#pragma once
#include <string>
#include <vector>
#include "Json.hpp"
#include "Plugin.hpp"

// Helpers for calling into the game. Everything here must run on the game thread.
namespace Gml
{
	constexpr double INSTANCE_NOONE = -4.0;
	constexpr double INSTANCE_ALL = -3.0;
	constexpr double INSTANCE_GLOBAL = -5.0;

	// Limits for converting nested arrays / structs, the game has some huge ones
	struct ReadLimits
	{
		int MaxDepth = 2;
		int MaxItems = 50;
	};

	// Calls a GML builtin, throws if it doesn't exist
	YYRValue Call(const std::string& Name, const std::vector<YYRValue>& Args = {});

	int KindOf(const YYRValue& Value);

	// Copies the string right away, the runner may free it once the RValue goes away
	std::string ToStdString(const YYRValue& Value);

	YYRValue Undefined();

	// GML only has doubles, prints whole numbers (ids, counts, ...) without ".0"
	Json Number(double Value);

	Json ToJson(const YYRValue& Value, const ReadLimits& Limits, int Depth = 0);
	YYRValue FromJson(const Json& Value);

	std::string ObjectName(double ObjectIndex);

	// Throws if there is no object with that name
	double ObjectIndexByName(const std::string& Name);

	bool InstanceExists(double Instance);
	double InstanceObject(double Instance);

	// Number of live instances of the object (and its children), 0 if the object doesn't exist
	int InstanceCount(const std::string& ObjectName);

	// First live instance of the object, INSTANCE_NOONE if there is none
	double FindInstance(const std::string& ObjectName);

	// Target is an instance id or INSTANCE_GLOBAL
	YYRValue ReadVariable(double Target, const std::string& Name);

	double ReadGlobalNumber(const std::string& Name);
	double ReadInstanceNumber(double Instance, const std::string& Name);

	// Contents of a ds_list, empty if the list doesn't exist (anymore)
	std::vector<YYRValue> ReadList(double List);
}
