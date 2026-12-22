#pragma once
#include <functional>
#include "Plugin.hpp"

// Game scripts that use self (e.g. __card_name) need a CInstance*, which builtins can't hand out for an instance id.
// Work queued here runs from the code execute callback the next time one of the instance's events runs,
// with that instance as self, like a GML with() block. Other than OnCodeExecute, these may be called from any thread.
namespace InstanceContext
{
	void Queue(double Instance, std::function<void(CInstance* Self)> Work);

	// True while queued work for the instance hasn't run yet
	bool IsPending(double Instance);

	// Drops queued work, e.g. after the instance was destroyed before any of its events ran
	void Cancel(double Instance);

	// Call from the EVT_CODE_EXECUTE callback, before the event's code runs
	void OnCodeExecute(CInstance* Self);

	// Calls a game script (by name, e.g. "__card_name") or a method value with Self as self and other
	YYRValue CallScript(CInstance* Self, const YYRValue& Script, const std::vector<YYRValue>& Args = {});
}
