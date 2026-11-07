#include "Gml.hpp"
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <stdexcept>

namespace Gml
{
	constexpr double DS_TYPE_LIST = 2.0;

	YYRValue Call(const std::string& Name, const std::vector<YYRValue>& Args)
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

	Json Number(double Value)
	{
		if (std::isfinite(Value) && Value == std::floor(Value) && std::fabs(Value) < 1e15)
			return static_cast<long long>(Value);
		return Value;
	}

	Json ToJson(const YYRValue& Value, const ReadLimits& Limits, int Depth)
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

	double ObjectIndexByName(const std::string& Name)
	{
		static std::map<std::string, double> s_Cache;
		auto It = s_Cache.find(Name);
		if (It != s_Cache.end())
			return It->second;

		double Index = static_cast<double>(Call("asset_get_index", { Name }));
		// asset_get_index also finds sprites, rooms, ... with that name
		if (Index < 0 || !static_cast<bool>(Call("object_exists", { Index })) || ObjectName(Index) != Name)
			throw std::runtime_error("Unknown object: " + Name + " (use list_objects to find names)");
		return s_Cache[Name] = Index;
	}

	bool InstanceExists(double Instance)
	{
		return static_cast<bool>(Call("instance_exists", { Instance }));
	}

	double InstanceObject(double Instance)
	{
		return static_cast<double>(Call("variable_instance_get", { Instance, "object_index" }));
	}

	int InstanceCount(const std::string& ObjectName)
	{
		return static_cast<int>(Call("instance_number", { ObjectIndexByName(ObjectName) }));
	}

	double FindInstance(const std::string& ObjectName)
	{
		return static_cast<double>(Call("instance_find", { ObjectIndexByName(ObjectName), 0.0 }));
	}

	YYRValue ReadVariable(double Target, const std::string& Name)
	{
		if (Target == INSTANCE_GLOBAL)
			return Call("variable_global_get", { Name });
		return Call("variable_instance_get", { Target, Name });
	}

	// NaN (null in JSON) if the variable isn't a number, e.g. not set yet
	static double ToNumber(const YYRValue& Value)
	{
		switch (KindOf(Value))
		{
		case VALUE_REAL:
		case VALUE_BOOL:
			return Value.As<RValue>().Real;
		case VALUE_INT32:
			return Value.As<RValue>().I32;
		case VALUE_INT64:
			return static_cast<double>(Value.As<RValue>().I64);
		default:
			return std::numeric_limits<double>::quiet_NaN();
		}
	}

	double ReadGlobalNumber(const std::string& Name)
	{
		return ToNumber(ReadVariable(INSTANCE_GLOBAL, Name));
	}

	double ReadInstanceNumber(double Instance, const std::string& Name)
	{
		return ToNumber(ReadVariable(Instance, Name));
	}

	std::vector<YYRValue> ReadList(double List)
	{
		std::vector<YYRValue> Items;
		if (!std::isfinite(List) || !static_cast<bool>(Call("ds_exists", { List, DS_TYPE_LIST })))
			return Items;

		int Size = static_cast<int>(Call("ds_list_size", { List }));
		for (int i = 0; i < Size; i++)
			Items.push_back(Call("ds_list_find_value", { List, static_cast<double>(i) }));
		return Items;
	}
}
