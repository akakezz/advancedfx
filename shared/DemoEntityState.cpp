#include "DemoTimeline.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <tfdemo/gamestate.hpp>
#include <tfdemo/parser.hpp>

namespace advancedfx
{
namespace DemoTimeline
{
namespace
{
constexpr std::size_t MaxPlayerStateChanges = 1000000;
constexpr std::size_t MaxDerivedEvents = 20000;
constexpr std::size_t MaxIndexedEvents = 250000;
constexpr std::uint32_t InvalidEntityHandle = 0x1fffff;
constexpr std::uint32_t FlagOnGround = 1u << 0;
constexpr float FullChargeThreshold = 0.99f;

struct PlayerNetworkState
{
	int Class = -1;
	int Team = -1;
	int Alive = -1;
	int Airborne = -1;
	std::array<std::uint32_t, 5> Conditions{};
	bool HaveConditions = false;

	bool operator==(const PlayerNetworkState &other) const noexcept
	{
		return Class == other.Class && Team == other.Team && Alive == other.Alive &&
			Airborne == other.Airborne && Conditions == other.Conditions &&
			HaveConditions == other.HaveConditions;
	}
	bool operator!=(const PlayerNetworkState &other) const noexcept { return !(*this == other); }
};

struct PlayerNetworkChange
{
	int Tick = 0;
	PlayerNetworkState State;
};
using PlayerNetworkHistory = std::map<int, std::vector<PlayerNetworkChange>>;

struct BuildingSnapshot
{
	std::string Type;
	int Team = -1;
	int BuilderEntity = 0;
	int BuilderUserId = 0;
	std::string BuilderName;
	int Level = 1;
	int Health = 0;
	int MaxHealth = 0;
	bool UnderConstruction = false;
	bool Sapped = false;
	bool Mini = false;
};

enum class MedigunType
{
	Unknown,
	Standard,
	Kritzkrieg,
	QuickFix,
	Vaccinator
};

struct MedigunSnapshot
{
	int OwnerEntity = 0;
	int OwnerUserId = 0;
	std::string OwnerName;
	float Charge = -1.0f;
	int ItemDefinitionIndex = -1;
	int ResistType = -1;
	MedigunType Type = MedigunType::Unknown;
};

MedigunType MedigunTypeFromItemDefinition(int itemDefinitionIndex)
{
	switch (itemDefinitionIndex)
	{
	case 29: case 211: case 663:
	case 796: case 805: case 885: case 894: case 903: case 912: case 961: case 970:
	case 15008: case 15010: case 15025: case 15039: case 15050: case 15078: case 15097:
	case 15121: case 15122: case 15123: case 15145: case 15146:
		return MedigunType::Standard;
	case 35: return MedigunType::Kritzkrieg;
	case 411: return MedigunType::QuickFix;
	case 998: return MedigunType::Vaccinator;
	default: return MedigunType::Unknown;
	}
}

const char *MedigunTypeName(MedigunType type)
{
	switch (type)
	{
	case MedigunType::Standard: return "Medigun";
	case MedigunType::Kritzkrieg: return "Kritzkrieg";
	case MedigunType::QuickFix: return "Quick-Fix";
	case MedigunType::Vaccinator: return "Vaccinator";
	default: return "unknown Medigun";
	}
}

const char *MedigunResistTypeName(int resistType)
{
	switch (resistType)
	{
	case 0: return "bullet";
	case 1: return "blast";
	case 2: return "fire";
	default: return "unknown";
	}
}

struct ControlPointSnapshot
{
	int Owner = -1;
	bool Locked = false;
	int ProgressBucket = -1;
};

struct CartSnapshot
{
	int Team = -1;
	float Progress = 0.0f;
	int ProgressBucket = -1;
};

struct FlagSnapshot
{
	int Status = -1;
	int Team = -1;
	int Type = -1;
	int Disabled = -1;
	int OwnerEntity = 0;
	int OwnerUserId = 0;
	std::string OwnerName;
	int PreviousOwnerEntity = 0;
	int PreviousOwnerUserId = 0;
	std::string PreviousOwnerName;
};

void IncrementSaturated(std::uint32_t &value)
{
	if (value != (std::numeric_limits<std::uint32_t>::max)())
		++value;
}

std::string ClassName(int value)
{
	static const char *const names[] = {
		"unknown", "scout", "sniper", "soldier", "demoman", "medic", "heavy", "pyro", "spy", "engineer"
	};
	return value >= 0 && value <= 9 ? names[value] : "unknown";
}

std::string TeamName(int value)
{
	static const char *const names[] = {"unassigned", "spectator", "red", "blue"};
	return value >= 0 && value <= 3 ? names[value] : "unknown";
}

std::string TeamName(tfdemo::Team value)
{
	return tfdemo::to_string(value);
}

bool ReadInt(const tfdemo::Entity &entity, const char *table, const char *name, std::int64_t &out)
{
	const tfdemo::PropValue *value = table ? entity.find(table, name) : entity.find(name);
	if (!value || !value->is_int())
		return false;
	out = value->as_int();
	return true;
}

bool ReadFloat(const tfdemo::Entity &entity, const char *table, const char *name, float &out)
{
	const tfdemo::PropValue *value = table ? entity.find(table, name) : entity.find(name);
	if (!value || !value->is_float())
		return false;
	out = value->as_float();
	return true;
}

std::int64_t IntOr(const tfdemo::Entity &entity, const char *table, const char *name, std::int64_t fallback)
{
	std::int64_t value = fallback;
	ReadInt(entity, table, name, value);
	return value;
}

const tfdemo::Entity *EntityFromHandle(const tfdemo::ParserState &state, std::int64_t rawHandle)
{
	const std::uint32_t handle = static_cast<std::uint32_t>(rawHandle);
	if (handle == InvalidEntityHandle)
		return nullptr;
	const tfdemo::Entity *entity = state.entity(tfdemo::handle_to_index(handle));
	return entity && entity->handle() == handle ? entity : nullptr;
}

std::optional<tfdemo::PlayerInfo> PlayerInfoForEntity(const tfdemo::ParserState &state, int entityIndex)
{
	if (entityIndex <= 0)
		return std::nullopt;
	return state.player_by_entity(entityIndex);
}

void AddField(Event &event, const std::string &name, const std::string &value,
              FieldLayer layer = FieldLayer::Derived)
{
	if (!value.empty())
		event.EnrichedFields.push_back({name, value, layer});
}

void AddNumber(Event &event, const std::string &name, std::int64_t value,
               FieldLayer layer = FieldLayer::Derived)
{
	AddField(event, name, std::to_string(value), layer);
}

void AddFloat(Event &event, const std::string &name, float value,
              FieldLayer layer = FieldLayer::Derived)
{
	AddField(event, name, std::to_string(value), layer);
}

Event MakeEvent(int tick, Category category, const std::string &name, const std::string &summary,
                const char *evidence = "network_entity_state")
{
	Event event;
	event.Tick = tick;
	event.Kind = category;
	event.Name = name;
	event.Summary = summary;
	AddField(event, "evidence_source", evidence);
	return event;
}

void AddPlayerFields(Event &event, int userId, const std::string &name,
                     const PlayerNetworkState &state)
{
	if (userId > 0)
	{
		AddNumber(event, "userid", userId);
	}
	AddField(event, "player_name", name, FieldLayer::Context);
	if (state.Class > 0)
		AddField(event, "player_class", ClassName(state.Class), FieldLayer::Context);
	if (state.Team >= 0)
		AddField(event, "player_team", TeamName(state.Team), FieldLayer::Context);
	if (state.Alive >= 0)
		AddField(event, "player_alive", state.Alive ? "1" : "0", FieldLayer::Context);
	if (state.Airborne >= 0)
		AddField(event, "player_airborne", state.Airborne ? "1" : "0", FieldLayer::Context);
}

std::uint64_t NativeTransitionKey(int tick, int userId) noexcept
{
	return (std::uint64_t(static_cast<std::uint32_t>(tick)) << 32) |
		std::uint32_t(userId);
}

const char *ConditionName(unsigned condition)
{
	// TFCond values from the TF2 shared definitions. Keeping the full table
	// makes generic condition transitions searchable even when HLAE has not
	// yet assigned a dedicated gameplay-event interpretation to that bit.
	switch (condition)
	{
	case 0: return "slowed";
	case 1: return "zoomed";
	case 2: return "disguising";
	case 3: return "disguised";
	case 4: return "cloaked";
	case 5: return "invulnerable";
	case 6: return "teleported_glow";
	case 7: return "taunting";
	case 8: return "uber_fading";
	case 9: return "cloak_flickering";
	case 10: return "teleporting";
	case 11: return "crit_boosted";
	case 12: return "temporary_damage_bonus";
	case 13: return "dead_ringered";
	case 14: return "bonked";
	case 15: return "stunned";
	case 16: return "buffed";
	case 17: return "charging";
	case 18: return "demo_buff";
	case 19: return "crit_cola";
	case 20: return "in_heal_radius";
	case 21: return "healing";
	case 22: return "on_fire";
	case 23: return "overhealed";
	case 24: return "jarated";
	case 25: return "bleeding";
	case 26: return "defense_buffed";
	case 27: return "milked";
	case 28: return "mega_heal";
	case 29: return "regen_buff";
	case 30: return "marked_for_death";
	case 31: return "no_healing_damage_buff";
	case 32: return "speed_buff_ally";
	case 33: return "halloween_crit_candy";
	case 34: return "crit_canteen";
	case 35: return "crit_demo_charge";
	case 36: return "crit_hype";
	case 37: return "crit_first_blood";
	case 38: return "crit_on_win";
	case 39: return "crit_flag_capture";
	case 40: return "crit_on_kill";
	case 41: return "restrict_to_melee";
	case 42: return "defense_buff_no_crit_block";
	case 43: return "reprogrammed";
	case 44: return "crit_mmmph";
	case 45: return "defense_buff_mmmph";
	case 46: return "focus_buff";
	case 47: return "disguise_removed";
	case 48: return "marked_for_death_silent";
	case 49: return "disguised_as_dispenser";
	case 50: return "sapped";
	case 51: return "ubercharged_hidden";
	case 52: return "ubercharged_canteen";
	case 53: return "halloween_bomb_head";
	case 54: return "halloween_thriller";
	case 55: return "radius_heal_on_damage";
	case 56: return "crit_on_damage";
	case 57: return "uber_on_take_damage";
	case 58: return "uber_bullet_resist";
	case 59: return "uber_blast_resist";
	case 60: return "uber_fire_resist";
	case 61: return "small_bullet_resist";
	case 62: return "small_blast_resist";
	case 63: return "small_fire_resist";
	case 64: return "stealthed";
	case 65: return "medigun_debuff";
	case 66: return "stealthed_user_buff_fade";
	case 67: return "bullet_immune";
	case 68: return "blast_immune";
	case 69: return "fire_immune";
	case 70: return "prevent_death";
	case 71: return "mvm_bot_radiowave";
	case 72: return "halloween_speed_boost";
	case 73: return "halloween_quick_heal";
	case 74: return "halloween_giant";
	case 75: return "halloween_tiny";
	case 76: return "halloween_in_hell";
	case 77: return "halloween_ghost_mode";
	case 78: return "mini_crit_on_kill";
	case 79: return "obscured_smoke";
	case 80: return "parachute";
	case 81: return "blast_jumping";
	case 82: return "halloween_kart";
	case 83: return "halloween_kart_dash";
	case 84: return "balloon_head";
	case 85: return "melee_only";
	case 86: return "swimming_curse";
	case 87: return "freeze_input";
	case 88: return "halloween_kart_cage";
	case 89: return "has_rune";
	case 90: return "rune_strength";
	case 91: return "rune_haste";
	case 92: return "rune_regen";
	case 93: return "rune_resist";
	case 94: return "rune_vampire";
	case 95: return "rune_warlock";
	case 96: return "rune_precision";
	case 97: return "rune_agility";
	case 98: return "grappling_hook";
	case 99: return "grappling_hook_safe_fall";
	case 100: return "grappling_hook_latched";
	case 101: return "grappling_hook_bleeding";
	case 102: return "afterburn_immune";
	case 103: return "rune_knockout";
	case 104: return "rune_imbalance";
	case 105: return "crit_rune_temp";
	case 106: return "passtime_interception";
	case 107: return "swimming_no_effects";
	case 108: return "eyeaduct_underworld";
	case 109: return "king_rune";
	case 110: return "plague_rune";
	case 111: return "supernova_rune";
	case 112: return "plague";
	case 113: return "king_aura";
	case 114: return "spawn_outline";
	case 115: return "knocked_into_air";
	case 116: return "competitive_winner";
	case 117: return "competitive_loser";
	case 118: return "healing_debuff";
	case 119: return "passtime_penalty_debuff";
	case 120: return "grappled_to_player";
	case 121: return "grappled_by_player";
	case 122: return "parachute_deployed";
	case 123: return "gas";
	case 124: return "burning_pyro";
	case 125: return "rocketpack";
	case 126: return "lost_footing";
	case 127: return "air_current";
	case 128: return "halloween_hell_heal";
	case 129: return "powerup_mode_dominant";
	case 130: return "immune_to_pushback";
	default: return nullptr;
	}
}

bool IsAirborneCondition(unsigned condition)
{
	return condition == 80 || condition == 81 || condition == 115 || condition == 122 ||
		condition == 125 || condition == 126 || condition == 127;
}

// Track every condition bit internally, but only persist transitions that are
// useful when searching or interpreting gameplay moments.
bool IsSearchableCondition(unsigned condition)
{
	switch (condition)
	{
	case 0: case 1: case 3: case 4: case 5: case 7: case 11: case 14: case 15:
	case 16: case 17: case 22: case 23: case 24: case 25: case 26: case 27:
	case 28: case 30: case 32: case 48: case 50: case 58: case 59: case 60:
	case 61: case 62: case 63: case 67: case 68: case 69: case 80: case 81:
	case 98: case 115: case 123: case 124:
		return true;
	default:
		return false;
	}
}

std::string ConditionLabel(unsigned condition)
{
	switch (condition)
	{
	case 0: return "Slowed";
	case 1: return "Scoped / zoomed";
	case 3: return "Disguised";
	case 4: return "Cloak";
	case 5: return "Invulnerability / ÜberCharge";
	case 7: return "Taunting";
	case 11: return "Critical boost";
	case 14: return "Bonk!";
	case 15: return "Stun";
	case 16: return "Buff Banner";
	case 17: return "Demoman shield charge";
	case 22: return "Afterburn";
	case 23: return "Overhealed";
	case 24: return "Jarate";
	case 25: return "Bleeding";
	case 26: return "Defense buff";
	case 27: return "Mad Milk";
	case 28: return "Quick-Fix megaheal";
	case 30: return "Marked for death";
	case 32: return "Speed boost";
	case 48: return "Silent mark for death";
	case 50: return "Sapped";
	case 58: return "Über bullet resistance";
	case 59: return "Über blast resistance";
	case 60: return "Über fire resistance";
	case 61: return "Bullet resistance";
	case 62: return "Blast resistance";
	case 63: return "Fire resistance";
	case 67: return "Bullet immunity";
	case 68: return "Blast immunity";
	case 69: return "Fire immunity";
	case 80: return "Parachute";
	case 81: return "Blast jumping";
	case 98: return "Grappling hook";
	case 115: return "Knocked airborne / airblast";
	case 123: return "Gas Passer";
	case 124: return "Dragon's Fury afterburn";
	default:
		if (const char *name = ConditionName(condition))
		{
			std::string label(name);
			std::replace(label.begin(), label.end(), '_', ' ');
			if (!label.empty()) label[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(label[0])));
			return label;
		}
		return "Condition " + std::to_string(condition);
	}
}

bool IsBuildingClass(const std::string &name)
{
	return name == "CObjectSentrygun" || name == "CObjectDispenser" || name == "CObjectTeleporter";
}

std::string BuildingType(const tfdemo::Entity &entity)
{
	if (!entity.server_class)
		return "unknown";
	const std::string &name = entity.server_class->name;
	if (name == "CObjectSentrygun") return "sentry";
	if (name == "CObjectDispenser") return "dispenser";
	if (name == "CObjectTeleporter")
		return IntOr(entity, "DT_BaseObject", "m_iObjectMode", 0) == 1
			? "teleporter_exit" : "teleporter_entrance";
	return "unknown";
}

BuildingSnapshot ReadBuilding(const tfdemo::ParserState &state, const tfdemo::Entity &entity)
{
	BuildingSnapshot out;
	out.Type = BuildingType(entity);
	out.Team = static_cast<int>(IntOr(entity, "DT_BaseEntity", "m_iTeamNum", -1));
	const std::int64_t builderHandle = IntOr(entity, "DT_BaseObject", "m_hBuilder", InvalidEntityHandle);
	if (const tfdemo::Entity *builder = EntityFromHandle(state, builderHandle))
	{
		out.BuilderEntity = builder->index;
		if (const auto info = PlayerInfoForEntity(state, builder->index))
		{
			out.BuilderUserId = info->user_id;
			out.BuilderName = info->name;
		}
	}
	out.Level = static_cast<int>(IntOr(entity, "DT_BaseObject", "m_iUpgradeLevel", 1));
	out.Health = static_cast<int>(IntOr(entity, "DT_BaseObject", "m_iHealth", 0));
	out.MaxHealth = static_cast<int>(IntOr(entity, "DT_BaseObject", "m_iMaxHealth", 0));
	out.UnderConstruction = IntOr(entity, "DT_BaseObject", "m_bBuilding", 0) != 0;
	out.Sapped = IntOr(entity, "DT_BaseObject", "m_bHasSapper", 0) != 0;
	out.Mini = IntOr(entity, "DT_BaseObject", "m_bMiniBuilding", 0) != 0;
	return out;
}

bool IsOneOf(const std::string &value, std::initializer_list<const char *> names)
{
	for (const char *name : names)
		if (value == name) return true;
	return false;
}

bool HasChangedProperty(const tfdemo::Entity &entity, const tfdemo::EntityChange &change,
                       std::initializer_list<const char *> names)
{
	if (change.kind == tfdemo::EntityChange::Kind::Created)
		return true;
	if (!entity.server_class)
		return false;
	for (const int propertyIndex : change.changed_props)
	{
		if (propertyIndex < 0 || static_cast<std::size_t>(propertyIndex) >= entity.server_class->props.size())
			continue;
		if (IsOneOf(entity.server_class->props[static_cast<std::size_t>(propertyIndex)].name, names))
			return true;
	}
	return false;
}

bool IsProjectileClass(const std::string &name)
{
	return name.find("Projectile") != std::string::npos || name.find("Grenade") != std::string::npos ||
		name == "CTFStunBall" || name == "CTFBall_Ornament";
}

// Includes properties intentionally recognized but not persisted as events
// (for example active-weapon, cart-speed and capper-count updates). They should
// not be reported as unknown merely because they are not searchable moments.
bool IsInterpretedProperty(const std::string &className, const tfdemo::FlatProp &property)
{
	const std::string &name = property.name;
	if (className == "CTFPlayer")
		return IsOneOf(name, {"m_iClass", "m_iTeamNum", "m_lifeState", "m_fFlags",
			"m_vecOrigin", "m_vecOrigin[2]", "m_angEyeAngles[0]", "m_angEyeAngles[1]",
			"m_nPlayerCond", "m_nPlayerCondEx", "m_nPlayerCondEx2", "m_nPlayerCondEx3",
			"m_nPlayerCondEx4", "m_hActiveWeapon"});
	if (className == "CWeaponMedigun")
		return IsOneOf(name, {"m_hOwner", "m_flChargeLevel", "m_iItemDefinitionIndex", "m_nChargeResistType"});
	if (IsBuildingClass(className))
		return IsOneOf(name, {"m_iObjectType", "m_iObjectMode", "m_iTeamNum", "m_hBuilder",
			"m_iUpgradeLevel", "m_iHealth", "m_iMaxHealth", "m_bBuilding",
			"m_flPercentageConstructed", "m_bHasSapper", "m_bMiniBuilding"});
	if (className == "CTFObjectiveResource")
		return IsOneOf(name, {"m_iNumControlPoints", "m_iOwner", "m_iCappingTeam", "m_flLazyCapPerc",
			"m_bCPLocked", "m_bCPIsVisible", "m_iNumTeamMembers"});
	if (className == "CTeamTrainWatcher")
		return IsOneOf(name, {"m_iTeamNum", "m_flTotalProgress", "m_iTrainSpeedLevel", "m_nNumCappers"});
	if (className == "CCaptureFlag")
		return IsOneOf(name, {"m_nFlagStatus", "m_iTeamNum", "m_nType", "m_bDisabled", "m_hOwnerEntity", "m_hPrevOwner"});
	if (className.find("Projectile") != std::string::npos || className.find("Grenade") != std::string::npos ||
		className == "CTFStunBall" || className == "CTFBall_Ornament")
		return IsOneOf(name, {"m_vecOrigin", "m_angRotation", "m_vInitialVelocity", "m_bCritical",
			"m_iDeflected", "m_hLauncher", "m_hOriginalLauncher", "m_hThrower", "m_hOwnerEntity",
			"m_iTeamNum", "m_iType"});
	return false;
}

class EntityStateCollector final : public tfdemo::DemoHandler
{
public:
	EntityStateCollector(const Index &sourceIndex, std::size_t maxStoredEvents,
	                     const std::atomic_bool &cancel, std::atomic<float> &progress,
	                     bool collectPropertyCoverageDiagnostics, NativeEventSink *nativeEventSink)
		: m_MaxStoredEvents(maxStoredEvents), m_Cancel(cancel), m_Progress(progress),
		  m_CollectPropertyCoverageDiagnostics(collectPropertyCoverageDiagnostics),
		  m_NativeEventSink(nativeEventSink)
	{
		std::size_t spawnCount = 0, deathCount = 0;
		for (const Event &event : sourceIndex.Events)
		{
			if (event.Name == "player_spawn") ++spawnCount;
			else if (event.Name == "player_death") ++deathCount;
		}
		m_NativeSpawnEvents.reserve(spawnCount);
		m_NativeDeathEvents.reserve(deathCount);
		for (const Event &event : sourceIndex.Events)
		{
			const bool spawn = event.Name == "player_spawn";
			if (!spawn && event.Name != "player_death") continue;
			const auto found = event.Fields.find("userid");
			if (found == event.Fields.end()) continue;
			const auto key = NativeTransitionKey(event.Tick, std::atoi(found->second.c_str()));
			(spawn ? m_NativeSpawnEvents : m_NativeDeathEvents).insert(key);
		}
	}

