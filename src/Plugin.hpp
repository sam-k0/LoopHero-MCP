#pragma once
#include <string>
#include "SDK/SDK.hpp"

inline const std::string gPluginName = "sam-k0.loophero.mcp";
inline const std::string gPluginVersion = "0.1.0";

DllExport inline std::string GetPluginName() // For yytk, mandatory
{
	return gPluginName;
}

namespace Misc
{
	// Never pass text as the format string, game strings contain '%' ("% chance for").
	inline void Print(const std::string& Text, Color TextColor = CLR_DEFAULT)
	{
		PrintMessage(TextColor, "%s", (gPluginName + ": " + Text).c_str());
	}
}
