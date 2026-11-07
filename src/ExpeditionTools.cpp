#include "GameTools.hpp"
#include "Gml.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

using namespace Gml;

namespace
{
	// o_hero only exists while an expedition runs, o_pause while the player paused it,
	// o_fight_window while a battle is on screen.

	bool InExpedition()
	{
		return InstanceCount("o_hero") > 0;
	}

	void RequireExpedition()
	{
		if (!InExpedition())
			throw std::runtime_error("No expedition is running, start one from the camp first");
	}

	std::string ClassName(double HeroClass)
	{
		switch (static_cast<int>(HeroClass))
		{
		case 0: return "Warrior";
		case 1: return "Rogue";
		case 2: return "Necromancer";
		default: return "class " + std::to_string(static_cast<int>(HeroClass));
		}
	}

	// The game joins stat lines with '#', e.g. "13-20#+421#" and "Damage#Max hp#"
	std::vector<std::string> SplitHash(const std::string& Text)
	{
		std::vector<std::string> Parts;
		size_t Start = 0;
		while (Start < Text.size())
		{
			size_t End = Text.find('#', Start);
			if (End == std::string::npos)
				End = Text.size();
			Parts.push_back(Text.substr(Start, End - Start));
			Start = End + 1;
		}
		return Parts;
	}

	// Reads a [title, values, labels, ...] array, as used by items and the hero's stat panel
	Json StatLines(const YYRValue& Text, std::string* Title = nullptr)
	{
		Json Stats = Json::array();
		if (KindOf(Text) != VALUE_ARRAY || static_cast<int>(Call("array_length_1d", { Text })) < 3)
			return Stats;

		if (Title)
			*Title = ToStdString(Call("array_get", { Text, 0.0 }));
		std::vector<std::string> Values = SplitHash(ToStdString(Call("array_get", { Text, 1.0 })));
		std::vector<std::string> Labels = SplitHash(ToStdString(Call("array_get", { Text, 2.0 })));

		for (size_t i = 0; i < Values.size() && i < Labels.size(); i++)
			Stats.push_back({ { "stat", Labels[i] }, { "value", Values[i] } });
		return Stats;
	}

	Json ItemJson(double Item)
	{
		std::string Name;
		Json Stats = StatLines(ReadVariable(Item, "text"), &Name);
		return {
			{ "id", Number(Item) },
			{ "name", Name },
			{ "type", Number(ReadInstanceNumber(Item, "itm_index")) },
			{ "rarity", Number(ReadInstanceNumber(Item, "itm_rare")) },
			{ "level", Number(ReadInstanceNumber(Item, "item_level")) },
			{ "stats", std::move(Stats) },
		};
	}

	// During a battle the fighting hero has the live hp
	std::pair<double, double> HeroHp()
	{
		double FightHero = FindInstance("o_fight_hero");
		if (FightHero != INSTANCE_NOONE && InstanceExists(FightHero))
			return { ReadInstanceNumber(FightHero, "hp"), ReadInstanceNumber(FightHero, "hpmax") };
		return { ReadGlobalNumber("HP"), ReadGlobalNumber("HPmax") };
	}

	// --- Tools (game thread only) ---

	Json ExpeditionOverview(const Json&)
	{
		bool Paused = InstanceCount("o_pause") > 0;
		if (!InExpedition())
			return { { "in_expedition", false }, { "paused", Paused } };

		bool InBattle = InstanceCount("o_fight_window") > 0;
		auto [Hp, MaxHp] = HeroHp();
		double DayTimer = ReadGlobalNumber("day_timer");
		double DayLength = ReadGlobalNumber("day_timer_max");

		Json Result = {
			{ "in_expedition", true },
			{ "paused", Paused },
			{ "in_battle", InBattle },
			{ "loop", Number(ReadGlobalNumber("circle_num")) },
			{ "tile", Number(ReadGlobalNumber("road_active")) },
			{ "tiles_per_loop", Number(ReadGlobalNumber("road_length")) },
			{ "day_progress", DayLength > 0 ? std::round(DayTimer / DayLength * 100.0) / 100.0 : 0.0 },
			{ "hp", Number(Hp) },
			{ "max_hp", Number(MaxHp) },
			{ "potions", Number(ReadGlobalNumber("heal_potions")) },
			{ "cards_in_hand", InstanceCount("o_card") },
			{ "enemies_on_map", InstanceCount("o_enemy") },
		};
		if (InBattle)
			Result["battle_enemies"] = InstanceCount("o_fight_enemy");
		return Result;
	}

