#include "McpServer.hpp"
#include "Plugin.hpp"
#include <stdexcept>
#include <algorithm>
#include <cstring>

namespace
{
	const char* SUPPORTED_VERSIONS[] = { "2025-06-18", "2025-03-26", "2024-11-05" };

	enum RpcError
	{
		PARSE_ERROR = -32700,
		INVALID_REQUEST = -32600,
		METHOD_NOT_FOUND = -32601,
		INVALID_PARAMS = -32602,
		INTERNAL_ERROR = -32603,
	};

	// Thrown inside request handlers to produce a JSON-RPC error
	struct RpcException : std::runtime_error
	{
		int Code;
		RpcException(int ErrorCode, const std::string& Message) : std::runtime_error(Message), Code(ErrorCode) {}
	};

	const Json* Find(const Json& Object, const char* Key)
	{
		if (!Object.is_object())
			return nullptr;
		auto It = Object.find(Key);
		return It == Object.end() ? nullptr : &*It;
	}

	void CollectToolName(const Json& Message, std::vector<std::string>& Tools)
	{
		if (!Message.is_object())
			return;
		const Json* Method = Find(Message, "method");
		if (!Method || !Method->is_string() || *Method != "tools/call")
			return;
		const Json* Params = Find(Message, "params");
		const Json* Name = Params ? Find(*Params, "name") : nullptr;
		if (Name && Name->is_string())
			Tools.push_back(Name->get<std::string>());
	}

	Json ErrorMessage(const Json& Id, int Code, const std::string& Message)
	{
		return {
			{ "jsonrpc", "2.0" },
			{ "id", Id },
			{ "error", { { "code", Code }, { "message", Message } } },
		};
	}

	HttpResponse JsonResponse(int Status, const Json& Body)
	{
		HttpResponse Response;
		Response.Status = Status;
		Response.ContentType = "application/json";
		Response.Body = DumpJson(Body);
		return Response;
	}

	// Blocks DNS rebinding: browsers always send Origin, so only accept local pages
	bool IsAllowedOrigin(const std::string& Origin)
	{
		std::string Host = Origin;
		for (const char* Scheme : { "http://", "https://" })
		{
			if (Host.rfind(Scheme, 0) == 0)
			{
				Host.erase(0, strlen(Scheme));
				break;
			}
		}

		if (Host.rfind("[::1]", 0) == 0)
			Host = "[::1]";
		else
			Host = Host.substr(0, Host.find_first_of(":/"));

		return Host == "localhost" || Host == "127.0.0.1" || Host == "[::1]";
	}
}

std::string DumpJson(const Json& Value)
{
	// Game strings aren't guaranteed to be valid UTF-8
	return Value.dump(-1, ' ', false, Json::error_handler_t::replace);
}

McpServer::McpServer(std::string Name, std::string Version, std::string Instructions, bool Verbose)
	: m_Name(std::move(Name)), m_Version(std::move(Version)), m_Instructions(std::move(Instructions)), m_Verbose(Verbose)
{
}

void McpServer::AddTool(McpTool Tool)
{
	m_Tools.push_back(std::move(Tool));
}

HttpResponse McpServer::HandleHttp(const HttpRequest& Request)
{
	std::vector<std::string> Tools;
	HttpResponse Response = HandleHttpRequest(Request, Tools);

	if (m_Verbose)
	{
		std::string Summary;
		if (Tools.empty())
		{
			Summary = Request.Method + " " + Request.Path;
		}
		else
		{
			Summary = Tools.size() > 1 ? "tools " : "tool ";
			for (size_t i = 0; i < Tools.size(); i++)
			{
				if (i > 0)
					Summary += ", ";
				Summary += Tools[i];
			}
		}
		Summary += " -> " + std::to_string(Response.Status);
		Misc::Print(Summary);
	}

	return Response;
}

HttpResponse McpServer::HandleHttpRequest(const HttpRequest& Request, std::vector<std::string>& Tools)
{
	if (Request.Path != "/mcp")
	{
		HttpResponse Response;
		Response.Status = 404;
		Response.ContentType = "text/plain";
		Response.Body = "The MCP endpoint is /mcp";
		return Response;
	}

	if (const std::string* Origin = Request.Header("origin"); Origin && !IsAllowedOrigin(*Origin))
	{
		HttpResponse Response;
		Response.Status = 403;
		Response.ContentType = "text/plain";
		Response.Body = "Origin not allowed";
		return Response;
	}

	// No server-initiated SSE stream and no sessions to delete
	if (Request.Method != "POST")
	{
		HttpResponse Response;
		Response.Status = 405;
		Response.Headers.emplace_back("Allow", "POST");
		return Response;
	}

	Json Message;
	try
	{
		Message = Json::parse(Request.Body);
	}
	catch (const std::exception& e)
	{
		return JsonResponse(400, ErrorMessage(nullptr, PARSE_ERROR, e.what()));
	}

	Json Reply;
	if (Message.is_array())
	{
		// Batches were dropped in 2025-06-18, but older clients may still send them
		if (Message.empty())
			return JsonResponse(400, ErrorMessage(nullptr, INVALID_REQUEST, "Empty batch"));

		Json Replies = Json::array();
		for (const Json& Item : Message)
		{
			CollectToolName(Item, Tools);
			Json ItemReply = HandleMessage(Item);
			if (!ItemReply.is_null())
				Replies.push_back(std::move(ItemReply));
		}
		if (!Replies.empty())
			Reply = std::move(Replies);
	}
	else
	{
		CollectToolName(Message, Tools);
		Reply = HandleMessage(Message);
	}

	if (Reply.is_null())
	{
		HttpResponse Response;
		Response.Status = 202;
		return Response;
	}

	return JsonResponse(200, Reply);
}