	void OnNativeEvent(const Event &event)
	{
		const bool spawn = event.Name == "player_spawn";
		if (!spawn && event.Name != "player_death") return;
		const auto found = event.Fields.find("userid");
		if (found == event.Fields.end()) return;
		const auto key = NativeTransitionKey(event.Tick, std::atoi(found->second.c_str()));
		(spawn ? m_NativeSpawnEvents : m_NativeDeathEvents).insert(key);
	}

	void on_packet(const tfdemo::ParserState &state, const tfdemo::Packet &packet) override
	{
		if (m_Cancel.load())
			throw std::runtime_error("Indexing cancelled");
		if (m_NativeEventSink)
		{
			m_NativeEventSink->SetTickInterval(state.tick_interval());
			if (packet.type == tfdemo::PacketType::StringTables)
			{
				// Match the legacy reader's behavior: a string-table snapshot
				// replaces userinfo only when that particular snapshot contains
				// the userinfo table, not for unrelated table snapshots.
				if (const auto *snapshotPacket = std::get_if<tfdemo::StringTablesPacket>(&packet.body))
				{
					auto snapshotData = snapshotPacket->data;
					const auto snapshot = tfdemo::read_string_tables_snapshot(snapshotData);
					if (std::any_of(snapshot.tables.begin(), snapshot.tables.end(),
						[](const tfdemo::StringTablesSnapshot::Table &table) {
							return table.name == "userinfo";
						}))
						m_NativeEventSink->ResetUserInfo();
				}
			}
			return;
		}
		const int totalTicks = state.header().playback_ticks;
		if (totalTicks > 0 && packet.tick >= 0)
		{
			const double fraction = std::min(1.0, double(packet.tick) / double(totalTicks));
			m_Progress.store(float(0.5 + 0.49 * fraction));
		}
	}

