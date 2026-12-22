#include "GameTools.hpp"
#include "GameThread.hpp"
#include "Gml.hpp"
#include "InstanceContext.hpp"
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

	// --- Cards ---
	// Cards in hand are o_card instances. global.card_deck is a ds_list with one entry per card index:
	// 1 = in the deck, 0 = unlocked but not in the deck, -1 = locked.

	// The hand row, cards spawned elsewhere fly there anyway
	constexpr double HAND_Y = 359.0;

	const char* DeckStatus(double Status)
	{
		if (Status > 0)
			return "in_deck";
		return Status == 0 ? "unlocked" : "locked";
	}

	bool StructHas(const YYRValue& Struct, const std::string& Name)
	{
		return KindOf(Struct) == VALUE_OBJECT && static_cast<bool>(Call("variable_struct_exists", { Struct, Name }));
	}

	YYRValue StructGet(const YYRValue& Struct, const std::string& Name)
	{
		return Call("variable_struct_get", { Struct, Name });
	}

	// The game keeps its loaded language data in global.texts as nested structs:
	// texts.sectionMap.cardroad.pairs["crd<index>_1"].pair.val. Reading it in memory also sees
	// names added or changed at runtime (e.g. by mods with custom cards).
	std::string CardNameFromTexts(int CardIndex)
	{
		YYRValue Texts = ReadVariable(INSTANCE_GLOBAL, "texts");
		if (!StructHas(Texts, "sectionMap"))
			return "";

		YYRValue Sections = StructGet(Texts, "sectionMap");
		if (!StructHas(Sections, "cardroad"))
			return "";

		YYRValue Road = StructGet(Sections, "cardroad");
		if (!StructHas(Road, "pairs"))
			return "";

		YYRValue Pairs = StructGet(Road, "pairs");
		std::string Key = "crd" + std::to_string(CardIndex) + "_1";
		if (!StructHas(Pairs, Key))
			return "";

		YYRValue Entry = StructGet(Pairs, Key);
		if (!StructHas(Entry, "pair"))
			return "";

		YYRValue Pair = StructGet(Entry, "pair");
		if (!StructHas(Pair, "val"))
			return "";

		YYRValue Value = StructGet(Pair, "val");
		return KindOf(Value) == VALUE_STRING ? ToStdString(Value) : "";
	}

	// Fallback to the game's language file (local/lang_<global.lang>.ini, [cardroad] crd<index>_1),
	// empty if there is none
	std::string CardNameFromFile(int CardIndex)
	{
		char Exe[MAX_PATH] = { 0 };
		GetModuleFileNameA(nullptr, Exe, MAX_PATH);
		std::string Path(Exe);
		Path.erase(Path.find_last_of("\\/") + 1);
		Path += "local\\lang_" + ToStdString(ReadVariable(INSTANCE_GLOBAL, "lang")) + ".ini";

		char Name[256] = { 0 };
		std::string Key = "crd" + std::to_string(CardIndex) + "_1";
		GetPrivateProfileStringA("cardroad", Key.c_str(), "", Name, sizeof(Name), Path.c_str());
		return Name;
	}

	// Runtime card name, empty if there is none
	std::string CardName(int CardIndex)
	{
		std::string Name = CardNameFromTexts(CardIndex);
		return Name.empty() ? CardNameFromFile(CardIndex) : Name;
	}

	// Cards in hand, left to right
	std::vector<double> HandCards()
	{
		std::vector<std::pair<double, double>> Cards; // slot, instance
		double CardObject = ObjectIndexByName("o_card");
		int Count = InstanceCount("o_card");
		for (int i = 0; i < Count; i++)
		{
			double Card = static_cast<double>(Call("instance_find", { CardObject, static_cast<double>(i) }));
			Cards.push_back({ ReadInstanceNumber(Card, "card_number"), Card });
		}
		std::sort(Cards.begin(), Cards.end());

		std::vector<double> Result;
		for (const auto& [Slot, Card] : Cards)
			Result.push_back(Card);
		return Result;
	}

	// card_number is the card's slot in the hand (and sets its depth). card_destroy doesn't move the other cards, so close
	// the gaps like the game does when a card is played, otherwise new cards land on top of old ones.
	void CompactHand()
	{
		std::vector<double> Cards = HandCards();
		for (size_t Slot = 0; Slot < Cards.size(); Slot++)
		{
			Call("variable_instance_set", { Cards[Slot], "card_number", static_cast<double>(Slot) });
			Call("variable_instance_set", { Cards[Slot], "depth", -10500.0 - Slot });
		}
	}

	Json CardJson(double Card)
	{
		return {
			{ "id", Number(Card) },
			{ "card_index", Number(ReadInstanceNumber(Card, "card_index")) },
			{ "name", ToStdString(ReadVariable(Card, "name")) },
			{ "type", Number(ReadInstanceNumber(Card, "card_type")) },
		};
	}

	Json HandJson()
	{
		Json Hand = Json::array();
		for (double Card : HandCards())
			Hand.push_back(CardJson(Card));
		return Hand;
	}

	// "key": [numbers], at least one
	std::vector<double> NumberListArg(const Json& Args, const char* Key)
	{
		auto It = Args.find(Key);
		if (It == Args.end() || !It->is_array() || It->empty())
			throw std::runtime_error(std::string("Argument '") + Key + "' must be a non-empty array of numbers");

		std::vector<double> Values;
		for (const Json& Value : *It)
		{
			if (!Value.is_number())
				throw std::runtime_error(std::string("Argument '") + Key + "' must only contain numbers");
			Values.push_back(Value.get<double>());
		}
		return Values;
	}

	// Drops queued work unless dismissed, so a timeout/shutdown can't leave work for a later card event
	class InstanceWorkGuard
	{
	public:
		explicit InstanceWorkGuard(const std::vector<double>& Instances) : m_Instances(Instances) {}
		~InstanceWorkGuard() { CancelAll(); }

		InstanceWorkGuard(const InstanceWorkGuard&) = delete;
		InstanceWorkGuard& operator=(const InstanceWorkGuard&) = delete;

		void CancelAll()
		{
			if (!m_Active)
				return;
			m_Active = false;
			for (double Instance : m_Instances)
				InstanceContext::Cancel(Instance);
		}

		void Dismiss() { m_Active = false; }

	private:
		const std::vector<double>& m_Instances;
		bool m_Active = true;
	};

	// Waits until the work queued for Instances ran (one frame per check), so the result can be read back
	void WaitForInstanceWork(const std::vector<double>& Instances)
	{
		InstanceWorkGuard Guard(Instances);
		for (int Frame = 0; Frame < 120; Frame++)
		{
			bool Waiting = GameThread::Run([Instances]() -> Json {
				for (double Instance : Instances)
				{
					if (InstanceContext::IsPending(Instance) && InstanceExists(Instance))
						return true;
				}
				return false;
			}).get<bool>();
			if (!Waiting)
				break;
		}

		// Instances without a single event in 120 frames, don't let their work run at some random later point
		Guard.CancelAll();
	}

	Json GetCards(const Json&)
	{
		Json Deck = Json::array();
		std::vector<YYRValue> Entries = ReadList(ReadGlobalNumber("card_deck"));
		for (size_t i = 0; i < Entries.size(); i++)
		{
			std::string Name = CardName(static_cast<int>(i));
			if (Name.empty()) // unused card index
				continue;
			Deck.push_back({
				{ "card_index", i },
				{ "name", Name },
				{ "status", DeckStatus(static_cast<double>(Entries[i])) },
			});
		}

		int MaxCards = static_cast<int>(ReadGlobalNumber("max_cards"));
		int InHand = InstanceCount("o_card");
		return {
			{ "in_expedition", InExpedition() },
			{ "hand", HandJson() },
			{ "max_cards", MaxCards },
			{ "free_slots", (std::max)(0, MaxCards - InHand) },
			{ "deck", std::move(Deck) },
		};
	}

	// Like the game's own give-cards cheat: create the card, set card_index, then __card_name() as the card
	// fills in the name, texts, type and card back
	Json StartAddCards(const std::vector<double>& CardIndexes)
	{
		RequireExpedition();

		std::vector<YYRValue> Entries = ReadList(ReadGlobalNumber("card_deck"));
		for (double CardIndex : CardIndexes)
		{
			if (CardIndex != std::floor(CardIndex) || CardIndex < 0 || CardIndex >= Entries.size())
				throw std::runtime_error("There is no card with index " + Json(CardIndex).dump() + " (see get_cards)");
			if (static_cast<double>(Entries[static_cast<size_t>(CardIndex)]) < 0)
				throw std::runtime_error("Card " + std::to_string(static_cast<int>(CardIndex)) + " (" + CardName(static_cast<int>(CardIndex)) + ") is locked");
		}

		int Free = static_cast<int>(ReadGlobalNumber("max_cards")) - InstanceCount("o_card");
		if (static_cast<int>(CardIndexes.size()) > Free)
			throw std::runtime_error("Only " + std::to_string((std::max)(0, Free)) + " cards fit in the hand, the game would discard the oldest ones");

		// The create event puts each new card into slot instance_number - 1
		CompactHand();

		double CardObject = ObjectIndexByName("o_card");
		std::vector<double> Created;
		{
			InstanceWorkGuard Guard(Created);
			for (double CardIndex : CardIndexes)
			{
				double Slot = InstanceCount("o_card");
				double Card = static_cast<double>(Call("instance_create_depth", { Slot * 50.0, HAND_Y, -10500.0 - Slot, CardObject }));
				Call("variable_instance_set", { Card, "card_index", CardIndex });
				Created.push_back(Card);
				InstanceContext::Queue(Card, [](CInstance* Self) {
					InstanceContext::CallScript(Self, YYRValue(std::string("__card_name")));
				});
			}
			Guard.Dismiss();
		}
		return Created;
	}

	Json AddCards(const Json& Args)
	{
		std::vector<double> CardIndexes = NumberListArg(Args, "card_indexes");
		Json Created = GameThread::Run([CardIndexes] { return StartAddCards(CardIndexes); });

		std::vector<double> Cards = Created.get<std::vector<double>>();
		WaitForInstanceWork(Cards);

		return GameThread::Run([Cards]() -> Json {
			Json Added = Json::array();
			for (double Card : Cards)
			{
				if (InstanceExists(Card))
					Added.push_back(CardJson(Card));
			}
			return { { "added", std::move(Added) }, { "hand", HandJson() } };
		});
	}

	// Runs the card's own card_destroy method, the one the game uses to discard cards
	Json StartRemoveCards(const std::vector<double>& Cards)
	{
		RequireExpedition();

		double CardObject = ObjectIndexByName("o_card");
		for (double Card : Cards)
		{
			if (!InstanceExists(Card) || InstanceObject(Card) != CardObject)
				throw std::runtime_error(std::to_string(static_cast<long long>(Card)) + " is not a card in the hand (use the ids from get_cards)");
		}

		InstanceWorkGuard Guard(Cards);
		for (double Card : Cards)
		{
			InstanceContext::Queue(Card, [Card](CInstance* Self) {
				InstanceContext::CallScript(Self, ReadVariable(Card, "card_destroy"));
			});
		}
		Guard.Dismiss();
		return nullptr;
	}

	Json RemoveCards(const Json& Args)
	{
		std::vector<double> Given = NumberListArg(Args, "ids");
		std::vector<double> Cards;
		for (double Card : Given)
		{
			if (std::find(Cards.begin(), Cards.end(), Card) == Cards.end())
				Cards.push_back(Card);
		}
		GameThread::Run([Cards] { return StartRemoveCards(Cards); });
		WaitForInstanceWork(Cards);

		return GameThread::Run([Cards]() -> Json {
			Json Removed = Json::array();
			Json NotRemoved = Json::array();
			for (double Card : Cards)
				(InstanceExists(Card) ? NotRemoved : Removed).push_back(Number(Card));
			CompactHand();
			return { { "removed", std::move(Removed) }, { "not_removed", std::move(NotRemoved) }, { "hand", HandJson() } };
		});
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

	Server.AddTool(GameThreadTool(
		"get_cards",
		"The cards in hand (left to right, with the instance id remove_cards takes), how many more fit in the hand, "
		"and every card of the game with its card_index and whether it is in the deck, unlocked but not in the deck, or locked.",
		NoArguments(),
		GetCards));

	Server.AddTool({
		"add_cards",
		"Puts cards into the hand, like the game's own give-cards cheat. Locked cards and more cards than fit in the hand "
		"(see free_slots in get_cards) are refused. Changes the running game.",
		{
			{ "type", "object" },
			{ "properties", {
				{ "card_indexes", { { "type", "array" }, { "items", { { "type", "integer" } } },
					{ "description", "card_index of each card to add (from get_cards), repeat one to add it several times" } } },
			} },
			{ "required", { "card_indexes" } },
		},
		AddCards,
	});

	Server.AddTool({
		"remove_cards",
		"Discards cards from the hand the way the game does when the hand overflows. Changes the running game.",
		{
			{ "type", "object" },
			{ "properties", {
				{ "ids", { { "type", "array" }, { "items", { { "type", "integer" } } },
					{ "description", "Instance ids of cards in hand (from get_cards)" } } },
			} },
			{ "required", { "ids" } },
		},
		RemoveCards,
	});
}