Json McpServer::HandleMessage(const Json& Message)
{
	if (!Message.is_object())
		return ErrorMessage(nullptr, INVALID_REQUEST, "Expected a JSON-RPC object");

	const Json* Method = Find(Message, "method");
	const Json* Id = Find(Message, "id");

	// A response to a request we never sent
	if (!Method)
		return nullptr;

	if (!Method->is_string())
		return ErrorMessage(Id ? *Id : Json(), INVALID_REQUEST, "method must be a string");

	// Notifications (notifications/initialized, notifications/cancelled, ...) need no reply
	if (!Id)
		return nullptr;

	if (!Id->is_string() && !Id->is_number())
		return ErrorMessage(nullptr, INVALID_REQUEST, "id must be a string or number");

	const Json* Params = Find(Message, "params");
	if (Params && !Params->is_object())
		return ErrorMessage(*Id, INVALID_PARAMS, "params must be an object");

	try
	{
		return {
			{ "jsonrpc", "2.0" },
			{ "id", *Id },
			{ "result", HandleRequest(Method->get<std::string>(), Params) },
		};
	}
	catch (const RpcException& e)
	{
		return ErrorMessage(*Id, e.Code, e.what());
	}
	catch (const std::exception& e)
	{
		return ErrorMessage(*Id, INTERNAL_ERROR, e.what());
	}
}

Json McpServer::HandleRequest(const std::string& Method, const Json* Params)
{
	if (Method == "initialize")
	{
		std::string Version = SUPPORTED_VERSIONS[0];
		if (const Json* Requested = Params ? Find(*Params, "protocolVersion") : nullptr; Requested && Requested->is_string())
		{
			for (const char* Supported : SUPPORTED_VERSIONS)
			{
				if (*Requested == Supported)
					Version = Supported;
			}
		}

		Json Result = {
			{ "protocolVersion", Version },
			{ "capabilities", { { "tools", { { "listChanged", false } } } } },
			{ "serverInfo", { { "name", m_Name }, { "version", m_Version } } },
		};
		if (!m_Instructions.empty())
			Result["instructions"] = m_Instructions;
		return Result;
	}

	if (Method == "ping")
		return Json::object();

	if (Method == "tools/list")
	{
		Json Tools = Json::array();
		for (const McpTool& Tool : m_Tools)
		{
			Tools.push_back({
				{ "name", Tool.Name },
				{ "description", Tool.Description },
				{ "inputSchema", Tool.InputSchema },
			});
		}
		return { { "tools", std::move(Tools) } };
	}

	if (Method == "tools/call")
		return CallTool(Params);

	throw RpcException(METHOD_NOT_FOUND, "Method not found: " + Method);
}

Json McpServer::CallTool(const Json* Params)
{
	const Json* Name = Params ? Find(*Params, "name") : nullptr;
	if (!Name || !Name->is_string())
		throw RpcException(INVALID_PARAMS, "tools/call needs a tool name");

	auto Tool = std::find_if(m_Tools.begin(), m_Tools.end(), [&](const McpTool& Candidate) { return *Name == Candidate.Name; });
	if (Tool == m_Tools.end())
		throw RpcException(INVALID_PARAMS, "Unknown tool: " + Name->get<std::string>());

	Json Arguments = Json::object();
	if (const Json* Given = Find(*Params, "arguments"); Given && !Given->is_null())
	{
		if (!Given->is_object())
			throw RpcException(INVALID_PARAMS, "arguments must be an object");
		Arguments = *Given;
	}

	// Errors inside a tool are reported as a tool result, so the model can see them and retry
	try
	{
		Json Output = Tool->Handler(Arguments);

		Json Result = {
			{ "content", Json::array({ { { "type", "text" }, { "text", DumpJson(Output) } } }) },
		};
		if (Output.is_object())
			Result["structuredContent"] = std::move(Output);
		return Result;
	}
	catch (const std::exception& e)
	{
		return {
			{ "content", Json::array({ { { "type", "text" }, { "text", e.what() } } }) },
			{ "isError", true },
		};
	}
}
