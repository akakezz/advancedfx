#include "shared/DemoTimeline.h"

#include <tfdemo/encoder.hpp>
#include <tfdemo/parser.hpp>
#include <tfdemo/writer.hpp>

#include "synthetic.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace
{
int failures = 0;

void Check(bool condition, const char *message)
{
    if (!condition)
    {
        ++failures;
        std::cerr << "FAIL: " << message << "\n";
    }
}

tfdemo::ChangedProp IntProp(int index, std::int64_t value)
{
    return {index, tfdemo::PropValue(value)};
}

class PlayerEntityTrace final : public tfdemo::DemoHandler
{
public:
    std::vector<std::int64_t> ConditionWords;
    std::vector<std::vector<int>> ChangedProperties;

    void on_entity(const tfdemo::ParserState &, const tfdemo::Entity &entity,
                   const tfdemo::EntityChange &change) override
    {
        if (!entity.server_class || entity.server_class->name != "CTFPlayer")
            return;
        const auto *condition = entity.find("m_nPlayerCond");
        ConditionWords.push_back(condition && condition->is_int() ? condition->as_int() : -1);
        ChangedProperties.push_back(change.changed_props);
    }
};

std::filesystem::path WritePlayerConditionDemo()
{
    using namespace tfdemo;

    const std::vector<std::string> propertyNames = {
        "m_iClass",
        "m_iTeamNum",
        "m_lifeState",
        "m_fFlags",
        "m_nPlayerCond",
        "m_nPlayerCondEx",
        "m_nPlayerCondEx2",
        "m_nPlayerCondEx3",
        "m_nPlayerCondEx4"
    };

    const auto [dataTables, registry] =
        synthetic::data_tables_of(synthetic::int_table("DT_TFPlayerClassShared", propertyNames), "CTFPlayer");

    DemoHeader header = synthetic::header();
    header.server_name = "Synthetic TF2 test server";
    header.client_name = "Synthetic TF2 test client";
    header.map_name = "cp_test";
    header.game_directory = "tf";
    header.playback_time = 0.05f;
    header.playback_ticks = 3;
    header.playback_frames = 3;

    DemoWriter writer(header);
    writer.write(dataTables);

    PlayerInfo player;
    player.entity_index = 1;
    player.user_id = 42;
    player.name = "Medic";
    player.guid = "[U:1:1000042]";
    writer.write(synthetic::messages_frame(PacketType::Signon, 0, {
        synthetic::instance_baselines(registry),
        synthetic::userinfo_of(player)
    }));

    writer.write(Packet{PacketType::SyncTick, 0, SyncTickPacket{}});

    // A living Medic on RED, on the ground, with no active conditions.
    writer.write(synthetic::entering_frame(registry, 1, 1, {
        IntProp(0, 5),  // TF2 Medic class
        IntProp(1, 2),  // RED
        IntProp(2, 0),  // alive
        IntProp(3, 1),  // FL_ONGROUND
        IntProp(4, 0),
        IntProp(5, 0),
        IntProp(6, 0),
        IntProp(7, 0),
        IntProp(8, 0)
    }));

    // TF2 condition bit 17 is shield charge. The second packet changes only
    // that property so the real EntityStateCollector must detect its edge.
    PacketEntitiesContent update;
    update.max_entries = 2;
    update.delta_from = 1;
    EntityUpdate delta;
    delta.kind = EntityUpdate::Kind::Delta;
    delta.index = 1;
    delta.class_id = 0;
    delta.props = {IntProp(4, std::int64_t(1) << 17)};
    update.updates.push_back(std::move(delta));
    writer.write(synthetic::messages_frame(PacketType::Packet, 2, {
        encode_packet_entities(registry, update)
    }));
    writer.write(Packet{PacketType::Stop, 3, StopPacket{}});

    const auto bytes = writer.take_bytes();
    const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto file = std::filesystem::temp_directory_path() /
        ("hlae-network-state-fixture-" + std::to_string(nonce) + ".dem");
    std::ofstream stream(file, std::ios::binary | std::ios::trunc);
    if (!stream)
        throw std::runtime_error("Cannot create synthetic TF2 network-state fixture");
    stream.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!stream)
        throw std::runtime_error("Cannot write synthetic TF2 network-state fixture");
    return file;
}

