#include "GameTools.hpp"
#include "Gml.hpp"
#include <algorithm>
#include <map>
#include <stdexcept>

using namespace Gml;

namespace
{
	// --- Argument helpers ---

	const Json* Arg(const Json& Args, const char* Key)
	{
		auto It = Args.find(Key);
		return It == Args.end() || It->is_null() ? nullptr : &*It;
	}

	std::string StringArg(const Json& Args, const char* Key)
	{
		const Json* Value = Arg(Args, Key);
		if (!Value || !Value->is_string())
			throw std::runtime_error(std::string("Argument '") + Key + "' must be a string");
		return Value->get<std::string>();
	}

	int IntArg(const Json& Args, const char* Key, int Default, int Min, int Max)
	{
		const Json* Value = Arg(Args, Key);
		if (!Value)
			return Default;
		if (!Value->is_number())
			throw std::runtime_error(std::string("Argument '") + Key + "' must be a number");
		return std::clamp(Value->get<int>(), Min, Max);
	}

	ReadLimits LimitsArg(const Json& Args)
	{
		ReadLimits Limits;
		Limits.MaxDepth = IntArg(Args, "max_depth", Limits.MaxDepth, 0, 8);
		Limits.MaxItems = IntArg(Args, "max_items", Limits.MaxItems, 1, 1000);
		return Limits;
	}

	// "global" or an instance id; checks that the instance still exists
	double TargetArg(const Json& Args)
	{
		const Json* Value = Arg(Args, "instance");
		if (Value && Value->is_string() && *Value == "global")
			return INSTANCE_GLOBAL;
		if (!Value || !Value->is_number())
			throw std::runtime_error("Argument 'instance' must be an instance id or \"global\"");

		double Instance = Value->get<double>();
		// GML treats small numbers as object indices and would silently use the first instance of that object
		if (Instance < 100000)
			throw std::runtime_error("Instance ids start at 100000, " + std::to_string(static_cast<long long>(Instance)) + " looks like an object index (use list_instances)");
		if (!InstanceExists(Instance))
			throw std::runtime_error("Instance " + std::to_string(static_cast<long long>(Instance)) + " doesn't exist (anymore)");
		return Instance;
	}

	// --- Variable type checks (game thread only) ---

	bool IsNumberKind(int Kind)
	{
		return Kind == VALUE_REAL || Kind == VALUE_INT32 || Kind == VALUE_INT64;
	}

	bool IsNullKind(int Kind)
	{
		return Kind == VALUE_UNDEFINED || Kind == VALUE_UNSET || Kind == VALUE_NULL;
	}

	bool SameType(int OriginalKind, int NewKind)
	{
		if (IsNumberKind(OriginalKind) && IsNumberKind(NewKind))
			return true;
		if (IsNullKind(OriginalKind) && IsNullKind(NewKind))
			return true;
		return OriginalKind == NewKind;
	}

	const char* TypeName(int Kind)
	{
		if (IsNumberKind(Kind))
			return "number";
		if (IsNullKind(Kind))
			return "null";
		switch (Kind)
		{
		case VALUE_BOOL: return "bool";
		case VALUE_STRING: return "string";
		case VALUE_ARRAY: return "array";
		case VALUE_OBJECT: return "struct";
		case VALUE_PTR: return "pointer";
		default: return "another type";
		}
	}

	// --- Tools (game thread only) ---

	Json GameOverview(const Json&)
	{
		int Count = static_cast<int>(Call("instance_number", { INSTANCE_ALL }));

		std::map<int, int> PerObject;
		for (int i = 0; i < Count; i++)
		{
			double Instance = static_cast<double>(Call("instance_find", { INSTANCE_ALL, static_cast<double>(i) }));
			PerObject[static_cast<int>(InstanceObject(Instance))]++;
		}

		std::vector<std::pair<int, int>> Sorted(PerObject.begin(), PerObject.end());
		std::sort(Sorted.begin(), Sorted.end(), [](const auto& A, const auto& B) { return A.second > B.second; });

		Json Objects = Json::array();
		for (const auto& [Index, ObjectCount] : Sorted)
			Objects.push_back({ { "object", ObjectName(Index) }, { "object_index", Index }, { "count", ObjectCount } });

		return {
			{ "instance_count", Count },
			{ "hero_exists", PerObject.count(static_cast<int>(ObjectIndexByName("o_hero"))) > 0 },
			{ "objects", std::move(Objects) },
		};
	}

