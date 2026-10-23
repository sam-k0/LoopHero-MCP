#include "GameTools.hpp"
#include "GameThread.hpp"
#include "Plugin.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <stdexcept>

namespace
{
	constexpr double INSTANCE_ALL = -3.0;
	constexpr double INSTANCE_GLOBAL = -5.0;

	// Limits for converting nested arrays / structs, the game has some huge ones
	struct ReadLimits
	{
		int MaxDepth = 2;
		int MaxItems = 50;
	};

	// --- GML helpers (game thread only) ---

	YYRValue Call(const std::string& Name, const std::vector<YYRValue>& Args = {})
	{
		YYRValue Result;
		if (!CallBuiltin(Result, Name, nullptr, nullptr, Args))
			throw std::runtime_error("GML function not found: " + Name);
		return Result;
	}

	int KindOf(const YYRValue& Value)
	{
		return Value.As<RValue>().Kind & 0xFFFFFF;
	}

	// Copies the string right away, the runner may free it once the RValue goes away
	std::string ToStdString(const YYRValue& Value)
	{
		const char* Text = static_cast<const char*>(Value);
		return Text ? Text : "";
	}

	YYRValue Undefined()
	{
		RValue Raw = {};
		Raw.Kind = VALUE_UNDEFINED;
		return YYRValue(Raw);
	}

	// GML only has doubles, print whole numbers (ids, counts, ...) without ".0"
	Json Number(double Value)
	{
		if (std::isfinite(Value) && Value == std::floor(Value) && std::fabs(Value) < 1e15)
			return static_cast<long long>(Value);
		return Value;
	}

	Json ToJson(const YYRValue& Value, const ReadLimits& Limits, int Depth = 0)
	{
		const RValue& Raw = Value.As<RValue>();

		switch (KindOf(Value))
		{
		case VALUE_REAL:
			return Number(Raw.Real);
		case VALUE_INT32:
			return Raw.I32;
		case VALUE_INT64:
			return Raw.I64;
		case VALUE_BOOL:
			return Raw.Real != 0.0;
		case VALUE_STRING:
			return ToStdString(Value);
		case VALUE_UNDEFINED:
		case VALUE_UNSET:
		case VALUE_NULL:
			return nullptr;
		case VALUE_ARRAY:
		{
			int Length = static_cast<int>(Call("array_length_1d", { Value }));
			if (Depth >= Limits.MaxDepth)
				return { { "type", "array" }, { "length", Length } };

			Json Items = Json::array();
			for (int i = 0; i < Length && i < Limits.MaxItems; i++)
				Items.push_back(ToJson(Call("array_get", { Value, static_cast<double>(i) }), Limits, Depth + 1));
			if (Length > Limits.MaxItems)
				Items.push_back("... " + std::to_string(Length - Limits.MaxItems) + " more");
			return Items;
		}
		case VALUE_OBJECT:
		{
			std::string Type = ToStdString(Call("typeof", { Value }));
			if (Type != "struct")
				return "<" + Type + ">";

			YYRValue Names = Call("variable_struct_get_names", { Value });
			int Count = static_cast<int>(Call("array_length_1d", { Names }));
			if (Depth >= Limits.MaxDepth)
				return { { "type", "struct" }, { "fields", Count } };

			Json Fields = Json::object();
			for (int i = 0; i < Count && i < Limits.MaxItems; i++)
			{
				std::string Name = ToStdString(Call("array_get", { Names, static_cast<double>(i) }));
				Fields[Name] = ToJson(Call("variable_struct_get", { Value, Name }), Limits, Depth + 1);
			}
			if (Count > Limits.MaxItems)
				Fields["..."] = std::to_string(Count - Limits.MaxItems) + " more fields";
			return Fields;
		}
		case VALUE_PTR:
		{
			char Buffer[32];
			snprintf(Buffer, sizeof(Buffer), "<ptr %p>", Raw.Pointer);
			return Buffer;
		}
		default:
			return "<kind " + std::to_string(KindOf(Value)) + ">";
		}
	}