	void on_string_table_created(const tfdemo::ParserState &, const tfdemo::StringTable &table) override
	{
		if (m_NativeEventSink && table.name() == "userinfo")
			m_NativeEventSink->ResetUserInfo();
	}

	void on_game_event_list(const tfdemo::ParserState &state) override
	{
		if (!m_NativeEventSink) return;
		for (const auto &descriptor : state.game_events().descriptors())
			m_NativeEventSink->AddEventDescriptor(descriptor.name);
	}

	void on_game_event(const tfdemo::ParserState &state, const tfdemo::GameEvent &event) override
	{
		if (!m_NativeEventSink || !event.descriptor) return;
		if (event.values.size() != event.descriptor->keys.size())
			throw std::runtime_error("Game event value count does not match its descriptor");
		std::vector<std::pair<std::string, std::string>> fields;
		fields.reserve(event.values.size());
		for (std::size_t i = 0; i < event.values.size(); ++i)
		{
			std::string value;
			const auto &field = event.values[i];
			if (const auto *text = std::get_if<std::string>(&field))
				value = *text;
			else if (const auto *number = std::get_if<float>(&field))
				value = std::to_string(*number);
			else if (const auto *integer = std::get_if<std::int32_t>(&field))
				value = std::to_string(*integer);
			else if (const auto *flag = std::get_if<bool>(&field))
				value = *flag ? "1" : "0";
			else
				throw std::runtime_error("Unsupported native game-event value");
			fields.emplace_back(event.descriptor->keys[i].name, std::move(value));
		}
		const Event *nativeEvent = m_NativeEventSink->AddGameEvent(
			static_cast<int>(state.demo_tick()), event.descriptor->name, std::move(fields));
		if (nativeEvent) OnNativeEvent(*nativeEvent);
	}

	void on_end(const tfdemo::ParserState &state) override
	{
		if (!m_NativeEventSink) return;
		m_NativeEventSink->SetTickInterval(state.tick_interval());
		m_NativeEventSink->FinishNativeEvents();
	}

	void on_data_tables(const tfdemo::ParserState &state) override
	{
		m_ServerClassCount = static_cast<std::uint32_t>(std::min<std::size_t>(
			state.send_tables().classes().size(), (std::numeric_limits<std::uint32_t>::max)()));
	}

	void on_entity(const tfdemo::ParserState &state, const tfdemo::Entity &entity,
	               const tfdemo::EntityChange &change) override
	{
		IncrementSaturated(m_EntityChangeCount);
		if (m_CollectPropertyCoverageDiagnostics)
			CapturePropertyCoverage(entity, change);
		if (change.kind == tfdemo::EntityChange::Kind::Deleted)
		{
			HandleDeletedEntity(state, entity);
			return;
		}
		if (change.kind == tfdemo::EntityChange::Kind::Left)
			return;

		if (entity.server_class && entity.server_class->name == "CTFPlayer" &&
			HasChangedProperty(entity, change, {"m_iClass", "m_iTeamNum", "m_lifeState", "m_fFlags",
				"m_nPlayerCond", "m_nPlayerCondEx", "m_nPlayerCondEx2", "m_nPlayerCondEx3", "m_nPlayerCondEx4"}))
			CapturePlayer(state, entity);
		CaptureProjectile(state, entity, change);
		CaptureBuilding(state, entity, change);
		CaptureMedigun(state, entity, change);

		if (entity.server_class && entity.server_class->name == "CTFObjectiveResource" &&
			HasChangedProperty(entity, change, {"m_iNumControlPoints", "m_iOwner", "m_iCappingTeam", "m_flLazyCapPerc",
				"m_bCPLocked", "m_bCPIsVisible"}))
			CaptureObjectives(state);
		else if (entity.server_class && entity.server_class->name == "CTeamTrainWatcher" &&
			HasChangedProperty(entity, change, {"m_iTeamNum", "m_flTotalProgress"}))
			CaptureCart(state, entity);
		else if (entity.server_class && entity.server_class->name == "CCaptureFlag" &&
			HasChangedProperty(entity, change, {"m_nFlagStatus", "m_iTeamNum", "m_nType", "m_bDisabled", "m_hOwnerEntity", "m_hPrevOwner"}))
			CaptureFlag(state, entity);
	}

	void on_string_table_changed(const tfdemo::ParserState &state, const tfdemo::StringTable &table,
	                             const tfdemo::StringTableChange &change) override
	{
		// Userinfo can arrive after an entity was created. Revisit that player
		// entity when its identity becomes available rather than losing the
		// class/team/state history permanently.
		if (table.name() != "userinfo")
			return;
		const int entityIndex = change.index + 1;
		const auto player = state.player_by_entity(entityIndex);
		if (m_NativeEventSink)
		{
			if (player)
				m_NativeEventSink->UpdateUserInfo(entityIndex, player->user_id, player->name);
			else
				m_NativeEventSink->RemoveUserInfo(entityIndex);
		}
		auto knownPlayer = m_EntityUserIds.find(entityIndex);
		if (knownPlayer != m_EntityUserIds.end() && (!player || player->user_id != knownPlayer->second))
		{
			m_CurrentPlayers.erase(knownPlayer->second);
			m_EntityUserIds.erase(knownPlayer);
		}
		if (const tfdemo::Entity *entity = state.entity(entityIndex))
			CapturePlayer(state, *entity);
	}

	void on_temp_entity(const tfdemo::ParserState &, const tfdemo::TempEntity &) override
	{
		IncrementSaturated(m_TempEntityCount);
	}

	void on_sound(const tfdemo::ParserState &, const tfdemo::Sound &) override
	{
		IncrementSaturated(m_SoundCount);
	}

	std::uint32_t ServerClassCount() const noexcept { return m_ServerClassCount; }
	std::uint32_t EntityChangeCount() const noexcept { return m_EntityChangeCount; }
	std::uint32_t EntityTempEntityCount() const noexcept { return m_TempEntityCount; }
	std::uint32_t EntitySoundCount() const noexcept { return m_SoundCount; }
	std::uint32_t DerivedEventCount() const noexcept { return m_DerivedEventCount; }
	std::uint32_t DerivedEventDropped() const noexcept { return m_DerivedEventDropped; }
	std::size_t PlayerStateCount() const noexcept { return m_PlayerStateCount; }
	std::size_t PlayerCount() const noexcept { return m_History.size(); }
	const PlayerNetworkHistory &History() const noexcept { return m_History; }
	const std::vector<Event> &Events() const noexcept { return m_Events; }
	std::uint32_t SubdecodeErrors() const noexcept { return m_SubdecodeErrors; }

private:
	void Emit(Event event)
	{
		IncrementSaturated(m_DerivedEventCount);
		// Keep reconstructed event types in their own namespace. A TF2 demo
		// may also register a native game-event descriptor with the same name
		// (even when that native event never occurs). Without this distinction,
		// the two sources are merged into one catalog row and Count can exceed
		// the native SeenCount.
		event.Name.insert(0, "derived_");
		if (m_Events.size() >= m_MaxStoredEvents)
		{
			IncrementSaturated(m_DerivedEventDropped);
			return;
		}
		m_Events.push_back(std::move(event));
	}

	struct PropertyCoverageClass
	{
		std::vector<std::string> Names;
		std::vector<std::uint32_t> Counts;
	};

