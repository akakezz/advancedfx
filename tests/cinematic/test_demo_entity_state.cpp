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
#include <stdexcept>
#include <string>
#include <sstream>
#include <vector>
#include <utility>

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

tfdemo::ChangedProp FloatProp(int index, float value)
{
    return {index, tfdemo::PropValue(value)};
}

std::pair<tfdemo::Packet, tfdemo::SendTableRegistry> DataTablesOfClasses(
    const std::vector<tfdemo::SendTable> &tables,
    const std::vector<tfdemo::ServerClass> &classes)
{
    check::BitWriter writer;
    for (const auto &table : tables)
    {
        writer.flag(true).flag(table.needs_decoder).string(table.name).bits(table.props.size(), 10);
        for (const auto &definition : table.props)
        {
            writer.bits(static_cast<unsigned>(definition.type), 5)
                .string(definition.name).bits(definition.flags, 16);
            if (definition.type == tfdemo::SendPropType::DataTable)
            {
                writer.string(definition.table_name);
                continue;
            }
            writer.f32(definition.low_value).f32(definition.high_value).bits(definition.bit_count, 7);
        }
    }
    writer.flag(false).u16(static_cast<unsigned>(classes.size()));
    for (const auto &serverClass : classes)
        writer.u16(serverClass.id).string(serverClass.name).string(serverClass.table_name);

    tfdemo::SendTableRegistry registry;
    registry.load(tables, classes);
    return {
        tfdemo::Packet{tfdemo::PacketType::DataTables, 0,
            tfdemo::DataTablesPacket{writer.stream()}},
        std::move(registry)
    };
}

tfdemo::CreateStringTableMessage InstanceBaselinesForClasses(
    const tfdemo::SendTableRegistry &registry)
{
    std::vector<tfdemo::StringTableUpdateEntry> entries;
    entries.reserve(registry.classes().size());
    for (const auto &serverClass : registry.classes())
    {
        tfdemo::StringTableUpdateEntry entry;
        entry.index = serverClass.id;
        entry.text = tfdemo::StringTableSentText{false, 0, 0, std::to_string(serverClass.id)};
        tfdemo::BitWriter baseline;
        tfdemo::encode_props(baseline, serverClass, {});
        entry.user_data = baseline.take_bytes();
        entries.push_back(std::move(entry));
    }
    return synthetic::string_table_of("instancebaseline", 1024, entries);
}

class MedigunWireTrace final : public tfdemo::DemoHandler
{
public:
    std::vector<std::string> Entities;

    void on_entity(const tfdemo::ParserState &state, const tfdemo::Entity &entity,
                   const tfdemo::EntityChange &change) override
    {
        if (!entity.server_class)
            return;
        if (entity.server_class->name != "CTFPlayer" && entity.server_class->name != "CWeaponMedigun")
            return;
        std::ostringstream row;
        row << "tick=" << state.demo_tick()
            << " class=" << entity.server_class->name
            << " index=" << entity.index
            << " serial=" << entity.serial
            << " handle=" << entity.handle()
            << " change=" << static_cast<int>(change.kind);
        if (entity.server_class->name == "CTFPlayer")
        {
            const auto *playerClass = entity.find("DT_TFPlayerClassShared", "m_iClass");
            const auto *life = entity.find("DT_BasePlayer", "m_lifeState");
            row << " userinfo=";
            const auto info = state.player_by_entity(entity.index);
            row << (info ? info->user_id : -1);
            row << " classProp=" << (playerClass && playerClass->is_int() ? playerClass->as_int() : -999);
            row << " life=" << (life && life->is_int() ? life->as_int() : -999);
        }
        else
        {
            const auto *owner = entity.find("DT_BaseCombatWeapon", "m_hOwner");
            const auto *charge = entity.find("DT_TFWeaponMedigunDataNonLocal", "m_flChargeLevel");
            const auto *item = entity.find("DT_EconEntity", "m_iItemDefinitionIndex");
            row << " owner=" << (owner && owner->is_int() ? owner->as_int() : -999)
                << " charge=" << (charge && charge->is_float() ? charge->as_float() : -999.0f)
                << " item=" << (item && item->is_int() ? item->as_int() : -999);
            if (owner && owner->is_int())
            {
                const auto handle = static_cast<std::uint32_t>(owner->as_int());
                const auto *resolved = state.entity(tfdemo::handle_to_index(handle));
                row << " resolved=" << (resolved ? resolved->handle() : 0)
                    << " ownerInfo=";
                const auto info = state.player_by_entity(tfdemo::handle_to_index(handle));
                row << (info ? info->user_id : -1);
            }
        }
        Entities.push_back(row.str());
    }
};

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
        InstanceBaselinesForClasses(registry),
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

