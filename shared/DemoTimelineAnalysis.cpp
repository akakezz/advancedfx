#include "DemoTimeline.h"

#include <cctype>
#include <cstdlib>
#include <initializer_list>
#include <map>
#include <set>
#include <string>
#include <utility>

namespace advancedfx
{
namespace DemoTimeline
{
namespace
{
struct PlayerState
{
    enum class LifeState { Unknown, Alive, Dead, Disconnected };

    std::string Class;
    std::string Team;
    LifeState Life = LifeState::Unknown;
    int LifeNumber = 0;
    int SpawnTick = -1;
    bool AirborneKnown = false;
    bool Airborne = false;
};

struct BuildingState
{
    int OwnerUserId = 0;
    std::string Type;
    int BuiltTick = -1;
};

std::string Lower(std::string value)
{
    for (char &c : value)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return value;
}

const std::string *FindField(const Event &event, std::initializer_list<const char *> names)
{
    for (const char *name : names)
    {
        if (const auto *value = GetField(event, name)) return value;
    }
    return nullptr;
}

int UserId(const Event &event, const char *field)
{
    const auto *value = FindField(event, {field});
    if (!value || value->empty())
        return 0;
    char *end = nullptr;
    const long parsed = std::strtol(value->c_str(), &end, 10);
    return end == value->c_str() || *end != '\0' || parsed < 0 || parsed > 65535
        ? 0 : static_cast<int>(parsed);
}

std::string NormalizeClass(std::string value)
{
    value = Lower(std::move(value));
    static const char *const names[] = {
        "unknown", "scout", "sniper", "soldier", "demoman", "medic",
        "heavy", "pyro", "spy", "engineer"
    };
    char *end = nullptr;
    const long parsed = std::strtol(value.c_str(), &end, 10);
    if (end != value.c_str() && *end == '\0')
        return parsed >= 0 && parsed <= 9 ? names[parsed] : "unknown";
    const std::string prefix = "tf_class_";
    if (value.compare(0, prefix.size(), prefix) == 0)
        value.erase(0, prefix.size());
    return value.empty() ? "unknown" : value;
}

std::string NormalizeTeam(std::string value)
{
    value = Lower(std::move(value));
    static const char *const names[] = {"unassigned", "spectator", "red", "blue"};
    char *end = nullptr;
    const long parsed = std::strtol(value.c_str(), &end, 10);
    if (end != value.c_str() && *end == '\0')
        return parsed >= 0 && parsed <= 3 ? names[parsed] : "unknown";
    if (value == "team_red") return "red";
    if (value == "team_blue") return "blue";
    if (value.empty()) return "unknown";
    return value;
}

std::string SpecialKill(int value)
{
    static const char *const names[] = {
        "none", "headshot", "backstab", "burning", "wrench_fix", "minigun", "suicide",
        "taunt_hadouken", "burning_flare", "taunt_high_noon", "taunt_grand_slam",
        "penetrate_my_team", "penetrate_all_players", "taunt_fencing",
        "penetrate_nonburning_teammate", "taunt_arrow_stab", "telefrag", "burning_arrow",
        "flyingburn", "pumpkin_bomb", "decapitation", "taunt_grenade", "baseball",
        "charge_impact", "taunt_barbarian_swing", "air_sticky_burst", "defensive_sticky",
        "pickaxe", "rocket_directhit", "taunt_uberslice", "player_sentry", "standard_sticky",
        "shotgun_revenge_crit", "taunt_engineer_guitar_smash", "bleeding", "gold_wrench",
        "carried_building", "combo_punch", "taunt_engineer_arm_kill", "fish_kill", "trigger_hurt",
        "decapitation_boss", "stickbomb_explosion", "aegis_round", "flare_explosion", "boots_stomp",
        "plasma", "plasma_charged", "plasma_gib", "practice_sticky", "eyeball_rocket",
        "headshot_decapitation", "taunt_armageddon", "flare_pellet", "cleaver", "cleaver_crit",
        "sapper_recorder_death", "merasmus_player_bomb", "merasmus_grenade", "merasmus_zap",
        "merasmus_decapitation", "cannonball_push", "taunt_allclass_guitar_riff", "throwable",
        "throwable_kill", "spell_teleport", "spell_skeleton", "spell_mirv", "spell_meteor",
        "spell_lightning", "spell_fireball", "spell_monoculus", "spell_blastjump", "spell_bats",
        "spell_tiny", "kart", "giant_hammer", "rune_reflect"
    };
    return value >= 0 && value < static_cast<int>(sizeof(names) / sizeof(names[0]))
        ? names[value] : "other";
}

bool IsKillMethod(const std::string &killType)
{
    // Only explicitly recognized techniques enter the Kill method facet.
    // Weapon, projectile, damage-effect and penetration custom-kill codes do
    // not become "Other special kill" merely because they are unfamiliar.
    if (killType == "headshot" || killType == "backstab" || killType == "decapitation" ||
        killType == "headshot_decapitation" || killType == "merasmus_decapitation" ||
        killType == "decapitation_boss" || killType == "telefrag" ||
        killType == "charge_impact" || killType == "boots_stomp" ||
        killType == "giant_hammer" || killType == "combo_punch" ||
        killType == "rune_reflect" || killType == "aegis_round" || killType == "kart")
        return true;
    return killType.compare(0, 6, "taunt_") == 0;
}

void AddDeathFacets(const Event &event, std::map<std::string, std::string> &fields)
{
    auto numeric = [&](std::initializer_list<const char *> names, long fallback = -1) {
        const auto *value = FindField(event, names);
        if (!value || value->empty()) return fallback;
        char *end = nullptr;
        const long parsed = std::strtol(value->c_str(), &end, 10);
        return end == value->c_str() || *end != '\0' ? fallback : parsed;
    };
    auto truth = [&](std::initializer_list<const char *> names) {
        const auto *value = FindField(event, names);
        if (!value) return false;
        const std::string lowered = Lower(*value);
        return lowered == "1" || lowered == "true" || lowered == "yes";
    };

    std::string critical = "unknown";
    const long critType = numeric({"crit_type", "critType"});
    if (critType == 0) critical = "none";
    else if (critType == 1) critical = "mini";
    else if (critType == 2) critical = "full";
    else if (truth({"minicrit", "mini_crit", "minicrit_type"})) critical = "mini";
    else if (truth({"crit", "critical"})) critical = "full";
    fields["death_crit_type"] = critical;
    fields["death_crit_label"] = critical == "full" ? "Critical hit" :
        critical == "mini" ? "Mini-crit" : critical == "none" ? "Not critical" : "Critical status unknown";

    const long customKill = numeric({"customkill", "custom_kill", "custom"});
    const std::string custom = customKill > 0 && customKill <= 255
        ? SpecialKill(static_cast<int>(customKill)) : std::string();
    const long damageBits = numeric({"damagebits", "damage_bits"}, 0);
    const long victim = numeric({"userid", "victim_userid"}, 0);
    const long attacker = numeric({"attacker", "attacker_userid"}, 0);
    std::string weapon;
    if (const auto *value = FindField(event, {"weapon_logclassname", "weapon"}))
        weapon = Lower(*value);
    const auto contains = [&](std::initializer_list<const char *> tokens) {
        for (const char *token : tokens)
            if (weapon.find(token) != std::string::npos) return true;
        return false;
    };

    // A source answers what delivered the damage. Kill-method codes such as
    // headshot/backstab/taunt are deliberately excluded from this facet.
    std::string cause;
    if (custom == "suicide" || (victim > 0 && attacker == victim)) cause = "suicide";
    else if (custom == "player_sentry") cause = "sentry";
    else if (custom == "bleeding") cause = "bleeding";
    else if ((damageBits & (1L << 5)) != 0) cause = "fall";       // DMG_FALL
    else if ((damageBits & (1L << 3)) != 0 || custom == "burning" ||
             custom == "burning_flare" || custom == "burning_arrow" ||
             custom == "flyingburn") cause = "burning";          // DMG_BURN
    else if (custom == "telefrag" || custom == "trigger_hurt" || custom == "pumpkin_bomb" ||
             custom == "merasmus_zap" || custom == "spell_teleport") cause = "environment";
    else if (fields.count("inflictor_building_type"))
    {
        const auto &buildingType = fields["inflictor_building_type"];
        cause = buildingType == "sentry" ? "sentry" : "building";
    }
    else if (custom == "charge_impact" || custom == "backstab" || custom == "fish_kill" ||
             (damageBits & ((1L << 2) | (1L << 7))) != 0 ||
             contains({"knife", "sword", "bat", "wrench", "fists", "shovel", "bonesaw", "club",
                       "fireaxe", "pickaxe", "pan", "bottle", "kukri", "glove", "machete", "axe"}))
        cause = "melee";
    else if ((damageBits & (1L << 6)) != 0 ||
             custom == "rocket_directhit" || custom == "standard_sticky" ||
             custom == "air_sticky_burst" || custom == "defensive_sticky" ||
             custom == "stickbomb_explosion" || custom == "eyeball_rocket" ||
             custom == "cannonball_push" || custom == "flare_explosion" ||
             custom == "flare_pellet" || custom == "baseball" || custom == "cleaver" ||
             custom == "cleaver_crit" || custom == "throwable" || custom == "throwable_kill" ||
             contains({"projectile", "rocket", "grenade", "sticky", "arrow", "flare", "cleaver",
                       "cannonball", "ball_of", "crossbow_bolt", "syringe"}))
        cause = "projectile";
    else if ((damageBits & ((1L << 1) | (1L << 29))) != 0 ||
             contains({"sniper", "scattergun", "shotgun", "pistol", "revolver", "smg", "minigun",
                       "ambassador", "peppergun", "syringe_gun", "nailgun"}))
        cause = "hitscan";
    else if (weapon.find("sentry") != std::string::npos) cause = "sentry";
    else if (attacker <= 0) cause = "environment";
    else cause = "unknown";

    fields["death_cause"] = cause;
    static const std::pair<const char *, const char *> labels[] = {
        {"projectile", "Projectile / explosive"}, {"hitscan", "Hitscan / bullets"},
        {"melee", "Melee"}, {"sentry", "Sentry"}, {"burning", "Fire / afterburn"},
        {"fall", "Fall damage"}, {"bleeding", "Bleeding"},
        {"suicide", "Self-inflicted / suicide"}, {"environment", "World / environmental"},
        {"building", "Other building"}, {"unknown", "Unknown source"}
    };
    std::string label = "Unknown source";
    for (const auto &item : labels) if (cause == item.first) { label = item.second; break; }
    fields["death_cause_label"] = std::move(label);
}

int PositiveField(const Event &event, std::initializer_list<const char *> names)
{
    const auto *value = FindField(event, names);
    if (!value || value->empty())
        return 0;
    char *end = nullptr;
    const long parsed = std::strtol(value->c_str(), &end, 10);
    return end == value->c_str() || *end != '\0' || parsed <= 0 || parsed > 65535
        ? 0 : static_cast<int>(parsed);
}

bool HasDistinctPlayerActors(const Event &event, const char *attackerField, const char *victimField)
{
    const int attacker = PositiveField(event, {attackerField});
    const int victim = PositiveField(event, {victimField});
    return attacker > 0 && victim > 0 && attacker != victim;
}

bool ParseBooleanValue(const std::string &value, bool &out)
{
    const std::string normalized = Lower(value);
    if (normalized == "1" || normalized == "true" || normalized == "yes" || normalized == "on")
    {
        out = true;
        return true;
    }
    if (normalized == "0" || normalized == "false" || normalized == "no" || normalized == "off")
    {
        out = false;
        return true;
    }
    return false;
}

bool ParseIntegerValue(const std::string &value, long &out)
{
    if (value.empty()) return false;
    char *end = nullptr;
    const long parsed = std::strtol(value.c_str(), &end, 10);
    if (end == value.c_str() || *end != '\0') return false;
    out = parsed;
    return true;
}

std::string LifeStateName(PlayerState::LifeState state)
{
    switch (state)
    {
    case PlayerState::LifeState::Alive: return "alive";
    case PlayerState::LifeState::Dead: return "dead";
    case PlayerState::LifeState::Disconnected: return "disconnected";
    default: return std::string();
    }
}

void AddRoleSnapshot(std::map<std::string, std::string> &fields, int tick, const char *role, int userId,
                     const std::map<int, PlayerState> &players)
{
    if (userId <= 0)
        return;
    auto found = players.find(userId);
    if (found == players.end())
        return;

    const PlayerState &state = found->second;
    const std::string prefix(role);
    if (!state.Class.empty())
        fields[prefix + "_class"] = state.Class;
    if (!state.Team.empty())
        fields[prefix + "_team"] = state.Team;

    const std::string lifeState = LifeStateName(state.Life);
    if (!lifeState.empty())
        fields[prefix + "_life_state"] = lifeState;
    if (state.LifeNumber > 0)
        fields[prefix + "_life_number"] = std::to_string(state.LifeNumber);
    if (state.SpawnTick >= 0 && tick >= state.SpawnTick)
        fields[prefix + "_life_ticks"] = std::to_string(tick - state.SpawnTick);
    if (state.AirborneKnown)
        fields[prefix + "_airborne"] = state.Airborne ? "1" : "0";
}

void AttachBuildingSnapshot(std::map<std::string, std::string> &fields, int tick, const BuildingState &building, int entityIndex)
{
    fields["building_entindex"] = std::to_string(entityIndex);
    if (building.OwnerUserId > 0)
        fields["building_owner_userid"] = std::to_string(building.OwnerUserId);
    if (!building.Type.empty())
        fields["building_type"] = building.Type;
    if (building.BuiltTick >= 0 && tick >= building.BuiltTick)
        fields["building_age_ticks"] = std::to_string(tick - building.BuiltTick);
}

} // namespace

std::size_t EnrichEvents(std::vector<Event> &events)
{
    std::map<int, PlayerState> players;
    std::map<int, BuildingState> buildings;
    std::size_t addedBytes = 0;

    // Preserve every native jump event, including markers whose counterpart is
    // outside the recorded interval. Only matched, sufficiently long jumps (or
    // jumps ending in death) are allowed to change reconstructed airborne state.
    std::vector<bool> confirmedJumpTransitions(events.size(), false);
    std::map<std::string, std::pair<std::size_t, int>> pendingJumps;
    for (std::size_t i = 0; i < events.size(); ++i)
    {
        const Event &event = events[i];
        if (event.Name == "player_death")
        {
            const int userId = UserId(event, "userid");
            if (userId > 0)
                for (const char *family : {"rocket", "sticky", "rocketpack"})
                {
                    const std::string key = std::string(family) + ":" + std::to_string(userId);
                    const auto pending = pendingJumps.find(key);
                    if (pending == pendingJumps.end()) continue;
                    if (event.Tick - pending->second.second >= 6)
                        confirmedJumpTransitions[pending->second.first] = true;
                    pendingJumps.erase(pending);
                }
        }

        std::string family;
        bool landed = false;
        if (event.Name == "rocket_jump") family = "rocket";
        else if (event.Name == "rocket_jump_landed") { family = "rocket"; landed = true; }
        else if (event.Name == "sticky_jump") family = "sticky";
        else if (event.Name == "sticky_jump_landed") { family = "sticky"; landed = true; }
        else if (event.Name == "rocketpack_launch") family = "rocketpack";
        else if (event.Name == "rocketpack_landed") { family = "rocketpack"; landed = true; }
        else continue;

        const int userId = UserId(event, "userid");
        if (userId <= 0) continue;
        const std::string key = family + ":" + std::to_string(userId);
        if (!landed)
            pendingJumps[key] = {i, event.Tick};
        else
        {
            const auto pending = pendingJumps.find(key);
            if (pending != pendingJumps.end())
            {
                if (event.Tick - pending->second.second >= 6)
                {
                    confirmedJumpTransitions[pending->second.first] = true;
                    confirmedJumpTransitions[i] = true;
                }
                pendingJumps.erase(pending);
            }
        }
    }

    for (std::size_t eventIndex = 0; eventIndex < events.size(); ++eventIndex)
    {
        Event &event = events[eventIndex];
        auto fieldBytes = [](const std::map<std::string, std::string> &values) {
            std::size_t bytes = 0;
            for (const auto &field : values)
                bytes += field.first.size() + field.second.size() + 64;
            return bytes;
        };
        std::size_t oldFieldBytes = fieldBytes(event.Fields);
        for (const auto &field : event.EnrichedFields)
            oldFieldBytes += field.Name.size() + field.Value.size() + 32;
        const int userId = UserId(event, "userid");
        // Build a temporary unified view for analysis. Only new or changed
        // values are stored back as compact, tagged enrichment records.
        std::map<std::string, std::string> fields = event.Fields;
        for (const auto &field : event.EnrichedFields)
            if (!fields.count(field.Name)) fields.emplace(field.Name, field.Value);

        // Game events provide reliable transitions from the point at which they occur.
        // Demos that begin mid-life may not contain an initial class/team event.
        if (userId > 0 && (event.Name == "player_spawn" || event.Name == "player_changeclass"))
        {
            if (const auto *value = FindField(event, {"class", "playerclass", "class_id"}))
                players[userId].Class = NormalizeClass(*value);
        }
        if (userId > 0 && (event.Name == "player_spawn" || event.Name == "player_team"))
        {
            if (const auto *value = FindField(event, {"team", "teamnum", "team_id"}))
                players[userId].Team = NormalizeTeam(*value);
        }

        // Keep only state that can be reconstructed from explicit game-event
        // transitions. Unknown state stays unknown; we do not infer health or
        // timed conditions from incomplete event streams.
        if (userId > 0 && event.Name == "player_spawn")
        {
            PlayerState &state = players[userId];
            state.Life = PlayerState::LifeState::Alive;
            ++state.LifeNumber;
            state.SpawnTick = event.Tick;
            state.AirborneKnown = true;
            state.Airborne = false;
        }
        else if (userId > 0 && event.Name == "player_death")
            players[userId].Life = PlayerState::LifeState::Dead;
        else if (userId > 0 && event.Name == "player_disconnect")
            players[userId].Life = PlayerState::LifeState::Disconnected;

        int movementUserId = userId;
        if (event.Name == "player_rocketpack_pushed")
            movementUserId = UserId(event, "pushed");
        if (movementUserId <= 0 && (event.Name == "air_dash" || event.Name == "landed"))
            movementUserId = PositiveField(event, {"player_userid"});
        if (movementUserId <= 0 && (event.Name == "parachute_deploy" || event.Name == "parachute_holster"))
            movementUserId = PositiveField(event, {"player_userid", "index_userid"});
        if (movementUserId > 0)
        {
            PlayerState &state = players[movementUserId];
            const bool confirmedJumpTransition = confirmedJumpTransitions[eventIndex];
            if (((event.Name == "rocket_jump" || event.Name == "sticky_jump" ||
                  event.Name == "rocketpack_launch") && confirmedJumpTransition) ||
                event.Name == "air_dash" || event.Name == "parachute_deploy" ||
                event.Name == "player_rocketpack_pushed")
            {
                state.AirborneKnown = true;
                state.Airborne = true;
            }
            else if (((event.Name == "rocket_jump_landed" || event.Name == "sticky_jump_landed" ||
                       event.Name == "rocketpack_landed") && confirmedJumpTransition) || event.Name == "landed")
            {
                state.AirborneKnown = true;
                state.Airborne = false;
            }
        }

        // Building entity indices are meaningful only while an explicitly
        // observed building exists. Link later kill records to that known
        // building, then discard it on the corresponding removal event.
        const bool buildingCreate = event.Name == "player_builtobject" || event.Name == "object_built";
        const bool buildingRemove = event.Name == "object_destroyed" || event.Name == "object_removed" ||
                                    event.Name == "object_detonated";
        const bool buildingReference = buildingCreate || buildingRemove ||
            event.Name == "player_upgradedobject" || event.Name == "player_carryobject" ||
            event.Name == "player_dropobject";
        const int buildingIndex = buildingReference ? PositiveField(event, {"index", "building_entindex"}) : 0;
        if (buildingIndex > 0)
        {
            if (buildingCreate)
            {
                BuildingState state;
                state.OwnerUserId = PositiveField(event, {"userid", "owner_userid", "ownerid"});
                if (const auto *value = FindField(event, {"objecttype", "object", "type"}))
                    state.Type = *value;
                state.BuiltTick = event.Tick;
                buildings[buildingIndex] = state;
                AttachBuildingSnapshot(fields, event.Tick, state, buildingIndex);
            }
            else
            {
                auto building = buildings.find(buildingIndex);
                if (building != buildings.end())
                    AttachBuildingSnapshot(fields, event.Tick, building->second, buildingIndex);
                else if (buildingRemove)
                {
                    BuildingState state;
                    state.OwnerUserId = PositiveField(event, {"owner_userid", "userid", "ownerid"});
                    if (const auto *value = FindField(event, {"objecttype", "object", "type"}))
                        state.Type = *value;
                    AttachBuildingSnapshot(fields, event.Tick, state, buildingIndex);
                }
            }
            if (buildingRemove)
                buildings.erase(buildingIndex);
        }

        const int inflictorIndex = PositiveField(event, {"inflictor_entindex"});
        if (event.Name == "player_death" && inflictorIndex > 0)
        {
            auto building = buildings.find(inflictorIndex);
            if (building != buildings.end())
            {
                fields["inflictor_entity_kind"] = "building";
                fields["inflictor_building_entindex"] = std::to_string(inflictorIndex);
                if (building->second.OwnerUserId > 0)
                    fields["inflictor_building_owner_userid"] = std::to_string(building->second.OwnerUserId);
                if (!building->second.Type.empty())
                    fields["inflictor_building_type"] = building->second.Type;
                if (building->second.BuiltTick >= 0 && event.Tick >= building->second.BuiltTick)
                    fields["inflictor_building_age_ticks"] = std::to_string(event.Tick - building->second.BuiltTick);
            }
        }

        if (event.Name == "player_death")
            AddDeathFacets(event, fields);

        if (event.Name == "medic_death")
        {
            // Native TF2 medic_death declares a boolean field named "charged".
            const auto charged = fields.find("charged");
            bool hadFullCharge = false;
            if (charged != fields.end() && ParseBooleanValue(charged->second, hadFullCharge))
            {
                fields["medic_had_full_charge"] = hadFullCharge ? "1" : "0";
                if (hadFullCharge)
                {
                    fields["uber_drop"] = "1";
                    fields["moment_uber_drop"] = "1";
                }
            }
        }

        if (event.Name == "player_death" || event.Name == "player_hurt")
        {
            AddRoleSnapshot(fields, event.Tick, "victim", UserId(event, "userid"), players);
            if (event.Name == "player_death")
            {
                const auto *rocketJump = FindField(event, {"rocket_jump"});
                if (rocketJump && (*rocketJump == "0" || *rocketJump == "1"))
                {
                    fields["victim_rocket_jumping"] = *rocketJump;
                    if (*rocketJump == "1") fields["victim_airborne"] = "1";
                }
            }
            AddRoleSnapshot(fields, event.Tick, "attacker", UserId(event, "attacker"), players);
            AddRoleSnapshot(fields, event.Tick, "assister", UserId(event, "assister"), players);

            if (event.Name == "player_death")
            {
                if (const auto *custom = FindField(event, {"customkill", "custom_kill", "custom"}))
                {
                    char *end = nullptr;
                    const long parsed = std::strtol(custom->c_str(), &end, 10);
                    if (end != custom->c_str() && *end == '\0' && parsed > 0 && parsed <= 255)
                    {
                        const std::string killType = SpecialKill(static_cast<int>(parsed));
                        if (killType == "rocket_directhit")
                        {
                            fields["kill_custom"] = killType;
                            fields["direct_hit"] = "1";
                            fields["moment_direct_hit"] = "1";
                        }
                        if (IsKillMethod(killType))
                            fields["special_kill"] = killType;
                        if (killType == "charge_impact")
                        {
                            fields["shield_charge_impact"] = "1";
                            fields["moment_shield_charge"] = "1";
                        }
                    }
                }
            }
            else if (event.Name == "player_hurt")
            {
                // player_hurt.custom is a damage classification, not a kill type.
                if (const auto *custom = FindField(event, {"custom"}))
                {
                    char *end = nullptr;
                    const long parsed = std::strtol(custom->c_str(), &end, 10);
                    if (end != custom->c_str() && *end == '\0' && parsed > 0 && parsed <= 255)
                    {
                        if (parsed == 23) // TF_CUSTOM_CHARGE_IMPACT
                            fields["shield_charge_impact"] = "1";
                        else if (parsed == 28) // TF_CUSTOM_ROCKET_DIRECTHIT
                        {
                            fields["direct_hit"] = "1";
                            const auto airborne = fields.find("victim_airborne");
                            const bool distinctPlayers = HasDistinctPlayerActors(event, "attacker", "userid");
                            if (distinctPlayers && airborne != fields.end() && airborne->second == "1")
                            {
                                fields["airshot"] = "1";
                                fields["moment_airshot"] = "1";
                            }
                        }
                    }
                }
            }
        }

        // Objective, support and movement events do not consistently use the
        // death-event role names. Prefer the event's primary actor when known.
        int playerActorId = userId;
        if (event.Name == "pass_score") playerActorId = UserId(event, "scorer");
        else if (event.Name == "pass_get" || event.Name == "pass_free") playerActorId = UserId(event, "owner");
        else if (event.Name == "pass_pass_caught") playerActorId = UserId(event, "catcher");
        else if (event.Name == "pass_ball_stolen") playerActorId = UserId(event, "attacker");
        else if (event.Name == "pass_ball_blocked") playerActorId = UserId(event, "blocker");
        if (event.Name == "object_destroyed")
            playerActorId = UserId(event, "attacker"); // userid identifies the building owner.
        else if (event.Name == "object_sapped")
        {
            const int attackerId = UserId(event, "attacker");
            if (attackerId > 0) playerActorId = attackerId;
        }
        if (playerActorId <= 0) playerActorId = UserId(event, "player_userid");
        if (playerActorId <= 0) playerActorId = UserId(event, "blocker_userid");
        if (playerActorId <= 0) playerActorId = UserId(event, "attacker_userid");
        if (playerActorId <= 0) playerActorId = UserId(event, "capper_userid");
        if (playerActorId <= 0) playerActorId = UserId(event, "medic_userid");
        if (playerActorId <= 0) playerActorId = UserId(event, "user_id");
        const bool playerFieldIsSlot =
            event.Name == "air_dash" || event.Name == "landed" ||
            event.Name == "teamplay_flag_event" || event.Name == "controlpoint_starttouch" ||
            event.Name == "controlpoint_endtouch" || event.Name == "demoman_det_stickies" ||
            event.Name == "player_score_changed" || event.Name == "rd_player_score_points" ||
            event.Name == "player_escort_score";
        if (playerActorId <= 0 && playerFieldIsSlot)
            playerActorId = UserId(event, "player_userid");
        if (playerActorId <= 0 && !playerFieldIsSlot) playerActorId = UserId(event, "player");
        if (playerActorId <= 0) playerActorId = UserId(event, "healer_userid");
        if (playerActorId <= 0) playerActorId = UserId(event, "healer");
        if (playerActorId <= 0) playerActorId = UserId(event, "stunner");
        if (playerActorId <= 0) playerActorId = UserId(event, "dominator");
        if (playerActorId <= 0) playerActorId = UserId(event, "thrower_userid");
        if (playerActorId <= 0) playerActorId = UserId(event, "pyro_userid");
        if (playerActorId <= 0) playerActorId = UserId(event, "pusher_userid");
        if (playerActorId <= 0 && event.Name != "payload_pushed") playerActorId = UserId(event, "pusher");
        if (playerActorId <= 0) playerActorId = UserId(event, "mitigator");
        if (playerActorId <= 0) playerActorId = UserId(event, "preventor");
        if (playerActorId <= 0) playerActorId = UserId(event, "spy");
        if (playerActorId <= 0) playerActorId = UserId(event, "buff_owner");
        if (event.Name == "player_shield_blocked" && UserId(event, "blocker_userid") > 0)
            playerActorId = UserId(event, "blocker_userid");
        AddRoleSnapshot(fields, event.Tick, "player", playerActorId, players);
        int attackerRoleId = UserId(event, "attacker_userid");
        if (attackerRoleId <= 0) attackerRoleId = UserId(event, "attacker");
        if (attackerRoleId <= 0 && (event.Name == "player_ignited" || event.Name == "player_ignited_inv"))
            attackerRoleId = UserId(event, "pyro_userid");
        if (attackerRoleId <= 0 && (event.Name == "player_jarated" || event.Name == "player_jarated_fade"))
            attackerRoleId = UserId(event, "thrower_userid");
        if (attackerRoleId <= 0 && event.Name == "player_domination")
            attackerRoleId = UserId(event, "dominator");
        if (attackerRoleId <= 0 && event.Name == "player_stunned")
            attackerRoleId = UserId(event, "stunner");
        if (attackerRoleId <= 0 && (event.Name == "player_extinguished" || event.Name == "crossbow_heal"))
            attackerRoleId = UserId(event, "healer_userid");
        AddRoleSnapshot(fields, event.Tick, "attacker", attackerRoleId, players);
        AddRoleSnapshot(fields, event.Tick, "assister", UserId(event, "assister"), players);
        int blockerRoleId = UserId(event, "blocker_userid");
        if (blockerRoleId <= 0 && event.Name != "teamplay_capture_blocked")
            blockerRoleId = UserId(event, "blocker");
        AddRoleSnapshot(fields, event.Tick, "blocker", blockerRoleId, players);
        AddRoleSnapshot(fields, event.Tick, "carrier", UserId(event, "carrier_userid"), players);
        AddRoleSnapshot(fields, event.Tick, "capper", UserId(event, "capper_userid"), players);
        int ownerRoleId = UserId(event, "owner_userid");
        if (ownerRoleId <= 0) ownerRoleId = UserId(event, "ownerid");
        if (ownerRoleId <= 0) ownerRoleId = UserId(event, "owner");
        AddRoleSnapshot(fields, event.Tick, "owner", ownerRoleId, players);
        AddRoleSnapshot(fields, event.Tick, "scorer", UserId(event, "scorer"), players);
        AddRoleSnapshot(fields, event.Tick, "passer", UserId(event, "passer"), players);
        AddRoleSnapshot(fields, event.Tick, "catcher", UserId(event, "catcher"), players);
        AddRoleSnapshot(fields, event.Tick, "partner", UserId(event, "partner_userid"), players);
        AddRoleSnapshot(fields, event.Tick, "source", UserId(event, "source_userid"), players);
        AddRoleSnapshot(fields, event.Tick, "pushed", UserId(event, "pushed"), players);
        AddRoleSnapshot(fields, event.Tick, "damaged", UserId(event, "damaged"), players);
        AddRoleSnapshot(fields, event.Tick, "preventor", UserId(event, "preventor"), players);
        AddRoleSnapshot(fields, event.Tick, "mitigator", UserId(event, "mitigator"), players);
        AddRoleSnapshot(fields, event.Tick, "spy", UserId(event, "spy"), players);
        AddRoleSnapshot(fields, event.Tick, "buff_owner", UserId(event, "buff_owner"), players);
        int victimRoleId = UserId(event, "victim_userid");
        if (victimRoleId <= 0 && (event.Name == "player_stunned" || event.Name == "pass_ball_stolen" ||
                                  event.Name == "damage_prevented" || event.Name == "projectile_direct_hit" ||
                                  event.Name == "player_directhit_stun"))
            victimRoleId = UserId(event, "victim"); // These events use user IDs or explicitly resolved player entity indices.
        AddRoleSnapshot(fields, event.Tick, "victim", victimRoleId, players);
        // A direct projectile hit is an airshot only when the victim's airborne
        // state is explicitly known at this event tick. Unknown remains untagged.
        if (event.Name == "projectile_direct_hit" || event.Name == "player_directhit_stun")
        {
            fields["direct_hit"] = "1";
            fields["moment_direct_hit"] = "1";
            if (event.Name == "player_directhit_stun")
                fields["direct_hit_stun"] = "1";
            auto airborne = fields.find("victim_airborne");
            const bool distinctPlayers = HasDistinctPlayerActors(
                event, "attacker_userid", "victim_userid");
            if (distinctPlayers && airborne != fields.end() && airborne->second == "1")
            {
                fields["airshot"] = "1";
                fields["moment_airshot"] = "1";
            }
        }
        if (event.Name == "object_deflected")
        {
            long weaponId = 0;
            const auto value = fields.find("weaponid");
            const bool hasWeaponId = value != fields.end() && ParseIntegerValue(value->second, weaponId);
            if (hasWeaponId)
            {
                fields["deflection_weapon_id"] = std::to_string(weaponId);
                if (weaponId == 0)
                {
                    // TF2 uses weaponid == 0 for the owner being physically pushed,
                    // not for a projectile reflect.
                    fields["player_push"] = "1";
                }
                else
                {
                    fields["deflection"] = "1";
                    fields["moment_deflection"] = "1";
                    fields["projectile_reflect"] = "1";
                }
            }
            else
                fields["deflection_event"] = "1"; // Preserve an incomplete native event without guessing.
        }
        if (event.Name == "player_death")
        {
            // A deflection kill is inferred from the death event's weapon token.
            // The original weapon/log-classname fields remain untouched.
            for (const char *weaponField : {"weapon", "weapon_logclassname"})
            {
                const auto weapon = fields.find(weaponField);
                if (weapon == fields.end()) continue;
                const std::string token = Lower(weapon->second);
                if (token.compare(0, 8, "deflect_") == 0)
                {
                    fields["deflection_kill"] = "1";
                    fields["special_kill"] = "deflection_kill";
                    break;
                }
            }
            const auto victimClass = fields.find("victim_class");
            if (victimClass != fields.end() && Lower(victimClass->second) == "medic")
            {
                fields["medic_pick"] = "1"; // Informative annotation; class/death filters cover the same query.
            }
            const auto directHit = fields.find("direct_hit");
            const auto airborne = fields.find("victim_airborne");
            const auto rocketJump = fields.find("rocket_jump");
            const bool knownAirborne = (airborne != fields.end() && airborne->second == "1") ||
                (rocketJump != fields.end() && rocketJump->second == "1");
            const bool distinctPlayers = HasDistinctPlayerActors(event, "attacker", "userid");
            if (directHit != fields.end() && directHit->second == "1" &&
                knownAirborne && distinctPlayers)
            {
                fields["airshot"] = "1";
                fields["moment_airshot"] = "1";
            }
            const auto charge = fields.find("shield_charge_impact");
            if (charge != fields.end() && charge->second == "1")
                fields["moment_shield_charge"] = "1";
        }

        int healerRoleId = UserId(event, "healer_userid");
        if (healerRoleId <= 0 && event.Name != "player_extinguished" && event.Name != "crossbow_heal")
            healerRoleId = UserId(event, "healer");
        AddRoleSnapshot(fields, event.Tick, "healer", healerRoleId, players);
        AddRoleSnapshot(fields, event.Tick, "patient", UserId(event, "patient"), players);

        int targetRoleId = UserId(event, "target_userid");
        if (targetRoleId <= 0 && event.Name == "player_chargedeployed")
            targetRoleId = UserId(event, "targetid");
        if (targetRoleId <= 0 && event.Name != "crossbow_heal")
            targetRoleId = UserId(event, "target");
        AddRoleSnapshot(fields, event.Tick, "target", targetRoleId, players);

        int medicRoleId = UserId(event, "medic_userid");
        if (medicRoleId <= 0 && event.Name != "player_healed_medic" && event.Name != "player_healed_by_medic")
            medicRoleId = UserId(event, "medic");
        AddRoleSnapshot(fields, event.Tick, "medic", medicRoleId, players);
        AddRoleSnapshot(fields, event.Tick, "user", UserId(event, "user_id"), players);
        AddRoleSnapshot(fields, event.Tick, "stunner", UserId(event, "stunner"), players);
        AddRoleSnapshot(fields, event.Tick, "dominator", UserId(event, "dominator"), players);
        AddRoleSnapshot(fields, event.Tick, "dominated", UserId(event, "dominated"), players);
        int throwerRoleId = UserId(event, "thrower_userid");
        if (throwerRoleId <= 0 && event.Name != "player_jarated")
            throwerRoleId = UserId(event, "thrower");
        AddRoleSnapshot(fields, event.Tick, "thrower", throwerRoleId, players);
        int pyroRoleId = UserId(event, "pyro_userid");
        if (pyroRoleId <= 0 && event.Name != "player_ignited" && event.Name != "player_ignited_inv")
            pyroRoleId = UserId(event, "pyro");
        AddRoleSnapshot(fields, event.Tick, "pyro", pyroRoleId, players);
        if (event.Name == "player_ignited" || event.Name == "player_ignited_inv" ||
            event.Name == "player_jarated" || event.Name == "player_jarated_fade" || event.Name == "player_domination")
            AddRoleSnapshot(fields, event.Tick, "victim", event.Name == "player_domination" ? UserId(event, "dominated") : UserId(event, "victim_userid"), players);
        else if (event.Name == "player_extinguished" || event.Name == "crossbow_heal")
            AddRoleSnapshot(fields, event.Tick, "victim", event.Name == "crossbow_heal" ? UserId(event, "target_userid") : UserId(event, "victim_userid"), players);
        AddRoleSnapshot(fields, event.Tick, "buff_owner", UserId(event, "buff_owner"), players);
        AddRoleSnapshot(fields, event.Tick, "builder", UserId(event, "builderid") > 0 ? UserId(event, "builderid") : UserId(event, "builder_id"), players);
        int pusherRoleId = UserId(event, "pusher_userid");
        if (pusherRoleId <= 0 && event.Name != "payload_pushed")
            pusherRoleId = UserId(event, "pusher");
        AddRoleSnapshot(fields, event.Tick, "pusher", pusherRoleId, players);
        AddRoleSnapshot(fields, event.Tick, "shooter", UserId(event, "shooter_userid"), players);
        AddRoleSnapshot(fields, event.Tick, "attached_entity", UserId(event, "attached_entity_userid"), players);
        AddRoleSnapshot(fields, event.Tick, "deflector", UserId(event, "deflector_userid"), players);
        AddRoleSnapshot(fields, event.Tick, "projectile_owner", UserId(event, "projectile_owner_userid"), players);
        AddRoleSnapshot(fields, event.Tick, "pushed", UserId(event, "pushed_userid"), players);
        // Point-capture events can list several player slots in one cappers string.
        auto capperIds = fields.find("capper_userids");
        if (capperIds != fields.end())
        {
            std::string classes, teams;
            std::size_t begin = 0;
            while (begin < capperIds->second.size())
            {
                const auto end = capperIds->second.find(';', begin);
                const auto token = capperIds->second.substr(begin, end == std::string::npos ? end : end - begin);
                char *parseEnd = nullptr;
                const long id = std::strtol(token.c_str(), &parseEnd, 10);
                if (parseEnd != token.c_str() && *parseEnd == '\0' && id > 0 && id <= 65535)
                {
                    auto player = players.find(static_cast<int>(id));
                    if (player != players.end())
                    {
                        auto appendUnique = [](std::string &list, const std::string &value) {
                            if (value.empty()) return;
                            std::size_t at = 0;
                            while (at <= list.size())
                            {
                                auto sep = list.find(';', at);
                                if (list.substr(at, sep == std::string::npos ? sep : sep - at) == value) return;
                                if (sep == std::string::npos) break;
                                at = sep + 1;
                            }
                            if (!list.empty()) list += ';';
                            list += value;
                        };
                        appendUnique(classes, player->second.Class);
                        appendUnique(teams, player->second.Team);
                    }
                }
                if (end == std::string::npos) break;
                begin = end + 1;
            }
            if (!classes.empty()) fields["player_class"] = classes;
            if (!teams.empty()) fields["player_team"] = teams;
        }

        static const std::set<std::string> derivedFieldNames = {
            "death_cause", "death_cause_label", "death_crit_type", "death_crit_label",
            "condition_id", "condition_name", "condition_label", "condition_state",
            "medic_had_full_charge", "uber_drop", "moment_uber_drop",
            "kill_custom", "special_kill", "direct_hit", "moment_direct_hit",
            "direct_hit_stun", "shield_charge_impact", "moment_shield_charge",
            "airshot", "moment_airshot", "player_push", "deflection",
            "moment_deflection", "projectile_reflect", "deflection_event",
            "deflection_kill", "medic_pick"
        };
        event.EnrichedFields.clear();
        std::size_t enrichedCount = 0;
        for (const auto &field : fields)
        {
            const auto native = event.Fields.find(field.first);
            if (native == event.Fields.end() || native->second != field.second)
                ++enrichedCount;
        }
        event.EnrichedFields.reserve(enrichedCount);
        for (const auto &field : fields)
        {
            const auto native = event.Fields.find(field.first);
            if (native != event.Fields.end() && native->second == field.second)
                continue;
            const FieldLayer layer = derivedFieldNames.count(field.first)
                ? FieldLayer::Derived : FieldLayer::Context;
            event.EnrichedFields.push_back({field.first, field.second, layer});
        }
        std::size_t newFieldBytes = fieldBytes(event.Fields);
        for (const auto &field : event.EnrichedFields)
            newFieldBytes += field.Name.size() + field.Value.size() + 32;
        if (newFieldBytes > oldFieldBytes)
            addedBytes += newFieldBytes - oldFieldBytes;
    }
    return addedBytes;
}

} // namespace DemoTimeline
} // namespace advancedfx