	void CapturePropertyCoverage(const tfdemo::Entity &entity, const tfdemo::EntityChange &change)
	{
		if (!entity.server_class || change.changed_props.empty()) return;
		const void *classKey = static_cast<const void *>(entity.server_class);
		auto found = m_PropertyCoverage.find(classKey);
		if (found == m_PropertyCoverage.end())
		{
			PropertyCoverageClass coverage;
			coverage.Names.resize(entity.server_class->props.size());
			coverage.Counts.resize(entity.server_class->props.size(), 0);
			for (std::size_t i = 0; i < entity.server_class->props.size(); ++i)
			{
				const auto &property = entity.server_class->props[i];
				if (!IsInterpretedProperty(entity.server_class->name, property))
					coverage.Names[i] = entity.server_class->name + "." + property.table_name + "." + property.name;
			}
			found = m_PropertyCoverage.emplace(classKey, std::move(coverage)).first;
		}
		PropertyCoverageClass &coverage = found->second;
		for (const int propertyIndex : change.changed_props)
		{
			if (propertyIndex < 0 || static_cast<std::size_t>(propertyIndex) >= coverage.Names.size())
				continue;
			const std::size_t index = static_cast<std::size_t>(propertyIndex);
			if (coverage.Names[index].empty()) continue;
			IncrementSaturated(m_UnmappedPropertyChanges);
			IncrementSaturated(coverage.Counts[index]);
		}
	}
	void AddPlayerRole(Event &event, const tfdemo::ParserState &state, const char *role, int entityIndex)
	{
		const auto info = PlayerInfoForEntity(state, entityIndex);
		if (!info || info->user_id <= 0)
			return;
		const std::string prefix(role);
		AddNumber(event, prefix, info->user_id);
		AddField(event, prefix + "_name", info->name, FieldLayer::Context);
		AddNumber(event, "userid", info->user_id);
		AddField(event, "player_name", info->name, FieldLayer::Context);
		const auto player = m_CurrentPlayers.find(info->user_id);
		if (player != m_CurrentPlayers.end())
		{
			if (player->second.Class > 0)
			{
				AddField(event, prefix + "_class", ClassName(player->second.Class), FieldLayer::Context);
				AddField(event, "player_class", ClassName(player->second.Class), FieldLayer::Context);
			}
			if (player->second.Team >= 0)
			{
				AddField(event, prefix + "_team", TeamName(player->second.Team), FieldLayer::Context);
				AddField(event, "player_team", TeamName(player->second.Team), FieldLayer::Context);
			}
			if (player->second.Alive >= 0)
				AddField(event, "player_alive", player->second.Alive ? "1" : "0", FieldLayer::Context);
			if (player->second.Airborne >= 0)
				AddField(event, "player_airborne", player->second.Airborne ? "1" : "0", FieldLayer::Context);
		}
	}

	void CapturePlayer(const tfdemo::ParserState &state, const tfdemo::Entity &entity)
	{
		if (!entity.server_class || entity.server_class->name != "CTFPlayer")
			return;
		const auto player = state.player_by_entity(entity.index);
		if (!player || player->user_id <= 0)
			return;

		auto knownPlayer = m_EntityUserIds.find(entity.index);
		if (knownPlayer != m_EntityUserIds.end() && knownPlayer->second != player->user_id)
			m_CurrentPlayers.erase(knownPlayer->second);
		m_EntityUserIds[entity.index] = player->user_id;
		m_PlayerNames[player->user_id] = player->name;

		const auto previousIt = m_CurrentPlayers.find(player->user_id);
		const bool hadPrevious = previousIt != m_CurrentPlayers.end();
		PlayerNetworkState next = hadPrevious ? previousIt->second : PlayerNetworkState{};

		std::int64_t raw = 0;
		if (ReadInt(entity, "DT_TFPlayerClassShared", "m_iClass", raw) || ReadInt(entity, nullptr, "m_iClass", raw))
			next.Class = raw >= 1 && raw <= 9 ? static_cast<int>(raw) : -1;
		if (ReadInt(entity, "DT_BaseEntity", "m_iTeamNum", raw) || ReadInt(entity, nullptr, "m_iTeamNum", raw))
			next.Team = raw >= 0 && raw <= 3 ? static_cast<int>(raw) : -1;
		if (ReadInt(entity, "DT_BasePlayer", "m_lifeState", raw) || ReadInt(entity, nullptr, "m_lifeState", raw))
			next.Alive = raw == 0 ? 1 : 0;

		bool haveFlags = false;
		if (ReadInt(entity, "DT_BasePlayer", "m_fFlags", raw) || ReadInt(entity, nullptr, "m_fFlags", raw))
		{
			const std::uint32_t flags = static_cast<std::uint32_t>(raw);
			next.Airborne = (flags & FlagOnGround) ? 0 : 1;
			haveFlags = true;
		}

		static const char *const conditionProps[] = {
			"m_nPlayerCond", "m_nPlayerCondEx", "m_nPlayerCondEx2", "m_nPlayerCondEx3", "m_nPlayerCondEx4"};
		bool sawConditionProperty = false;
		for (std::size_t i = 0; i < next.Conditions.size(); ++i)
		{
			if (ReadInt(entity, "DT_TFPlayerShared", conditionProps[i], raw) || ReadInt(entity, nullptr, conditionProps[i], raw))
			{
				next.Conditions[i] = static_cast<std::uint32_t>(raw);
				sawConditionProperty = true;
			}
		}
		if (sawConditionProperty)
			next.HaveConditions = true;
		if (!haveFlags && next.HaveConditions)
		{
			for (unsigned condition : {80u, 81u, 115u, 122u, 125u, 126u, 127u})
				if (HasCondition(next, condition))
				{
					next.Airborne = 1;
					break;
				}
		}

		if (hadPrevious)
		{
			if (previousIt->second.Class > 0 && next.Class > 0 && previousIt->second.Class != next.Class)
			{
				if (previousIt->second.Class == 5 && next.Class != 5)
					m_MedigunByUserId.erase(player->user_id);
				Event event = MakeEvent(static_cast<int>(state.demo_tick()), Category::Player,
					"player_class_changed", player->name + " changed class to " + ClassName(next.Class));
				AddPlayerFields(event, player->user_id, player->name, next);
				AddField(event, "previous_class", ClassName(previousIt->second.Class));
				Emit(std::move(event));
			}
			if (previousIt->second.Team >= 0 && next.Team >= 0 && previousIt->second.Team != next.Team)
			{
				Event event = MakeEvent(static_cast<int>(state.demo_tick()), Category::Player,
					"player_team_changed", player->name + " changed team to " + TeamName(next.Team));
				AddPlayerFields(event, player->user_id, player->name, next);
				AddField(event, "previous_team", TeamName(previousIt->second.Team));
				Emit(std::move(event));
			}
			if (previousIt->second.Alive >= 0 && next.Alive >= 0 && previousIt->second.Alive != next.Alive)
			{
				const bool becameAlive = next.Alive != 0;
				const auto &nativeEvents = becameAlive ? m_NativeSpawnEvents : m_NativeDeathEvents;
				const bool hasNative = nativeEvents.find(
					NativeTransitionKey(static_cast<int>(state.demo_tick()), player->user_id)) != nativeEvents.end();
				if (!hasNative && becameAlive)
				{
					Event event = MakeEvent(static_cast<int>(state.demo_tick()), Category::Player,
						"player_respawned", player->name + " became alive (network state)");
					AddPlayerFields(event, player->user_id, player->name, next);
					Emit(std::move(event));
				}
				else if (!hasNative && next.Alive == 0)
				{
					Event event = MakeEvent(static_cast<int>(state.demo_tick()), Category::Deaths,
						"player_became_dead", player->name + " became dead (network state)");
					AddPlayerFields(event, player->user_id, player->name, next);
					Emit(std::move(event));
				}
			}
			if (previousIt->second.Alive == 1 && next.Alive == 0 && next.Class == 5)
			{
				auto medigun = m_MedigunByUserId.find(player->user_id);
				if (medigun != m_MedigunByUserId.end() && medigun->second.Charge >= FullChargeThreshold)
				{
					const auto &charge = medigun->second;
					const bool standardUber = charge.Type == MedigunType::Standard;
					std::string eventName;
					std::string summary;
					switch (charge.Type)
					{
					case MedigunType::Standard:
						eventName = "medic_uber_drop";
						summary = player->name + " dropped ÜberCharge";
						break;
					case MedigunType::Kritzkrieg:
						eventName = "medic_kritzkrieg_charge_drop";
						summary = player->name + " died with a full Kritzkrieg charge";
						break;
					case MedigunType::QuickFix:
						eventName = "medic_quickfix_charge_drop";
						summary = player->name + " died with a full Quick-Fix charge";
						break;
					case MedigunType::Vaccinator:
					{
						const int readySegments = (std::max)(0, (std::min)(4, static_cast<int>(charge.Charge * 4.0f)));
						eventName = "medic_vaccinator_charge_drop";
						summary = player->name + " died with " + std::to_string(readySegments) +
							" Vaccinator charge segment(s) ready";
						break;
					}
					default:
						eventName = "medic_full_charge_drop";
						summary = player->name + " died with a near-full Medigun charge (weapon type unknown)";
						break;
					}
					Event event = MakeEvent(static_cast<int>(state.demo_tick()), Category::Deaths,
						eventName, summary, "networked_player_and_medigun_state");
					AddPlayerFields(event, player->user_id, player->name, next);
					AddFloat(event, "charge_level_at_death", charge.Charge);
					AddField(event, "medigun_type", MedigunTypeName(charge.Type));
					AddNumber(event, "medigun_item_definition_index", charge.ItemDefinitionIndex);
					AddField(event, "medigun_charge_drop", "1");
					AddField(event, "moment_medigun_charge_drop", "1");
					if (standardUber)
					{
						AddField(event, "uber_drop", "1");
						AddField(event, "moment_uber_drop", "1");
					}
					if (charge.Type == MedigunType::Vaccinator)
					{
						const int readySegments = (std::max)(0, (std::min)(4, static_cast<int>(charge.Charge * 4.0f)));
						AddNumber(event, "vaccinator_charge_segments_ready", readySegments);
						AddField(event, "vaccinator_resist_type", MedigunResistTypeName(charge.ResistType));
					}
					AddField(event, "evidence_confidence", "medigun_item_and_full_charge_observed_at_death");
					AddField(event, "event_alias", "medic_death");
					Emit(std::move(event));
				}
				m_MedigunByUserId.erase(player->user_id);
			}
			// Airborne/landing transitions remain in PlayerStates for airshot analysis,
			// but are not emitted as hundreds of thousands of ordinary search events.
			if (previousIt->second.HaveConditions && next.HaveConditions)
				CaptureConditionChanges(state, player->user_id, player->name, previousIt->second, next);
		}

		const bool contextChanged = !hadPrevious || previousIt->second.Class != next.Class ||
			previousIt->second.Team != next.Team || previousIt->second.Alive != next.Alive ||
			previousIt->second.Airborne != next.Airborne;
		if (contextChanged)
			RecordPlayerState(player->user_id, static_cast<int>(state.demo_tick()), next);
		m_CurrentPlayers[player->user_id] = next;
	}

	void RecordPlayerState(int userId, int tick, const PlayerNetworkState &state)
	{
		auto &history = m_History[userId];
		if (!history.empty() && history.back().Tick == tick)
		{
			history.back().State = state;
			return;
		}
		if (m_PlayerStateCount >= MaxPlayerStateChanges)
			throw std::runtime_error("Entity-state pass exceeded the player-state transition limit");
		history.push_back({tick, state});
		++m_PlayerStateCount;
	}

