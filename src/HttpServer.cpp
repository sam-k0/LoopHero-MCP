#include "HttpServer.hpp"
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <algorithm>
#include <cctype>

namespace
{
	constexpr size_t MAX_HEADER_SIZE = 64 * 1024;
	constexpr size_t MAX_BODY_SIZE = 4 * 1024 * 1024;
	constexpr DWORD IDLE_TIMEOUT_MS = 60 * 1000;

	std::string ToLower(std::string Text)
	{
		std::transform(Text.begin(), Text.end(), Text.begin(), [](unsigned char c) { return static_cast<char>(tolower(c)); });
		return Text;
	}

	std::string Trim(const std::string& Text)
	{
		size_t Begin = Text.find_first_not_of(" \t");
		if (Begin == std::string::npos)
			return "";
		size_t End = Text.find_last_not_of(" \t");
		return Text.substr(Begin, End - Begin + 1);
	}

	const char* StatusText(int Status)
	{
		switch (Status)
		{
		case 200: return "OK";
		case 202: return "Accepted";
		case 204: return "No Content";
		case 400: return "Bad Request";
		case 403: return "Forbidden";
		case 404: return "Not Found";
		case 405: return "Method Not Allowed";
		case 406: return "Not Acceptable";
		case 411: return "Length Required";
		case 413: return "Payload Too Large";
		case 415: return "Unsupported Media Type";
		case 431: return "Request Header Fields Too Large";
		case 500: return "Internal Server Error";
		case 501: return "Not Implemented";
		case 503: return "Service Unavailable";
		default: return "Unknown";
		}
	}

	bool SendAll(SOCKET Socket, const std::string& Data)
	{
		size_t Sent = 0;
		while (Sent < Data.size())
		{
			int Chunk = static_cast<int>(std::min<size_t>(Data.size() - Sent, 64 * 1024));
			int Result = send(Socket, Data.data() + Sent, Chunk, 0);
			if (Result <= 0)
				return false;
			Sent += Result;
		}
		return true;
	}

	void SendResponse(SOCKET Socket, const HttpResponse& Response, bool KeepAlive)
	{
		std::string Out = "HTTP/1.1 " + std::to_string(Response.Status) + " " + StatusText(Response.Status) + "\r\n";
		if (!Response.ContentType.empty())
			Out += "Content-Type: " + Response.ContentType + "\r\n";
		Out += "Content-Length: " + std::to_string(Response.Body.size()) + "\r\n";
		Out += KeepAlive ? "Connection: keep-alive\r\n" : "Connection: close\r\n";
		for (const auto& [Name, Value] : Response.Headers)
			Out += Name + ": " + Value + "\r\n";
		Out += "\r\n";
		Out += Response.Body;
		SendAll(Socket, Out);
	}

	HttpResponse ErrorResponse(int Status)
	{
		HttpResponse Response;
		Response.Status = Status;
		Response.ContentType = "text/plain";
		Response.Body = StatusText(Status);
		return Response;
	}
}

const std::string* HttpRequest::Header(const std::string& LowercaseName) const
{
	for (const auto& [Name, Value] : Headers)
	{
		if (Name == LowercaseName)
			return &Value;
	}
	return nullptr;
}

HttpServer::~HttpServer()
{
	Stop();
}

bool HttpServer::Start(const std::string& BindAddress, unsigned short Port, Handler RequestHandler, std::string& Error)
{
	WSADATA WsaData;
	if (int Result = WSAStartup(MAKEWORD(2, 2), &WsaData))
	{
		Error = "WSAStartup failed with " + std::to_string(Result);
		return false;
	}

	sockaddr_in Address = {};
	Address.sin_family = AF_INET;
	Address.sin_port = htons(Port);
	if (inet_pton(AF_INET, BindAddress.c_str(), &Address.sin_addr) != 1)
	{
		Error = "Invalid bind address " + BindAddress;
		WSACleanup();
		return false;
	}

	SOCKET Listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (Listener == INVALID_SOCKET)
	{
		Error = "socket() failed with " + std::to_string(WSAGetLastError());
		WSACleanup();
		return false;
	}

	// Don't let another process steal the port
	BOOL Exclusive = TRUE;
	setsockopt(Listener, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&Exclusive), sizeof(Exclusive));

	if (bind(Listener, reinterpret_cast<sockaddr*>(&Address), sizeof(Address)) == SOCKET_ERROR || listen(Listener, SOMAXCONN) == SOCKET_ERROR)
	{
		Error = "Couldn't listen on " + BindAddress + ":" + std::to_string(Port) + " (error " + std::to_string(WSAGetLastError()) + ")";
		closesocket(Listener);
		WSACleanup();
		return false;
	}

	m_Handler = std::move(RequestHandler);
	m_Listener = Listener;
	m_Running = true;
	m_AcceptThread = std::thread(&HttpServer::AcceptLoop, this);
	return true;
}

