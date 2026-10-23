#pragma once
#include <string>
#include <vector>
#include <utility>
#include <functional>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <set>

struct HttpRequest
{
	std::string Method;
	std::string Path; // without the query string
	std::vector<std::pair<std::string, std::string>> Headers; // names lowercased
	std::string Body;

	const std::string* Header(const std::string& LowercaseName) const;
};

struct HttpResponse
{
	int Status = 200;
	std::string ContentType;
	std::string Body;
	std::vector<std::pair<std::string, std::string>> Headers;
};

// Small blocking HTTP/1.1 server, one thread per connection. Only Content-Length bodies are supported.
class HttpServer
{
public:
	using Handler = std::function<HttpResponse(const HttpRequest&)>;

	~HttpServer();

	// Binds and starts the accept thread, returns false (with Error set) if the socket couldn't be bound
	bool Start(const std::string& BindAddress, unsigned short Port, Handler RequestHandler, std::string& Error);

	// Closes every socket and waits for the connection threads to finish
	void Stop();

private:
	void AcceptLoop();
	void ServeConnection(uintptr_t Client);

	Handler m_Handler;
	uintptr_t m_Listener = ~uintptr_t(0);
	std::thread m_AcceptThread;
	std::atomic<bool> m_Running = false;

	std::mutex m_ClientsLock;
	std::condition_variable m_ClientsDone;
	std::set<uintptr_t> m_Clients;
};