	void CaptureConditionChanges(const tfdemo::ParserState &state, int userId, const std::string &name,
	                             const PlayerNetworkState &previous, const PlayerNetworkState &current)
	{
		for (unsigned word = 0; word < current.Conditions.size(); ++word)
		{
			const std::uint32_t added = current.Conditions[word] & ~previous.Conditions[word];
			const std::uint32_t removed = previous.Conditions[word] & ~current.Conditions[word];
			for (unsigned bit = 0; bit < 32; ++bit)
			{
				const std::uint32_t mask = std::uint32_t(1) << bit;
				if (!(added & mask) && !(removed & mask))
					continue;
				const unsigned condition = word * 32 + bit;
				if (!IsSearchableCondition(condition))
					continue;
				const bool enabled = (added & mask) != 0;
				const std::string label = ConditionLabel(condition);
				const Category category = Category::StatusEffects;
				const char *eventName = enabled ? "player_condition_added" : "player_condition_removed";
				// Promote common gameplay conditions to searchable, human-readable events.
				// Each bit transition produces one event, not a generic event plus a duplicate.
				switch (condition)
				{
				case 0: eventName = enabled ? "player_slowed" : "player_slow_ended"; break;
				case 1: eventName = enabled ? "player_zoomed" : "player_unzoomed"; break;
				case 3: eventName = enabled ? "player_disguised" : "player_undisguised"; break;
				case 4: eventName = enabled ? "player_cloaked" : "player_uncloaked"; break;
				case 5:
					eventName = current.Class == 5
						? (enabled ? "medic_invulnerability_started" : "medic_invulnerability_ended")
						: (enabled ? "player_invulnerability_started" : "player_invulnerability_ended");
					break;
				case 7: eventName = enabled ? "player_taunting" : "player_taunt_ended"; break;
				case 11: eventName = enabled ? "player_crit_boosted" : "player_crit_boost_ended"; break;
				case 14: eventName = enabled ? "player_bonked" : "player_bonk_ended"; break;
				case 15: eventName = enabled ? "player_stunned" : "player_stun_ended"; break;
				case 16: eventName = enabled ? "player_offense_buffed" : "player_offense_buff_ended"; break;
				case 17: eventName = enabled ? "player_shield_charge_started" : "player_shield_charge_ended"; break;
				case 21: eventName = enabled ? "player_healing_started" : "player_healing_ended"; break;
				case 22: eventName = enabled ? "player_ignited" : "player_burning_ended"; break;
				case 23: eventName = enabled ? "player_overhealed" : "player_overheal_ended"; break;
				case 24: eventName = enabled ? "player_jarated" : "player_jarate_ended"; break;
				case 25: eventName = enabled ? "player_bleeding" : "player_bleeding_ended"; break;
				case 26: eventName = enabled ? "player_defense_buffed" : "player_defense_buff_ended"; break;
				case 27: eventName = enabled ? "player_milked" : "player_milk_ended"; break;
				case 28: eventName = enabled ? "player_mega_healed" : "player_mega_heal_ended"; break;
				case 30: eventName = enabled ? "player_marked_for_death" : "player_marked_for_death_ended"; break;
				case 48: eventName = enabled ? "player_marked_for_death_silent" : "player_marked_for_death_silent_ended"; break;
				case 50: eventName = enabled ? "player_sapped" : "player_sap_ended"; break;
				case 58: case 59: case 60: case 61: case 62: case 63: case 67: case 68: case 69:
					eventName = enabled ? "player_resistance_gained" : "player_resistance_lost";
					break;
				case 32: eventName = enabled ? "player_speed_buffed" : "player_speed_buff_ended"; break;
				case 80: eventName = enabled ? "player_parachuting" : "player_parachute_ended"; break;
				case 81: eventName = enabled ? "player_blast_jumping" : "player_blast_jump_ended"; break;
				case 98: eventName = enabled ? "player_grappling_hook_started" : "player_grappling_hook_ended"; break;
				case 115: eventName = enabled ? "player_knocked_into_air" : "player_knocked_airborne_ended"; break;
				case 123: eventName = enabled ? "player_gassed" : "player_gas_ended"; break;
				case 124: eventName = enabled ? "player_burning_pyro" : "player_burning_pyro_ended"; break;
				default: break;
				}
				// Condition changes are common. Keep their event payload deliberately lean:
				// class/team/alive/airborne context is available from compact PlayerStates.
				Event event;
				event.Tick = static_cast<int>(state.demo_tick());
				event.Kind = category;
				event.Name = "player_condition_changed";
				// The UI builds this summary from player_name, condition_label and
				// condition_state. Avoid storing a unique player/action string per transition.
				if (userId > 0) AddNumber(event, "userid", userId);
				AddField(event, "player_name", name, FieldLayer::Context);
				AddField(event, "event_alias", eventName);
				AddNumber(event, "condition_id", condition);
				AddField(event, "condition_label", label);
				AddField(event, "condition_state", enabled ? "active" : "inactive");
				if (IsAirborneCondition(condition) && enabled)
					AddField(event, "airborne_condition", "1");
				if (condition == 17 && enabled)
					AddField(event, "shield_charge_started", "1");
				Emit(std::move(event));
			}
		}
	}

	void CaptureProjectile(const tfdemo::ParserState &state, const tfdemo::Entity &entity,
	                       const tfdemo::EntityChange &change)
	{
		if (!entity.server_class || !IsProjectileClass(entity.server_class->name))
			return;
		if (change.kind != tfdemo::EntityChange::Kind::Created &&
			!HasChangedProperty(entity, change, {"m_iDeflected"}))
			return;
		const auto projectile = tfdemo::read_projectile(state, entity);
		if (!projectile)
			return;
		const std::uint32_t handle = entity.handle();
		const auto previous = m_Projectiles.find(handle);
		if (previous == m_Projectiles.end())
		{
			m_Projectiles.emplace(handle, *projectile);
			// Track creation internally; routine projectile spawn/expiry churn is
			// not useful as a persistent gameplay marker.
			return;
		}

		const tfdemo::ProjectileState &old = previous->second;
		const bool reflected = projectile->deflected > old.deflected;
		if (reflected)
		{
			Event event = MakeEvent(static_cast<int>(state.demo_tick()), Category::Combat,
				"projectile_deflected", std::string("Projectile reflected: ") + projectile->class_name);
			AddProjectileFields(event, state, *projectile);
			AddNumber(event, "previous_deflected_count", old.deflected);
			AddNumber(event, "deflected_count", projectile->deflected);
			AddNumber(event, "deflection_count_delta", projectile->deflected - old.deflected);
			AddField(event, "deflection", "1");
			AddField(event, "moment_deflection", "1");
			AddField(event, "projectile_reflect", "1");
			AddField(event, "event_alias", "object_deflected");
			AddField(event, "evidence_type", "networked_deflection_counter");
			AddProjectileOwnerChangeFields(event, state, old.owner, projectile->owner);
			Emit(std::move(event));
		}
		previous->second = *projectile;
	}

	void AddProjectileFields(Event &event, const tfdemo::ParserState &state,
	                         const tfdemo::ProjectileState &projectile)
	{
		AddNumber(event, "projectile_entindex", projectile.entity_index);
		AddField(event, "projectile_class", projectile.class_name);
		AddField(event, "projectile_kind", tfdemo::to_string(projectile.kind));
		AddField(event, "projectile_team", TeamName(static_cast<int>(projectile.team)));
		AddNumber(event, "projectile_deflected", projectile.deflected);
		AddNumber(event, "projectile_launcher_entindex", projectile.launcher);
		AddNumber(event, "projectile_owner_entindex", projectile.owner);
		AddField(event, "projectile_critical", projectile.critical ? "1" : "0");
		// Trajectory values are consumed transiently by hit reconstruction; writing
		// them into every lifecycle event creates high-cardinality cache strings.
		AddPlayerRole(event, state, "owner", projectile.owner);
	}

	void AddProjectileOwnerChangeFields(Event &event, const tfdemo::ParserState &state,
	                                    int oldOwner, int newOwner)
	{
		AddNumber(event, "previous_owner_entindex", oldOwner);
		AddNumber(event, "owner_entindex", newOwner);
		if (const auto info = PlayerInfoForEntity(state, oldOwner))
		{
			AddNumber(event, "previous_owner_userid", info->user_id);
			AddField(event, "previous_owner_name", info->name, FieldLayer::Context);
		}
		if (const auto info = PlayerInfoForEntity(state, newOwner))
		{
			AddNumber(event, "owner_userid", info->user_id);
			AddField(event, "owner_name", info->name, FieldLayer::Context);
		}
	}

	void CaptureBuilding(const tfdemo::ParserState &state, const tfdemo::Entity &entity,
	                    const tfdemo::EntityChange &change)
	{
		if (!entity.server_class || !IsBuildingClass(entity.server_class->name))
			return;
		if (change.kind != tfdemo::EntityChange::Kind::Created &&
			!HasChangedProperty(entity, change, {"m_iUpgradeLevel", "m_bBuilding", "m_bHasSapper"}))
			return;
		const std::uint32_t handle = entity.handle();
		const BuildingSnapshot current = ReadBuilding(state, entity);
		const auto previous = m_Buildings.find(handle);
		if (previous == m_Buildings.end())
		{
			m_Buildings.emplace(handle, current);
			if (change.kind == tfdemo::EntityChange::Kind::Created)
			{
				Event event = MakeEvent(static_cast<int>(state.demo_tick()), Category::Building,
					"building_created", "Building created: " + current.Type);
				AddBuildingFields(event, entity, current);
				Emit(std::move(event));
			}
			return;
		}
		const BuildingSnapshot old = previous->second;
		if (old.UnderConstruction && !current.UnderConstruction)
		{
			Event event = MakeEvent(static_cast<int>(state.demo_tick()), Category::Building,
				"building_completed", "Building completed: " + current.Type);
			AddBuildingFields(event, entity, current);
			Emit(std::move(event));
		}
		if (current.Level > old.Level)
		{
			Event event = MakeEvent(static_cast<int>(state.demo_tick()), Category::Building,
				"building_upgraded", "Building upgraded: " + current.Type);
			AddBuildingFields(event, entity, current);
			AddNumber(event, "previous_level", old.Level);
			Emit(std::move(event));
		}
		if (!old.Sapped && current.Sapped)
		{
			Event event = MakeEvent(static_cast<int>(state.demo_tick()), Category::Building,
				"building_sapped", "Building sapped: " + current.Type);
			AddBuildingFields(event, entity, current);
			Emit(std::move(event));
		}
		else if (old.Sapped && !current.Sapped)
		{
			Event event = MakeEvent(static_cast<int>(state.demo_tick()), Category::Building,
				"building_unsapped", "Building unsapped: " + current.Type);
			AddBuildingFields(event, entity, current);
			Emit(std::move(event));
		}
		previous->second = current;
	}

