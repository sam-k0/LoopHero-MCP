#pragma once
#include <string>
#include <vector>
#include <functional>
#include "Json.hpp"
#include "HttpServer.hpp"

// Serializes without throwing on invalid UTF-8
std::string DumpJson(const Json& Value);

struct McpTool
{
	std::string Name;
	std::string Description;
	Json InputSchema;

	// Returns the tool result. Throw std::exception to report a tool error to the client.
	std::function<Json(const Json& Arguments)> Handler;
};

// MCP over the Streamable HTTP transport (JSON responses only, no SSE, no sessions).
class McpServer
{
public:
	McpServer(std::string Name, std::string Version, std::string Instructions, bool Verbose = false);

	void AddTool(McpTool Tool);

	// Entry point for the HTTP server
	HttpResponse HandleHttp(const HttpRequest& Request);

private:
	HttpResponse HandleHttpRequest(const HttpRequest& Request, std::vector<std::string>& Tools);

	// Returns null for notifications and stray responses, which get no reply
	Json HandleMessage(const Json& Message);
	Json HandleRequest(const std::string& Method, const Json* Params);
	Json CallTool(const Json* Params);

	std::string m_Name;
	std::string m_Version;
	std::string m_Instructions;
	bool m_Verbose;
	std::vector<McpTool> m_Tools;
};
