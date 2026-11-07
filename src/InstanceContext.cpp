#include "InstanceContext.hpp"
#include "Gml.hpp"
#include <exception>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace InstanceContext
{
	// Instance id -> queued work. Only touched on the game thread.
	static std::unordered_map<int, std::vector<std::function<void(CInstance*)>>> s_Pending;

	void Queue(double Instance, std::function<void(CInstance* Self)> Work)
	{
		s_Pending[static_cast<int>(Instance)].push_back(std::move(Work));
	}

	bool IsPending(double Instance)
	{
		return s_Pending.count(static_cast<int>(Instance)) != 0;
	}

	void Cancel(double Instance)
	{
		s_Pending.erase(static_cast<int>(Instance));
	}

	void OnCodeExecute(CInstance* Self)
	{
		// Runs for every event of every instance, keep the common case cheap
		if (s_Pending.empty() || !Self)
			return;

		auto It = s_Pending.find(Self->i_id);
		if (It == s_Pending.end())
			return;

		std::vector<std::function<void(CInstance*)>> Work = std::move(It->second);
		s_Pending.erase(It);

		for (auto& Job : Work)
		{
			try
			{
				Job(Self);
			}
			catch (const std::exception& Error)
			{
				Misc::Print(std::string("Queued work for instance ") + std::to_string(Self->i_id) + " failed: " + Error.what(), CLR_RED);
			}
		}
	}

	YYRValue CallScript(CInstance* Self, const YYRValue& Script, const std::vector<YYRValue>& Args)
	{
		// script_execute takes a script index, so resolve names and unwrap methods (their self is Self anyway)
		YYRValue Index = Script;
		if (Gml::KindOf(Script) == VALUE_STRING)
		{
			std::string Name = Gml::ToStdString(Script);
			Index = Gml::Call("asset_get_index", { Name });
			if (static_cast<double>(Index) < 0 || !static_cast<bool>(Gml::Call("script_exists", { Index })))
				throw std::runtime_error("Unknown script: " + Name);
		}
		else if (Gml::KindOf(Script) == VALUE_OBJECT)
		{
			Index = Gml::Call("method_get_index", { Script });
		}

		std::vector<YYRValue> CallArgs = { Index };
		CallArgs.insert(CallArgs.end(), Args.begin(), Args.end());

		YYRValue Result;
		if (!CallBuiltin(Result, "script_execute", Self, Self, CallArgs))
			throw std::runtime_error("GML function not found: script_execute");
		return Result;
	}
}