	void AddBuildingFields(Event &event, const tfdemo::Entity &entity, const BuildingSnapshot &building)
	{
		AddNumber(event, "building_entindex", entity.index);
		AddNumber(event, "building_handle", entity.handle());
		AddField(event, "building_type", building.Type);
		AddField(event, "building_team", TeamName(building.Team));
		AddNumber(event, "builder_entindex", building.BuilderEntity);
		if (building.BuilderUserId > 0)
		{
			AddNumber(event, "builder_userid", building.BuilderUserId);
			AddNumber(event, "userid", building.BuilderUserId);
			AddField(event, "builder_name", building.BuilderName, FieldLayer::Context);
			AddField(event, "player_name", building.BuilderName, FieldLayer::Context);
			const auto builderState = m_CurrentPlayers.find(building.BuilderUserId);
			if (builderState != m_CurrentPlayers.end())
			{
				if (builderState->second.Class > 0)
					AddField(event, "player_class", ClassName(builderState->second.Class), FieldLayer::Context);
				if (builderState->second.Team >= 0)
					AddField(event, "player_team", TeamName(builderState->second.Team), FieldLayer::Context);
			}
		}
		AddNumber(event, "building_level", building.Level);
		AddNumber(event, "building_health", building.Health);
		AddNumber(event, "building_max_health", building.MaxHealth);
		AddField(event, "building_under_construction", building.UnderConstruction ? "1" : "0");
		AddField(event, "building_sapped", building.Sapped ? "1" : "0");
		AddField(event, "building_mini", building.Mini ? "1" : "0");
	}

	void CaptureMedigun(const tfdemo::ParserState &state, const tfdemo::Entity &entity,
	                    const tfdemo::EntityChange &change)
	{
		if (!entity.server_class || entity.server_class->name != "CWeaponMedigun")
			return;
		if (change.kind != tfdemo::EntityChange::Kind::Created &&
			!HasChangedProperty(entity, change, {"m_hOwner", "m_flChargeLevel", "m_iItemDefinitionIndex", "m_nChargeResistType"}))
			return;
		std::int64_t ownerHandle = InvalidEntityHandle;
		ReadInt(entity, "DT_BaseCombatWeapon", "m_hOwner", ownerHandle);
		const tfdemo::Entity *owner = EntityFromHandle(state, ownerHandle);
		MedigunSnapshot current;
		if (owner)
		{
			current.OwnerEntity = owner->index;
			if (const auto info = PlayerInfoForEntity(state, owner->index))
			{
				current.OwnerUserId = info->user_id;
				current.OwnerName = info->name;
			}
		}
		if (!ReadFloat(entity, "DT_TFWeaponMedigunDataNonLocal", "m_flChargeLevel", current.Charge))
			ReadFloat(entity, "DT_LocalTFWeaponMedigunData", "m_flChargeLevel", current.Charge);
		std::int64_t itemDefinitionIndex = -1;
		if (ReadInt(entity, "DT_EconEntity", "m_iItemDefinitionIndex", itemDefinitionIndex) ||
			ReadInt(entity, nullptr, "m_iItemDefinitionIndex", itemDefinitionIndex))
		{
			current.ItemDefinitionIndex = static_cast<int>(itemDefinitionIndex);
			current.Type = MedigunTypeFromItemDefinition(current.ItemDefinitionIndex);
		}
		std::int64_t resistType = -1;
		if (ReadInt(entity, nullptr, "m_nChargeResistType", resistType))
			current.ResistType = static_cast<int>(resistType);
		if (current.OwnerUserId > 0 && current.Charge >= 0.0f)
			m_MedigunByUserId[current.OwnerUserId] = current;

		const std::uint32_t handle = entity.handle();
		const auto previous = m_Mediguns.find(handle);
		if (previous == m_Mediguns.end())
		{
			m_Mediguns.emplace(handle, current);
			if (change.kind == tfdemo::EntityChange::Kind::Created && current.OwnerUserId > 0 &&
				current.Charge >= FullChargeThreshold)
				EmitMedigunEvent(state, "medigun_charge_ready", current, current.Charge,
					"Medigun charge ready (first observed)");
			return;
		}
		const MedigunSnapshot old = previous->second;
		if (old.OwnerUserId > 0 && old.OwnerUserId != current.OwnerUserId)
			m_MedigunByUserId.erase(old.OwnerUserId);
		if (current.OwnerUserId > 0 && current.OwnerUserId == old.OwnerUserId &&
			old.Charge >= FullChargeThreshold && current.Charge >= 0.0f &&
			current.Charge < FullChargeThreshold &&
			old.Charge - current.Charge > 0.02f)
		{
			const auto player = m_CurrentPlayers.find(current.OwnerUserId);
			const bool invulnerable = player != m_CurrentPlayers.end() && HasCondition(player->second, 5);
			EmitMedigunEvent(state, invulnerable ? "medigun_uber_activated" : "medigun_charge_spent",
				current, current.Charge, invulnerable ? "ÜberCharge activated" : "Medigun charge spent");
		}
		if (current.OwnerUserId > 0 && current.OwnerUserId == old.OwnerUserId &&
			current.Charge >= FullChargeThreshold && old.Charge >= 0.0f && old.Charge < FullChargeThreshold)
			EmitMedigunEvent(state, "medigun_charge_ready", current, current.Charge, "Medigun charge ready");
		previous->second = current;
	}

	void EmitMedigunEvent(const tfdemo::ParserState &state, const char *eventName,
	                      const MedigunSnapshot &medigun, float charge, const std::string &summary)
	{
		Event event = MakeEvent(static_cast<int>(state.demo_tick()), Category::Support, eventName,
			summary, "networked_medigun_state");
		if (medigun.OwnerUserId > 0)
		{
			const auto player = m_CurrentPlayers.find(medigun.OwnerUserId);
			AddPlayerFields(event, medigun.OwnerUserId, medigun.OwnerName,
				player == m_CurrentPlayers.end() ? PlayerNetworkState{} : player->second);
			AddField(event, "medic_name", medigun.OwnerName, FieldLayer::Context);
		}
		AddNumber(event, "medigun_owner_entindex", medigun.OwnerEntity);
		AddFloat(event, "charge_level", charge);
		AddField(event, "medigun_type", MedigunTypeName(medigun.Type));
		AddNumber(event, "medigun_item_definition_index", medigun.ItemDefinitionIndex);
		Emit(std::move(event));
	}

	void CaptureObjectives(const tfdemo::ParserState &state)
	{
		try
		{
			const tfdemo::GameState game = tfdemo::read_game_state(state);
			for (const tfdemo::ControlPointState &point : game.control_points)
			{
				ControlPointSnapshot current;
				current.Owner = static_cast<int>(point.owner);
				current.Locked = point.locked;
				current.ProgressBucket = static_cast<int>(std::floor(std::clamp(point.progress, 0.0f, 1.0f) * 4.0f));
				auto previous = m_ControlPoints.find(point.index);
				if (previous != m_ControlPoints.end())
				{
					if (previous->second.Owner >= 0 && current.Owner >= 0 && previous->second.Owner != current.Owner)
					{
						Event event = MakeEvent(static_cast<int>(state.demo_tick()), Category::Objective,
							"control_point_owner_changed", "Control point ownership changed");
					AddNumber(event, "control_point_index", point.index);
					AddField(event, "previous_owner_team", TeamName(previous->second.Owner));
					AddField(event, "owner_team", TeamName(current.Owner));
					AddField(event, "capture_team", TeamName(static_cast<int>(point.capping_team)));
					Emit(std::move(event));
					}
					if (previous->second.Locked != current.Locked)
					{
						Event event = MakeEvent(static_cast<int>(state.demo_tick()), Category::Objective,
							current.Locked ? "control_point_locked" : "control_point_unlocked",
							current.Locked ? "Control point locked" : "Control point unlocked");
						AddNumber(event, "control_point_index", point.index);
						AddField(event, "owner_team", TeamName(current.Owner));
						Emit(std::move(event));
					}
					if (current.ProgressBucket > previous->second.ProgressBucket && current.ProgressBucket > 0)
					{
						Event event = MakeEvent(static_cast<int>(state.demo_tick()), Category::Objective,
							"control_point_progress_milestone", "Control point capture progress milestone");
						AddNumber(event, "control_point_index", point.index);
						AddNumber(event, "progress_percent", current.ProgressBucket * 25);
						AddField(event, "capture_team", TeamName(static_cast<int>(point.capping_team)));
						Emit(std::move(event));
					}
					previous->second = current;
				}
				else
					m_ControlPoints.emplace(point.index, current);
			}

		}
		catch (const std::exception &)
		{
			IncrementSaturated(m_SubdecodeErrors);
		}
	}

	// CCaptureFlag.m_nFlagStatus: 0 reset, 1 carried, 2 dropped.
	static const char *FlagStatusName(int status)
	{
		switch (status)
		{
		case 0: return "reset";
		case 1: return "carried";
		case 2: return "dropped";
		default: return "unknown";
		}
	}

	FlagSnapshot ReadFlag(const tfdemo::ParserState &state, const tfdemo::Entity &entity)
	{
		FlagSnapshot out;
		std::int64_t value = -1;
		if (ReadInt(entity, nullptr, "m_nFlagStatus", value)) out.Status = static_cast<int>(value);
		if (ReadInt(entity, "DT_BaseEntity", "m_iTeamNum", value)) out.Team = static_cast<int>(value);
		if (ReadInt(entity, nullptr, "m_nType", value)) out.Type = static_cast<int>(value);
		if (ReadInt(entity, nullptr, "m_bDisabled", value)) out.Disabled = value != 0 ? 1 : 0;
		if (const tfdemo::Entity *owner = EntityFromHandle(state,
			IntOr(entity, "DT_BaseEntity", "m_hOwnerEntity", InvalidEntityHandle)))
		{
			out.OwnerEntity = owner->index;
			if (const auto info = PlayerInfoForEntity(state, owner->index))
			{
				out.OwnerUserId = info->user_id;
				out.OwnerName = info->name;
			}
		}
		if (const tfdemo::Entity *previousOwner = EntityFromHandle(state,
			IntOr(entity, nullptr, "m_hPrevOwner", InvalidEntityHandle)))
		{
			out.PreviousOwnerEntity = previousOwner->index;
			if (const auto info = PlayerInfoForEntity(state, previousOwner->index))
			{
				out.PreviousOwnerUserId = info->user_id;
				out.PreviousOwnerName = info->name;
			}
		}
		return out;
	}