	Json ListObjects(const Json& Args)
	{
		std::string Filter;
		if (Arg(Args, "filter"))
			Filter = StringArg(Args, "filter");

		Json Objects = Json::array();
		for (int i = 0; static_cast<bool>(Call("object_exists", { static_cast<double>(i) })); i++)
		{
			std::string Name = ObjectName(i);
			if (Filter.empty() || Name.find(Filter) != std::string::npos)
				Objects.push_back({ { "object", Name }, { "object_index", i } });
		}
		return { { "objects", std::move(Objects) } };
	}

	Json ListInstances(const Json& Args)
	{
		double Object = INSTANCE_ALL;
		if (Arg(Args, "object"))
			Object = ObjectIndexByName(StringArg(Args, "object"));
		int Limit = IntArg(Args, "limit", 200, 1, 5000);

		int Count = static_cast<int>(Call("instance_number", { Object }));
		Json Instances = Json::array();
		for (int i = 0; i < Count && i < Limit; i++)
		{
			double Instance = static_cast<double>(Call("instance_find", { Object, static_cast<double>(i) }));
			Instances.push_back({
				{ "id", Number(Instance) },
				{ "object", ObjectName(InstanceObject(Instance)) },
				{ "x", Number(static_cast<double>(ReadVariable(Instance, "x"))) },
				{ "y", Number(static_cast<double>(ReadVariable(Instance, "y"))) },
			});
		}

		return { { "count", Count }, { "instances", std::move(Instances) } };
	}

	Json GetVariables(const Json& Args)
	{
		double Target = TargetArg(Args);
		ReadLimits Limits = LimitsArg(Args);

		std::vector<std::string> Names;
		if (const Json* Requested = Arg(Args, "names"))
		{
			if (!Requested->is_array())
				throw std::runtime_error("Argument 'names' must be an array of strings");
			for (const Json& Name : *Requested)
			{
				if (!Name.is_string())
					throw std::runtime_error("Argument 'names' must be an array of strings");
				Names.push_back(Name.get<std::string>());
			}
		}
		else
		{
			YYRValue AllNames = Call("variable_instance_get_names", { Target });
			int Count = static_cast<int>(Call("array_length_1d", { AllNames }));
			for (int i = 0; i < Count; i++)
				Names.push_back(ToStdString(Call("array_get", { AllNames, static_cast<double>(i) })));
			std::sort(Names.begin(), Names.end());
		}

		Json Variables = Json::object();
		for (const std::string& Name : Names)
			Variables[Name] = ToJson(ReadVariable(Target, Name), Limits);

		Json Result = Json::object();
		if (Target == INSTANCE_GLOBAL)
		{
			Result["instance"] = "global";
		}
		else
		{
			Result["instance"] = Number(Target);
			Result["object"] = ObjectName(InstanceObject(Target));
			Result["x"] = Number(static_cast<double>(ReadVariable(Target, "x")));
			Result["y"] = Number(static_cast<double>(ReadVariable(Target, "y")));
		}
		Result["variables"] = std::move(Variables);
		return Result;
	}

	Json SetVariable(const Json& Args)
	{
		double Target = TargetArg(Args);
		std::string Name = StringArg(Args, "name");
		const Json* Value = Args.contains("value") ? &Args["value"] : nullptr;
		if (!Value)
			throw std::runtime_error("Argument 'value' is required");

		bool Exists = Target == INSTANCE_GLOBAL
			? static_cast<bool>(Call("variable_global_exists", { Name }))
			: static_cast<bool>(Call("variable_instance_exists", { Target, Name }));
		if (!Exists)
			throw std::runtime_error("Variable '" + Name + "' doesn't exist (see get_variables)");

		YYRValue Original = ReadVariable(Target, Name);
		YYRValue NewValue = FromJson(*Value);
		if (!SameType(KindOf(Original), KindOf(NewValue)))
		{
			throw std::runtime_error("Variable '" + Name + "' is of type " + TypeName(KindOf(Original)) +
				", can't set it to " + TypeName(KindOf(NewValue)));
		}

		if (Target == INSTANCE_GLOBAL)
			Call("variable_global_set", { Name, NewValue });
		else
			Call("variable_instance_set", { Target, Name, NewValue });

		return { { "name", Name }, { "value", ToJson(ReadVariable(Target, Name), ReadLimits{}) } };
	}

