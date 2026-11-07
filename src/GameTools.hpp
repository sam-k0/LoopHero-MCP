#pragma once
#include <vector>
#include "McpServer.hpp"

// A group of tools that is switched on and off in the [MCP] section of options.ini
struct ToolCategory
{
	const char* Setting;      // options.ini key, e.g. "DataTools"
	const char* Instructions; // appended to the server instructions while the category is enabled
	void (*Register)(McpServer& Server);
};

const std::vector<ToolCategory>& GetToolCategories();

// Wraps Impl so it runs on the game thread
McpTool GameThreadTool(std::string Name, std::string Description, Json Schema, Json (*Impl)(const Json&));

// Game internals for debugging: objects, instances, raw variables, GML builtins
void RegisterDataTools(McpServer& Server);

// Helps the player during an expedition: game state, hero, equipment
void RegisterExpeditionTools(McpServer& Server);