	void AddFlagFields(Event &event, const tfdemo::Entity &entity, const FlagSnapshot &flag)
	{
		AddNumber(event, "flag_entindex", entity.index);
		AddNumber(event, "flag_handle", entity.handle());
		AddNumber(event, "flag_status", flag.Status);
		AddField(event, "flag_state", FlagStatusName(flag.Status));
		AddField(event, "flag_team", TeamName(flag.Team));
		AddNumber(event, "flag_type", flag.Type);
		AddField(event, "flag_disabled", flag.Disabled == 1 ? "1" : flag.Disabled == 0 ? "0" : "unknown");
		if (flag.OwnerUserId > 0)
		{
			AddNumber(event, "owner", flag.OwnerUserId);
			AddNumber(event, "userid", flag.OwnerUserId);
			AddField(event, "owner_name", flag.OwnerName, FieldLayer::Context);
			AddField(event, "player_name", flag.OwnerName, FieldLayer::Context);
			const auto player = m_CurrentPlayers.find(flag.OwnerUserId);
			if (player != m_CurrentPlayers.end())
			{
				if (player->second.Class > 0)
					AddField(event, "player_class", ClassName(player->second.Class), FieldLayer::Context);
				if (player->second.Team >= 0)
					AddField(event, "player_team", TeamName(player->second.Team), FieldLayer::Context);
			}
		}
		AddNumber(event, "previous_owner_entindex", flag.PreviousOwnerEntity);
		AddNumber(event, "previous_owner_userid", flag.PreviousOwnerUserId);
		AddField(event, "previous_owner_name", flag.PreviousOwnerName, FieldLayer::Context);
	}

	void CaptureFlag(const tfdemo::ParserState &state, const tfdemo::Entity &entity)
	{
		const std::uint32_t handle = entity.handle();
		const FlagSnapshot current = ReadFlag(state, entity);
		auto previous = m_Flags.find(handle);
		if (previous == m_Flags.end())
		{
			m_Flags.emplace(handle, current);
			return;
		}

		const FlagSnapshot old = previous->second;
		if (old.Status != current.Status && old.Status >= 0 && current.Status >= 0)
		{
			const char *eventName = "flag_status_changed";
			const char *summary = "Flag status changed";
			if (current.Status == 1) { eventName = "flag_picked_up"; summary = "Flag picked up"; }
			else if (current.Status == 2) { eventName = "flag_dropped"; summary = "Flag dropped"; }
			else if (current.Status == 0) { eventName = "flag_reset"; summary = "Flag reset"; }
			Event event = MakeEvent(static_cast<int>(state.demo_tick()), Category::Objective, eventName, summary);
			AddFlagFields(event, entity, current);
			AddNumber(event, "previous_flag_status", old.Status);
			AddField(event, "previous_flag_state", FlagStatusName(old.Status));
			if (current.Status == 2 && old.OwnerUserId > 0)
			{
				AddNumber(event, "dropped_by_userid", old.OwnerUserId);
				AddField(event, "dropped_by_name", old.OwnerName, FieldLayer::Context);
			}
			Emit(std::move(event));
		}
		else if (old.OwnerUserId > 0 && current.OwnerUserId > 0 && old.OwnerUserId != current.OwnerUserId)
		{
			Event event = MakeEvent(static_cast<int>(state.demo_tick()), Category::Objective,
				"flag_carrier_changed", "Flag carrier changed");
			AddFlagFields(event, entity, current);
			AddNumber(event, "previous_owner_userid", old.OwnerUserId);
			AddField(event, "previous_owner_name", old.OwnerName, FieldLayer::Context);
			Emit(std::move(event));
		}
		if (old.Disabled >= 0 && current.Disabled >= 0 && old.Disabled != current.Disabled)
		{
			Event event = MakeEvent(static_cast<int>(state.demo_tick()), Category::Objective,
				current.Disabled ? "flag_disabled" : "flag_enabled",
				current.Disabled ? "Flag disabled" : "Flag enabled");
			AddFlagFields(event, entity, current);
			Emit(std::move(event));
		}
		previous->second = current;
	}

	void CaptureCart(const tfdemo::ParserState &state, const tfdemo::Entity &entity)
	{
		CartSnapshot current;
		current.Team = static_cast<int>(IntOr(entity, "DT_BaseEntity", "m_iTeamNum", -1));
		current.Progress = 0.0f;
		ReadFloat(entity, "DT_TeamTrainWatcher", "m_flTotalProgress", current.Progress);
		current.ProgressBucket = static_cast<int>(std::floor(std::clamp(current.Progress, 0.0f, 1.0f) * 4.0f));
		auto previous = m_Carts.find(entity.index);
		if (previous == m_Carts.end())
		{
			m_Carts.emplace(entity.index, current);
			return;
		}
		if (current.ProgressBucket > previous->second.ProgressBucket)
		{
			Event event = MakeEvent(static_cast<int>(state.demo_tick()), Category::Objective,
				"payload_progress_milestone", "Payload cart progress milestone");
			AddNumber(event, "cart_entindex", entity.index);
			AddField(event, "team", TeamName(current.Team));
			AddNumber(event, "progress_percent", current.ProgressBucket * 25);
			AddNumber(event, "previous_progress_percent", previous->second.ProgressBucket * 25);
			Emit(std::move(event));
		}
		previous->second = current;
	}

	void HandleDeletedEntity(const tfdemo::ParserState &state, const tfdemo::Entity &entity)
	{
		const std::uint32_t handle = entity.handle();
		if (entity.server_class)
		{
			const auto projectile = m_Projectiles.find(handle);
			if (projectile != m_Projectiles.end())
			{
				// Direct-hit analysis consumes deletion in real time. Persisting every
				// removal would dominate the index with routine projectile cleanup.
				m_Projectiles.erase(projectile);
			}
			const auto building = m_Buildings.find(handle);
			if (building != m_Buildings.end())
			{
				Event event = MakeEvent(static_cast<int>(state.demo_tick()), Category::Building,
					"building_removed", "Building removed: " + building->second.Type);
				AddNumber(event, "building_entindex", entity.index);
				AddField(event, "building_type", building->second.Type);
				AddField(event, "building_team", TeamName(building->second.Team));
				AddNumber(event, "builder_userid", building->second.BuilderUserId);
				AddField(event, "builder_name", building->second.BuilderName, FieldLayer::Context);
				Emit(std::move(event));
				m_Buildings.erase(building);
			}
			auto medigun = m_Mediguns.find(handle);
			if (medigun != m_Mediguns.end())
			{
				// Keep the last charge observation through entity deletion: the
				// corresponding player-death update can arrive later in this tick.
				m_Mediguns.erase(medigun);
			}
			auto flag = m_Flags.find(handle);
			if (flag != m_Flags.end())
				m_Flags.erase(flag);
			if (entity.server_class->name == "CTeamTrainWatcher")
				m_Carts.erase(entity.index);
			if (entity.server_class->name == "CTFPlayer")
			{
				auto knownPlayer = m_EntityUserIds.find(entity.index);
				if (knownPlayer != m_EntityUserIds.end())
				{
					m_CurrentPlayers.erase(knownPlayer->second);
					m_EntityUserIds.erase(knownPlayer);
				}
			}
		}
	}

public:
	void Finalize(Index &index, const tfdemo::DirectHitAnalyser &directHits)
	{
		index.PlayerStates.clear();
		index.PlayerStates.reserve(m_PlayerStateCount);
		for (const auto &player : m_History)
		{
			for (const PlayerNetworkChange &change : player.second)
			{
				PlayerStateSnapshot snapshot;
				snapshot.UserId = player.first;
				snapshot.Tick = change.Tick;
				snapshot.Class = change.State.Class >= 0 ? static_cast<std::uint8_t>(change.State.Class) : 255;
				snapshot.Team = change.State.Team >= 0 ? static_cast<std::uint8_t>(change.State.Team) : 255;
				snapshot.Alive = change.State.Alive >= 0 ? static_cast<std::uint8_t>(change.State.Alive) : 255;
				snapshot.Airborne = change.State.Airborne >= 0 ? static_cast<std::uint8_t>(change.State.Airborne) : 255;
				index.PlayerStates.push_back(snapshot);
			}
		}

		index.EntityUnmappedPropertyChanges = m_UnmappedPropertyChanges;
		std::vector<std::pair<std::string, std::uint32_t>> unmapped;
		for (const auto &classCoverage : m_PropertyCoverage)
			for (std::size_t i = 0; i < classCoverage.second.Names.size(); ++i)
				if (!classCoverage.second.Names[i].empty() && classCoverage.second.Counts[i] > 0)
					unmapped.emplace_back(classCoverage.second.Names[i], classCoverage.second.Counts[i]);
		std::stable_sort(unmapped.begin(), unmapped.end(), [](const auto &a, const auto &b) {
			if (a.second != b.second) return a.second > b.second;
			return a.first < b.first;
		});
		index.EntityUnmappedProperties.clear();
		const std::size_t propertyLimit = (std::min)(unmapped.size(), std::size_t(64));
		index.EntityUnmappedProperties.reserve(propertyLimit);
		for (std::size_t i = 0; i < propertyLimit; ++i)
			index.EntityUnmappedProperties.push_back({unmapped[i].first, unmapped[i].second});

		for (const tfdemo::DirectHit &hit : directHits.hits())
		{
			const auto victimName = m_PlayerNames.find(hit.victim_user_id);
			const auto attackerName = m_PlayerNames.find(hit.attacker_user_id);
			std::string summary = "Estimated projectile direct hit";
			if (attackerName != m_PlayerNames.end() && victimName != m_PlayerNames.end())
				summary = attackerName->second + " hit " + victimName->second + " with a " +
					tfdemo::to_string(hit.kind) + " (estimated direct hit)";
			else if (victimName != m_PlayerNames.end())
				summary = victimName->second + " was hit by a " + tfdemo::to_string(hit.kind) + " (attacker unknown)";
			Event event = MakeEvent(static_cast<int>(hit.tick), Category::Combat,
				"projectile_direct_hit", summary, "projectile_path_and_player_hurt");
			if (hit.victim > 0) AddNumber(event, "victim_entindex", hit.victim, FieldLayer::Context);
			if (hit.attacker > 0) AddNumber(event, "attacker_entindex", hit.attacker, FieldLayer::Context);
			if (hit.victim_user_id > 0)
			{
				AddNumber(event, "userid", hit.victim_user_id, FieldLayer::Context);
				AddNumber(event, "victim", hit.victim_user_id, FieldLayer::Context);
				AddNumber(event, "victim_userid", hit.victim_user_id, FieldLayer::Context);
				if (victimName != m_PlayerNames.end())
					AddField(event, "victim_name", victimName->second, FieldLayer::Context);
			}
			if (hit.attacker_user_id > 0)
			{
				AddNumber(event, "attacker", hit.attacker_user_id, FieldLayer::Context);
				AddNumber(event, "attacker_userid", hit.attacker_user_id, FieldLayer::Context);
				if (attackerName != m_PlayerNames.end())
					AddField(event, "attacker_name", attackerName->second, FieldLayer::Context);
			}
			AddField(event, "projectile_kind", tfdemo::to_string(hit.kind));
			AddField(event, "critical", hit.critical ? "1" : "0");
			AddNumber(event, "damageamount", hit.damage);
			AddField(event, "direct_hit", "1");
			AddField(event, "event_alias", "player_hurt");
			AddField(event, "moment_direct_hit", "1");
			AddField(event, "evidence_confidence", "geometry_inferred");
			if (hit.victim_user_id > 0 && hit.attacker_user_id > 0 &&
				hit.attacker_user_id != hit.victim_user_id)
			{
				const PlayerStateSnapshot *victim = SnapshotAt(index.PlayerStates, hit.victim_user_id, static_cast<int>(hit.tick));
				if (victim && victim->Airborne == 1)
				{
					AddField(event, "victim_airborne", "1");
					AddField(event, "airshot", "1");
					AddField(event, "moment_airshot", "1");
					AddField(event, "airshot_evidence", "direct_hit_and_network_airborne");
				}
			}
			Emit(std::move(event));
		}

		index.Events.insert(index.Events.end(), m_Events.begin(), m_Events.end());
		std::stable_sort(index.Events.begin(), index.Events.end(), [](const Event &a, const Event &b) {
			return a.Tick < b.Tick;
		});
	}

private:
	static const PlayerStateSnapshot *SnapshotAt(const std::vector<PlayerStateSnapshot> &states,
	                                             int userId, int tick)
	{
		return FindPlayerStateAt(states, userId, tick);
	}

