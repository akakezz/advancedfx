#include "DemoTimeline.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <set>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace advancedfx
{
namespace DemoTimeline
{
namespace
{
// Source demo protocol 3, network protocols 15..24. Layout references:
// Valve's public demoformat.h and demostf/parser (see doc/CINEMATIC_CAMERA.md).
class Bits
{
	const std::vector<unsigned char> *m_Data;
	size_t m_Pos = 0, m_End;

public:
	explicit Bits(const std::vector<unsigned char> &data) : m_Data(&data), m_End(data.size() * 8)
	{
	}
	size_t Left() const
	{
		return m_End - m_Pos;
	}
	uint32_t U(unsigned count)
	{
		if (count > 32 || count > Left())
			throw std::runtime_error("Truncated network message");
		if ((m_Pos & 7) == 0 && (count & 7) == 0)
		{
			uint32_t value = 0;
			for (unsigned i = 0; i < count; i += 8)
				value |= uint32_t((*m_Data)[(m_Pos + i) / 8]) << i;
			m_Pos += count;
			return value;
		}
		uint32_t value = 0;
		for (unsigned i = 0; i < count; ++i, ++m_Pos)
			value |= uint32_t(((*m_Data)[m_Pos / 8] >> (m_Pos % 8)) & 1) << i;
		return value;
	}
	void Skip(size_t count)
	{
		if (count > Left())
			throw std::runtime_error("Truncated message payload");
		m_Pos += count;
	}
	Bits Part(size_t count)
	{
		Bits out = *this;
		Skip(count);
		out.m_End = m_Pos;
		return out;
	}
	uint32_t Var()
	{
		uint32_t value = 0;
		for (unsigned shift = 0; shift < 35; shift += 7)
		{
			unsigned byte = U(8);
			if (shift == 28 && (byte & 0xf0))
				throw std::runtime_error("Invalid variable-length integer");
			value |= (byte & 127) << shift;
			if (!(byte & 128))
				return value;
		}
		throw std::runtime_error("Invalid variable-length integer");
	}
	std::string String(size_t limit = 4096)
	{
		std::string out;
		while (out.size() <= limit)
		{
			auto c = U(8);
			if (!c)
				return out;
			out.push_back(char(c));
		}
		throw std::runtime_error("Oversized demo string");
	}
	std::vector<unsigned char> Bytes(size_t count)
	{
		if (count > Left() / 8)
			throw std::runtime_error("Truncated byte payload");
		std::vector<unsigned char> out(count);
		if ((m_Pos & 7) == 0)
		{
			std::copy_n(m_Data->begin() + static_cast<std::ptrdiff_t>(m_Pos / 8), count, out.begin());
			m_Pos += count * 8;
			return out;
		}
		for (auto &b : out)
			b = static_cast<unsigned char>(U(8));
		return out;
	}
};

unsigned Log2(unsigned n)
{
	unsigned bits = 0;
	while (n >>= 1)
		++bits;
	return bits;
}

bool IsFrequentEvent(const std::string &name)
{
	static const std::unordered_set<std::string_view> names = {
		"player_chat", "player_say", "player_hint_message", "achievement_increment",
		"competitive_stats_update", "arena_player_notification", "item_pickup",
		"flag_status_update", "flagstatus_update", "escort_progress", "escort_speed", "escort_recede",
		"teamplay_update_timer", "teamplay_timer_flash", "controlpoint_update_images",
		"controlpoint_update_layout", "controlpoint_update_capping", "controlpoint_pulse_element",
		"controlpoint_fake_capture_multiplier", "controlpoint_updateimages", "controlpoint_updatelayout",
		"controlpoint_updatecapping", "controlpoint_updateowner", "controlpoint_fake_capture",
		"controlpoint_fake_capture_mult"
	};
	return names.find(name) != names.end();
}
Category EventCategoryImpl(const std::string &eventName)
{
	// Reconstructed types share the same taxonomy as their native counterparts.
	const std::string_view fullName(eventName);
	const std::string_view name = fullName.compare(0, 8, "derived_") == 0
		? fullName.substr(8) : fullName;
	if (name == "player_death" || name == "player_became_dead" || name == "medic_death" ||
	    name == "environmental_death" || name == "medic_uber_drop" ||
	    name == "medic_kritzkrieg_charge_drop" || name == "medic_quickfix_charge_drop" ||
	    name == "medic_vaccinator_charge_drop" || name == "medic_full_charge_drop")
		return Category::Deaths;
	if (name == "player_condition_changed" || name == "player_ignited" ||
	    name == "player_ignited_inv" || name == "player_burning_ended" ||
	    name == "player_burning_pyro" || name == "player_burning_pyro_ended" ||
	    name == "player_stunned" || name == "player_stun_ended" ||
	    name == "player_jarated" || name == "player_jarated_fade" ||
	    name == "player_milked" || name == "player_milk_ended" ||
	    name == "player_slowed" || name == "player_slow_ended" ||
	    name == "player_zoomed" || name == "player_unzoomed" ||
	    name == "player_disguised" || name == "player_undisguised" ||
	    name == "player_overhealed" || name == "player_overheal_ended" ||
	    name == "player_defense_buffed" || name == "player_defense_buff_ended" ||
	    name == "player_mega_healed" || name == "player_mega_heal_ended" ||
	    name == "player_sapped" || name == "player_sap_ended" ||
	    name == "player_resistance_gained" || name == "player_resistance_lost" ||
	    name == "player_bleeding" || name == "player_bleeding_ended" ||
	    name == "player_gassed" || name == "player_gas_ended" ||
	    name == "gas_doused_player_ignited" || name == "player_cloaked" ||
	    name == "player_uncloaked" || name == "player_marked_for_death" ||
	    name == "player_marked_for_death_ended" ||
	    name == "player_invulnerability_started" || name == "player_invulnerability_ended")
		return Category::StatusEffects;
	if (name.find("teamplay_round_") == 0 || name == "teamplay_game_over" || name == "teamplay_win_panel" ||
	    name == "game_start" || name == "game_end" || name == "round_start" || name == "round_end" ||
	    name == "tf_game_over" || name == "tf_map_time_remaining" || name == "teamplay_map_time_remaining" ||
	    name == "teamplay_pre_round_time_left" || name == "teamplay_update_timer" ||
	    name == "teamplay_restart_round" || name == "teamplay_ready_restart" ||
	    name == "teamplay_round_restart_seconds" || name == "teamplay_team_ready" ||
	    name == "teamplay_waiting_about_to_end" || name == "teamplay_waiting_abouttoend")
		return Category::Round;
	if (name.find("teamplay_point_") == 0 || name.find("teamplay_flag_") == 0 ||
	    name == "teamplay_capture_blocked" || name == "controlpoint_starttouch" ||
	    name == "controlpoint_endtouch" || name == "teamplay_capture_broken" ||
	    name == "teamplay_point_locked" || name == "teamplay_point_unlocked" ||
	    name == "teamplay_overtime_begin" || name == "teamplay_overtime_end" ||
	    name == "teamplay_sudden_death_begin" || name == "teamplay_sudden_death_end" ||
	    name == "teamplay_setup_finished" || name == "teamplay_waiting_begins" ||
	    name == "teamplay_waiting_ends" || name == "teamplay_alert" ||
	    name == "teamplay_timer_time_added" || name == "teamplay_timer_flash" ||
	    name == "controlpoint_initialized" || name == "controlpoint_update_images" ||
	    name == "controlpoint_update_layout" || name == "controlpoint_update_capping" ||
	    name == "controlpoint_update_owner" || name == "controlpoint_updateimages" ||
	    name == "controlpoint_updatelayout" || name == "controlpoint_updatecapping" ||
	    name == "controlpoint_updateowner" || name == "controlpoint_pulse_element" ||
	    name == "controlpoint_fake_capture" || name == "controlpoint_fake_capture_mult" ||
	    name == "controlpoint_fake_capture_multiplier" ||
	    name == "control_point_owner_changed" || name == "control_point_locked" ||
	    name == "control_point_unlocked" || name == "control_point_progress_milestone" ||
	    name == "payload_progress_milestone" || name == "flag_status_changed" ||
	    name == "flag_picked_up" || name == "flag_dropped" || name == "flag_reset" ||
	    name == "flag_carrier_changed" || name == "flag_disabled" || name == "flag_enabled" ||
	    name == "payload_pushed" || name == "escort_progress" || name == "escort_speed" ||
	    name == "escort_recede" || name == "ctf_flag_captured" || name == "flag_status_update" ||
	    name == "flag_carried_in_detection_zone" || name == "pass_get" || name == "pass_score" ||
	    name == "pass_free" || name == "pass_pass_caught" || name == "pass_ball_stolen" ||
	    name == "pass_ball_blocked" || name == "teamplay_team_balanced_player" ||
	    name == "teamplay_teambalanced_player" ||
	    name == "player_asked_for_ball" || name == "player_askedforball" ||
	    name == "flagstatus_update" || name == "player_escort_score" ||
	    name == "rd_team_points_changed" || name == "rd_player_score_points")
		return Category::Objective;
	if (name == "building_created" || name == "building_completed" || name == "building_upgraded" ||
	    name == "building_sapped" || name == "building_unsapped" || name == "building_removed" ||
	    name == "object_destroyed" || name == "object_sapped" || name == "object_unsapped" ||
	    name == "object_upgraded" || name == "player_sapped_object" ||
	    name == "player_builtobject" || name == "player_upgradedobject" || name == "player_carryobject" ||
	    name == "player_dropobject" || name == "object_built" || name == "object_removed" ||
	    name == "object_detonated" || name == "building_healed" || name == "localplayer_builtobject" ||
	    name == "building_info_changed" || name == "sentry_on_go_active")
		return Category::Building;
	if (name == "player_class_changed" || name == "player_team_changed" ||
	    name == "player_respawned" ||
	    name == "player_spawn" || name == "player_changeclass" || name == "player_team" ||
	    name == "player_connect" || name == "player_connect_client" || name == "player_disconnect" ||
	    name == "player_changename" || name == "player_info" || name == "player_initial_spawn" ||
	    name == "player_regenerate" || name == "post_inventory_application" ||
	    name == "localplayer_respawn" || name == "player_account_changed" ||
	    name == "localplayer_changeteam" || name == "localplayer_changeclass" ||
	    name == "localplayer_changedisguise" || name == "localplayer_becameobserver" ||
	    name == "localplayer_score_changed" || name == "player_score_changed" ||
	    name == "player_stats_updated" || name == "spy_pda_reset" ||
	    name == "player_abandoned_match" || name == "player_turned_to_ghost")
		return Category::Player;
	if (name == "player_hurt" || name == "player_damaged" || name == "npc_hurt" || name == "player_shield_blocked" ||
	    name == "object_deflected" || name == "player_domination" || name == "dead_ringer_cheat_death" ||
	    name == "deadringer_cheat_death" ||
	    name == "projectile_direct_hit" || name == "projectile_removed" || name == "arrow_impact" ||
	    name == "player_directhit_stun" || name == "player_damage_dodged" || name == "damage_resisted" ||
	    name == "damage_mitigated" || name == "damage_prevented" || name == "player_destroyed_pipe_bomb" ||
	    name == "player_pinned" || name == "demoman_det_stickies" ||
	    name == "scout_grand_slam" || name == "scout_slamdoll_landed" ||
	    name == "throwable_hit" || name == "player_destroyed_pipebomb" ||
	    name == "killed_capping_player" ||
	    name == "capper_killed" || name == "killed_ball_carrier" ||
	    name == "team_leader_killed" || name == "conga_kill")
		return Category::Combat;
	if (name == "medigun_charge_ready" ||
	    name == "medigun_uber_activated" || name == "medigun_charge_spent" ||
	    name == "player_chargedeployed" || name == "player_chargeready" ||
	    name == "player_healed_medic" || name == "player_invulned" ||
	    name == "player_extinguished" || name == "player_buff" || name == "deploy_buff_banner" || name == "player_healed" ||
	    name == "crossbow_heal" || name == "player_heal_on_hit" || name == "player_healonhit" || name == "local_player_healed" ||
	    name == "player_steal_sandvich" || name == "player_stealsandvich" ||
	    name == "player_called_for_medic" || name == "player_calledformedic" ||
	    name == "player_healed_by_medic" || name == "player_healedbymedic" ||
	    name == "player_healedmediccall" || name == "medic_defended" ||
	    name == "medigun_shield_blocked_damage" || name == "revive_player_notify" ||
	    name == "revive_player_stopped" || name == "revive_player_complete" ||
	    name == "local_player_healed" || name == "localplayer_healed" ||
	    name == "local_player_charge_ready" || name == "localplayer_chargeready" ||
	    name == "local_player_wind_down" || name == "localplayer_winddown")
		return Category::Support;
	if (name == "player_became_airborne" || name == "player_landed" ||
	    name == "rocket_jump" || name == "rocket_jump_landed" || name == "sticky_jump" ||
	    name == "sticky_jump_landed" || name == "air_dash" || name == "landed" ||
	    name == "rocketpack_launch" || name == "rocketpack_landed" || name == "parachute_deploy" ||
	    name == "parachute_holster" || name == "player_teleported" || name == "player_rocketpack_pushed")
		return Category::Movement;
	if (name.find("mvm_") == 0 || name.find("halloween_") == 0 ||
	    name.find("eyeball_boss_") == 0 || name.find("merasmus_") == 0 ||
	    name.find("pumpkin_lord_") == 0 || name.find("raid_") == 0 ||
	    name.find("quest_") == 0 || name.find("rd_") == 0 ||
	    name == "player_say" || name == "player_chat" || name == "player_upgraded" ||
	    name == "player_mvp" || name == "player_highfive_start" || name == "player_highfive_cancel" ||
	    name == "player_highfive_success" || name == "player_used_powerup_bottle" ||
	    name == "player_bonus_points" || name == "player_bonuspoints" || name == "fish_notice" ||
	    name == "fish_notice_arm" || name == "fish_notice__arm" || name == "duel_status" ||
	    name == "achievement_event" || name == "achievement_increment" ||
	    name == "achievement_earned" || name == "achievement_earned_local" ||
	    name == "competitive_victory" || name == "competitive_stats_update" ||
	    name == "arena_match_max_streak" || name == "arena_match_maxstreak" || name == "arena_win_panel" ||
	    name == "arena_player_notification" || name == "pve_win_panel" ||
	    name == "training_complete" || name == "localplayer_pickup_weapon" ||
	    name == "player_currency_changed" || name == "item_found" || name == "item_pickup" ||
	    name == "player_hint_message" || name == "special_score" ||
	    name == "player_killed_achievement_zone" || name == "mini_game_win" ||
	    name == "minigame_won")
		return Category::Special;
	// Keep unfamiliar events discoverable in a useful family rather than
	// dumping every newly introduced player/projectile/object event into Other.
	if (name.compare(0, 12, "localplayer_") == 0 || name.compare(0, 7, "player_") == 0)
		return Category::Player;
	if (name.compare(0, 11, "projectile_") == 0 || name.compare(0, 4, "npc_") == 0)
		return Category::Combat;
	if (name.compare(0, 9, "building_") == 0 || name.compare(0, 7, "object_") == 0)
		return Category::Building;
	if (name.compare(0, 6, "medic_") == 0 || name.compare(0, 8, "medigun_") == 0)
		return Category::Support;
	if (name.compare(0, 13, "controlpoint_") == 0 || name.compare(0, 15, "teamplay_point_") == 0 ||
	    name.compare(0, 14, "teamplay_flag_") == 0 || name.compare(0, 5, "pass_") == 0)
		return Category::Objective;
	return Category::Other;
}

uint32_t LE(const unsigned char *p)
{
	return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}
std::vector<unsigned char> Decompress(Bits data)
{
	const size_t expected = data.U(32), size = data.U(32);
	if (expected > 16 * 1024 * 1024 || size < 4 || size > data.Left() / 8)
		throw std::runtime_error("Invalid compressed string table size");
	auto bytes = data.Bytes(size);
	std::vector<unsigned char> out;
	out.reserve(expected);
	auto copy = [&](size_t offset, size_t count) {
		if (!offset || offset > out.size() || count > expected - out.size())
			throw std::runtime_error("Invalid compressed string table reference");
		while (count--)
			out.push_back(out[out.size() - offset]);
	};
	if (!std::memcmp(bytes.data(), "SNAP", 4))
	{
		std::vector<unsigned char> raw(bytes.begin() + 4, bytes.end());
		Bits input(raw);
		if (input.Var() != expected)
			throw std::runtime_error("Snappy size mismatch");
		while (out.size() < expected)
		{
			unsigned tag = input.U(8), type = tag & 3;
			if (type == 0)
			{
				size_t n = tag >> 2;
				if (n >= 60)
					n = input.U(unsigned(n - 59) * 8);
				++n;
				if (n > expected - out.size())
					throw std::runtime_error("Oversized Snappy literal");
				auto literal = input.Bytes(n);
				out.insert(out.end(), literal.begin(), literal.end());
			}
			else if (type == 1)
			{
				unsigned next = input.U(8);
				copy(((tag & 224) << 3) | next, 4 + ((tag >> 2) & 7));
			}
			else
			{
				unsigned offset = input.U(type == 2 ? 16 : 32);
				copy(offset, 1 + (tag >> 2));
			}
		}
	}
	else if (!std::memcmp(bytes.data(), "LZSS", 4))
	{
		if (bytes.size() < 8 || LE(bytes.data() + 4) != expected)
			throw std::runtime_error("LZSS size mismatch");
		size_t p = 8;
		while (out.size() < expected)
		{
			if (p >= bytes.size())
				throw std::runtime_error("Truncated LZSS table");
			unsigned flags = bytes[p++];
			for (int bit = 0; bit < 8 && out.size() < expected; ++bit)
			{
				if (p >= bytes.size())
					throw std::runtime_error("Truncated LZSS token");
				if (!(flags & (1 << bit)))
					out.push_back(bytes[p++]);
				else
				{
					if (p + 2 > bytes.size())
						throw std::runtime_error("Truncated LZSS reference");
					unsigned a = bytes[p++], b = bytes[p++], n = (b & 15) + 1;
					if (n == 1)
						throw std::runtime_error("Early LZSS terminator");
					copy(((a << 4) | (b >> 4)) + 1, n);
				}
			}
		}
	}
	else
		throw std::runtime_error("Unsupported string table compression");
	return out;
}

struct Definition
{
	std::string Name;
	std::vector<std::pair<std::string, unsigned>> Fields;
};
struct Table
{
	std::string Name;
	unsigned Maximum = 0;
	int FixedBits = -1;
};
struct Reader : NativeEventSink
{
	Index Result;
	IndexOptions Options;
	unsigned Protocol = 0;
	std::map<unsigned, Definition> Definitions;
	std::map<std::string, EventTypeInfo> ObservedEventTypes;
	std::vector<Table> Tables;
	std::map<int, std::string> Players;
	std::map<int, int> PlayerUserIds;
	int RecorderId = -1;
	void ResetUserInfo() override
	{
		PlayerUserIds.clear();
	}
	void UpdateUserInfo(int entityIndex, int id, const std::string &name) override
	{
		if (entityIndex > 0) PlayerUserIds.erase(entityIndex);
		if (id <= 0 || name.empty()) return;
		if (Players.size() >= 65536 && !Players.count(id))
			throw std::runtime_error("Too many demo player identities");
		Players[id] = name;
		if (entityIndex > 0) PlayerUserIds[entityIndex] = id;
		if (name == Result.Recorder)
			RecorderId = id;
	}
	void RemoveUserInfo(int entityIndex) override
	{
		if (entityIndex > 0) PlayerUserIds.erase(entityIndex);
	}
	void SetTickInterval(double interval) override
	{
		if (interval > 0.0) Result.Interval = interval;
	}
	void AddEventDescriptor(const std::string &name) override
	{
		auto &observed = ObservedEventTypes[name];
		observed.Name = name;
		observed.Kind = EventCategory(name);
		observed.DescriptorDemoCount = 1;
	}
	void User(const std::vector<unsigned char> &data, int playerIndex = -1)
	{
		if (data.size() < 36)
		{
			RemoveUserInfo(playerIndex);
			return;
		}
		int id = int(LE(data.data() + 32));
		std::string name(reinterpret_cast<const char *>(data.data()), 32);
		name.resize(name.find('\0') == std::string::npos ? name.size() : name.find('\0'));
		UpdateUserInfo(playerIndex, id, name);
	}
	void FinishNativeEvents() override
	{
		// Some demos deliver/refresh userinfo after the associated game event.
		// Resolve movement actor IDs once more against the complete player table
		// rather than permanently keeping the name lookup result from that tick.
		for (auto &event : Result.Events)
		{
			if (event.Kind != Category::Movement)
				continue;

			const std::string *idField = GetField(event, "userid");
			if (!idField) idField = GetField(event, "user_id");
			if (!idField) idField = GetField(event, "player_userid");
			if (idField)
			{
				char *end = nullptr;
				const long id = std::strtol(idField->c_str(), &end, 10);
				if (end != idField->c_str() && *end == '\0' && id > 0 && id <= 65535)
				{
					auto player = Players.find(static_cast<int>(id));
					if (player != Players.end() && !player->second.empty() &&
					    player->second != "?" && player->second != "Player ?" &&
					    player->second != "Unknown")
					{
						auto resolvedName = std::find_if(event.EnrichedFields.begin(), event.EnrichedFields.end(),
						[](const EnrichedField &field) {
							return field.Layer == FieldLayer::Context && field.Name == "player_name";
						});
						if (resolvedName == event.EnrichedFields.end())
							event.EnrichedFields.push_back({"player_name", player->second, FieldLayer::Context});
						else
							resolvedName->Value = player->second;
					}
				}
			}
			for (auto field = event.EnrichedFields.begin(); field != event.EnrichedFields.end(); )
			{
				const bool nameField = field->Name.size() >= 5 &&
					field->Name.compare(field->Name.size() - 5, 5, "_name") == 0;
				if (field->Layer == FieldLayer::Context && nameField && IsPlaceholderActorName(field->Value))
					field = event.EnrichedFields.erase(field);
				else
					++field;
			}
			event.Summary = DisplaySummary(event);
		}
		std::stable_sort(Result.Events.begin(), Result.Events.end(),
		                 [](const Event &a, const Event &b) { return a.Tick < b.Tick; });
		EnrichEvents(Result.Events);
	}
	std::string Player(const std::string &id)
	{
		int value = std::atoi(id.c_str());
		auto found = Players.find(value);
		return found == Players.end() ? (value == 0 ? "World" : "User #" + id) : found->second;
	}
	void Entries(Bits data, const Table &table, unsigned count)
	{
		if (count > table.Maximum || count > 65536)
			throw std::runtime_error("Invalid string table count");
		std::vector<std::string> history;
		int index = -1;
		for (unsigned i = 0; i < count; ++i)
		{
			index = data.U(1) ? index + 1 : int(data.U(Log2(table.Maximum)));
			if (index < 0 || unsigned(index) >= table.Maximum)
				throw std::runtime_error("Invalid string table index");
			std::string text;
			if (data.U(1))
			{
				if (data.U(1))
				{
					unsigned h = data.U(5), length = data.U(5);
					if (h >= history.size() || length > history[h].size())
						throw std::runtime_error("Invalid string table history");
					text = history[h].substr(0, length) + data.String();
				}
				else
					text = data.String();
			}
			if (data.U(1))
			{
				size_t bits = table.FixedBits >= 0 ? size_t(table.FixedBits) : size_t(data.U(14)) * 8;
				auto payload = data.Part(bits);
				User(payload.Bytes(payload.Left() / 8), table.Name == "userinfo" ? index + 1 : -1);
			}
			if (history.size() == 32)
				history.erase(history.begin());
			history.push_back(text);
		}
	}
	void Snapshot(Bits data)
	{
		unsigned count = data.U(8);
		for (unsigned i = 0; i < count; ++i)
		{
			auto name = data.String();
			unsigned entries = data.U(16);
			if (name == "userinfo") PlayerUserIds.clear();
			for (unsigned j = 0; j < entries; ++j)
			{
				data.String();
				if (data.U(1))
				{
					auto payload = data.Bytes(data.U(16));
					if (name == "userinfo")
						User(payload, static_cast<int>(j) + 1);
				}
			}
			if (data.U(1))
				for (unsigned j = 0, n = data.U(16); j < n; ++j)
				{
					data.String();
					if (data.U(1))
						data.Skip(size_t(data.U(16)) * 8);
				}
		}
	}
	void GameEvent(Bits data, int tick)
	{
		unsigned id = data.U(9);
		auto definition = Definitions.find(id);
		if (definition == Definitions.end())
			throw std::runtime_error("Game event has no descriptor");
		std::vector<std::pair<std::string, std::string>> fields;
		fields.reserve(definition->second.Fields.size());
		for (const auto &field : definition->second.Fields)
		{
			std::string value;
			switch (field.second)
			{
			case 1:
				value = data.String();
				break;
			case 2: {
				uint32_t raw = data.U(32);
				float number;
				std::memcpy(&number, &raw, 4);
				value = std::to_string(number);
				break;
			}
			case 3:
				value = std::to_string(int32_t(data.U(32)));
				break;
			case 4:
				value = std::to_string(int16_t(data.U(16)));
				break;
			case 5:
				value = std::to_string(data.U(8));
				break;
			case 6:
				value = data.U(1) ? "1" : "0";
				break;
			case 7:
				break;
			default:
				throw std::runtime_error("Unknown event field type");
			}
			fields.emplace_back(field.first, std::move(value));
		}
		AddGameEvent(tick, definition->second.Name, std::move(fields));
	}
	const Event *AddGameEvent(int tick, const std::string &eventName,
	                          std::vector<std::pair<std::string, std::string>> &&fields) override
	{
		Event event;
		event.Tick = tick;
		event.Name = eventName;
		for (auto &field : fields)
			event.Fields.emplace(std::move(field.first), std::move(field.second));
		auto &observedType = ObservedEventTypes[event.Name];
		observedType.Name = event.Name;
		if (observedType.SeenCount < UINT32_MAX) ++observedType.SeenCount;
		const auto &name = event.Name;
		event.Kind = EventCategory(name);
		observedType.Kind = event.Kind;

		// These options only depend on the descriptor-decoded raw fields. Apply
		// them before copying the entire field map into the enrichment scratch
		// view so discarded high-frequency/routine events avoid that work.
		auto rawNumber = [&](const char *key, long fallback = 0) -> long {
			auto found = event.Fields.find(key);
			if (found == event.Fields.end() || found->second.empty()) return fallback;
			char *end = nullptr;
			const long value = std::strtol(found->second.c_str(), &end, 10);
			return end == found->second.c_str() || *end != '\0' ? fallback : value;
		};
		auto rawTruth = [&](const char *key) {
			auto found = event.Fields.find(key);
			if (found == event.Fields.end()) return false;
			if (found->second == "true" || found->second == "yes" || found->second == "on") return true;
			if (found->second == "false" || found->second == "no" || found->second == "off") return false;
			return rawNumber(key) != 0;
		};
		if (event.Kind == Category::Building && name == "building_healed" &&
		    !Options.IncludeRoutineHealing && rawNumber("amount") < 50)
			return nullptr;
		if (event.Kind == Category::Combat && name == "player_hurt" &&
		    !Options.IncludeRoutineDamage && !rawTruth("crit") && !rawTruth("minicrit") &&
		    !rawTruth("allseecrit") && rawNumber("custom") <= 0 && rawNumber("bonuseffect") <= 0 &&
		    rawNumber("damageamount") < 50)
			return nullptr;
		if (event.Kind == Category::Support && name == "player_healed" &&
		    !Options.IncludeRoutineHealing && rawNumber("amount") < 50)
			return nullptr;
		if (!Options.IncludeFrequentEvents && IsFrequentEvent(name))
			return nullptr;

		// Keep state-transition events internally even when their visible category
		// is disabled. EnrichEvents needs them to reconstruct later player/building context;
		// the final category filter removes them from the persisted index afterwards.
		const bool stateTransition =
			name == "player_death" ||
			name == "rocket_jump" || name == "rocket_jump_landed" ||
			name == "sticky_jump" || name == "sticky_jump_landed" ||
			name == "air_dash" || name == "landed" ||
			name == "rocketpack_launch" || name == "rocketpack_landed" ||
			name == "parachute_deploy" || name == "player_rocketpack_pushed" ||
			name == "player_builtobject" || name == "object_built" ||
			name == "object_destroyed" || name == "object_removed" || name == "object_detonated";
		const auto categoryIndex = static_cast<std::size_t>(event.Kind);
		if (event.Kind != Category::Player && !stateTransition &&
		    categoryIndex < CategoryCount && !Options.Categories[categoryIndex])
			return nullptr;

		// Work on a resolved scratch view. The descriptor-decoded values in
		// event.Fields remain untouched and are persisted as the raw record.
		auto f = event.Fields;
		auto addPlayerName = [&](const char *idField, const char *nameField) {
			auto id = f.find(idField);
			if (id == f.end()) return;
			char *end = nullptr;
			const long value = std::strtol(id->second.c_str(), &end, 10);
			if (end != id->second.c_str() && *end == '\0' && value > 0 && value <= 65535)
				f[nameField] = Player(id->second);
		};
		auto addIndexedPlayerName = [&](const char *indexField, const char *nameField, const char *userIdField) {
			auto slot = f.find(indexField);
			if (slot == f.end()) return;
			char *end = nullptr;
			const long value = std::strtol(slot->second.c_str(), &end, 10);
			if (end == slot->second.c_str() || *end != '\0' || value <= 0 || value > 65535) return;
			auto found = PlayerUserIds.find(static_cast<int>(value));
			if (found == PlayerUserIds.end()) f[nameField] = "Player #" + slot->second;
			else { f[nameField] = Player(std::to_string(found->second)); f[userIdField] = std::to_string(found->second); }
		};
		// TF2 objective actors use player-slot indices, while many other events use user IDs.
		addPlayerName("userid", "player_name");
		addPlayerName("attacker", "attacker_name");
		addPlayerName("assister", "assister_name");
		addPlayerName("ownerid", "owner_name");
		if (name == "player_sapped_object" && f.count("ownerid"))
			f["owner_userid"] = f["ownerid"];
		if (name == "object_destroyed")
		{
			addPlayerName("userid", "owner_name");
			if (f.count("userid")) f["owner_userid"] = f["userid"];
			if (!f["attacker_name"].empty()) f["player_name"] = f["attacker_name"];
			else f.erase("player_name"); // Do not mistake the building owner for its destroyer.
		}
		if (name == "teamplay_capture_blocked")
		{
			addIndexedPlayerName("blocker", "blocker_name", "blocker_userid");
			addIndexedPlayerName("victim", "victim_name", "victim_userid");
		}
		if (name == "teamplay_flag_event")
		{
			addIndexedPlayerName("player", "player_name", "player_userid");
			addIndexedPlayerName("carrier", "carrier_name", "carrier_userid");
		}
		if (name == "controlpoint_starttouch" || name == "controlpoint_endtouch")
			addIndexedPlayerName("player", "player_name", "player_userid");
		if (name == "teamplay_point_captured" || name == "teamplay_point_startcapture" || name == "teamplay_win_panel")
		{
			auto cappers = f.find("cappers");
			if (cappers != f.end())
			{
				std::string names, userIds;
				for (unsigned char slot : cappers->second)
				{
					if (!slot) continue;
					auto found = PlayerUserIds.find(static_cast<int>(slot));
					if (!names.empty()) names += ", ";
					if (found == PlayerUserIds.end()) names += "Player #" + std::to_string(slot);
					else
					{
						names += Player(std::to_string(found->second));
						if (!userIds.empty()) userIds += ";";
						userIds += std::to_string(found->second);
					}
				}
				if (!names.empty()) { f["capper_names"] = names; f["player_name"] = names; }
				if (!userIds.empty()) f["capper_userids"] = userIds;
			}
		}
		if (name == "player_connect" || name == "player_connect_client" || name == "player_changename")
		{
			int user = std::atoi(f["userid"].c_str());
			auto label = name == "player_changename" ? f["newname"] : f["name"];
			if (user > 0 && !label.empty())
			{
				if (Players.size() >= 65536 && !Players.count(user))
					throw std::runtime_error("Too many demo player identities");
				Players[user] = label;
				if (label == Result.Recorder)
					RecorderId = user;
			}
		}
		auto number = [&](const char *key, long fallback = 0) -> long {
			auto found = f.find(key);
			if (found == f.end() || found->second.empty()) return fallback;
			char *end = nullptr;
			long value = std::strtol(found->second.c_str(), &end, 10);
			return end == found->second.c_str() || *end != '\0' ? fallback : value;
		};
		auto truth = [&](const char *key) {
			auto found = f.find(key);
			if (found == f.end()) return false;
			if (found->second == "true" || found->second == "yes" || found->second == "on") return true;
			if (found->second == "false" || found->second == "no" || found->second == "off") return false;
			return number(key) != 0;
		};
		auto teamName = [](std::string value) {
			if (value == "2") return std::string("Red");
			if (value == "3") return std::string("Blue");
			return value;
		};
		auto isPlaceholderActor = [](const std::string &value) { return IsPlaceholderActorName(value); };
		auto actor = [&]() -> std::string {
			for (const char *key : {"player_name", "attacker_name", "healer_name", "medic_name", "user_name", "stunner_name", "thrower_name", "pyro_name", "pusher_name", "dominator_name", "builder_name", "owner_name", "scorer_name", "passer_name", "catcher_name", "blocker_name", "buff_owner_name", "mitigator_name", "preventor_name", "spy_name"}) {
				auto found = f.find(key);
				if (found == f.end() || isPlaceholderActor(found->second)) continue;
				return found->second;
			}
			return std::string();
		};
		auto movementActor = [&]() -> std::string {
			// The standard jump events identify their actor by Source user ID.
			// Resolve that ID directly instead of trusting stale or malformed
			// auxiliary name fields in the event payload.
			if (name == "rocket_jump" || name == "rocket_jump_landed" ||
			    name == "sticky_jump" || name == "sticky_jump_landed" ||
			    name == "rocketpack_launch" || name == "rocketpack_landed")
			{
				auto id = f.find("userid");
				if (id != f.end())
				{
					char *end = nullptr;
					const long value = std::strtol(id->second.c_str(), &end, 10);
					if (end != id->second.c_str() && *end == '\0' && value > 0 && value <= 65535)
					{
						auto found = Players.find(static_cast<int>(value));
						if (found != Players.end() && !isPlaceholderActor(found->second)) return found->second;
					}
					return std::string();
				}
			}
			return actor();
		};
		if (name == "player_death")
		{
			f["victim_name"] = Player(f["userid"]);
			f["attacker_name"] = Player(f["attacker"]);
			if (std::atoi(f["assister"].c_str()) > 0)
				f["assister_name"] = Player(f["assister"]);
			event.Summary = f["attacker_name"] + " killed " + f["victim_name"];
			if (!f["weapon"].empty()) event.Summary += " (" + f["weapon"] + ")";
			event.RecorderDeath = RecorderId > 0 && std::atoi(f["userid"].c_str()) == RecorderId;
		}

		// Resolve event-specific user IDs into names. Some TF2 events use player-slot/entity
		// indices instead; those are handled explicitly below through the userinfo mapping.
		for (const auto &pair : {std::pair<const char *, const char *> {"user_id", "user_name"},
		                          {"healer", "healer_name"}, {"patient", "patient_name"},
		                          {"target_id", "target_name"}, {"targetid", "target_name"}, {"target", "target_name"},
		                          {"stunner", "stunner_name"}, {"dominator", "dominator_name"},
		                          {"dominated", "dominated_name"}, {"thrower", "thrower_name"},
		                          {"pyro", "pyro_name"}, {"buff_owner", "buff_owner_name"},
		                          {"mitigator", "mitigator_name"}, {"damaged", "damaged_name"},
		                          {"preventor", "preventor_name"}, {"spy", "spy_name"},
		                          {"medic_userid", "medic_name"}, {"owner_id", "owner_id_name"},
		                          {"builder_id", "builder_name"}, {"builderid", "builder_name"},
		                          {"pusher", "pusher_name"}, {"pushed", "pushed_name"},
		                          {"scorer", "scorer_name"}, {"passer", "passer_name"},
		                          {"catcher", "catcher_name"}, {"blocker", "blocker_name"},
		                          {"owner", "owner_name"}, {"victim", "victim_name"}})
		{
			// These particular fields are player-slot/entity indices, not user IDs.
			// Their authoritative translation is performed by addIndexedPlayerName below.
			const bool slotField =
				(name == "player_extinguished" && std::string(pair.first) == "healer") ||
				(name == "crossbow_heal" && (std::string(pair.first) == "healer" || std::string(pair.first) == "target")) ||
				(name == "payload_pushed" && std::string(pair.first) == "pusher") ||
				((name == "air_dash" || name == "landed") && std::string(pair.first) == "player");
			if (!slotField)
				addPlayerName(pair.first, pair.second);
		}
		if (name == "player_mvp" || name == "player_used_powerup_bottle")
			addPlayerName("player", "player_name");
		// These TF2 game events identify players by entity index rather than
		// Source user ID. Convert them through the userinfo table so reconstructed
		// player-state transitions can be reconciled with the native event.
		if (name == "player_ignited" || name == "player_ignited_inv")
		{
			addIndexedPlayerName("pyro_entindex", "pyro_name", "pyro_userid");
			addIndexedPlayerName("victim_entindex", "victim_name", "victim_userid");
		}
		if (name == "player_jarated" || name == "player_jarated_fade")
		{
			addIndexedPlayerName("thrower_entindex", "thrower_name", "thrower_userid");
			addIndexedPlayerName("victim_entindex", "victim_name", "victim_userid");
		}
		if (name == "player_extinguished")
		{
			addIndexedPlayerName("victim", "victim_name", "victim_userid");
			addIndexedPlayerName("healer", "healer_name", "healer_userid");
		}
		if (name == "landed" || name == "air_dash")
			addIndexedPlayerName("player", "player_name", "player_userid");
		if (name == "achievement_earned")
		{
			addIndexedPlayerName("player", "player_name", "player_userid");
			if (f.count("achievement")) f["achievement_id"] = f["achievement"];
		}
		// These TF2 events carry player entity indices rather than Source user IDs.
		// Resolve them through the userinfo slot map before attaching player-state snapshots.
		if (name == "projectile_direct_hit" || name == "player_directhit_stun")
		{
			addIndexedPlayerName("attacker", "attacker_name", "attacker_userid");
			addIndexedPlayerName("victim", "victim_name", "victim_userid");
		}
		if (name == "arrow_impact")
		{
			addIndexedPlayerName("shooter", "shooter_name", "shooter_userid");
			addIndexedPlayerName("attachedEntity", "attached_entity_name", "attached_entity_userid");
		}
		if (name == "projectile_removed")
			addIndexedPlayerName("attacker", "attacker_name", "attacker_userid");
		if (name == "parachute_deploy" || name == "parachute_holster" || name == "player_initial_spawn")
			addIndexedPlayerName("index", "player_name", "player_userid");
		if (name == "player_pinned")
			addIndexedPlayerName("pinned", "player_name", "player_userid");
		if (name == "object_deflected")
		{
			if (f.count("userid"))
			{
				f["deflector_userid"] = f["userid"];
				if (f.count("player_name")) f["deflector_name"] = f["player_name"];
			}
			if (f.count("ownerid"))
			{
				if (f.count("weaponid") && f["weaponid"] == "0")
				{
					f["pushed_userid"] = f["ownerid"];
					if (f.count("owner_name")) f["pushed_name"] = f["owner_name"];
				}
				else
				{
					f["projectile_owner_userid"] = f["ownerid"];
					if (f.count("owner_name")) f["projectile_owner_name"] = f["owner_name"];
				}
			}
			if (f.count("object_entindex")) f["deflected_object_entindex"] = f["object_entindex"];
			if (f.count("object_entindex") && f.count("weaponid") && f["weaponid"] != "0")
				f["projectile_entindex"] = f["object_entindex"];
			if (f.count("weaponid"))
			{
				f["deflection_weapon_id"] = f["weaponid"];
				if (f["weaponid"] != "0") f["projectile_weapon_id"] = f["weaponid"];
			}
		}
		if (name == "player_steal_sandvich" || name == "player_stealsandvich")
		{
			addPlayerName("owner", "owner_name");
			addPlayerName("target", "target_name");
		}
		if (name == "pass_get" || name == "pass_free")
			addPlayerName("owner", "owner_name");
		if (name == "pass_score")
			addPlayerName("scorer", "scorer_name");
		if (name == "pass_pass_caught")
		{
			addPlayerName("passer", "passer_name");
			addPlayerName("catcher", "catcher_name");
		}
		if (name == "pass_ball_stolen")
			addPlayerName("victim", "victim_name");
		if (name == "pass_ball_blocked")
		{
			addPlayerName("owner", "owner_name");
			addPlayerName("blocker", "blocker_name");
		}
		if (name == "damage_resisted")
			addIndexedPlayerName("entindex", "player_name", "player_userid");
		if (name == "player_highfive_start" || name == "player_highfive_cancel")
			addIndexedPlayerName("entindex", "player_name", "player_userid");
		if (name == "player_highfive_success")
		{
			addIndexedPlayerName("initiator_entindex", "player_name", "player_userid");
			addIndexedPlayerName("partner_entindex", "partner_name", "partner_userid");
		}
		if (name == "player_heal_on_hit")
			addIndexedPlayerName("entindex", "player_name", "player_userid");
		if (name == "player_bonus_points" || name == "player_bonuspoints")
		{
			addIndexedPlayerName("player_entindex", "player_name", "player_userid");
			addIndexedPlayerName("source_entindex", "source_name", "source_userid");
		}
		if (name == "air_dash" || name == "landed")
			addIndexedPlayerName("player", "player_name", "player_userid");
		if (name == "player_ignited" || name == "player_ignited_inv")
		{
			addIndexedPlayerName("pyro_entindex", "pyro_name", "pyro_userid");
			addIndexedPlayerName("victim_entindex", "victim_name", "victim_userid");
			addIndexedPlayerName("medic_entindex", "medic_name", "medic_userid");
		}
		if (name == "player_extinguished")
		{
			addIndexedPlayerName("victim", "victim_name", "victim_userid");
			addIndexedPlayerName("healer", "healer_name", "healer_userid");
		}
		if (name == "crossbow_heal")
		{
			addIndexedPlayerName("healer", "healer_name", "healer_userid");
			addIndexedPlayerName("target", "target_name", "target_userid");
		}
		if (name == "player_healed_medic" || name == "player_healed_by_medic")
			addIndexedPlayerName("medic", "medic_name", "medic_userid");
		if (name == "player_healedbymedic")
			addIndexedPlayerName("medic", "medic_name", "medic_userid");
		if (name == "demoman_det_stickies" || name == "player_score_changed" || name == "rd_player_score_points")
			addIndexedPlayerName("player", "player_name", "player_userid");
		if (name == "player_healonhit")
			addIndexedPlayerName("entindex", "player_name", "player_userid");
		if (name == "player_escort_score")
			addIndexedPlayerName("player", "player_name", "player_userid");
		if (name == "player_stunned")
			addPlayerName("victim", "victim_name");
		if (name == "payload_pushed")
			addIndexedPlayerName("pusher", "pusher_name", "pusher_userid");
		if (name == "player_shield_blocked")
		{
			addIndexedPlayerName("attacker_entindex", "attacker_name", "attacker_userid");
			addIndexedPlayerName("blocker_entindex", "blocker_name", "blocker_userid");
		}
		if (name == "player_jarated" || name == "player_jarated_fade")
		{
			addIndexedPlayerName("thrower_entindex", "thrower_name", "thrower_userid");
			addIndexedPlayerName("victim_entindex", "victim_name", "victim_userid");
		}
		if (name == "player_connect" || name == "player_connect_client" || name == "player_changename")
		{
			int user = int(number("userid"));
			auto label = name == "player_changename" ? f["newname"] : f["name"];
			if (user > 0 && !label.empty())
			{
				if (Players.size() >= 65536 && !Players.count(user))
					throw std::runtime_error("Too many demo player identities");
				Players[user] = label;
				if (label == Result.Recorder) RecorderId = user;
			}
		}
		if (name == "object_destroyed")
		{
			addPlayerName("userid", "owner_name");
			if (f.count("userid")) f["owner_userid"] = f["userid"];
			if (!f["attacker_name"].empty()) f["player_name"] = f["attacker_name"];
			else f.erase("player_name");
		}
		if (name == "player_sapped_object" && f.count("ownerid"))
			f["owner_userid"] = f["ownerid"];
		if (name == "teamplay_capture_blocked")
		{
			addIndexedPlayerName("blocker", "blocker_name", "blocker_userid");
			addIndexedPlayerName("victim", "victim_name", "victim_userid");
		}
		if (name == "teamplay_flag_event")
		{
			addIndexedPlayerName("player", "player_name", "player_userid");
			addIndexedPlayerName("carrier", "carrier_name", "carrier_userid");
		}
		if (name == "controlpoint_starttouch" || name == "controlpoint_endtouch")
			addIndexedPlayerName("player", "player_name", "player_userid");
		if (name == "teamplay_point_captured" || name == "teamplay_point_startcapture" || name == "teamplay_win_panel")
		{
			auto cappers = f.find("cappers");
			if (cappers != f.end())
			{
				std::string names, userIds;
				for (unsigned char slot : cappers->second)
				{
					if (!slot) continue;
					auto found = PlayerUserIds.find(static_cast<int>(slot));
					if (!names.empty()) names += ", ";
					if (found == PlayerUserIds.end()) names += "Player #" + std::to_string(slot);
					else
					{
						names += Player(std::to_string(found->second));
						if (!userIds.empty()) userIds += ";";
						userIds += std::to_string(found->second);
					}
				}
				if (!names.empty()) { f["capper_names"] = names; f["player_name"] = names; }
				if (!userIds.empty()) f["capper_userids"] = userIds;
			}
		}
		if (event.Kind == Category::Objective)
		{
			if (name == "teamplay_point_captured")
			{
				std::string team = teamName(f["team"]);
				event.Summary = team.empty() ? "Control point captured" : team + " captured a control point";
				if (!f["cpname"].empty()) event.Summary += ": " + f["cpname"];
				else if (!f["cp"].empty()) event.Summary += " (point " + f["cp"] + ")";
				if (!f["capper_names"].empty()) event.Summary += " — " + f["capper_names"];
			}
			else if (name == "teamplay_point_startcapture")
			{
				std::string team = teamName(f["capteam"]);
				event.Summary = team.empty() ? "Control point capture started" : team + " began capturing a control point";
				if (!f["cpname"].empty()) event.Summary += ": " + f["cpname"];
				if (!f["capper_names"].empty()) event.Summary += " — " + f["capper_names"];
			}
			else if (name == "teamplay_capture_blocked")
				event.Summary = f["blocker_name"].empty() ? "Control point capture blocked"
					: f["blocker_name"] + " blocked a control point capture" +
					  (f["victim_name"].empty() ? std::string() : " after " + f["victim_name"] + " died");
			else if (name == "teamplay_flag_event" && !f["player_name"].empty())
				event.Summary = f["player_name"] + " - flag event (" + f["eventtype"] + ")";
			else if ((name == "controlpoint_starttouch" || name == "controlpoint_endtouch") && !f["player_name"].empty())
				event.Summary = f["player_name"] + (name == "controlpoint_starttouch" ? " entered a control point" : " left a control point");
			else if (name == "payload_pushed")
				event.Summary = actor().empty() ? "Payload pushed" : actor() + " pushed the payload";
			else if (name.find("escort_") == 0)
				event.Summary = "Payload " + name.substr(7);
			else if (name == "teamplay_overtime_begin") event.Summary = "Overtime began";
			else if (name == "teamplay_overtime_end") event.Summary = "Overtime ended";
			else if (name == "teamplay_sudden_death_begin") event.Summary = "Sudden death began";
			else if (name == "teamplay_sudden_death_end") event.Summary = "Sudden death ended";
			else if (name == "teamplay_setup_finished") event.Summary = "Setup time ended";
			else if (name == "teamplay_waiting_begins") event.Summary = "Waiting period began";
			else if (name == "teamplay_waiting_ends") event.Summary = "Waiting period ended";
			else if (name == "player_escort_score") event.Summary = f["player_name"].empty() ? "Player earned payload escort points" : f["player_name"] + " earned payload escort points";
			else if (name == "pass_score") event.Summary = actor().empty() ? "Pass Time score" : actor() + " scored the ball";
			else if (name == "pass_get") event.Summary = actor().empty() ? "Ball picked up" : actor() + " picked up the ball";
			else if (name == "pass_ball_stolen") event.Summary = actor().empty() ? "Ball stolen" : actor() + " stole the ball";
			else if (name == "pass_ball_blocked") event.Summary = f["blocker_name"].empty() ? "Pass blocked" : f["blocker_name"] + " blocked a pass";
			else if (name == "player_asked_for_ball" || name == "player_askedforball") event.Summary = f["player_name"].empty() ? "Player asked for the ball" : f["player_name"] + " asked for the ball";
			else if (name == "pass_free") event.Summary = f["owner_name"].empty() ? "Ball dropped" : f["owner_name"] + " lost the ball";
			else if (name == "pass_pass_caught") event.Summary = f["catcher_name"].empty() ? "Pass caught" : f["catcher_name"] + " caught a pass" + (f["passer_name"].empty() ? std::string() : " from " + f["passer_name"]);
		}
		else if (event.Kind == Category::Building)
		{
			const std::string who = actor();
			if (name == "object_destroyed")
				event.Summary = who.empty() ? "Building destroyed" : who + " destroyed " +
					(f["owner_name"].empty() ? "a building" : f["owner_name"] + "'s building");
			else if (name == "object_sapped" || name == "player_sapped_object")
				event.Summary = who.empty() ? "Building sapped" : who + " sapped " +
					(name == "player_sapped_object" && !f["owner_name"].empty() ? f["owner_name"] + "'s building" : "a building");
			else if (name == "player_builtobject" || name == "object_built")
				event.Summary = who.empty() ? "Building constructed" : who + " built a building";
			else if (name == "player_upgradedobject" || name == "player_upgraded")
				event.Summary = who.empty() ? "Building upgraded" : who + " upgraded a building";
			else if (name == "player_carryobject") event.Summary = who.empty() ? "Building picked up" : who + " picked up a building";
			else if (name == "player_dropobject") event.Summary = who.empty() ? "Building dropped" : who + " dropped a building";
			else if (name == "object_detonated") event.Summary = who.empty() ? "Building detonated" : who + " detonated a building";
			else if (name == "object_removed") event.Summary = who.empty() ? "Building removed" : who + " removed a building";
			else if (name == "building_healed")
				event.Summary = who.empty() ? "Building repaired" : who + " repaired a building";
			else if (name == "localplayer_builtobject") event.Summary = "Local player built a building";
			else if (name == "building_info_changed") event.Summary = "Building information updated";
			else if (name == "sentry_on_go_active") event.Summary = "Sentry became active";
			if (!f["objecttype"].empty()) event.Summary += " (object type " + f["objecttype"] + ")";
		}
		else if (event.Kind == Category::Round)
		{
			if (name == "teamplay_win_panel")
			{
				std::string team = teamName(f["winning_team"]);
				event.Summary = team.empty() ? "Round results announced" : team + " won the round";
				if (!f["capper_names"].empty()) event.Summary += " — cappers: " + f["capper_names"];
			}
			else if (name == "teamplay_round_win")
				event.Summary = teamName(f["team"]) + " won the round";
			else if (name == "teamplay_round_start") event.Summary = "Round started";
			else if (name == "teamplay_round_stalemate") event.Summary = "Round ended in a stalemate";
			else if (name == "teamplay_game_over") event.Summary = "Game over";
		}
		else if (event.Kind == Category::Combat)
		{
			const std::string who = actor();
			if (name == "player_hurt")
			{
				const std::string victim = f["player_name"].empty() ? Player(f["userid"]) : f["player_name"];
				event.Summary = f["attacker_name"].empty() ? "Damage dealt to " + victim : f["attacker_name"] + " hit " + victim;
				if (!f["damageamount"].empty()) event.Summary += " for " + f["damageamount"] + " damage";
				if (truth("crit")) event.Summary += " (critical)";
				else if (truth("minicrit")) event.Summary += " (mini-crit)";
				if (number("custom") > 0) event.Summary += " (special damage " + f["custom"] + ")";
			}
			else if (name == "player_ignited" || name == "player_ignited_inv")
				event.Summary = f["pyro_name"].empty() ? "Player ignited" : f["pyro_name"] + " ignited " + (f["victim_name"].empty() ? "a player" : f["victim_name"]);
			else if (name == "player_stunned")
				event.Summary = f["stunner_name"].empty() ? "Player stunned" : f["stunner_name"] + " stunned " + (f["victim_name"].empty() ? "a player" : f["victim_name"]);
			else if (name == "player_jarated" || name == "player_jarated_fade")
				event.Summary = f["thrower_name"].empty() ? "Player jarated" : f["thrower_name"] + " jarated " + (f["victim_name"].empty() ? "a player" : f["victim_name"]);
			else if (name == "projectile_direct_hit")
				event.Summary = f["attacker_name"].empty() ? "Projectile direct hit" :
					f["attacker_name"] + " scored a projectile direct hit" +
					(f["victim_name"].empty() ? std::string() : " on " + f["victim_name"]);
			else if (name == "arrow_impact")
				event.Summary = f["shooter_name"].empty() ? "Arrow or bolt impact" :
					f["shooter_name"] + " hit " + (f["attached_entity_name"].empty() ? "a target" : f["attached_entity_name"]) +
					" with a projectile" + (truth("isCrit") ? " (critical)" : "");
			else if (name == "projectile_removed")
			{
				event.Summary = f["attacker_name"].empty() ? "Projectile removed" : f["attacker_name"] + "'s projectile removed";
				if (!f["num_hit"].empty()) event.Summary += " after " + f["num_hit"] + " hit(s)";
				if (!f["num_direct_hit"].empty()) event.Summary += ", " + f["num_direct_hit"] + " direct hit(s)";
			}
			else if (name == "player_directhit_stun")
				event.Summary = f["attacker_name"].empty() ? "Direct-hit stun" :
					f["attacker_name"] + " direct-hit stunned " + (f["victim_name"].empty() ? "a player" : f["victim_name"]);
			else if (name == "object_deflected")
			{
				const long weaponValue = number("weaponid", number("weapon_id", number("deflection_weapon_id", -1)));
				if (weaponValue == 0)
					event.Summary = who.empty() ? "Player pushed" : who + " pushed " +
						(f["owner_name"].empty() ? "a player" : f["owner_name"]);
				else
					event.Summary = who.empty() ? "Projectile deflected" : who + " deflected a projectile" +
						(f["owner_name"].empty() ? std::string() : " owned by " + f["owner_name"]);
			}
			else if (name == "demoman_det_stickies")
				event.Summary = f["player_name"].empty() ? "Demoman detonated stickies" : f["player_name"] + " detonated stickies";
			else if (name == "player_damaged")
				event.Summary = who.empty() ? "Player damaged" : who + " took damage";
			else if (name == "player_destroyed_pipebomb")
				event.Summary = who.empty() ? "Sticky bomb destroyed" : who + " destroyed a sticky bomb";
			else if (name == "player_domination")
				event.Summary = f["dominator_name"].empty() ? "Domination recorded" : f["dominator_name"] + " dominated " + (f["dominated_name"].empty() ? "a player" : f["dominated_name"]);
			else if (name == "player_shield_blocked")
				event.Summary = f["blocker_name"].empty() ? "Razorback blocked a backstab" :
					f["blocker_name"] + "'s Razorback blocked " + (f["attacker_name"].empty() ? "a backstab" : f["attacker_name"] + "'s backstab");
			else if (name == "damage_mitigated") event.Summary = who.empty() ? "Damage mitigated" : who + " mitigated damage";
			else if (name == "damage_prevented") event.Summary = who.empty() ? "Damage prevented" : who + " prevented damage";
			else if (name == "dead_ringer_cheat_death" || name == "deadringer_cheat_death") event.Summary = f["spy_name"].empty() ? "Dead Ringer activated" : f["spy_name"] + " escaped with the Dead Ringer";
			else event.Summary = who.empty() ? name : who + " — " + name;
		}
		else if (event.Kind == Category::Support)
		{
			const std::string who = actor();
			if (name == "player_chargedeployed")
				event.Summary = who.empty() ? "ÜberCharge deployed" : who + " deployed an ÜberCharge";
			else if (name == "player_healed" || name == "crossbow_heal")
				event.Summary = f["healer_name"].empty() ? "Healing event" : f["healer_name"] + " healed " + (f["patient_name"].empty() ? (f["target_name"].empty() ? "a player" : f["target_name"]) : f["patient_name"]);
			else if (name == "player_invulned")
				event.Summary = who.empty() ? "Player made invulnerable" : who + " received invulnerability";
			else if (name == "player_buff")
				event.Summary = f["player_name"].empty() ? "Player received a buff" : f["player_name"] + " received a buff";
			else if (name == "deploy_buff_banner")
				event.Summary = f["buff_owner_name"].empty() ? "Buff banner deployed" : f["buff_owner_name"] + " deployed a buff banner";
			else if (name == "player_extinguished")
				event.Summary = f["healer_name"].empty() ? "Player extinguished" : f["healer_name"] + " extinguished " + (f["victim_name"].empty() ? "a teammate" : f["victim_name"]);
			else if (name == "player_healed_medic")
				event.Summary = f["medic_name"].empty() ? "Medic received healing" : f["medic_name"] + " received healing";
			else if (name == "player_healedbymedic")
				event.Summary = f["medic_name"].empty() ? "Local player healed by a Medic" : f["medic_name"] + " healed the local player";
			else if (name == "player_healedmediccall")
				event.Summary = f["player_name"].empty() ? "Local player healed someone who called for a Medic" : "Local player healed " + f["player_name"] + " after their Medic call";
			else if (name == "local_player_healed" || name == "localplayer_healed")
				event.Summary = "Local player received healing";
			else if (name == "player_called_for_medic" || name == "player_calledformedic")
				event.Summary = who.empty() ? "Player called for a Medic" : who + " called for a Medic";
			else if (name == "player_healed_by_medic")
				event.Summary = f["medic_name"].empty() ? "Local player was healed by a Medic" : "Local player was healed by " + f["medic_name"];
			else if (name == "local_player_charge_ready" || name == "localplayer_chargeready") event.Summary = "Local player ÜberCharge ready";
			else if (name == "local_player_wind_down" || name == "localplayer_winddown") event.Summary = "Local player charge winding down";
			else if (name == "medigun_shield_blocked_damage")
				event.Summary = who.empty() ? "Medigun shield blocked damage" : who + "'s medigun shield blocked damage";
			else if (name == "revive_player_notify") event.Summary = "Player revive beacon created";
			else if (name == "revive_player_stopped") event.Summary = "Player revive stopped";
			else if (name == "revive_player_complete") event.Summary = "Player revived";
			else if (name == "medic_death")
				event.Summary = (who.empty() ? "Medic killed" : who + " died as Medic") +
					((truth("charged") || truth("ubercharge")) ? " with a full ÜberCharge" : std::string());
			else if (name == "player_steal_sandvich" || name == "player_stealsandvich")
				event.Summary = "Sandvich theft" + (f["owner_name"].empty() ? std::string() : " involving " + f["owner_name"]) + (f["target_name"].empty() ? std::string() : " and " + f["target_name"]);
			else event.Summary = who.empty() ? name : who + " — " + name;
			if (!f["amount"].empty()) event.Summary += " (" + f["amount"] + ")";
		}
		else if (event.Kind == Category::Movement)
		{
			const std::string who = movementActor();
			std::string action = name;
			std::replace(action.begin(), action.end(), '_', ' ');
			event.Summary = who.empty() ? action : who + " — " + action;
		}
		else if (event.Kind == Category::Other)
		{
			const std::string who = actor();
			std::string action = name;
			std::replace(action.begin(), action.end(), '_', ' ');
			event.Summary = who.empty() ? action : who + " — " + action;
		}
		else if (event.Kind == Category::Special)
		{
			const std::string who = actor();
			if (name == "player_say" || name == "player_chat")
				event.Summary = (who.empty() ? "Player" : who) + ": " + f["text"];
			else if (name == "player_highfive_success")
				event.Summary = f["player_name"].empty() ? "High-five completed" : f["player_name"] + " high-fived " + (f["partner_name"].empty() ? "another player" : f["partner_name"]);
			else if (name == "player_mvp")
				event.Summary = f["player_name"].empty() ? "Match MVP" : f["player_name"] + " was named MVP";
			else if (name == "player_used_powerup_bottle")
				event.Summary = f["player_name"].empty() ? "Power-up used" : f["player_name"] + " used a power-up bottle";
			else if (name == "achievement_earned")
				event.Summary = (f["player_name"].empty() ? "Player" : f["player_name"]) +
					std::string(" earned achievement #") + (f["achievement_id"].empty() ? "?" : f["achievement_id"]);
			else if (name == "player_highfive_start") event.Summary = f["player_name"].empty() ? "High-five started" : f["player_name"] + " started a high-five";
			else if (name == "player_highfive_cancel") event.Summary = f["player_name"].empty() ? "High-five cancelled" : f["player_name"] + " cancelled a high-five";
			else
			{
				std::string action = name;
				std::replace(action.begin(), action.end(), '_', ' ');
				event.Summary = who.empty() ? action : who + " — " + action;
			}
		}
		if (f.count("userid") && name != "object_destroyed") f["player_name"] = Player(f["userid"]);
		else if (f.count("user_id") && !f["user_id"].empty()) f["player_name"] = Player(f["user_id"]);
		else if (name == "object_destroyed")
		{
			if (!f["attacker_name"].empty()) f["player_name"] = f["attacker_name"];
			else f.erase("player_name");
		}
		else if (!f.count("player_name"))
		{
			if (f.count("blocker_name")) f["player_name"] = f["blocker_name"];
			else if (f.count("capper_names")) f["player_name"] = f["capper_names"];
			else if (f.count("healer_name")) f["player_name"] = f["healer_name"];
			else if (f.count("medic_name")) f["player_name"] = f["medic_name"];
			else if (f.count("user_name")) f["player_name"] = f["user_name"];
			else if (f.count("scorer_name")) f["player_name"] = f["scorer_name"];
			else if (f.count("owner_name")) f["player_name"] = f["owner_name"];
			else if (f.count("dominator_name")) f["player_name"] = f["dominator_name"];
			else if (f.count("mitigator_name")) f["player_name"] = f["mitigator_name"];
			else if (f.count("preventor_name")) f["player_name"] = f["preventor_name"];
			else if (f.count("spy_name")) f["player_name"] = f["spy_name"];
			else if (f.count("buff_owner_name")) f["player_name"] = f["buff_owner_name"];
			else if (f.count("stunner_name")) f["player_name"] = f["stunner_name"];
			else if (f.count("thrower_name")) f["player_name"] = f["thrower_name"];
			else if (f.count("pyro_name")) f["player_name"] = f["pyro_name"];
			else if (f.count("pusher_name")) f["player_name"] = f["pusher_name"];
			else if (f.count("passer_name")) f["player_name"] = f["passer_name"];
			else if (f.count("catcher_name")) f["player_name"] = f["catcher_name"];
			else if (f.count("partner_name")) f["player_name"] = f["partner_name"];
		}
		if (event.Summary.empty())
		{
			event.Summary = name;
			std::replace(event.Summary.begin(), event.Summary.end(), '_', ' ');
		}
		// TF2 can expose an internal localization token in optional event fields.
		for (const std::string &token : {std::string(" | #BLOCKCHAIN"), std::string("#BLOCKCHAIN")})
		{
			std::size_t pos = 0;
			while ((pos = event.Summary.find(token, pos)) != std::string::npos)
				event.Summary.erase(pos, token.size());
		}
		while (event.Summary.find("  ") != std::string::npos)
			event.Summary.erase(event.Summary.find("  "), 1);
		while (!event.Summary.empty() && (event.Summary.front() == ' ' || event.Summary.front() == '|'))
			event.Summary.erase(event.Summary.begin());
		while (!event.Summary.empty() && (event.Summary.back() == ' ' || event.Summary.back() == '|'))
			event.Summary.pop_back();
		// Store only aliases/resolutions in the context layer. Keep the native
		// descriptor fields intact even when a convenience value normalizes one.
		for (const auto &field : f)
		{
			auto native = event.Fields.find(field.first);
			if (native == event.Fields.end() || native->second != field.second)
				event.EnrichedFields.push_back({field.first, field.second, FieldLayer::Context});
		}
		event.Summary = DisplaySummary(event);
		if (tick >= 0)
		{
			if (Result.Events.size() >= 250000)
				throw std::runtime_error("Event index exceeds 250000 entries");
			Result.Events.push_back(std::move(event));
			return &Result.Events.back();
		}
		return nullptr;
	}
	void Packet(Bits b, int tick)
	{
		while (b.Left() >= 6)
		{
			unsigned type = b.U(6);
			switch (type)
			{
			case 0:
				break;
			case 1:
				b.String();
				break;
			case 2:
				b.Skip(32);
				b.String();
				b.Skip(1);
				break;
			case 3:
				b.Skip(64);
				break;
			case 4:
			case 7:
				b.String();
				break;
			case 5:
				for (unsigned i = 0, n = b.U(8); i < n; ++i)
				{
					b.String();
					b.String();
				}
				break;
			case 6:
				b.Skip(40);
				break;
			case 8: {
				b.Skip(98 + (Protocol > 17 ? 128 : 32));
				b.Skip(16);
				uint32_t raw = b.U(32);
				float interval;
				std::memcpy(&interval, &raw, 4);
				if (std::isfinite(interval) && interval > 0 && interval < 1)
					Result.Interval = interval;
				b.Skip(8);
				for (int i = 0; i < 4; ++i)
					b.String();
				if (Protocol > 15)
					b.Skip(1);
				break;
			}
			case 10: {
				unsigned n = b.U(16);
				if (!b.U(1))
					for (unsigned i = 0; i < n; ++i)
					{
						b.Skip(Log2(n) + 1);
						b.String();
						b.String();
					}
				break;
			}
			case 11:
				b.Skip(1);
				break;
			case 12: {
				Table table;
				table.Name = b.String();
				table.Maximum = b.U(16);
				if (!table.Maximum || Tables.size() >= 32)
					throw std::runtime_error("Invalid string table header");
				unsigned n = b.U(Log2(table.Maximum) + 1), length = Protocol > 23 ? b.Var() : b.U(20);
				if (b.U(1))
				{
					b.Skip(12);
					table.FixedBits = int(b.U(4));
				}
				bool compressed = b.U(1) != 0;
				auto part = b.Part(length);
				if (table.Name == "userinfo")
				{
					if (compressed)
					{
						auto bytes = Decompress(part);
						Entries(Bits(bytes), table, n);
					}
					else
						Entries(part, table, n);
				}
				Tables.push_back(table);
				break;
			}
			case 13: {
				unsigned id = b.U(5), n = b.U(1) ? b.U(16) : 1, length = b.U(20);
				auto part = b.Part(length);
				if (id >= Tables.size())
					throw std::runtime_error("String table update has no descriptor");
				if (Tables[id].Name == "userinfo")
					Entries(part, Tables[id], n);
				break;
			}
			case 14: {
				b.String();
				if (b.U(8) == 255)
					b.Skip(16);
				break;
			}
			case 15:
				b.Skip(16);
				b.Skip(b.U(16));
				break;
			case 17: {
				bool reliable = b.U(1) != 0;
				if (!reliable)
					b.Skip(8);
				b.Skip(b.U(reliable ? 8 : 16));
				break;
			}
			case 18:
				b.Skip(11);
				break;
			case 19:
				b.Skip(49);
				break;
			case 20:
				b.Skip(48);
				break;
			case 21: {
				bool axis[3] = {b.U(1) != 0, b.U(1) != 0, b.U(1) != 0};
				for (bool present : axis)
					if (present)
					{
						bool integral = b.U(1) != 0, fraction = b.U(1) != 0;
						if (integral || fraction)
							b.Skip(1 + (integral ? 14 : 0) + (fraction ? 5 : 0));
					}
				b.Skip(9);
				if (b.U(1))
					b.Skip(24);
				b.Skip(1);
				break;
			}
			case 23:
				b.Skip(8);
				b.Skip(b.U(11));
				break;
			case 24:
				b.Skip(20);
				b.Skip(b.U(11));
				break;
			case 25: {
				auto part = b.Part(b.U(11));
				GameEvent(part, tick);
				break;
			}
			case 26: {
				b.Skip(11);
				if (b.U(1))
					b.Skip(32);
				b.Skip(12);
				unsigned n = b.U(20);
				b.Skip(size_t(n) + 1);
				break;
			}
			case 27: {
				b.Skip(8);
				unsigned n = Protocol > 23 ? b.Var() : b.U(17);
				b.Skip(n);
				break;
			}
			case 28:
				b.Skip(Protocol > 22 ? 14 : 13);
				break;
			case 29:
				b.Skip(16);
				b.Skip(size_t(b.U(16)) * 8);
				break;
			case 30: {
				unsigned n = b.U(9);
				auto data = b.Part(b.U(20));
				for (unsigned i = 0; i < n; ++i)
				{
					unsigned id = data.U(9);
					Definition def;
					def.Name = data.String(256);
					// The demo carries the descriptor table for every registered game event.
					// Keep all of them, including types that never fire in this recording.
					auto &eventType = ObservedEventTypes[def.Name];
					eventType.Name = def.Name;
					eventType.Kind = EventCategory(def.Name);
					eventType.DescriptorDemoCount = 1;
					while (unsigned kind = data.U(3))
					{
						auto name = data.String(256);
						if (def.Fields.size() >= 128)
							throw std::runtime_error("Oversized game event definition");
						def.Fields.emplace_back(name, kind);
					}
					Definitions[id] = std::move(def);
				}
				break;
			}
			case 31:
				b.Skip(32);
				b.String();
				break;
			case 32:
				b.Skip(size_t(b.U(32)) * 8);
				break;
			default:
				throw std::runtime_error("Unsupported network message " + std::to_string(type) +
				                         " at demo tick " + std::to_string(tick));
			}
		}
	}
};


} // namespace

Category EventCategory(const std::string &eventName)
{
    return EventCategoryImpl(eventName);
}

const std::string *GetContextField(const Event &event, const std::string &name)
{
    for (const auto &field : event.EnrichedFields)
        if (field.Layer == FieldLayer::Context && field.Name == name)
            return &field.Value;
    return nullptr;
}

const std::string *GetDerivedField(const Event &event, const std::string &name)
{
    for (const auto &field : event.EnrichedFields)
        if (field.Layer == FieldLayer::Derived && field.Name == name)
            return &field.Value;
    return nullptr;
}

const std::string *GetField(const Event &event, const std::string &name)
{
    const auto native = event.Fields.find(name);
    if (native != event.Fields.end()) return &native->second;
    if (const auto *context = GetContextField(event, name)) return context;
    return GetDerivedField(event, name);
}

SearchEventView MakeSearchEventView(const SearchEventRow &row,
    const std::vector<std::string> &strings, const std::vector<SearchFieldRef> &fields)
{
    SearchEventView view;
    if (row.NameId >= strings.size() || row.SummaryId >= strings.size() ||
        row.FirstField > fields.size() || row.FieldCount > fields.size() - row.FirstField)
        return view;
    view.Tick = row.Tick;
    view.Kind = row.Kind;
    view.RecorderDeath = row.RecorderDeath;
    view.Name = strings[row.NameId];
    view.Summary = strings[row.SummaryId];
    view.Strings = &strings;
    view.Fields = &fields;
    view.FirstField = row.FirstField;
    view.FieldCount = row.FieldCount;
    return view;
}

const std::string *GetContextField(const SearchEventView &event, const std::string &name)
{
    if (!event.Strings || !event.Fields) return nullptr;
    const auto end = static_cast<std::size_t>(event.FirstField) + event.FieldCount;
    for (std::size_t i = event.FirstField; i < end; ++i)
    {
        const auto &field = (*event.Fields)[i];
        if (field.Layer == static_cast<std::uint8_t>(FieldLayer::Context) &&
            field.NameId < event.Strings->size() && field.ValueId < event.Strings->size() &&
            (*event.Strings)[field.NameId] == name)
            return &(*event.Strings)[field.ValueId];
    }
    return nullptr;
}

const std::string *GetDerivedField(const SearchEventView &event, const std::string &name)
{
    if (!event.Strings || !event.Fields) return nullptr;
    const auto end = static_cast<std::size_t>(event.FirstField) + event.FieldCount;
    for (std::size_t i = event.FirstField; i < end; ++i)
    {
        const auto &field = (*event.Fields)[i];
        if (field.Layer == static_cast<std::uint8_t>(FieldLayer::Derived) &&
            field.NameId < event.Strings->size() && field.ValueId < event.Strings->size() &&
            (*event.Strings)[field.NameId] == name)
            return &(*event.Strings)[field.ValueId];
    }
    return nullptr;
}

const std::string *GetField(const SearchEventView &event, const std::string &name)
{
    if (!event.Strings || !event.Fields) return nullptr;
    const auto end = static_cast<std::size_t>(event.FirstField) + event.FieldCount;
    for (std::size_t i = event.FirstField; i < end; ++i)
    {
        const auto &field = (*event.Fields)[i];
        if (field.Layer == 0xff && field.NameId < event.Strings->size() &&
            field.ValueId < event.Strings->size() && (*event.Strings)[field.NameId] == name)
            return &(*event.Strings)[field.ValueId];
    }
    if (const auto *context = GetContextField(event, name)) return context;
    return GetDerivedField(event, name);
}

Event MaterializeSearchEvent(const SearchEventView &event)
{
    Event result;
    result.Tick = event.Tick;
    result.Kind = event.Kind;
    result.RecorderDeath = event.RecorderDeath;
    result.Name.assign(event.Name.data(), event.Name.size());
    result.Summary.assign(event.Summary.data(), event.Summary.size());
    if (!event.Strings || !event.Fields) return result;
    const auto end = static_cast<std::size_t>(event.FirstField) + event.FieldCount;
    for (std::size_t i = event.FirstField; i < end; ++i)
    {
        const auto &field = (*event.Fields)[i];
        if (field.NameId >= event.Strings->size() || field.ValueId >= event.Strings->size())
            continue;
        const auto &name = (*event.Strings)[field.NameId];
        const auto &value = (*event.Strings)[field.ValueId];
        if (field.Layer == 0xff)
            result.Fields.emplace(name, value);
        else if (field.Layer <= static_cast<std::uint8_t>(FieldLayer::Derived))
            result.EnrichedFields.push_back({name, value, static_cast<FieldLayer>(field.Layer)});
    }
    return result;
}


namespace
{
int EventInteger(const Event &event, const char *field)
{
    const std::string *value = GetField(event, field);
    if (!value || value->empty()) return 0;
    char *end = nullptr;
    const long parsed = std::strtol(value->c_str(), &end, 10);
    return end == value->c_str() || *end != '\0' || parsed < (std::numeric_limits<int>::min)() ||
        parsed > (std::numeric_limits<int>::max)() ? 0 : static_cast<int>(parsed);
}

int EventIntegerAny(const Event &event, std::initializer_list<const char *> fields)
{
    for (const char *field : fields)
    {
        const int value = EventInteger(event, field);
        if (value > 0) return value;
    }
    return 0;
}

bool HasSamePositiveId(const Event &derived, const char *derivedField,
                       const Event &native, const char *nativeField)
{
    const int left = EventInteger(derived, derivedField);
    const int right = EventInteger(native, nativeField);
    return left > 0 && left == right;
}

bool HasAnyNativeName(const Event &native, std::initializer_list<const char *> names)
{
    for (const char *name : names)
        if (native.Name == name) return true;
    return false;
}

bool HasAnyEventField(const Event &event, std::initializer_list<const char *> fields)
{
    for (const char *field : fields)
        if (GetField(event, field)) return true;
    return false;
}

struct NativeEventNameCandidates
{
    std::array<std::string_view, 4> Names{};
    std::size_t Count = 0;

    void Add(std::string_view name)
    {
        if (name.empty()) return;
        for (std::size_t i = 0; i < Count; ++i)
            if (Names[i] == name) return;
        if (Count < Names.size()) Names[Count++] = name;
    }
};

NativeEventNameCandidates NativeNamesForDerivedEvent(const Event &derived)
{
    NativeEventNameCandidates result;
    const auto add = [&](std::string_view name) { result.Add(name); };

    if (derived.Name == "derived_projectile_deflected")
        add("object_deflected");
    else if (derived.Name == "derived_player_condition_changed")
    {
        switch (EventInteger(derived, "condition_id"))
        {
        case 5: add("player_invulned"); break;
        case 15: add("player_stunned"); break;
        case 22: add("player_ignited"); add("player_ignited_inv"); break;
        case 24: add("player_jarated"); break;
        case 25: add("player_bleeding"); break;
        case 27: add("player_milked"); break;
        case 30: case 48: add("player_marked_for_death"); break;
        case 123: add("player_gassed"); break;
        default: break;
        }
        if (const auto *alias = GetField(derived, "event_alias"))
            add(*alias);
    }
    else if (derived.Name == "derived_medic_uber_drop" ||
             derived.Name == "derived_medic_kritzkrieg_charge_drop" ||
             derived.Name == "derived_medic_quickfix_charge_drop" ||
             derived.Name == "derived_medic_vaccinator_charge_drop" ||
             derived.Name == "derived_medic_full_charge_drop")
        add("medic_death");
    else if (derived.Name == "derived_projectile_direct_hit")
    {
        add("player_hurt");
        add("projectile_direct_hit");
    }
    else if (derived.Name == "derived_player_ignited")
    {
        add("player_ignited");
        add("player_ignited_inv");
    }
    else if (derived.Name == "derived_player_jarated") add("player_jarated");
    else if (derived.Name == "derived_player_bleeding") add("player_bleeding");
    else if (derived.Name == "derived_player_milked") add("player_milked");
    else if (derived.Name == "derived_player_gassed") add("player_gassed");
    else if (derived.Name == "derived_player_marked_for_death" ||
             derived.Name == "derived_player_marked_for_death_silent")
        add("player_marked_for_death");
    else if (derived.Name == "derived_player_stunned") add("player_stunned");
    else if (derived.Name == "derived_player_invulnerability_started" ||
             derived.Name == "derived_medic_invulnerability_started")
        add("player_invulned");
    else if (derived.Name == "derived_medigun_uber_activated") add("player_chargedeployed");
    else if (derived.Name == "derived_medigun_charge_ready") add("player_chargeready");
    else if (derived.Name == "derived_player_team_changed") add("player_team");
    else if (derived.Name == "derived_player_class_changed") add("player_changeclass");
    else if (derived.Name == "derived_player_landed") add("landed");
    else if (derived.Name == "derived_building_created")
    {
        add("object_built");
        add("player_builtobject");
    }
    else if (derived.Name == "derived_building_upgraded")
    {
        add("object_upgraded");
        add("player_upgradedobject");
    }
    else if (derived.Name == "derived_building_removed")
    {
        add("object_destroyed");
        add("object_removed");
    }
    else if (derived.Name == "derived_building_sapped")
    {
        add("object_sapped");
        add("player_sapped_object");
    }
    else if (derived.Name == "derived_building_unsapped") add("object_unsapped");
    else if (derived.Name == "derived_control_point_owner_changed")
    {
        add("controlpoint_update_owner");
        add("teamplay_point_captured");
    }
    else if (derived.Name == "derived_control_point_locked") add("teamplay_point_locked");
    else if (derived.Name == "derived_control_point_unlocked") add("teamplay_point_unlocked");

    return result;
}

bool NativeCorroborates(const Event &derived, const Event &native)
{
    // Entity property transitions can become visible one or two ticks after
    // the corresponding svc_GameEvent. Event names and entity/player identity
    // are the primary join keys; categories are presentation metadata and are
    // not guaranteed to agree between the native and reconstructed streams.
    if (std::abs(derived.Tick - native.Tick) > 2 ||
        derived.Name.compare(0, 8, "derived_") != 0)
        return false;

    if (derived.Name == "derived_projectile_deflected" && native.Name == "object_deflected")
    {
        if (!HasSamePositiveId(derived, "projectile_entindex", native, "object_entindex"))
            return false;
        // The projectile's owner handle can lag the deflection counter by a
        // packet update. Accept either the old-owner pair or the new-owner /
        // deflector pair as corroboration, but do not require both transitions
        // to have arrived in the same network update.
        const int deflector = EventInteger(derived, "owner_userid");
        const int nativeDeflector = EventInteger(native, "userid");
        const int previousOwner = EventInteger(derived, "previous_owner_userid");
        const int nativeOwner = EventInteger(native, "ownerid");
        const bool oldOwnerMatches = previousOwner > 0 && nativeOwner > 0 && previousOwner == nativeOwner;
        const bool newOwnerMatches = deflector > 0 && nativeDeflector > 0 && deflector == nativeDeflector;
        if (previousOwner > 0 && nativeOwner > 0 && deflector > 0 && nativeDeflector > 0 &&
            !oldOwnerMatches && !newOwnerMatches)
            return false;
        // object_deflected with weaponid 0 is a player push, not a projectile reflection.
        return EventInteger(native, "weaponid") != 0;
    }

    if (derived.Name == "derived_player_condition_changed")
    {
        const int condition = EventInteger(derived, "condition_id");
        const char *nativeName = nullptr;
        const char *nativePlayerField = "userid";
        switch (condition)
        {
        case 5: nativeName = "player_invulned"; break;
        case 15: nativeName = "player_stunned"; nativePlayerField = "victim"; break;
        case 22:
            if (HasAnyNativeName(native, {"player_ignited", "player_ignited_inv"}))
                return HasSamePositiveId(derived, "userid", native, "victim_userid");
            break;
        case 24: nativeName = "player_jarated"; nativePlayerField = "victim_userid"; break;
        case 25: nativeName = "player_bleeding"; break;
        case 27: nativeName = "player_milked"; break;
        case 30: case 48: nativeName = "player_marked_for_death"; break;
        case 123: nativeName = "player_gassed"; break;
        default: break;
        }
        const std::string *alias = GetField(derived, "event_alias");
        return ((nativeName && native.Name == nativeName) || (alias && native.Name == *alias)) &&
            HasSamePositiveId(derived, "userid", native, nativePlayerField);
    }

    if (native.Name == "medic_death" &&
        (derived.Name == "derived_medic_uber_drop" ||
         derived.Name == "derived_medic_kritzkrieg_charge_drop" ||
         derived.Name == "derived_medic_quickfix_charge_drop" ||
         derived.Name == "derived_medic_vaccinator_charge_drop" ||
         derived.Name == "derived_medic_full_charge_drop"))
        return HasSamePositiveId(derived, "userid", native, "userid");

    if (derived.Name == "derived_projectile_direct_hit" && native.Name == "player_hurt")
    {
        if (!HasSamePositiveId(derived, "userid", native, "userid")) return false;
        const int derivedDamage = EventInteger(derived, "damageamount");
        const int nativeDamage = EventInteger(native, "damageamount");
        if (derivedDamage > 0 && nativeDamage > 0 && derivedDamage != nativeDamage) return false;
        const int derivedAttacker = EventInteger(derived, "attacker");
        const int nativeAttacker = EventInteger(native, "attacker");
        return derivedAttacker == 0 || nativeAttacker == 0 || derivedAttacker == nativeAttacker;
    }
    if (derived.Name == "derived_projectile_direct_hit" && native.Name == "projectile_direct_hit")
    {
        if (!HasSamePositiveId(derived, "userid", native, "victim_userid")) return false;
        const int derivedAttacker = EventInteger(derived, "attacker");
        const int nativeAttacker = EventInteger(native, "attacker_userid");
        return derivedAttacker == 0 || nativeAttacker == 0 || derivedAttacker == nativeAttacker;
    }

    if (derived.Name == "derived_player_ignited" &&
        HasAnyNativeName(native, {"player_ignited", "player_ignited_inv"}))
        return HasSamePositiveId(derived, "userid", native, "victim_userid");
    if (derived.Name == "derived_player_jarated" && native.Name == "player_jarated")
        return HasSamePositiveId(derived, "userid", native, "victim_userid");
    if (derived.Name == "derived_player_bleeding" && native.Name == "player_bleeding")
        return HasSamePositiveId(derived, "userid", native, "userid");
    if (derived.Name == "derived_player_milked" && native.Name == "player_milked")
        return HasSamePositiveId(derived, "userid", native, "userid");
    if (derived.Name == "derived_player_gassed" && native.Name == "player_gassed")
        return HasSamePositiveId(derived, "userid", native, "userid");
    if ((derived.Name == "derived_player_marked_for_death" ||
         derived.Name == "derived_player_marked_for_death_silent") &&
        native.Name == "player_marked_for_death")
        return HasSamePositiveId(derived, "userid", native, "userid");
    if (derived.Name == "derived_player_stunned" && native.Name == "player_stunned")
        return HasSamePositiveId(derived, "userid", native, "victim");
    if ((derived.Name == "derived_player_invulnerability_started" ||
         derived.Name == "derived_medic_invulnerability_started") && native.Name == "player_invulned")
        return HasSamePositiveId(derived, "userid", native, "userid");
    if (derived.Name == "derived_medigun_uber_activated" && native.Name == "player_chargedeployed")
        return HasSamePositiveId(derived, "userid", native, "userid");
    if (derived.Name == "derived_medigun_charge_ready" && native.Name == "player_chargeready")
        return HasSamePositiveId(derived, "userid", native, "userid");
    if (derived.Name == "derived_player_team_changed" && native.Name == "player_team")
        return HasSamePositiveId(derived, "userid", native, "userid");
    if (derived.Name == "derived_player_class_changed" && native.Name == "player_changeclass")
        return HasSamePositiveId(derived, "userid", native, "userid");
    if (derived.Name == "derived_player_landed" && native.Name == "landed")
        return HasSamePositiveId(derived, "userid", native, "player_userid");

    const int derivedBuilding = EventInteger(derived, "building_entindex");
    const int nativeBuilding = EventIntegerAny(native, {"object_entindex", "index", "entindex"});
    if (derived.Name == "derived_building_created" &&
        (native.Name == "object_built" || native.Name == "player_builtobject"))
        return derivedBuilding > 0 && derivedBuilding == nativeBuilding;
    if (derived.Name == "derived_building_upgraded" &&
        (native.Name == "object_upgraded" || native.Name == "player_upgradedobject"))
        return derivedBuilding > 0 && derivedBuilding == nativeBuilding;
    if (derived.Name == "derived_building_removed" &&
        (native.Name == "object_destroyed" || native.Name == "object_removed"))
        return derivedBuilding > 0 && derivedBuilding == nativeBuilding;
    if (derived.Name == "derived_building_sapped" &&
        (native.Name == "object_sapped" || native.Name == "player_sapped_object"))
        return derivedBuilding > 0 && derivedBuilding == nativeBuilding;
    if (derived.Name == "derived_building_unsapped" && native.Name == "object_unsapped")
        return derivedBuilding > 0 && derivedBuilding == nativeBuilding;

    const int derivedPoint = EventInteger(derived, "control_point_index");
    const int nativePoint = EventIntegerAny(native, {"control_point_index", "index", "cp", "point"});
    const bool hasPointIds = GetField(derived, "control_point_index") &&
        HasAnyEventField(native, {"control_point_index", "index", "cp", "point"});
    if (hasPointIds && derivedPoint == nativePoint)
    {
        if (derived.Name == "derived_control_point_owner_changed" &&
            (native.Name == "controlpoint_update_owner" || native.Name == "teamplay_point_captured"))
            return true;
        if (derived.Name == "derived_control_point_locked" && native.Name == "teamplay_point_locked")
            return true;
        if (derived.Name == "derived_control_point_unlocked" && native.Name == "teamplay_point_unlocked")
            return true;
    }

    return false;
}

void MergeNetworkFields(Event &native, const Event &derived)
{
    for (const EnrichedField &field : derived.EnrichedFields)
    {
        if (!GetField(native, field.Name))
            native.EnrichedFields.push_back(field);
    }
    if (derived.Name == "derived_medic_uber_drop" ||
        derived.Name == "derived_medic_kritzkrieg_charge_drop" ||
        derived.Name == "derived_medic_quickfix_charge_drop" ||
        derived.Name == "derived_medic_vaccinator_charge_drop" ||
        derived.Name == "derived_medic_full_charge_drop")
        native.Summary = derived.Summary;
    if (!GetField(native, "network_reconstructed_event"))
        native.EnrichedFields.push_back({"network_reconstructed_event", derived.Name, FieldLayer::Derived});
    if (!GetField(native, "network_reconstruction_corroborated"))
        native.EnrichedFields.push_back({"network_reconstruction_corroborated", "1", FieldLayer::Derived});
    if (!GetField(native, "native_game_event_observed"))
        native.EnrichedFields.push_back({"native_game_event_observed", "1", FieldLayer::Derived});
}
} // namespace

void ReconcileNetworkDerivedEvents(Index &index)
{
    index.EntityDerivedEventMerged = 0;
    if (index.Events.empty()) return;
    std::vector<bool> matchedNative(index.Events.size(), false);
    std::vector<bool> removeDerived(index.Events.size(), false);
    // Native corroboration only accepts a small, explicit set of event names
    // for each reconstructed event. Index by name and tick so a busy tick with
    // many unrelated native events does not multiply the reconciliation work.
    // string_view keys refer to stable Event::Name storage for this function's
    // duration; the Events vector is not resized until the reconciliation pass ends.
    const bool eventsTickSorted = std::is_sorted(index.Events.begin(), index.Events.end(),
        [](const Event &a, const Event &b) { return a.Tick < b.Tick; });
    std::unordered_map<std::string_view, std::vector<std::size_t>> nativeByName;
    for (std::size_t i = 0; i < index.Events.size(); ++i)
    {
        const Event &event = index.Events[i];
        if (event.Name.compare(0, 8, "derived_") != 0)
            nativeByName[std::string_view(event.Name)].push_back(i);
    }
    // The production input is already tick-sorted. Preserve correctness for
    // direct callers too, whose event vectors may not yet have been ordered.
    if (!eventsTickSorted)
        for (auto &entry : nativeByName)
            std::stable_sort(entry.second.begin(), entry.second.end(), [&](std::size_t a, std::size_t b) {
                return index.Events[a].Tick < index.Events[b].Tick;
            });

    std::uint32_t merged = 0;
    constexpr int tickTolerance = 2;
    std::vector<std::size_t> candidates;

    for (std::size_t derivedIndex = 0; derivedIndex < index.Events.size(); ++derivedIndex)
    {
        const Event &derived = index.Events[derivedIndex];
        if (derived.Name.compare(0, 8, "derived_") != 0) continue;

        const auto nativeNames = NativeNamesForDerivedEvent(derived);
        candidates.clear();
        for (std::size_t nameIndex = 0; nameIndex < nativeNames.Count; ++nameIndex)
        {
            const auto byName = nativeByName.find(nativeNames.Names[nameIndex]);
            if (byName == nativeByName.end()) continue;
            const auto first = std::lower_bound(byName->second.begin(), byName->second.end(),
                derived.Tick - tickTolerance, [&](std::size_t eventIndex, int tick) {
                    return index.Events[eventIndex].Tick < tick;
                });
            const auto last = std::upper_bound(first, byName->second.end(),
                derived.Tick + tickTolerance, [&](int tick, std::size_t eventIndex) {
                    return tick < index.Events[eventIndex].Tick;
                });
            candidates.insert(candidates.end(), first, last);
        }
        // Preserve the former tick-offset then native-event order. The original
        // event position breaks ties between corroborating events at the same tick.
        std::sort(candidates.begin(), candidates.end(), [&](std::size_t a, std::size_t b) {
            const int tickA = index.Events[a].Tick;
            const int tickB = index.Events[b].Tick;
            return tickA != tickB ? tickA < tickB : a < b;
        });

        std::size_t bestNativeIndex = index.Events.size();
        int bestTickDistance = tickTolerance + 1;
        for (const std::size_t nativeIndex : candidates)
        {
            if (matchedNative[nativeIndex]) continue;
            if (!NativeCorroborates(derived, index.Events[nativeIndex])) continue;
            const int tickDistance = std::abs(derived.Tick - index.Events[nativeIndex].Tick);
            if (tickDistance < bestTickDistance)
            {
                bestTickDistance = tickDistance;
                bestNativeIndex = nativeIndex;
            }
        }
        if (bestNativeIndex == index.Events.size()) continue;

        MergeNetworkFields(index.Events[bestNativeIndex], derived);
        matchedNative[bestNativeIndex] = true;
        removeDerived[derivedIndex] = true;
        if (merged != (std::numeric_limits<std::uint32_t>::max)()) ++merged;
    }

    if (merged == 0) return;
    std::vector<Event> reconciled;
    reconciled.reserve(index.Events.size() - merged);
    for (std::size_t i = 0; i < index.Events.size(); ++i)
        if (!removeDerived[i]) reconciled.push_back(std::move(index.Events[i]));
    index.Events = std::move(reconciled);
    index.EntityDerivedEventMerged = merged;
    // Reconciliation only annotates native events and removes matched derived
    // events. Preserve the existing chronological order; sort only if callers
    // supplied an index that was not already ordered.
    if (!eventsTickSorted)
        std::stable_sort(index.Events.begin(), index.Events.end(), [](const Event &a, const Event &b) {
            return a.Tick < b.Tick;
        });
}

namespace
{
std::string LowerAscii(std::string value)
{
    for (char &c : value)
        if ('A' <= c && c <= 'Z') c = char(c - 'A' + 'a');
    return value;
}

bool MatchListValue(const std::string *value, const std::string &wanted)
{
    if (wanted.empty()) return true;
    if (!value) return false;
    const std::string lower = LowerAscii(*value);
    std::size_t begin = 0;
    while (begin <= lower.size())
    {
        const auto end = lower.find(';', begin);
        if (lower.substr(begin, end == std::string::npos ? end : end - begin) == wanted)
            return true;
        if (end == std::string::npos) break;
        begin = end + 1;
    }
    return false;
}

template <typename EventType>
bool ParsePositiveUserId(const EventType &event, const std::string &field, int &userId)
{
    const std::string *value = GetField(event, field);
    if (!value || value->empty()) return false;
    char *end = nullptr;
    const long parsed = std::strtol(value->c_str(), &end, 10);
    if (end == value->c_str() || *end != '\0' || parsed <= 0 ||
        parsed > (std::numeric_limits<int>::max)()) return false;
    userId = static_cast<int>(parsed);
    return true;
}

std::string ClassName(std::uint8_t value)
{
    static const char *const names[] = {
        "", "scout", "sniper", "soldier", "demoman", "medic", "heavy", "pyro", "spy", "engineer"
    };
    return value > 0 && value < sizeof(names) / sizeof(names[0]) ? names[value] : std::string();
}

std::string TeamName(std::uint8_t value)
{
    switch (value)
    {
    case 0: return "unassigned";
    case 1: return "spectator";
    case 2: return "red";
    case 3: return "blue";
    default: return std::string();
    }
}
} // namespace

const PlayerStateSnapshot *FindPlayerStateAt(const std::vector<PlayerStateSnapshot> &states,
                                             int userId, int tick)
{
    const std::pair<int, int> key{userId, tick};
    const auto next = std::upper_bound(states.begin(), states.end(), key,
        [](const std::pair<int, int> &value, const PlayerStateSnapshot &state) {
            return value.first < state.UserId ||
                (value.first == state.UserId && value.second < state.Tick);
        });
    if (next == states.begin()) return nullptr;
    const auto &candidate = *std::prev(next);
    return candidate.UserId == userId ? &candidate : nullptr;
}

template <typename EventType>
bool MatchesRoleStateFiltersImpl(const EventType &event, const Index &index, const char *role,
                                const std::string &classFilter, const std::string &teamFilter)
{
    if (classFilter.empty() && teamFilter.empty()) return true;
    const std::string classField = std::string(role) + "_class";
    const std::string teamField = std::string(role) + "_team";
    const std::string *knownClass = GetField(event, classField);
    const std::string *knownTeam = GetField(event, teamField);
    if (knownClass && !MatchListValue(knownClass, classFilter)) return false;
    if (knownTeam && !MatchListValue(knownTeam, teamFilter)) return false;
    const bool needClass = !classFilter.empty() && !knownClass;
    const bool needTeam = !teamFilter.empty() && !knownTeam;
    if (!needClass && !needTeam) return true;

    std::string idField = role;
    if (std::string(role) == "victim" || std::string(role) == "player")
        idField = "userid";
    if (std::string(role) == "player" && !GetField(event, idField))
        idField = "player_userid";
    int userId = 0;
    if (!ParsePositiveUserId(event, idField, userId)) return false;

    const PlayerStateSnapshot *snapshot = FindPlayerStateAt(index.PlayerStates, userId, event.Tick);
    if (!snapshot) return false;
    if (needClass && ClassName(snapshot->Class) != classFilter) return false;
    if (needTeam && TeamName(snapshot->Team) != teamFilter) return false;
    return true;
}

bool MatchesRoleStateFilters(const Event &event, const Index &index, const char *role,
                             const std::string &classFilter, const std::string &teamFilter)
{
    return MatchesRoleStateFiltersImpl(event, index, role, classFilter, teamFilter);
}
bool MatchesRoleStateFilters(const SearchEventView &event, const Index &index, const char *role,
                             const std::string &classFilter, const std::string &teamFilter)
{
    return MatchesRoleStateFiltersImpl(event, index, role, classFilter, teamFilter);
}

template <typename EventType>
static bool MatchesConditionImpl(const EventType &event, const std::string &condition)
{
	if (condition.empty()) return true;
	if (event.Kind != Category::StatusEffects && event.Name != "derived_player_condition_changed")
		return false;
	auto normalize = [](std::string value) {
			for (char &c : value) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			value.erase(std::remove_if(value.begin(), value.end(), [](unsigned char c) {
				return !std::isalnum(c);
			}), value.end());
			return value;
	};
	std::string expected = normalize(condition);
	// Normalize common names/synonyms that differ from the engine's condition token.
	if (expected == "jarate" || expected == "yellowpaint") expected = "jarat";
	else if (expected == "madmilk") expected = "milk";
	else if (expected == "gaspasser") expected = "gas";
	else if (expected == "afterburn" || expected == "fire") expected = "burn";
	else if (expected == "uber" || expected == "ubercharge" || expected == "ber" ||
	         expected == "bercharge" || expected == "invul" || expected == "invulnerability") expected = "invulner";
	if (expected.empty()) return false;
	auto has = [&](const std::string &value) {
		return normalize(value).find(expected) != std::string::npos;
	};
	for (const char *field : {"condition_label", "condition_name", "event_alias", "condition_id"})
	{
		if (const auto *value = GetField(event, field); value && has(*value)) return true;
	}
	// Native event names remain directly searchable using their familiar status names.
	static const std::pair<const char *, const char *> nativeConditions[] = {
		{"player_ignited", "burn"}, {"player_ignited_inv", "burn"}, {"player_burning_ended", "burn"},
		{"player_burning_pyro", "burn"}, {"player_burning_pyro_ended", "burn"},
		{"gas_doused_player_ignited", "burn"},
		{"player_jarated", "jarat"}, {"player_jarated_fade", "jarat"},
		{"player_milked", "milk"}, {"player_milk_ended", "milk"},
		{"player_gassed", "gas"}, {"player_gas_ended", "gas"},
		{"player_bleeding", "bleed"}, {"player_bleeding_ended", "bleed"},
		{"player_stunned", "stun"}, {"player_stun_ended", "stun"},
		{"player_marked_for_death", "marked"}, {"player_marked_for_death_ended", "marked"},
		{"player_cloaked", "cloak"}, {"player_uncloaked", "cloak"},
		{"player_slowed", "slowed"}, {"player_slow_ended", "slowed"},
		{"player_zoomed", "zoomed"}, {"player_unzoomed", "zoomed"},
		{"player_disguised", "disguised"}, {"player_undisguised", "disguised"},
		{"player_overhealed", "overhealed"}, {"player_overheal_ended", "overhealed"},
		{"player_defense_buffed", "defense buff"}, {"player_defense_buff_ended", "defense buff"},
		{"player_mega_healed", "quick-fix"}, {"player_mega_heal_ended", "quick-fix"},
		{"player_sapped", "sapped"}, {"player_sap_ended", "sapped"},
		{"player_resistance_gained", "resistance"}, {"player_resistance_lost", "resistance"},
		{"player_invulnerability_started", "invulner"}, {"player_invulnerability_ended", "invulner"}
	};
	for (const auto &item : nativeConditions)
		if (event.Name == item.first && normalize(item.second).find(expected) != std::string::npos)
			return true;
	return false;
}

bool MatchesCondition(const Event &event, const std::string &condition)
{
    return MatchesConditionImpl(event, condition);
}
bool MatchesCondition(const SearchEventView &event, const std::string &condition)
{
    return MatchesConditionImpl(event, condition);
}

template <typename EventType>
static bool MatchesDeathTypeImpl(const EventType &event, const std::string &deathType)
{
	if (deathType.empty()) return true;
	if (event.Name != "player_death") return false;
	const auto *cause = GetField(event, "death_cause");
	if (!cause) return false;
	std::string expected = deathType;
	std::string actual = *cause;
	for (char &c : expected) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	for (char &c : actual) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return actual == expected;
}

bool MatchesDeathType(const Event &event, const std::string &deathType)
{
    return MatchesDeathTypeImpl(event, deathType);
}
bool MatchesDeathType(const SearchEventView &event, const std::string &deathType)
{
    return MatchesDeathTypeImpl(event, deathType);
}

template <typename EventType>
static bool MatchesDeathCriticalImpl(const EventType &event, const std::string &criticalType)
{
	if (criticalType.empty()) return true;
	if (event.Name != "player_death") return false;
	const auto *value = GetField(event, "death_crit_type");
	return value && *value == criticalType;
}

bool MatchesDeathCritical(const Event &event, const std::string &criticalType)
{
    return MatchesDeathCriticalImpl(event, criticalType);
}
bool MatchesDeathCritical(const SearchEventView &event, const std::string &criticalType)
{
    return MatchesDeathCriticalImpl(event, criticalType);
}

template <typename EventType>
static bool MatchesSpecialKillImpl(const EventType &event, const std::string &specialKill)
{
    if (specialKill.empty()) return true;
    if (event.Name != "player_death") return false;
    const auto *value = GetDerivedField(event, "special_kill");
    if (!value || value->empty()) return false;
    std::string expected = specialKill;
    std::string actual = *value;
    auto lower = [](std::string &text) {
        for (char &c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    };
    lower(expected);
    lower(actual);
    if (expected == "*") return true;
    if (expected == "taunt") return actual.compare(0, 6, "taunt_") == 0;
    if (expected == "headshot") return actual == "headshot" || actual == "headshot_decapitation";
    if (expected == "decapitation")
        return actual == "decapitation" || actual == "merasmus_decapitation" ||
            actual == "decapitation_boss";
    if (expected == "shield_charge") return actual == "charge_impact";
    if (expected == "deflection_kill") return actual == "deflection_kill";
    if (expected == "other")
    {
        const bool common = actual == "headshot" || actual == "headshot_decapitation" ||
            actual == "backstab" || actual == "decapitation" ||
            actual == "merasmus_decapitation" || actual == "decapitation_boss" ||
            actual.compare(0, 6, "taunt_") == 0 || actual == "telefrag" ||
            actual == "charge_impact" || actual == "deflection_kill";
        return !common;
    }
    return actual == expected;
}

bool MatchesSpecialKill(const Event &event, const std::string &specialKill)
{
    return MatchesSpecialKillImpl(event, specialKill);
}
bool MatchesSpecialKill(const SearchEventView &event, const std::string &specialKill)
{
    return MatchesSpecialKillImpl(event, specialKill);
}

template <typename EventType>
static bool MatchesMedigunTypeImpl(const EventType &event, const std::string &medigunType)
{
    if (medigunType.empty()) return true;
    std::string actual;
    if (const auto *value = GetField(event, "medigun_type")) actual = *value;
    for (char &c : actual) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::string expected = medigunType;
    for (char &c : expected) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (expected == "unknown")
        return actual.empty() || actual == "unknown" || actual == "unknown medigun";
    return actual == expected;
}

bool MatchesMedigunType(const Event &event, const std::string &medigunType)
{
    return MatchesMedigunTypeImpl(event, medigunType);
}
bool MatchesMedigunType(const SearchEventView &event, const std::string &medigunType)
{
    return MatchesMedigunTypeImpl(event, medigunType);
}

template <typename EventType>
static bool MatchesMomentImpl(const EventType &event, const std::string &moment)
{
    if (moment.empty()) return true;
    auto flag = [&](const char *name) {
        const auto *value = GetField(event, name);
        if (!value) return false;
        std::string normalized = *value;
        for (char &c : normalized) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return normalized == "1" || normalized == "true" || normalized == "yes" || normalized == "on";
    };
    auto integer = [&](const char *name, long &result) {
        const auto *value = GetField(event, name);
        if (!value || value->empty()) return false;
        char *end = nullptr;
        const long parsed = std::strtol(value->c_str(), &end, 10);
        if (end == value->c_str() || *end != '\0') return false;
        result = parsed;
        return true;
    };
    if (moment == "airshot") return flag("airshot") || flag("moment_airshot");
    if (moment == "uber_drop" || moment == "medigun_charge_drop")
    {
        if (moment == "medigun_charge_drop" &&
            (flag("medigun_charge_drop") || flag("moment_medigun_charge_drop")))
            return true;
        if (event.Name == "medic_death")
        {
            if (moment == "uber_drop")
            {
                // If network reconstruction identified the item, trust its
                // classification instead of the generic native charged flag.
                if (const auto *type = GetField(event, "medigun_type"))
                    return *type == "Medigun" &&
                        (flag("uber_drop") || flag("moment_uber_drop"));
            }
            if (const auto *charged = GetField(event, "charged"))
            {
                std::string value = *charged;
                for (char &c : value) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                const bool isCharged = value == "1" || value == "true" || value == "yes" || value == "on";
                const bool isNotCharged = value == "0" || value == "false" || value == "no" || value == "off";
                if (isCharged) return true;
                if (isNotCharged) return false;
            }
        }
        if (moment == "uber_drop")
            return flag("uber_drop") || flag("moment_uber_drop");
        return flag("medigun_charge_drop") || flag("moment_medigun_charge_drop");
    }
    if (moment == "direct_hit") return flag("direct_hit") || flag("moment_direct_hit");
    if (moment == "deflection")
    {
        if (event.Name == "object_deflected")
        {
            long weaponId = 0;
            if (integer("weaponid", weaponId)) return weaponId != 0;
        }
        return flag("deflection") || flag("moment_deflection") || flag("projectile_reflect");
    }
    if (moment == "shield_charge") return flag("shield_charge_impact") || flag("moment_shield_charge");
    return false;
}

bool MatchesMoment(const Event &event, const std::string &moment)
{
    return MatchesMomentImpl(event, moment);
}
bool MatchesMoment(const SearchEventView &event, const std::string &moment)
{
    return MatchesMomentImpl(event, moment);
}

TextMatcher::TextMatcher(const std::string &lowerNeedle)
    : m_Needle(lowerNeedle)
{
    for (char &c : m_Needle)
        if ('A' <= c && c <= 'Z') c = char(c - 'A' + 'a');

    m_Prefix.assign(m_Needle.size(), 0);
    for (std::size_t i = 1, matched = 0; i < m_Needle.size(); ++i)
    {
        while (matched && m_Needle[i] != m_Needle[matched])
            matched = m_Prefix[matched - 1];
        if (m_Needle[i] == m_Needle[matched])
            ++matched;
        m_Prefix[i] = matched;
    }
}

bool TextMatcher::Matches(const Event &event) const
{
    if (m_Needle.empty()) return true;
    std::size_t matched = 0;
    bool havePart = false;
    auto consume = [&](unsigned char value) {
        if ('A' <= value && value <= 'Z')
            value = static_cast<unsigned char>(value - 'A' + 'a');
        const char c = static_cast<char>(value);
        while (matched && c != m_Needle[matched]) matched = m_Prefix[matched - 1];
        if (c == m_Needle[matched]) ++matched;
        return matched == m_Needle.size();
    };
    auto consumePart = [&](std::string_view part) {
        if (havePart && consume(' ')) return true;
        havePart = true;
        for (unsigned char c : part) if (consume(c)) return true;
        return false;
    };
    if (consumePart(event.Name) || consumePart(event.Summary)) return true;
    for (const auto &field : event.Fields)
        if (consumePart(field.first) || consumePart(field.second)) return true;
    for (const auto &field : event.EnrichedFields)
        if (consumePart(field.Name) || consumePart(field.Value)) return true;
    return false;
}

bool TextMatcher::Matches(const SearchEventView &event) const
{
    if (m_Needle.empty()) return true;
    if (!event.Strings || !event.Fields) return false;
    std::size_t matched = 0;
    bool havePart = false;
    auto consume = [&](unsigned char value) {
        if ('A' <= value && value <= 'Z')
            value = static_cast<unsigned char>(value - 'A' + 'a');
        const char c = static_cast<char>(value);
        while (matched && c != m_Needle[matched]) matched = m_Prefix[matched - 1];
        if (c == m_Needle[matched]) ++matched;
        return matched == m_Needle.size();
    };
    auto consumePart = [&](std::string_view part) {
        if (havePart && consume(' ')) return true;
        havePart = true;
        for (unsigned char c : part) if (consume(c)) return true;
        return false;
    };
    if (consumePart(event.Name) || consumePart(event.Summary)) return true;
    const auto end = static_cast<std::size_t>(event.FirstField) + event.FieldCount;
    for (std::size_t i = event.FirstField; i < end; ++i)
    {
        const auto &field = (*event.Fields)[i];
        if (field.NameId >= event.Strings->size() || field.ValueId >= event.Strings->size())
            continue;
        if (consumePart((*event.Strings)[field.NameId]) ||
            consumePart((*event.Strings)[field.ValueId]))
            return true;
    }
    return false;
}

bool IsPlayerNameField(const std::string &field)
{
	static const std::unordered_set<std::string_view> fields = {
		"player_name", "attacker_name", "victim_name", "assister_name", "owner_name",
		"builder_name", "healer_name", "medic_name", "patient_name", "user_name",
		"stunner_name", "thrower_name", "pyro_name", "pusher_name", "pushed_name",
		"dominator_name", "dominated_name", "scorer_name", "passer_name", "catcher_name",
		"blocker_name", "buff_owner_name", "mitigator_name", "preventor_name", "spy_name",
		"deflector_name", "projectile_owner_name", "shooter_name", "partner_name", "capper_names",
		"name", "oldname", "newname"
	};
	return fields.find(field) != fields.end();
}

bool IsPlayerNameValue(const std::string &value)
{
	if (value.empty() || IsPlaceholderActorName(value)) return false;
	std::string lowered = value;
	std::transform(lowered.begin(), lowered.end(), lowered.begin(), [](unsigned char c) {
		return static_cast<char>(std::tolower(c));
	});
	return lowered.find(" killed ") == std::string::npos &&
	       lowered.find(" committed suicide") == std::string::npos &&
	       lowered.find(" died") == std::string::npos;
}

bool IsPlaceholderActorName(const std::string &source)
{
	std::string value = source;
	auto trim = [](std::string &text) {
		while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.erase(text.begin());
		while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.pop_back();
	};
	trim(value);
	for (char &c : value)
		if ('A' <= c && c <= 'Z') c = char(c - 'A' + 'a');
	if (value.empty() || value == "?" || value == "unknown" || value == "unknown player" ||
	    value.find("#blockchain") != std::string::npos)
		return true;

	// Player #N and User #N are parser fallbacks, not actual player names.
	for (const char *prefix : {"player", "user"})
	{
		const std::size_t length = std::strlen(prefix);
		if (value.compare(0, length, prefix) != 0)
			continue;
		std::string suffix = value.substr(length);
		trim(suffix);
		if (suffix == "?" || suffix == "#?" || suffix.empty())
			return true;
		if (!suffix.empty() && suffix.front() == '#')
		{
			suffix.erase(suffix.begin());
			if (suffix.empty()) return true;
			bool digits = true;
			for (unsigned char c : suffix)
				if (!std::isdigit(c)) { digits = false; break; }
			if (digits) return true;
		}
	}
	return false;
}

template <typename EventType>
static std::string DisplaySummaryImpl(const EventType &event)
{
	// HLAE's ImGui fonts are built with the default Basic Latin + Latin
	// Supplement range (U+0020..U+00FF). The em dash (U+2014) is therefore
	// rendered as the font fallback glyph, which appears as '?' in the UI.
	// Normalize old cached summaries as well as newly generated ones.
	auto replaceAll = [](std::string &text, const std::string &from, const std::string &to) {
		std::size_t position = 0;
		while ((position = text.find(from, position)) != std::string::npos)
		{
			text.replace(position, from.size(), to);
			position += to.size();
		}
	};

	static const char *const movementNames[] = {
		"rocket_jump", "rocket_jump_landed", "sticky_jump", "sticky_jump_landed",
		"air_dash", "landed", "rocketpack_launch", "rocketpack_landed",
		"parachute_deploy", "parachute_holster", "player_teleported", "player_rocketpack_pushed"
	};
	std::string eventType(event.Name.data(), event.Name.size());
	static constexpr char kDerivedPrefix[] = "derived_";
	if (eventType.compare(0, sizeof(kDerivedPrefix) - 1, kDerivedPrefix) == 0)
		eventType.erase(0, sizeof(kDerivedPrefix) - 1);
	bool movement = event.Kind == Category::Movement;
	for (const char *name : movementNames)
		if (eventType == name) { movement = true; break; }
	if (eventType == "player_condition_changed" && event.Summary.empty())
	{
		const auto *player = GetField(event, "player_name");
		const auto *condition = GetField(event, "condition_label");
		const auto *state = GetField(event, "condition_state");
		const auto *conditionId = GetField(event, "condition_id");
		const std::string actor = player && !player->empty() ? *player : "Player";
		const std::string label = condition && !condition->empty() ? *condition :
			(conditionId && !conditionId->empty() ? "condition " + *conditionId : "a status effect");
		const bool active = state && *state == "active";
		return actor + (active ? " - affected by " : " - no longer affected by ") + label;
	}
	if (eventType == "medic_death")
	{
		const auto *player = GetField(event, "victim_name");
		if (!player || player->empty()) player = GetField(event, "player_name");
		if (!player || player->empty()) player = GetField(event, "medic_name");
		std::string summary = (player && !player->empty() ? *player : "Medic") + std::string(" died as Medic");
		const auto *attacker = GetField(event, "attacker_name");
		const auto *weapon = GetField(event, "weapon");
		if (attacker && !attacker->empty())
		{
			summary += " - killed by " + *attacker;
			if (weapon && !weapon->empty()) summary += " (" + *weapon + ")";
		}
		const auto *medigunType = GetField(event, "medigun_type");
		if (medigunType && *medigunType == "Medigun")
			summary += " - dropped full UberCharge";
		else if (medigunType && *medigunType == "Kritzkrieg")
			summary += " - dropped full Kritzkrieg charge";
		else if (medigunType && *medigunType == "Quick-Fix")
			summary += " - dropped full Quick-Fix charge";
		else if (medigunType && *medigunType == "Vaccinator")
		{
			const auto *segments = GetField(event, "vaccinator_charge_segments_ready");
			summary += " - died with Vaccinator charge";
			if (segments && !segments->empty()) summary += " (" + *segments + " segments ready)";
		}
		else
		{
			const auto *charged = GetField(event, "charged");
			const auto *fullCharge = GetField(event, "medic_had_full_charge");
			const bool chargedAtDeath = charged && (*charged == "1" || *charged == "true");
			const bool reconstructedFullCharge = fullCharge && *fullCharge == "1";
			const auto *chargeDrop = GetField(event, "medigun_charge_drop");
			const bool reconstructedChargeDrop = chargeDrop && *chargeDrop == "1";
			if (chargedAtDeath || reconstructedFullCharge || reconstructedChargeDrop)
				summary += " - died with a full charge (Medigun type unknown)";
		}
		return summary;
	}
	if (eventType == "environmental_death")
	{
		const auto *victim = GetField(event, "victim_name");
		if (!victim || victim->empty()) victim = GetField(event, "player_name");
		return victim && !victim->empty() ? *victim + " died from environmental damage" : "Environmental death";
	}
	if (!movement)
	{
		std::string summary(event.Summary.data(), event.Summary.size());
		replaceAll(summary, "\xE2\x80\x94", "-"); // U+2014 EM DASH
		replaceAll(summary, "\xE2\x80\x93", "-"); // U+2013 EN DASH
		return summary;
	}

	// Rebuild the description from structured fields. Never reuse a stale
	// summary string for movement events: old .didx files can contain unknown
	// actor placeholders in arbitrary positions in that string.
	std::string action = eventType;
	std::replace(action.begin(), action.end(), '_', ' ');
	std::string actor;
	const char *const actorFields[] = {
		"player_name", "pusher_name", "thrower_name", "pyro_name", "attacker_name"
	};
	for (const char *field : actorFields)
	{
		const auto *value = GetField(event, field);
		if (!value || IsPlaceholderActorName(*value))
			continue;
		actor = *value;
		break;
	}
	return actor.empty() ? action : actor + " - " + action;
}

std::string DisplaySummary(const Event &event)
{
    return DisplaySummaryImpl(event);
}

std::string DisplaySummary(const SearchEventView &event)
{
    return DisplaySummaryImpl(event);
}

bool SameMap(const std::string &left, const std::string &right)
{
	auto normalized = [](std::string value) {
		for (auto &c : value)
		{
			if (c == '\\')
				c = '/';
			if (c >= 'A' && c <= 'Z')
				c = char(c - 'A' + 'a');
		}
		auto maps = value.rfind("/maps/");
		if (maps != std::string::npos)
			value.erase(0, maps + 6);
		else if (value.compare(0, 5, "maps/") == 0)
			value.erase(0, 5);
		if (value.size() >= 4 && value.compare(value.size() - 4, 4, ".bsp") == 0)
			value.resize(value.size() - 4);
		return value;
	};
	auto a = normalized(left), b = normalized(right);
	if (a.empty() || b.empty())
		return false;
	if (a == b)
		return true;
	if (a.find('/') != std::string::npos && b.find('/') != std::string::npos)
		return false;
	return a.substr(a.find_last_of('/') + 1) == b.substr(b.find_last_of('/') + 1);
}
std::uint64_t IndexOptions::Fingerprint() const
{
	std::uint64_t hash = 14695981039346656037ull;
	auto add = [&](unsigned char value) { hash ^= value; hash *= 1099511628211ull; };
	for (bool enabled : Categories) add(enabled ? 1 : 0);
	add(IncludeRoutineDamage ? 1 : 0);
	add(IncludeRoutineHealing ? 1 : 0);
	add(IncludeFrequentEvents ? 1 : 0);
	add(EnableNetworkReconstruction ? 1 : 0);
	add(CollectPropertyCoverageDiagnostics ? 1 : 0);
	// Taxonomy v4 restores a distinct Deaths category and separates source, kill-method,
	// and critical facets. This affects native-only and network-enabled profiles.
	add(4);
	// Network reconstruction v5 removes persisted airborne/landing transition events,
	// keeps airborne state snapshots for airshot reconstruction, and compacts condition events.
	if (EnableNetworkReconstruction) add(5);
	return hash;
}

Index Read(const std::filesystem::path &file, const std::atomic_bool &cancel, std::atomic<float> &progress,
	   const IndexOptions &options)
{
	const auto readProcessingStart = std::chrono::steady_clock::now();
	Reader reader;
	reader.Options = options;
	reader.Result.OptionsFingerprint = options.Fingerprint();
	reader.Result.File = file;
	try
	{
		const auto stamp = std::filesystem::last_write_time(file);
		const auto size = std::filesystem::file_size(file);
		std::ifstream stream(file, std::ios::binary);
		auto readExact = [&](unsigned char *destination, size_t count) {
			if (count && !stream.read(reinterpret_cast<char *>(destination), static_cast<std::streamsize>(count)))
				throw std::runtime_error("Truncated demo file");
		};
		auto readByte = [&]() {
			unsigned char value;
			readExact(&value, 1);
			return value;
		};
		auto readU32 = [&]() {
			std::array<unsigned char, 4> value;
			readExact(value.data(), value.size());
			return LE(value.data());
		};
		auto bytes = [&](size_t count) {
			if (count > 16 * 1024 * 1024)
				throw std::runtime_error("Oversized demo packet");
			std::vector<unsigned char> out(count);
			if (!out.empty()) readExact(out.data(), out.size());
			return out;
		};
		auto header = bytes(1072);
		if (std::memcmp(header.data(), "HL2DEMO\0", 8) || LE(header.data() + 8) != 3)
			throw std::runtime_error("Expected a Source demo protocol 3 file (TF2/TF2C)");
		reader.Protocol = LE(header.data() + 12);
		if (reader.Protocol < 15 || reader.Protocol > 24)
			throw std::runtime_error("Unsupported demo network protocol");
		auto stringAt = [&](size_t pos) {
			std::string s(reinterpret_cast<char *>(header.data() + pos), 260);
			s.resize(s.find('\0') == std::string::npos ? s.size() : s.find('\0'));
			return s;
		};
		reader.Result.Map = stringAt(536);
		reader.Result.Recorder = stringAt(276);
		reader.Result.TotalTicks = int(LE(header.data() + 1060));
		if (reader.Result.TotalTicks < 0)
			throw std::runtime_error("Invalid demo tick count");
		bool combinedParserSucceeded = false;
		if (options.EnableNetworkReconstruction)
		{
			combinedParserSucceeded = EnrichEntityState(
				file, reader.Result, cancel, progress, options.CollectPropertyCoverageDiagnostics, &reader);
			if (!combinedParserSucceeded)
			{
				// Keep the existing native parser as a compatibility fallback when
				// the combined network parser rejects a recording.
				const std::string entityError = reader.Result.EntityStateError;
				reader = Reader{};
				reader.Options = options;
				reader.Protocol = LE(header.data() + 12);
				reader.Result.OptionsFingerprint = options.Fingerprint();
				reader.Result.File = file;
				reader.Result.Map = stringAt(536);
				reader.Result.Recorder = stringAt(276);
				reader.Result.TotalTicks = int(LE(header.data() + 1060));
				reader.Result.EntityStateError = entityError;
			}
		}
		const auto nativeParseStart = std::chrono::steady_clock::now();
		if (!combinedParserSucceeded)
		{
			const double nativeProgressScale = options.EnableNetworkReconstruction ? 0.5 : 0.98;
			bool stopped = false;
			while (!stopped)
			{
				if (cancel.load())
					throw std::runtime_error("Indexing cancelled");
				unsigned type = readByte();
				if (type == 7)
				{
					stopped = true;
					break;
				}
				int tick = static_cast<int>(readU32());
				switch (type)
				{
				case 1:
				case 2: {
					std::array<unsigned char, 84> ignoredHeader;
					readExact(ignoredHeader.data(), ignoredHeader.size());
					auto packet = bytes(readU32());
					reader.Packet(Bits(packet), tick);
					break;
				}
				case 3:
					break;
				case 5:
					(void)readU32();
					[[fallthrough]];
				case 4:
				case 6:
				case 8: {
					auto payload = bytes(readU32());
					if (type == 8)
						reader.Snapshot(Bits(payload));
					break;
				}
				case 7:
					stopped = true;
					break;
				default:
					throw std::runtime_error("Unsupported demo packet " + std::to_string(type));
				}
				progress.store(size ? float(nativeProgressScale * double(stream.tellg()) / double(size)) : 0);
			}
			reader.FinishNativeEvents();
			reader.Result.NativeParseMilliseconds = static_cast<std::uint64_t>(
				std::chrono::duration_cast<std::chrono::milliseconds>(
					std::chrono::steady_clock::now() - nativeParseStart).count());
		}
		if (options.EnableNetworkReconstruction && !combinedParserSucceeded)
		{
			// Preserve the original two-pass compatibility path when collecting
			// native events through the entity parser failed. The manual reader
			// above has already restored native events; retry entity reconstruction
			// without the native sink so the old behavior is retained.
			reader.Result.EntityStateError.clear();
			progress.store(0.5f);
			EnrichEntityState(file, reader.Result, cancel, progress,
				options.CollectPropertyCoverageDiagnostics, nullptr);
		}
		// Both the unified parser and the native-only fallback have completed
		// their file traversal; subsequent work is index finalization and cache I/O.
		progress.store(0.98f);
		if (std::filesystem::last_write_time(file) != stamp || std::filesystem::file_size(file) != size)
			throw std::runtime_error("Demo file changed while indexing");

		if (options.EnableNetworkReconstruction)
		{
			// Native events and network-derived state are now extracted in the same
			// parser traversal. Keep native observations authoritative when merging.
			ReconcileNetworkDerivedEvents(reader.Result);
			EnrichNetworkEventContext(reader.Result);
		}
		else
			reader.Result.EntityStateError = NetworkReconstructionDisabledMessage;
		if (std::filesystem::last_write_time(file) != stamp || std::filesystem::file_size(file) != size)
			throw std::runtime_error("Demo file changed while decoding entity state");
		// Reconstruct player class/team from the full event and network-state streams first, then retain
		// only categories selected for this cache profile.
		auto &events = reader.Result.Events;
		events.erase(std::remove_if(events.begin(), events.end(), [&](const Event &event) {
			const auto category = static_cast<std::size_t>(event.Kind);
			return category >= CategoryCount || !options.Categories[category];
		}), events.end());
		struct RetainedEventInfo
		{
			std::uint32_t Count = 0;
			Category Kind = Category::Other;
		};
		std::map<std::string, RetainedEventInfo> retainedEventCounts;
		std::set<std::string> conditionValues;
		std::set<std::string> playerNames;
		std::set<std::string> weaponValues;
		static const std::unordered_map<std::string_view, std::string_view> nativeConditionLabels = {
			{"player_ignited", "Afterburn"}, {"player_ignited_inv", "Afterburn"}, {"player_burning_ended", "Afterburn"},
			{"player_burning_pyro", "Afterburn"}, {"player_burning_pyro_ended", "Afterburn"},
			{"gas_doused_player_ignited", "Afterburn"},
			{"player_jarated", "Jarate"}, {"player_jarated_fade", "Jarate"},
			{"player_milked", "Mad Milk"}, {"player_milk_ended", "Mad Milk"},
			{"player_gassed", "Gas Passer"}, {"player_gas_ended", "Gas Passer"},
			{"player_bleeding", "Bleeding"}, {"player_bleeding_ended", "Bleeding"},
			{"player_stunned", "Stun"}, {"player_stun_ended", "Stun"},
			{"player_marked_for_death", "Marked for death"}, {"player_marked_for_death_ended", "Marked for death"},
			{"player_cloaked", "Cloak"}, {"player_uncloaked", "Cloak"},
			{"player_invulnerability_started", "Invulnerability / ÜberCharge"},
			{"player_invulnerability_ended", "Invulnerability / ÜberCharge"},
			{"player_slowed", "Slowed"}, {"player_slow_ended", "Slowed"},
			{"player_zoomed", "Scoped / zoomed"}, {"player_unzoomed", "Scoped / zoomed"},
			{"player_disguised", "Disguised"}, {"player_undisguised", "Disguised"},
			{"player_overhealed", "Overhealed"}, {"player_overheal_ended", "Overhealed"},
			{"player_defense_buffed", "Defense buff"}, {"player_defense_buff_ended", "Defense buff"},
			{"player_mega_healed", "Quick-Fix megaheal"}, {"player_mega_heal_ended", "Quick-Fix megaheal"},
			{"player_sapped", "Sapped"}, {"player_sap_ended", "Sapped"},
			{"player_resistance_gained", "Damage resistance"}, {"player_resistance_lost", "Damage resistance"}
		};
		auto addPlayerSuggestion = [&](const std::string &value) {
			if (IsPlayerNameValue(value)) playerNames.insert(value);
		};
		for (const auto &event : events)
		{
			auto &retained = retainedEventCounts[event.Name];
			if (retained.Count == 0) retained.Kind = event.Kind;
			if (retained.Count < UINT32_MAX) ++retained.Count;
			if (const auto *condition = GetField(event, "condition_label"); condition && !condition->empty())
				conditionValues.insert(*condition);
			const auto nativeCondition = nativeConditionLabels.find(event.Name);
			if (nativeCondition != nativeConditionLabels.end())
				conditionValues.insert(std::string(nativeCondition->second));

			// Collect suggestions in the same retained-event traversal used for
			// counts and condition names instead of walking every field again in a
			// separate full pass.
			auto collect = [&](const std::string &key, const std::string &value) {
				if (IsPlayerNameField(key) && key != "capper_names" &&
				    !(key == "player_name" && GetField(event, "capper_names")))
					addPlayerSuggestion(value);
				else if (key == "capper_names")
				{
					std::size_t begin = 0;
					while (begin < value.size())
					{
						const auto end = value.find(", ", begin);
						addPlayerSuggestion(value.substr(begin, end == std::string::npos ? end : end - begin));
						if (end == std::string::npos) break;
						begin = end + 2;
					}
				}
				if (key == "weapon" || key == "weapon_name")
					weaponValues.insert(value);
				else if (key == "weapon_def_index" || key == "projectile_weapon_id" ||
				         key == "deflection_weapon_id" || key == "weaponid" || key == "itemdefindex")
				{
					if (value != "0") weaponValues.insert("#" + value);
				}
			};
			for (const auto &field : event.Fields) collect(field.first, field.second);
			for (const auto &field : event.EnrichedFields)
				if (field.Layer == FieldLayer::Context) collect(field.Name, field.Value);
		}
		reader.Result.ConditionValues.assign(conditionValues.begin(), conditionValues.end());
		std::set<std::string> cataloguedEventTypes;
		for (auto &observed : reader.ObservedEventTypes)
		{
			auto retained = retainedEventCounts.find(observed.first);
			observed.second.Count = retained == retainedEventCounts.end() ? 0 : retained->second.Count;
			cataloguedEventTypes.insert(observed.first);
			reader.Result.EventTypes.push_back(std::move(observed.second));
		}
		// Entity-derived event names have no svc_GameEventList descriptor. Add
		// them to the same browser/search catalog without pretending they are native.
		for (const auto &retained : retainedEventCounts)
		{
			if (cataloguedEventTypes.count(retained.first)) continue;
			EventTypeInfo derived;
			derived.Name = retained.first;
			derived.Count = retained.second.Count;
			derived.SeenCount = retained.second.Count;
			derived.Kind = retained.second.Kind;
			derived.DescriptorDemoCount = 0;
			reader.Result.EventTypes.push_back(std::move(derived));
		}
		std::sort(reader.Result.EventTypes.begin(), reader.Result.EventTypes.end(),
			[](const EventTypeInfo &a, const EventTypeInfo &b) { return a.Name < b.Name; });
		for (const auto &item : playerNames) reader.Result.PlayerNames.push_back(item);
		for (const auto &item : weaponValues) reader.Result.WeaponValues.push_back(item);
		progress.store(1);
	}
	catch (const std::exception &error)
	{
		reader.Result.Error = error.what();
		reader.Result.Events.clear();
	}
	reader.Result.ReadProcessingMilliseconds = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::steady_clock::now() - readProcessingStart).count());
	return std::move(reader.Result);
}
} // namespace DemoTimeline
} // namespace advancedfx