std::filesystem::path WriteProjectileDeflectionDemo()
{
    using namespace tfdemo;

    // tfdemo recognizes projectile classes through this send-table path.
    // HLAE additionally reads m_iDeflected to detect a reflect counter edge.
    const auto table = synthetic::int_table(
        "DT_BaseProjectile", {"m_hOriginalLauncher", "m_iDeflected"});
    const auto [dataTables, registry] =
        synthetic::data_tables_of(table, "CTFProjectile_Rocket");

    DemoHeader header = synthetic::header();
    header.server_name = "Synthetic projectile test server";
    header.client_name = "Synthetic projectile test client";
    header.map_name = "cp_test";
    header.game_directory = "tf";
    header.playback_time = 0.05f;
    header.playback_ticks = 3;
    header.playback_frames = 3;

    DemoWriter writer(header);
    writer.write(dataTables);
    writer.write(synthetic::messages_frame(PacketType::Signon, 0, {
        synthetic::instance_baselines(registry)
    }));
    writer.write(Packet{PacketType::SyncTick, 0, SyncTickPacket{}});
    writer.write(synthetic::entering_frame(registry, 1, 1, {
        IntProp(0, 0), // no original launcher
        IntProp(1, 0)  // no reflections yet
    }));

    PacketEntitiesContent update;
    update.max_entries = 2;
    update.delta_from = 1;
    EntityUpdate delta;
    delta.kind = EntityUpdate::Kind::Delta;
    delta.index = 1;
    delta.class_id = 0;
    delta.props = {IntProp(1, 1)};
    update.updates.push_back(std::move(delta));
    writer.write(synthetic::messages_frame(PacketType::Packet, 2, {
        encode_packet_entities(registry, update)
    }));
    writer.write(Packet{PacketType::Stop, 3, StopPacket{}});

    const auto bytes = writer.take_bytes();
    const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto file = std::filesystem::temp_directory_path() /
        ("hlae-projectile-deflection-fixture-" + std::to_string(nonce) + ".dem");
    std::ofstream stream(file, std::ios::binary | std::ios::trunc);
    if (!stream)
        throw std::runtime_error("Cannot create synthetic projectile demo");
    stream.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!stream)
        throw std::runtime_error("Cannot write synthetic projectile demo");
    return file;
}

}

