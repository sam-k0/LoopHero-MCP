#pragma once
#include "McpServer.hpp"

// Registers the Loop Hero tools. Their handlers hop onto the game thread themselves.
void RegisterGameTools(McpServer& Server);