std::filesystem::path WriteMedigunDropDemo()
{
    using namespace tfdemo;

    // Two real server classes are needed: the collector resolves the Medigun's
    // owner handle back to a CTFPlayer userinfo identity before observing death.
    std::vector<SendTable> tables;
    tables.push_back(SendTable{"DT_TFPlayerClassShared", false, {
        synthetic::prop(SendPropType::Int, "m_iClass", SendPropFlag::Unsigned),
        synthetic::data_table_prop("baseentity", "DT_BaseEntity"),
        synthetic::data_table_prop("baseplayer", "DT_BasePlayer")
    }});
    tables.push_back(synthetic::int_table("DT_BaseEntity", {"m_iTeamNum"}));
    tables.push_back(synthetic::int_table("DT_BasePlayer", {"m_lifeState", "m_fFlags"}));
    tables.push_back(SendTable{"DT_WeaponMedigun", false, {
        synthetic::data_table_prop("basecombatweapon", "DT_BaseCombatWeapon"),
        synthetic::data_table_prop("medigundata", "DT_TFWeaponMedigunDataNonLocal"),
        synthetic::data_table_prop("econentity", "DT_EconEntity"),
        synthetic::prop(SendPropType::Int, "m_nChargeResistType", SendPropFlag::Unsigned)
    }});
    tables.push_back(synthetic::int_table("DT_BaseCombatWeapon", {"m_hOwner"}));
    tables.push_back(SendTable{"DT_TFWeaponMedigunDataNonLocal", false, {
        synthetic::prop(SendPropType::Float, "m_flChargeLevel", SendPropFlag::NoScale, 32)
    }});
    tables.push_back(synthetic::int_table("DT_EconEntity", {"m_iItemDefinitionIndex"}));

    ServerClass playerClass;
    playerClass.id = 0;
    playerClass.name = "CTFPlayer";
    playerClass.table_name = "DT_TFPlayerClassShared";
    ServerClass medigunClass;
    medigunClass.id = 1;
    medigunClass.name = "CWeaponMedigun";
    medigunClass.table_name = "DT_WeaponMedigun";
    auto [dataTables, registry] = DataTablesOfClasses(tables, {playerClass, medigunClass});

    DemoHeader header = synthetic::header();
    header.server_name = "Synthetic Medigun drop test server";
    header.client_name = "Synthetic Medigun drop test client";
    header.map_name = "cp_test";
    header.game_directory = "tf";
    header.playback_time = 0.05f;
    header.playback_ticks = 4;
    header.playback_frames = 4;

    DemoWriter writer(header);
    writer.write(dataTables);

    PlayerInfo player;
    player.entity_index = 1;
    player.user_id = 42;
    player.name = "Medic";
    player.guid = "[U:1:1000042]";
    writer.write(synthetic::messages_frame(PacketType::Signon, 0, {
        InstanceBaselinesForClasses(registry),
        synthetic::userinfo_of(player)
    }));
    writer.write(Packet{PacketType::SyncTick, 0, SyncTickPacket{}});

    const auto &playerServerClass = registry.server_class(0);
    const auto &medigunServerClass = registry.server_class(1);
    auto propertyIndex = [](const ServerClass &serverClass, const char *table, const char *name) {
        const auto index = serverClass.find_prop(table, name);
        if (!index)
            throw std::runtime_error(std::string("Missing synthetic property ") + table + "." + name);
        return *index;
    };
    auto sortProps = [](EntityUpdate &update) {
        std::sort(update.props.begin(), update.props.end(),
            [](const ChangedProp &a, const ChangedProp &b) { return a.index < b.index; });
    };

    PacketEntitiesContent entering;
    entering.max_entries = 3;
    EntityUpdate playerEnter;
    playerEnter.kind = EntityUpdate::Kind::Enter;
    playerEnter.index = 1;
    playerEnter.class_id = 0;
    playerEnter.serial = 1;
    playerEnter.props = {
        IntProp(propertyIndex(playerServerClass, "DT_TFPlayerClassShared", "m_iClass"), 5),
        IntProp(propertyIndex(playerServerClass, "DT_BaseEntity", "m_iTeamNum"), 2),
        IntProp(propertyIndex(playerServerClass, "DT_BasePlayer", "m_lifeState"), 0),
        IntProp(propertyIndex(playerServerClass, "DT_BasePlayer", "m_fFlags"), 1)
    };
    sortProps(playerEnter);

    EntityUpdate medigunEnter;
    medigunEnter.kind = EntityUpdate::Kind::Enter;
    medigunEnter.index = 2;
    medigunEnter.class_id = 1;
    medigunEnter.serial = 1;
    const std::int64_t ownerHandle = (std::int64_t(1) << kEntityIndexBits) | 1;
    medigunEnter.props = {
        IntProp(propertyIndex(medigunServerClass, "DT_BaseCombatWeapon", "m_hOwner"), ownerHandle),
        FloatProp(propertyIndex(medigunServerClass, "DT_TFWeaponMedigunDataNonLocal", "m_flChargeLevel"), 1.0f),
        IntProp(propertyIndex(medigunServerClass, "DT_EconEntity", "m_iItemDefinitionIndex"), 29),
        IntProp(propertyIndex(medigunServerClass, "DT_WeaponMedigun", "m_nChargeResistType"), 0)
    };
    sortProps(medigunEnter);
    entering.updates.push_back(std::move(playerEnter));
    entering.updates.push_back(std::move(medigunEnter));
    writer.write(synthetic::messages_frame(PacketType::Packet, 1, {
        encode_packet_entities(registry, entering)
    }));

    // The Medic then dies while the collector still has a full standard
    // Medigun associated with the resolved userid.
    PacketEntitiesContent death;
    death.max_entries = 3;
    death.delta_from = 1;
    EntityUpdate playerDeath;
    playerDeath.kind = EntityUpdate::Kind::Delta;
    playerDeath.index = 1;
    playerDeath.class_id = 0;
    playerDeath.props = {
        IntProp(propertyIndex(playerServerClass, "DT_BasePlayer", "m_lifeState"), 1)
    };
    death.updates.push_back(std::move(playerDeath));
    writer.write(synthetic::messages_frame(PacketType::Packet, 2, {
        encode_packet_entities(registry, death)
    }));
    writer.write(Packet{PacketType::Stop, 3, StopPacket{}});

    const auto bytes = writer.take_bytes();
    const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto file = std::filesystem::temp_directory_path() /
        ("hlae-medigun-drop-fixture-" + std::to_string(nonce) + ".dem");
    std::ofstream stream(file, std::ios::binary | std::ios::trunc);
    if (!stream)
        throw std::runtime_error("Cannot create synthetic Medigun drop demo");
    stream.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!stream)
        throw std::runtime_error("Cannot write synthetic Medigun drop demo");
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
    std::filesystem::path projectileFile;
    std::filesystem::path medigunFile;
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
        projectileFile = WriteProjectileDeflectionDemo();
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

        medigunFile = WriteMedigunDropDemo();
        {
            MedigunWireTrace wireTrace;
            tfdemo::DemoParser wireParser(tfdemo::DemoFile::open(medigunFile.string()));
            wireParser.run(wireTrace);
            for (const auto &row : wireTrace.Entities)
                std::cerr << "MEDIGUN WIRE: " << row << "\\n";
        }
        {
            advancedfx::DemoTimeline::Index medigunIndex;
            medigunIndex.File = medigunFile;
            medigunIndex.Map = "cp_test";
            medigunIndex.TotalTicks = 4;
            advancedfx::DemoTimeline::EnrichEntityState(
                medigunFile, medigunIndex, cancel, progress, false);
            Check(medigunIndex.EntityStateParsed,
                  medigunIndex.EntityStateError.empty() ? "Medigun entity-state pass completes" :
                  medigunIndex.EntityStateError.c_str());

            const advancedfx::DemoTimeline::Event *drop = nullptr;
            for (const auto &event : medigunIndex.Events)
            {
                if (event.Name == "medic_uber_drop")
                {
                    drop = &event;
                    break;
                }
            }
            if (!drop)
            {
                std::cerr << "Medigun fixture produced " << medigunIndex.Events.size()
                          << " events; player snapshots=" << medigunIndex.PlayerStates.size()
                          << " entity changes=" << medigunIndex.EntityChangeCount << "\\n";
                for (const auto &event : medigunIndex.Events)
                {
                    const auto *type = advancedfx::DemoTimeline::GetField(event, "medigun_type");
                    const auto *owner = advancedfx::DemoTimeline::GetField(event, "medic_name");
                    const auto *alive = advancedfx::DemoTimeline::GetField(event, "player_alive");
                    std::cerr << "MEDIGUN EVENT: tick=" << event.Tick << " name=" << event.Name
                              << " summary=" << event.Summary
                              << " type=" << (type ? *type : "<none>")
                              << " owner=" << (owner ? *owner : "<none>")
                              << " alive=" << (alive ? *alive : "<none>") << "\\n";
                }
                for (const auto &state : medigunIndex.PlayerStates)
                    std::cerr << "MEDIGUN STATE: tick=" << state.Tick << " userid=" << state.UserId
                              << " class=" << state.Class << " alive=" << state.Alive << "\\n";
            }
            Check(drop != nullptr,
                  "The production collector reconstructs a Medic full-charge death from player and Medigun entities");
            if (drop)
            {
                const auto *medic = advancedfx::DemoTimeline::GetField(*drop, "medic_name");
                const auto *charge = advancedfx::DemoTimeline::GetField(*drop, "charge_level_at_death");
                const auto *medigunType = advancedfx::DemoTimeline::GetField(*drop, "medigun_type");
                const auto *itemDefinition = advancedfx::DemoTimeline::GetField(*drop, "medigun_item_definition_index");
                const auto *uberDrop = advancedfx::DemoTimeline::GetField(*drop, "uber_drop");
                const auto *evidence = advancedfx::DemoTimeline::GetField(*drop, "evidence_confidence");
                Check(drop->Tick == 2 && drop->Kind == advancedfx::DemoTimeline::Category::Deaths,
                      "The derived Über drop retains the player-death tick and death category");
                Check(medic && *medic == "Medic",
                      "The Medigun owner handle resolves through userinfo to the Medic identity");
                Check(charge && *charge == "1.000000" && medigunType && *medigunType == "Medigun" &&
                      itemDefinition && *itemDefinition == "29",
                      "The drop preserves full charge level and standard Medigun item metadata");
                Check(uberDrop && *uberDrop == "1" && evidence &&
                      *evidence == "medigun_item_and_full_charge_observed_at_death",
                      "The drop carries the standard Über moment flag and its explicit network evidence");
            }
        }
    }
    catch (const std::exception &error)
    {
        Check(false, error.what());
    }
    {
        std::error_code ignored;
        if (!file.empty()) std::filesystem::remove(file, ignored);
        if (!projectileFile.empty()) std::filesystem::remove(projectileFile, ignored);
        if (!medigunFile.empty()) std::filesystem::remove(medigunFile, ignored);
    }

    if (failures)
    {
        std::cerr << failures << " Demo EntityState parser checks failed\n";
        return 1;
    }
    std::cout << "Demo EntityState parser checks passed\n";
    return 0;
}