	Json CallFunction(const Json& Args)
	{
		std::string Name = StringArg(Args, "name");

		std::vector<YYRValue> CallArgs;
		if (const Json* Given = Arg(Args, "args"))
		{
			if (!Given->is_array())
				throw std::runtime_error("Argument 'args' must be an array");
			for (const Json& Value : *Given)
				CallArgs.push_back(FromJson(Value));
		}

		return { { "result", ToJson(Call(Name, CallArgs), LimitsArg(Args)) } };
	}

	// --- Schemas ---

	Json LimitProperties()
	{
		return {
			{ "max_depth", { { "type", "integer" }, { "description", "How deep nested arrays / structs are expanded (default 2, max 8)" } } },
			{ "max_items", { { "type", "integer" }, { "description", "Max entries shown per array / struct (default 50)" } } },
		};
	}

	Json InstanceProperty()
	{
		return {
			{ "type", Json::array({ "integer", "string" }) },
			{ "description", "Instance id (from list_instances), or \"global\" for global variables" },
		};
	}
}

void RegisterDataTools(McpServer& Server)
{
	Server.AddTool(GameThreadTool(
		"game_overview",
		"Counts the live instances per object. Shows which screen the game is on (camp, expedition, menu) and which objects exist right now.",
		{ { "type", "object" }, { "properties", Json::object() } },
		GameOverview));

	Server.AddTool(GameThreadTool(
		"list_objects",
		"Lists the game's object types (o_hero, o_enemy, o_card, ...), whether or not an instance of them exists.",
		{
			{ "type", "object" },
			{ "properties", { { "filter", { { "type", "string" }, { "description", "Only return object names containing this text" } } } } },
		},
		ListObjects));

	Server.AddTool(GameThreadTool(
		"list_instances",
		"Lists live instances with their id, object and position. Pass an object name to only get instances of that object (and its children).",
		{
			{ "type", "object" },
			{ "properties", {
				{ "object", { { "type", "string" }, { "description", "Object name, e.g. o_hero or o_enemy" } } },
				{ "limit", { { "type", "integer" }, { "description", "Max instances to return (default 200)" } } },
			} },
		},
		ListInstances));

	Json GetSchema = { { "type", "object" }, { "properties", LimitProperties() }, { "required", Json::array({ "instance" }) } };
	GetSchema["properties"]["instance"] = InstanceProperty();
	GetSchema["properties"]["names"] = { { "type", "array" }, { "items", { { "type", "string" } } }, { "description", "Only read these variables (default: all of them)" } };
	Server.AddTool(GameThreadTool(
		"get_variables",
		"Reads the variables of an instance, or the global variables. Arrays and structs are expanded up to max_depth.",
		std::move(GetSchema),
		GetVariables));

	Json SetSchema = {
		{ "type", "object" },
		{ "properties", {
			{ "name", { { "type", "string" }, { "description", "Variable name" } } },
			{ "value", { { "type", Json::array({ "number", "string", "boolean", "null" }) }, { "description", "New value (null sets it to undefined)" } } },
		} },
		{ "required", Json::array({ "instance", "name", "value" }) },
	};
	SetSchema["properties"]["instance"] = InstanceProperty();
	Server.AddTool(GameThreadTool(
		"set_variable",
		"Sets an existing variable on an instance or a global variable and returns the stored value. The new value must have the same type as the current one. Changes the running game.",
		std::move(SetSchema),
		SetVariable));

	Json CallSchema = { { "type", "object" }, { "properties", LimitProperties() }, { "required", Json::array({ "name" }) } };
	CallSchema["properties"]["name"] = { { "type", "string" }, { "description", "GML builtin function name, e.g. instance_exists" } };
	CallSchema["properties"]["args"] = { { "type", "array" }, { "items", { { "type", Json::array({ "number", "string", "boolean", "null" }) } } }, { "description", "Arguments (numbers, strings, booleans, null for undefined)" } };
	Server.AddTool(GameThreadTool(
		"call_function",
		"Calls any GML builtin function in the game and returns its result. Wrong arguments can raise a GML error and crash the game, so check the GameMaker manual for the signature first.",
		std::move(CallSchema),
		CallFunction));
}