void HttpServer::Stop()
{
	if (!m_Running.exchange(false))
		return;

	closesocket(static_cast<SOCKET>(m_Listener));
	if (m_AcceptThread.joinable())
		m_AcceptThread.join();

	std::vector<std::thread> ClientThreads;
	{
		std::lock_guard Lock(m_ClientsLock);
		for (uintptr_t Client : m_Clients)
			shutdown(static_cast<SOCKET>(Client), SD_BOTH);
		ClientThreads.swap(m_ClientThreads);
	}

	// The accept loop is gone, so no new connection threads can be queued
	for (auto& ClientThread : ClientThreads)
	{
		if (ClientThread.joinable())
			ClientThread.join();
	}

	WSACleanup();
}

void HttpServer::AcceptLoop()
{
	while (m_Running)
	{
		SOCKET Client = accept(static_cast<SOCKET>(m_Listener), nullptr, nullptr);
		if (Client == INVALID_SOCKET)
			continue; // closed by Stop(), or a transient error

		DWORD Timeout = IDLE_TIMEOUT_MS;
		setsockopt(Client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&Timeout), sizeof(Timeout));

		{
			std::lock_guard Lock(m_ClientsLock);
			if (!m_Running)
			{
				closesocket(Client);
				break;
			}
			m_Clients.insert(Client);
			m_ClientThreads.emplace_back(&HttpServer::ServeConnection, this, static_cast<uintptr_t>(Client));
		}
	}
}

void HttpServer::ServeConnection(uintptr_t ClientHandle)
{
	SOCKET Client = static_cast<SOCKET>(ClientHandle);
	std::string Buffer;
	char Chunk[8192];

	auto ReadMore = [&]() -> bool
	{
		int Received = recv(Client, Chunk, sizeof(Chunk), 0);
		if (Received <= 0)
			return false;
		Buffer.append(Chunk, Received);
		return true;
	};

	while (m_Running)
	{
		// Read the request head
		size_t HeadEnd;
		while ((HeadEnd = Buffer.find("\r\n\r\n")) == std::string::npos)
		{
			if (Buffer.size() > MAX_HEADER_SIZE)
			{
				SendResponse(Client, ErrorResponse(431), false);
				goto Done;
			}
			if (!ReadMore())
				goto Done;
		}

		{
			HttpRequest Request;
			std::string Head = Buffer.substr(0, HeadEnd);
			Buffer.erase(0, HeadEnd + 4);

			size_t LineEnd = Head.find("\r\n");
			std::string RequestLine = Head.substr(0, LineEnd);

			size_t FirstSpace = RequestLine.find(' ');
			size_t SecondSpace = RequestLine.find(' ', FirstSpace + 1);
			if (FirstSpace == std::string::npos || SecondSpace == std::string::npos)
			{
				SendResponse(Client, ErrorResponse(400), false);
				goto Done;
			}

			Request.Method = RequestLine.substr(0, FirstSpace);
			Request.Path = RequestLine.substr(FirstSpace + 1, SecondSpace - FirstSpace - 1);
			std::string Version = RequestLine.substr(SecondSpace + 1);
			if (size_t Query = Request.Path.find('?'); Query != std::string::npos)
				Request.Path.erase(Query);

			while (LineEnd != std::string::npos)
			{
				size_t Next = Head.find("\r\n", LineEnd + 2);
				std::string Line = Head.substr(LineEnd + 2, Next == std::string::npos ? std::string::npos : Next - LineEnd - 2);
				LineEnd = Next;

				size_t Colon = Line.find(':');
				if (Colon == std::string::npos)
					continue;
				Request.Headers.emplace_back(ToLower(Trim(Line.substr(0, Colon))), Trim(Line.substr(Colon + 1)));
			}

			bool KeepAlive = Version == "HTTP/1.1";
			if (const std::string* Connection = Request.Header("connection"))
			{
				std::string Value = ToLower(*Connection);
				if (Value == "close")
					KeepAlive = false;
				else if (Value == "keep-alive")
					KeepAlive = true;
			}

			if (Request.Header("transfer-encoding"))
			{
				SendResponse(Client, ErrorResponse(411), false);
				goto Done;
			}

			size_t ContentLength = 0;
			if (const std::string* Length = Request.Header("content-length"))
			{
				char* End = nullptr;
				unsigned long long Parsed = strtoull(Length->c_str(), &End, 10);
				if (Length->empty() || *End != '\0')
				{
					SendResponse(Client, ErrorResponse(400), false);
					goto Done;
				}
				if (Parsed > MAX_BODY_SIZE)
				{
					SendResponse(Client, ErrorResponse(413), false);
					goto Done;
				}
				ContentLength = static_cast<size_t>(Parsed);
			}

			while (Buffer.size() < ContentLength)
			{
				if (!ReadMore())
					goto Done;
			}
			Request.Body = Buffer.substr(0, ContentLength);
			Buffer.erase(0, ContentLength);

			HttpResponse Response;
			try
			{
				Response = m_Handler(Request);
			}
			catch (...)
			{
				Response = ErrorResponse(500);
			}

			SendResponse(Client, Response, KeepAlive && m_Running);
			if (!KeepAlive)
				break;
		}
	}

Done:
	closesocket(Client);

	std::lock_guard Lock(m_ClientsLock);
	m_Clients.erase(ClientHandle);
}