	Json PlayerState(const Json&)
	{
		RequireExpedition();

		auto [Hp, MaxHp] = HeroHp();
		double Xp = ReadGlobalNumber("XP");
		double XpCap = ReadGlobalNumber("XPCAP");

		return {
			{ "class", ClassName(ReadGlobalNumber("hero_class")) },
			{ "hp", Number(Hp) },
			{ "max_hp", Number(MaxHp) },
			{ "xp", Number(Xp) },
			{ "xp_for_level_up", Number(XpCap) },
			{ "xp_needed", Number((std::max)(0.0, XpCap - Xp)) },
			{ "potions", Number(ReadGlobalNumber("heal_potions")) },
			{ "max_potions", Number(ReadGlobalNumber("heal_potions_max")) },
		};
	}

	Json GetEquipment(const Json&)
	{
		RequireExpedition();

		std::vector<std::pair<double, double>> Slots; // slot number, instance
		int SlotCount = InstanceCount("o_equip_slot");
		double SlotObject = ObjectIndexByName("o_equip_slot");
		for (int i = 0; i < SlotCount; i++)
		{
			double Slot = static_cast<double>(Call("instance_find", { SlotObject, static_cast<double>(i) }));
			Slots.push_back({ ReadInstanceNumber(Slot, "slot_num"), Slot });
		}
		std::sort(Slots.begin(), Slots.end());

		Json Equipped = Json::array();
		for (const auto& [SlotNum, Slot] : Slots)
		{
			double Item = ReadInstanceNumber(Slot, "item_index");
			bool HasItem = std::isfinite(Item) && Item >= 0 && InstanceExists(Item);
			Equipped.push_back({
				{ "slot", Number(SlotNum) },
				{ "slot_type", Number(ReadInstanceNumber(Slot, "slot_index")) },
				{ "item", HasItem ? ItemJson(Item) : Json(nullptr) },
			});
		}

		Json Inventory = Json::array();
		for (const YYRValue& Entry : ReadList(ReadGlobalNumber("inv_items")))
		{
			double Item = static_cast<double>(Entry);
			if (InstanceExists(Item))
				Inventory.push_back(ItemJson(Item));
		}

		return {
			{ "equipped", std::move(Equipped) },
			{ "inventory", std::move(Inventory) },
			{ "inventory_size", Number(ReadGlobalNumber("inv_length")) },
			{ "stats", StatLines(ReadVariable(INSTANCE_GLOBAL, "TXT_stat")) },
		};
	}

	Json NoArguments()
	{
		return { { "type", "object" }, { "properties", Json::object() } };
	}
}

void RegisterExpeditionTools(McpServer& Server)
{
	Server.AddTool(GameThreadTool(
		"expedition_overview",
		"Current state of the expedition in one call: whether the game is paused, the loop count, whether a battle is going on, "
		"the hero's position on the loop and hp, the time of day, potions, cards in hand and enemies on the map.",
		NoArguments(),
		ExpeditionOverview));

	Server.AddTool(GameThreadTool(
		"player_state",
		"The hero's class, hp and max hp, xp and the xp needed for the next level up, and healing potions.",
		NoArguments(),
		PlayerState));

	Server.AddTool(GameThreadTool(
		"get_equipment",
		"The hero's equipment slots and the items in them, the items in the inventory, and the hero's stats as the game shows them. "
		"An item fits a slot when its type matches the slot_type.",
		NoArguments(),
		GetEquipment));
}