int main()
{
    std::filesystem::path file;
    try
    {
        file = WritePlayerConditionDemo();
        // Verify the generated wire fixture independently before asking the
        // HLAE collector to interpret it. This localizes encoding vs. collector
        // failures and makes the asserted condition delta explicit.
        PlayerEntityTrace trace;
        tfdemo::DemoParser wireParser(tfdemo::DemoFile::open(file.string()));
        wireParser.run(trace);
        Check(trace.ConditionWords.size() >= 2 &&
              trace.ConditionWords.front() == 0 &&
              trace.ConditionWords.back() == (std::int64_t(1) << 17),
              "The real tfdemo parser decodes the shield-charge condition word transition");
        Check(!trace.ChangedProperties.empty() &&
              std::find(trace.ChangedProperties.back().begin(), trace.ChangedProperties.back().end(), 4) !=
                  trace.ChangedProperties.back().end(),
              "The real tfdemo parser reports m_nPlayerCond as the changed entity property");

        advancedfx::DemoTimeline::Index index;
        index.File = file;
        index.Map = "cp_test";
        index.TotalTicks = 3;
        std::atomic_bool cancel{false};
        std::atomic<float> progress{0.0f};

        // This invokes the production tfdemo::DemoParser and the actual HLAE
        // EntityStateCollector, not a parser stub or a prebuilt event record.
        advancedfx::DemoTimeline::EnrichEntityState(file, index, cancel, progress, false);
        Check(index.EntityStateParsed,
              index.EntityStateError.empty() ? "Production entity-state pass completes" :
              index.EntityStateError.c_str());
        Check(index.EntityServerClassCount == 1,
              "The parser reports the synthetic CTFPlayer server class");
        Check(index.EntityChangeCount >= 2,
              "The parser reports player creation and the condition update");
        Check(index.EntityPlayerCount == 1,
              "The collector resolves userinfo to one tracked player");
        Check(!index.PlayerStates.empty(),
              "The collector emits a compact player-state snapshot");

        if (!index.PlayerStates.empty())
        {
            const auto &state = index.PlayerStates.front();
            Check(state.UserId == 42 && state.Tick == 1,
                  "The player snapshot preserves user identity and demo tick");
            Check(state.Class == 5 && state.Team == 2 && state.Alive == 1 && state.Airborne == 0,
                  "The player snapshot reconstructs class, team, alive and grounded state");
        }

        const advancedfx::DemoTimeline::Event *condition = nullptr;
        for (const auto &event : index.Events)
        {
            if (event.Name == "derived_player_condition_changed")
            {
                condition = &event;
                break;
            }
        }
        Check(condition != nullptr,
              "The production collector emits a condition-change event from PacketEntities");

        if (condition)
        {
            const auto *actor = advancedfx::DemoTimeline::GetField(*condition, "player_name");
            const auto *alias = advancedfx::DemoTimeline::GetField(*condition, "event_alias");
            const auto *conditionId = advancedfx::DemoTimeline::GetField(*condition, "condition_id");
            const auto *state = advancedfx::DemoTimeline::GetField(*condition, "condition_state");
            Check(condition->Tick == 2 && condition->Kind == advancedfx::DemoTimeline::Category::StatusEffects,
                  "The condition event retains the network packet tick and status-effect category");
            Check(actor && *actor == "Medic",
                  "The condition event is enriched with the resolved userinfo name");
            Check(alias && *alias == "player_shield_charge_started",
                  "TF2 condition bit 17 is interpreted as a shield-charge start");
            Check(conditionId && *conditionId == "17" && state && *state == "active",
                  "The condition event retains its source bit and active state");
        }

        // A second fixture exercises HLAE's projectile deflection decoder
        // from a real parser callback rather than a synthetic Event instance.
        const auto projectileFile = WriteProjectileDeflectionDemo();
        {
            advancedfx::DemoTimeline::Index projectileIndex;
            projectileIndex.File = projectileFile;
            projectileIndex.Map = "cp_test";
            projectileIndex.TotalTicks = 3;
            advancedfx::DemoTimeline::EnrichEntityState(
                projectileFile, projectileIndex, cancel, progress, false);
            Check(projectileIndex.EntityStateParsed,
                  projectileIndex.EntityStateError.empty() ? "Projectile entity-state pass completes" :
                  projectileIndex.EntityStateError.c_str());
            Check(projectileIndex.EntityChangeCount >= 2,
                  "The parser reports projectile creation and deflection update");
            Check(projectileIndex.EntityDerivedEventCount == 1,
                  "A single deflection counter increase emits exactly one derived event");

            const advancedfx::DemoTimeline::Event *deflection = nullptr;
            for (const auto &event : projectileIndex.Events)
            {
                if (event.Name == "derived_projectile_deflected")
                {
                    deflection = &event;
                    break;
                }
            }
            Check(deflection != nullptr,
                  "The production collector reconstructs a projectile deflection from PacketEntities");
            if (deflection)
            {
                const auto *alias = advancedfx::DemoTimeline::GetField(*deflection, "event_alias");
                const auto *evidence = advancedfx::DemoTimeline::GetField(*deflection, "evidence_type");
                const auto *previous = advancedfx::DemoTimeline::GetField(*deflection, "previous_deflected_count");
                const auto *current = advancedfx::DemoTimeline::GetField(*deflection, "deflected_count");
                Check(deflection->Tick == 2 && deflection->Kind == advancedfx::DemoTimeline::Category::Combat,
                      "The reflected projectile event retains its packet tick and combat category");
                Check(alias && *alias == "object_deflected",
                      "The networked projectile event exposes the common object_deflected alias");
                Check(evidence && *evidence == "networked_deflection_counter" &&
                      previous && *previous == "0" && current && *current == "1",
                      "The deflection event records its evidence source and counter transition");
            }
        }
    }
    catch (const std::exception &error)
    {
        Check(false, error.what());
    }
    if (!file.empty())
    {
        std::error_code ignored;
        std::filesystem::remove(file, ignored);
    }

    if (failures)
    {
        std::cerr << failures << " Demo EntityState parser checks failed\n";
        return 1;
    }
    std::cout << "Demo EntityState parser checks passed\n";
    return 0;
}