	YYRValue FromJson(const Json& Value)
	{
		if (Value.is_boolean())
			return YYRValue(Value.get<bool>());
		if (Value.is_number())
			return YYRValue(Value.get<double>());
		if (Value.is_string())
			return YYRValue(Value.get<std::string>());
		if (Value.is_null())
			return Undefined();
		throw std::runtime_error("Only numbers, strings, booleans and null can be passed to the game");
	}

	std::string ObjectName(double ObjectIndex)
	{
		static std::map<int, std::string> s_Cache;
		int Index = static_cast<int>(ObjectIndex);
		auto It = s_Cache.find(Index);
		if (It != s_Cache.end())
			return It->second;
		return s_Cache[Index] = ToStdString(Call("object_get_name", { ObjectIndex }));
	}

	bool InstanceExists(double Instance)
	{
		return static_cast<bool>(Call("instance_exists", { Instance }));
	}

	double InstanceObject(double Instance)
	{
		return static_cast<double>(Call("variable_instance_get", { Instance, "object_index" }));
	}

	double ObjectIndexByName(const std::string& Name)
	{
		double Index = static_cast<double>(Call("asset_get_index", { Name }));
		// asset_get_index also finds sprites, rooms, ... with that name
		if (Index < 0 || !static_cast<bool>(Call("object_exists", { Index })) || ObjectName(Index) != Name)
			throw std::runtime_error("Unknown object: " + Name + " (use list_objects to find names)");
		return Index;
	}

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

	YYRValue ReadVariable(double Target, const std::string& Name)
	{
		if (Target == INSTANCE_GLOBAL)
			return Call("variable_global_get", { Name });
		return Call("variable_instance_get", { Target, Name });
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
			{ "hero_exists", PerObject.count(static_cast<int>(static_cast<double>(Call("asset_get_index", { "o_hero" })))) > 0 },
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

		YYRValue NewValue = FromJson(*Value);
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

	McpTool OnGameThread(std::string Name, std::string Description, Json Schema, Json (*Impl)(const Json&))
	{
		return {
			std::move(Name),
			std::move(Description),
			std::move(Schema),
			[Impl](const Json& Args) { return GameThread::Run([Impl, Args] { return Impl(Args); }); },
		};
	}
}

void RegisterGameTools(McpServer& Server)
{
	Server.AddTool(OnGameThread(
		"game_overview",
		"Counts the live instances per object. Shows which screen the game is on (camp, expedition, menu) and which objects exist right now.",
		{ { "type", "object" }, { "properties", Json::object() } },
		GameOverview));

	Server.AddTool(OnGameThread(
		"list_objects",
		"Lists the game's object types (o_hero, o_enemy, o_card, ...), whether or not an instance of them exists.",
		{
			{ "type", "object" },
			{ "properties", { { "filter", { { "type", "string" }, { "description", "Only return object names containing this text" } } } } },
		},
		ListObjects));

	Server.AddTool(OnGameThread(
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
	Server.AddTool(OnGameThread(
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
	Server.AddTool(OnGameThread(
		"set_variable",
		"Sets a variable on an instance or a global variable and returns the stored value. Changes the running game.",
		std::move(SetSchema),
		SetVariable));

	Json CallSchema = { { "type", "object" }, { "properties", LimitProperties() }, { "required", Json::array({ "name" }) } };
	CallSchema["properties"]["name"] = { { "type", "string" }, { "description", "GML builtin function name, e.g. instance_exists" } };
	CallSchema["properties"]["args"] = { { "type", "array" }, { "items", { { "type", Json::array({ "number", "string", "boolean", "null" }) } } }, { "description", "Arguments (numbers, strings, booleans, null for undefined)" } };
	Server.AddTool(OnGameThread(
		"call_function",
		"Calls any GML builtin function in the game and returns its result. Wrong arguments can raise a GML error and crash the game, so check the GameMaker manual for the signature first.",
		std::move(CallSchema),
		CallFunction));
}