	std::unordered_set<std::uint64_t> m_NativeSpawnEvents;
	std::unordered_set<std::uint64_t> m_NativeDeathEvents;
	std::size_t m_MaxStoredEvents = 0;
	const std::atomic_bool &m_Cancel;
	std::atomic<float> &m_Progress;
	std::uint32_t m_ServerClassCount = 0;
	bool m_CollectPropertyCoverageDiagnostics = false;
	NativeEventSink *m_NativeEventSink = nullptr;
	std::uint32_t m_EntityChangeCount = 0;
	std::uint32_t m_TempEntityCount = 0;
	std::uint32_t m_SoundCount = 0;
	std::uint32_t m_DerivedEventCount = 0;
	std::uint32_t m_DerivedEventDropped = 0;
	std::uint32_t m_SubdecodeErrors = 0;
	std::uint32_t m_UnmappedPropertyChanges = 0;
	std::unordered_map<const void *, PropertyCoverageClass> m_PropertyCoverage;
	std::map<int, PlayerNetworkState> m_CurrentPlayers;
	std::map<int, int> m_EntityUserIds;
	std::map<int, std::string> m_PlayerNames;
	PlayerNetworkHistory m_History;
	std::size_t m_PlayerStateCount = 0;
	std::map<std::uint32_t, tfdemo::ProjectileState> m_Projectiles;
	std::map<std::uint32_t, BuildingSnapshot> m_Buildings;
	std::map<std::uint32_t, MedigunSnapshot> m_Mediguns;
	std::map<int, MedigunSnapshot> m_MedigunByUserId;
	std::map<int, ControlPointSnapshot> m_ControlPoints;
	std::map<int, CartSnapshot> m_Carts;
	std::map<std::uint32_t, FlagSnapshot> m_Flags;
	std::vector<Event> m_Events;

	static bool HasCondition(const PlayerNetworkState &state, unsigned condition)
	{
		if (!state.HaveConditions || condition >= state.Conditions.size() * 32)
			return false;
		return (state.Conditions[condition / 32] & (std::uint32_t(1) << (condition % 32))) != 0;
	}
};


tfdemo::DemoFile OpenDemo(const std::filesystem::path &path)
{
	// Open through filesystem::path so Windows paths remain Unicode-safe.
	std::ifstream stream(path, std::ios::binary | std::ios::ate);
	if (!stream)
		throw std::runtime_error("Cannot open demo for entity-state decoding");
	const std::streamoff length = stream.tellg();
	if (length < 0 || static_cast<std::uint64_t>(length) >
	    static_cast<std::uint64_t>((std::numeric_limits<std::size_t>::max)()) ||
	    length > (std::numeric_limits<std::streamsize>::max)())
		throw std::runtime_error("Demo is too large to load for entity-state decoding");
	std::vector<std::uint8_t> bytes(static_cast<std::size_t>(length));
	stream.seekg(0);
	if (!bytes.empty() && !stream.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
		throw std::runtime_error("Cannot read demo for entity-state decoding");
	return tfdemo::DemoFile(tfdemo::Bytes::take(std::move(bytes)));
}

} // namespace

bool EnrichEntityState(const std::filesystem::path &file, Index &index,
                       const std::atomic_bool &cancel, std::atomic<float> &progress,
                       bool collectPropertyCoverageDiagnostics, NativeEventSink *nativeEventSink)
{
	const std::size_t remaining = index.Events.size() >= MaxIndexedEvents
		? 0 : MaxIndexedEvents - index.Events.size();
	EntityStateCollector collector(index, std::min(MaxDerivedEvents, remaining), cancel, progress,
		collectPropertyCoverageDiagnostics, nativeEventSink);
	bool parserCompleted = false;
	try
	{
		if (cancel.load()) throw std::runtime_error("Indexing cancelled");
		tfdemo::ParseOptions options;
		options.entities = true;
		options.temp_entities = false;
		options.sounds = false;
		const auto parseStart = std::chrono::steady_clock::now();
		tfdemo::DemoFile demo = OpenDemo(file);
		tfdemo::DemoParser parser(std::move(demo), options);
		tfdemo::DirectHitAnalyser directHits;
		tfdemo::HandlerList handlers;
		handlers.add(collector);
		handlers.add(directHits);
		if (nativeEventSink)
		{
			const auto totalBytes = std::filesystem::file_size(file);
			while (parser.step(handlers))
			{
				if (cancel.load()) throw std::runtime_error("Indexing cancelled");
				if (totalBytes)
				{
					const double fraction = std::min(1.0,
						double(parser.demo().offset()) / double(totalBytes));
					progress.store(float(0.98 * fraction));
				}
			}
		}
		else
			parser.run(handlers);
		if (nativeEventSink && !parser.ended_with_stop())
			throw std::runtime_error("Demo ended without a Stop frame.");
		parserCompleted = true;
		index.EntityParseMilliseconds = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now() - parseStart).count());
		if (cancel.load())
			throw std::runtime_error("Indexing cancelled");
		index.EntityServerClassCount = collector.ServerClassCount();
		index.EntityChangeCount = collector.EntityChangeCount();
		if (!index.EntityServerClassCount)
		{
			index.EntityStateError = "The demo did not provide usable server-class data; networked entity properties could not be interpreted.";
			return parserCompleted;
		}
		const auto finalizeStart = std::chrono::steady_clock::now();
		collector.Finalize(index, directHits);
		index.EntityFinalizeMilliseconds = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now() - finalizeStart).count());
		index.EntityTempEntityCount = collector.EntityTempEntityCount();
		index.EntitySoundCount = collector.EntitySoundCount();
		index.EntityDerivedEventCount = collector.DerivedEventCount();
		index.EntityDerivedEventDropped = collector.DerivedEventDropped();
		index.EntitySubdecodeErrors = collector.SubdecodeErrors();
		index.EntityPlayerCount = static_cast<std::uint32_t>(std::min<std::size_t>(
			collector.PlayerCount(), (std::numeric_limits<std::uint32_t>::max)()));
		index.EntityStateParsed = true;
	}
	catch (const std::exception &error)
	{
		if (cancel.load())
			throw;
		index.EntityStateError = error.what();
		if (index.EntityStateError.size() > 4096)
			index.EntityStateError.resize(4096);
		index.EntityStateParsed = false;
		index.EntityServerClassCount = 0;
		index.EntityChangeCount = 0;
		index.EntityPlayerCount = 0;
		index.EntityTempEntityCount = 0;
		index.EntitySoundCount = 0;
		index.EntityDerivedEventCount = 0;
		index.EntityDerivedEventMerged = 0;
		index.EntityDerivedEventDropped = 0;
		index.EntitySubdecodeErrors = 0;
		index.EntityUnmappedPropertyChanges = 0;
		index.EntityUnmappedProperties.clear();
		index.PlayerStates.clear();
	}
	return parserCompleted;
}

void EnrichNetworkEventContext(Index &index)
{
	auto latest = [&](int userId, int tick) -> const PlayerStateSnapshot * {
		return FindPlayerStateAt(index.PlayerStates, userId, tick);
	};
	auto add = [](Event &event, const std::string &name, const std::string &value) {
		if (GetField(event, name)) return;
		event.EnrichedFields.push_back({name, value, FieldLayer::Derived});
	};
	for (Event &event : index.Events)
	{
		int victimUserId = 0;
		const auto nativeVictim = event.Fields.find("userid");
		if (nativeVictim != event.Fields.end()) victimUserId = std::atoi(nativeVictim->second.c_str());
		if (victimUserId <= 0) continue;
		const PlayerStateSnapshot *victim = latest(victimUserId, event.Tick);
		if (!victim) continue;
		if (victim->Alive != 255) add(event, "victim_alive", victim->Alive ? "1" : "0");
		if (victim->Airborne != 255) add(event, "victim_airborne", victim->Airborne ? "1" : "0");
		if (victim->Class != 255) add(event, "victim_class", ClassName(victim->Class));
		if (victim->Team != 255) add(event, "victim_team", TeamName(victim->Team));

		// Native player_hurt carries TF_CUSTOM_ROCKET_DIRECTHIT, while the
		// entity pass supplies the victim's authoritative airborne state.
		// EnrichEvents runs before network reconstruction, so promote the
		// airshot only after both pieces of evidence are available. A self-hit
		// is still a direct hit, but must never be classified as an airshot.
		if (event.Name == "player_hurt" && victim->Airborne == 1)
		{
			const auto custom = event.Fields.find("custom");
			const auto attacker = event.Fields.find("attacker");
			if (custom != event.Fields.end() && attacker != event.Fields.end())
			{
				char *customEnd = nullptr;
				const long customKill = std::strtol(custom->second.c_str(), &customEnd, 10);
				char *attackerEnd = nullptr;
				const long attackerUserId = std::strtol(attacker->second.c_str(), &attackerEnd, 10);
				if (customEnd != custom->second.c_str() && *customEnd == '\0' && customKill == 28 &&
					attackerEnd != attacker->second.c_str() && *attackerEnd == '\0' &&
					attackerUserId > 0 && attackerUserId != victimUserId)
				{
					add(event, "airshot", "1");
					add(event, "moment_airshot", "1");
					add(event, "airshot_evidence", "player_hurt_direct_hit_and_network_airborne");
				}
			}
		}
	}
}

} // namespace DemoTimeline
} // namespace advancedfx
