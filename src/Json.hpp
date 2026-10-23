#pragma once
#include <nlohmann/json.hpp>

// Keeps keys in insertion order, so tool output reads like the game data
using Json = nlohmann::ordered_json;
