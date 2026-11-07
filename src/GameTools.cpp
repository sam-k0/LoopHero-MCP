#include "GameTools.hpp"
#include "GameThread.hpp"

const std::vector<ToolCategory>& GetToolCategories()
{
	static const std::vector<ToolCategory> s_Categories = {
		{
			"ExpeditionTools",
			"Expedition tools: start with expedition_overview (paused, loop, battle, hero hp). "
			"player_state has the hero's hp and xp, get_equipment the equipped items, the inventory and the hero's stats. "
			"get_cards lists the hand and the deck; add_cards and remove_cards change the hand, so confirm with the user first.",
			RegisterExpeditionTools,
		},
		{
			"DataTools",
			"Data tools (game internals, for debugging): game_overview counts the live instances per object. Useful objects: "
			"o_hero (the hero during an expedition), o_enemy, o_card (cards in hand), o_item (inventory and equipment), o_road (loop tiles), "
			"o_controller and o_camp_controller. Use list_instances to get instance ids, then get_variables to read them; the global "
			"variables hold most of the run state. set_variable and call_function change the live game, so confirm with the user first.",
			RegisterDataTools,
		},
	};
	return s_Categories;
}

McpTool GameThreadTool(std::string Name, std::string Description, Json Schema, Json (*Impl)(const Json&))
{
	return {
		std::move(Name),
		std::move(Description),
		std::move(Schema),
		[Impl](const Json& Args) { return GameThread::Run([Impl, Args] { return Impl(Args); }); },
	};
}
