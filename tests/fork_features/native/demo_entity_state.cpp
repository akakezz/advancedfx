#include "shared/DemoTimeline.h"

#include <tfdemo/encoder.hpp>
#include <tfdemo/gameevent.hpp>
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


std::vector<tfdemo::GameEventDescriptor> TestGameEventDescriptors()
{
    using Type = tfdemo::GameEventValueType;
    return {
        {1, "player_hurt", {
            {"userid", Type::Long}, {"attacker", Type::Long},
            {"custom", Type::Long}, {"damageamount", Type::Long}
        }},
        {2, "player_death", {
            {"userid", Type::Long}, {"attacker", Type::Long},
            {"customkill", Type::Long}, {"damagebits", Type::Long},
            {"weapon_logclassname", Type::String}, {"crit_type", Type::Long}
        }},
        {3, "object_deflected", {
            {"userid", Type::Long}, {"object_entindex", Type::Long},
            {"ownerid", Type::Long}, {"weaponid", Type::Long}
        }},
        {4, "medic_death", {
            {"userid", Type::Long}, {"charged", Type::Bool}
        }}
    };
}

const tfdemo::GameEventDescriptor &TestGameEventDescriptor(
    const std::vector<tfdemo::GameEventDescriptor> &descriptors, const std::string &name)
{
    const auto found = std::find_if(descriptors.begin(), descriptors.end(),
        [&](const tfdemo::GameEventDescriptor &descriptor) { return descriptor.name == name; });
    if (found == descriptors.end())
        throw std::runtime_error("Missing synthetic game-event descriptor " + name);
    return *found;
}

tfdemo::Message TestGameEventListMessage(
    const std::vector<tfdemo::GameEventDescriptor> &descriptors)
{
    tfdemo::BitWriter data;
    for (const auto &descriptor : descriptors)
    {
        data.write_checked_bits(descriptor.id, 9, "synthetic game-event id");
        data.write_string(descriptor.name);
        for (const auto &key : descriptor.keys)
        {
            data.write_bits(static_cast<std::uint32_t>(key.type), 3);
            data.write_string(key.name);
        }
        data.write_bits(0, 3);
    }

    tfdemo::GameEventListMessage message;
    message.event_count = static_cast<int>(descriptors.size());
    message.data = data.stream();
    return message;
}

tfdemo::Message TestGameEventMessage(
    const tfdemo::GameEventDescriptor &descriptor,
    std::vector<tfdemo::GameEventValue> values)
{
    tfdemo::GameEvent event;
    event.descriptor = &descriptor;
    event.values = std::move(values);
    tfdemo::BitWriter data;
    tfdemo::write_game_event(data, event);
    tfdemo::GameEventMessage message;
    message.data = data.stream();
    return message;
}

tfdemo::CreateStringTableMessage UserInfoForPlayers(const std::vector<tfdemo::PlayerInfo> &players)
{
    int maximumIndex = 0;
    for (const auto &player : players)
    {
        if (player.entity_index <= 0)
            throw std::runtime_error("Synthetic player entity index must be positive");
        maximumIndex = (std::max)(maximumIndex, player.entity_index);
    }
    std::vector<tfdemo::StringTableUpdateEntry> entries(static_cast<std::size_t>(maximumIndex));
    for (int index = 0; index < maximumIndex; ++index)
    {
        entries[static_cast<std::size_t>(index)].index = index;
        entries[static_cast<std::size_t>(index)].text =
            tfdemo::StringTableSentText{false, 0, 0, std::to_string(index)};
    }
    for (const auto &player : players)
    {
        auto &entry = entries[static_cast<std::size_t>(player.entity_index - 1)];
        entry.user_data = tfdemo::write_player_info(player, {});
    }
    return synthetic::string_table_of("userinfo", 256, entries);
}

class NativeGameEventTrace final : public tfdemo::DemoHandler
{
public:
    std::vector<std::string> Names;

    void on_game_event(const tfdemo::ParserState &, const tfdemo::GameEvent &event) override
    {
        Names.push_back(event.name());
    }
};

std::filesystem::path WritePlayerAirborneDemo()
{
    using namespace tfdemo;

    const auto descriptors = TestGameEventDescriptors();
    const auto [dataTables, registry] = synthetic::data_tables_of(
        synthetic::int_table("DT_TFPlayerClassShared",
            {"m_iClass", "m_iTeamNum", "m_lifeState", "m_fFlags"}),
        "CTFPlayer");

    DemoHeader header = synthetic::header();
    header.server_name = "Synthetic airborne-hit test server";
    header.client_name = "Synthetic airborne-hit test client";
    header.map_name = "cp_test";
    header.game_directory = "tf";
    header.playback_time = 0.1f;
    header.playback_ticks = 5;
    header.playback_frames = 5;

    DemoWriter writer(header);
    writer.write(dataTables);

    PlayerInfo victim;
    victim.entity_index = 1;
    victim.user_id = 42;
    victim.name = "Soldier";
    victim.guid = "[U:1:1000042]";
    PlayerInfo attacker;
    attacker.entity_index = 2;
    attacker.user_id = 84;
    attacker.name = "Pyro";
    attacker.guid = "[U:1:1000084]";

    writer.write(synthetic::messages_frame(PacketType::Signon, 0, {
        synthetic::instance_baselines(registry),
        UserInfoForPlayers({victim, attacker}),
        TestGameEventListMessage(descriptors)
    }));
    writer.write(Packet{PacketType::SyncTick, 0, SyncTickPacket{}});

    PacketEntitiesContent entering;
    entering.max_entries = 3;
    EntityUpdate victimEnter;
    victimEnter.kind = EntityUpdate::Kind::Enter;
    victimEnter.index = 1;
    victimEnter.class_id = 0;
    victimEnter.serial = 1;
    victimEnter.props = {IntProp(0, 3), IntProp(1, 2), IntProp(2, 0), IntProp(3, 1)};
    EntityUpdate attackerEnter;
    attackerEnter.kind = EntityUpdate::Kind::Enter;
    attackerEnter.index = 2;
    attackerEnter.class_id = 0;
    attackerEnter.serial = 1;
    attackerEnter.props = {IntProp(0, 7), IntProp(1, 3), IntProp(2, 0), IntProp(3, 1)};
    entering.updates.push_back(std::move(victimEnter));
    entering.updates.push_back(std::move(attackerEnter));
    writer.write(synthetic::messages_frame(PacketType::Packet, 1, {
        encode_packet_entities(registry, entering)
    }));

    PacketEntitiesContent airborne;
    airborne.max_entries = 3;
    airborne.delta_from = 1;
    EntityUpdate takeoff;
    takeoff.kind = EntityUpdate::Kind::Delta;
    takeoff.index = 1;
    takeoff.class_id = 0;
    takeoff.props = {IntProp(3, 0)}; // FL_ONGROUND cleared: victim is airborne.
    airborne.updates.push_back(std::move(takeoff));
    writer.write(synthetic::messages_frame(PacketType::Packet, 2, {
        encode_packet_entities(registry, airborne),
        TestGameEventMessage(TestGameEventDescriptor(descriptors, "player_hurt"),
            {std::int32_t(42), std::int32_t(84), std::int32_t(28), std::int32_t(90)}),
        TestGameEventMessage(TestGameEventDescriptor(descriptors, "player_hurt"),
            {std::int32_t(42), std::int32_t(42), std::int32_t(28), std::int32_t(20)})
    }));

    PacketEntitiesContent landed;
    landed.max_entries = 3;
    landed.delta_from = 2;
    EntityUpdate touchDown;
    touchDown.kind = EntityUpdate::Kind::Delta;
    touchDown.index = 1;
    touchDown.class_id = 0;
    touchDown.props = {IntProp(3, 1)}; // FL_ONGROUND set again.
    landed.updates.push_back(std::move(touchDown));
    writer.write(synthetic::messages_frame(PacketType::Packet, 3, {
        encode_packet_entities(registry, landed),
        TestGameEventMessage(TestGameEventDescriptor(descriptors, "player_hurt"),
            {std::int32_t(42), std::int32_t(84), std::int32_t(28), std::int32_t(90)})
    }));

    // One native player_death record per custom-kill code. These are decoded
    // from SVC_GameEvent and interpreted by the production analysis pass.
    for (const std::int32_t customKill : {1, 2, 23, 45, 54})
    {
        writer.write(synthetic::messages_frame(PacketType::Packet, 4, {
            TestGameEventMessage(TestGameEventDescriptor(descriptors, "player_death"),
                {std::int32_t(42), std::int32_t(84), customKill, std::int32_t(0),
                 std::string("tf_weapon_test"), std::int32_t(2)})
        }));
    }

    writer.write(Packet{PacketType::Stop, 5, StopPacket{}});
    const auto bytes = writer.take_bytes();
    const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto file = std::filesystem::temp_directory_path() /
        ("hlae-airborne-hit-fixture-" + std::to_string(nonce) + ".dem");
    std::ofstream stream(file, std::ios::binary | std::ios::trunc);
    if (!stream)
        throw std::runtime_error("Cannot create synthetic airborne-hit demo");
    stream.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!stream)
        throw std::runtime_error("Cannot write synthetic airborne-hit demo");
    return file;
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
    const auto descriptors = TestGameEventDescriptors();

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
        synthetic::userinfo_of(player),
        TestGameEventListMessage(descriptors)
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
        encode_packet_entities(registry, death),
        TestGameEventMessage(TestGameEventDescriptor(descriptors, "medic_death"),
            {std::int32_t(42), true})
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
    const auto descriptors = TestGameEventDescriptors();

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
        synthetic::instance_baselines(registry),
        TestGameEventListMessage(descriptors)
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
        encode_packet_entities(registry, update),
        TestGameEventMessage(TestGameEventDescriptor(descriptors, "object_deflected"),
            {std::int32_t(84), std::int32_t(1), std::int32_t(42), std::int32_t(1)})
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
        const std::vector<advancedfx::DemoTimeline::PlayerStateSnapshot> lookupStates = {
            {7, 10, 3, 2, 0, 0}, {7, 20, 5, 3, 1, 1}, {42, 15, 1, 2, 1, 0}
        };
        const auto *stateBeforeFirst = advancedfx::DemoTimeline::FindPlayerStateAt(lookupStates, 7, 9);
        const auto *stateBetween = advancedfx::DemoTimeline::FindPlayerStateAt(lookupStates, 7, 15);
        const auto *stateAtTick = advancedfx::DemoTimeline::FindPlayerStateAt(lookupStates, 7, 20);
        const auto *stateMissingUser = advancedfx::DemoTimeline::FindPlayerStateAt(lookupStates, 8, 30);
        Check(!stateBeforeFirst && stateBetween && stateBetween->Tick == 10 &&
              stateAtTick && stateAtTick->Class == 5 && !stateMissingUser,
              "Player-state lookup finds the latest matching userid/tick with a single sorted-range search");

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


        // Full native-event + network-state indexing verifies that airborne
        // classification uses the reconstructed state at the event tick.
        const auto airborneFile = WritePlayerAirborneDemo();
        {
            struct ScopedDemoFile
            {
                std::filesystem::path Path;
                ~ScopedDemoFile()
                {
                    std::error_code ignored;
                    std::filesystem::remove(Path, ignored);
                }
            } cleanup{airborneFile};

            NativeGameEventTrace nativeTrace;
            tfdemo::DemoParser nativeParser(tfdemo::DemoFile::open(airborneFile.string()));
            nativeParser.run(nativeTrace);
            Check(std::count(nativeTrace.Names.begin(), nativeTrace.Names.end(), "player_hurt") == 3,
                  "The pinned parser decodes all three native player_hurt events");
            Check(std::count(nativeTrace.Names.begin(), nativeTrace.Names.end(), "player_death") == 5,
                  "The pinned parser decodes all five native player_death custom-kill cases");

            advancedfx::DemoTimeline::Index airborneIndex =
                advancedfx::DemoTimeline::Read(airborneFile, cancel, progress);
            Check(airborneIndex.Error.empty(),
                  airborneIndex.Error.empty() ? "Full DemoTimeline read succeeds" : airborneIndex.Error.c_str());
            Check(airborneIndex.EntityStateParsed,
                  airborneIndex.EntityStateError.empty() ? "Airborne fixture network pass succeeds" :
                  airborneIndex.EntityStateError.c_str());
            const auto combinedHurtCount = std::count_if(
                airborneIndex.Events.begin(), airborneIndex.Events.end(),
                [](const auto &event) { return event.Name == "player_hurt"; });
            const auto combinedDeathCount = std::count_if(
                airborneIndex.Events.begin(), airborneIndex.Events.end(),
                [](const auto &event) { return event.Name == "player_death"; });
            Check(combinedHurtCount == std::count(nativeTrace.Names.begin(), nativeTrace.Names.end(), "player_hurt") &&
                  combinedDeathCount == std::count(nativeTrace.Names.begin(), nativeTrace.Names.end(), "player_death"),
                  "The single-pass library index preserves every native hurt and death event decoded by the parser");
            const auto namedNativeDeath = std::find_if(
                airborneIndex.Events.begin(), airborneIndex.Events.end(), [](const auto &event) {
                    return event.Name == "player_death" &&
                        advancedfx::DemoTimeline::GetField(event, "customkill") &&
                        *advancedfx::DemoTimeline::GetField(event, "customkill") == "1";
                });
            Check(namedNativeDeath != airborneIndex.Events.end() &&
                  advancedfx::DemoTimeline::GetField(*namedNativeDeath, "victim_name") &&
                  *advancedfx::DemoTimeline::GetField(*namedNativeDeath, "victim_name") == "Soldier" &&
                  advancedfx::DemoTimeline::GetField(*namedNativeDeath, "attacker_name") &&
                  *advancedfx::DemoTimeline::GetField(*namedNativeDeath, "attacker_name") == "Pyro",
                  "The single-pass native event path preserves player identities from userinfo callbacks");

            auto findHurt = [&](int attackerUserId, int damage, int tick)
                -> const advancedfx::DemoTimeline::Event * {
                for (const auto &event : airborneIndex.Events)
                    if (event.Name == "player_hurt" && event.Tick == tick &&
                        advancedfx::DemoTimeline::GetField(event, "attacker") &&
                        *advancedfx::DemoTimeline::GetField(event, "attacker") == std::to_string(attackerUserId) &&
                        advancedfx::DemoTimeline::GetField(event, "damageamount") &&
                        *advancedfx::DemoTimeline::GetField(event, "damageamount") == std::to_string(damage))
                        return &event;
                return nullptr;
            };
            const auto *airborneHit = findHurt(84, 90, 2);
            const auto *selfHit = findHurt(42, 20, 2);
            const auto *groundedHit = findHurt(84, 90, 3);
            Check(airborneHit != nullptr, "The native enemy rocket direct-hit record is retained");
            Check(selfHit != nullptr, "The native self-damage record is retained");
            Check(groundedHit != nullptr, "The native direct-hit record after landing is retained");

            if (airborneHit)
            {
                const auto *victimAirborne = advancedfx::DemoTimeline::GetField(*airborneHit, "victim_airborne");
                Check(victimAirborne && *victimAirborne == "1",
                      "The airborne native hit receives the victim's PacketEntities state");
                Check(advancedfx::DemoTimeline::MatchesMoment(*airborneHit, "airshot"),
                      "A distinct enemy rocket direct hit against an airborne victim is an airshot");
            }
            if (selfHit)
            {
                const auto *victimAirborne = advancedfx::DemoTimeline::GetField(*selfHit, "victim_airborne");
                Check(victimAirborne && *victimAirborne == "1",
                      "Self-damage still retains the victim's airborne context");
                Check(!advancedfx::DemoTimeline::MatchesMoment(*selfHit, "airshot"),
                      "Self-damage is never promoted to an airshot");
            }
            if (groundedHit)
            {
                const auto *victimAirborne = advancedfx::DemoTimeline::GetField(*groundedHit, "victim_airborne");
                Check(victimAirborne && *victimAirborne == "0",
                      "The post-landing hit receives grounded network state");
                Check(!advancedfx::DemoTimeline::MatchesMoment(*groundedHit, "airshot"),
                      "A direct hit after landing is not classified as an airshot");
            }

            auto findDeath = [&](int customKill) -> const advancedfx::DemoTimeline::Event * {
                for (const auto &event : airborneIndex.Events)
                    if (event.Name == "player_death" &&
                        advancedfx::DemoTimeline::GetField(event, "customkill") &&
                        *advancedfx::DemoTimeline::GetField(event, "customkill") == std::to_string(customKill))
                        return &event;
                return nullptr;
            };
            const auto *headshot = findDeath(1);
            const auto *backstab = findDeath(2);
            const auto *shieldImpact = findDeath(23);
            const auto *stomp = findDeath(45);
            const auto *cleaver = findDeath(54);
            Check(headshot && advancedfx::DemoTimeline::MatchesSpecialKill(*headshot, "headshot"),
                  "Native custom-kill 1 is classified as a headshot");
            Check(backstab && advancedfx::DemoTimeline::MatchesSpecialKill(*backstab, "backstab"),
                  "Native custom-kill 2 is classified as a backstab");
            Check(shieldImpact &&
                  advancedfx::DemoTimeline::MatchesSpecialKill(*shieldImpact, "shield_charge") &&
                  advancedfx::DemoTimeline::MatchesMoment(*shieldImpact, "shield_charge"),
                  "Native shield-charge impact is recognized as a special kill and shield moment");
            Check(stomp && advancedfx::DemoTimeline::MatchesSpecialKill(*stomp, "boots_stomp"),
                  "Native Boots stomp is classified as a kill method");
            Check(cleaver && !advancedfx::DemoTimeline::MatchesSpecialKill(*cleaver, "*") &&
                  !advancedfx::DemoTimeline::MatchesSpecialKill(*cleaver, "other"),
                  "Cleaver damage is not incorrectly promoted into the special-kill filter");
        }


        {
            advancedfx::DemoTimeline::Index reconciled =
                advancedfx::DemoTimeline::Read(projectileFile, cancel, progress);
            Check(reconciled.EntityStateParsed, "Full projectile fixture indexing succeeds");
            Check(reconciled.EntityDerivedEventMerged == 1,
                  "Native object_deflected is reconciled with its network counter transition");
            int deflectionCount = 0;
            for (const auto &event : reconciled.Events)
                if (event.Name == "object_deflected")
                {
                    ++deflectionCount;
                    const auto *networkName =
                        advancedfx::DemoTimeline::GetField(event, "network_reconstructed_event");
                    const auto *corroborated =
                        advancedfx::DemoTimeline::GetField(event, "network_reconstruction_corroborated");
                    Check(networkName && *networkName == "derived_projectile_deflected" &&
                          corroborated && *corroborated == "1",
                          "The retained native deflection has reconstructed-event evidence attached");
                    Check(advancedfx::DemoTimeline::MatchesMoment(event, "deflection"),
                          "The corroborated native projectile reflect remains searchable as a deflection moment");
                }
            Check(deflectionCount == 1,
                  "Native and network projectile-reflect evidence produces one visible event");
        }

        medigunFile = WriteMedigunDropDemo();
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
            {
                using namespace advancedfx::DemoTimeline;
                Index tieBreakIndex;
                Event earlierNative;
                earlierNative.Tick = 8;
                earlierNative.Name = "player_bleeding";
                earlierNative.Fields["userid"] = "42";
                tieBreakIndex.Events.push_back(earlierNative);

                Event derived;
                derived.Tick = 10;
                derived.Name = "derived_player_bleeding";
                derived.Fields["userid"] = "42";
                derived.EnrichedFields.push_back({"reconciliation_marker", "derived", FieldLayer::Derived});
                tieBreakIndex.Events.push_back(derived);

                Event laterNative;
                laterNative.Tick = 12;
                laterNative.Name = "player_bleeding";
                laterNative.Fields["userid"] = "42";
                tieBreakIndex.Events.push_back(laterNative);

                ReconcileNetworkDerivedEvents(tieBreakIndex);
                const auto *earlierMarker = GetField(tieBreakIndex.Events.front(), "reconciliation_marker");
                const auto *laterMarker = GetField(tieBreakIndex.Events.back(), "reconciliation_marker");
                Check(tieBreakIndex.EntityDerivedEventMerged == 1 && tieBreakIndex.Events.size() == 2 &&
                      earlierMarker && *earlierMarker == "derived" && !laterMarker,
                      "Name-indexed reconciliation preserves the closest-tick tie break and merges into only one native event");
            }

            const advancedfx::DemoTimeline::Event *drop = nullptr;
            for (const auto &event : medigunIndex.Events)
            {
                if (event.Name == "derived_medic_uber_drop")
                {
                    drop = &event;
                    break;
                }
            }
            Check(drop != nullptr,
                  "The production collector reconstructs a Medic full-charge death from player and Medigun entities");
            if (drop)
            {
                const auto *medic = advancedfx::DemoTimeline::GetField(*drop, "player_name");
                const auto *charge = advancedfx::DemoTimeline::GetField(*drop, "charge_level_at_death");
                const auto *medigunType = advancedfx::DemoTimeline::GetField(*drop, "medigun_type");
                const auto *itemDefinition = advancedfx::DemoTimeline::GetField(*drop, "medigun_item_definition_index");
                const auto *uberDrop = advancedfx::DemoTimeline::GetField(*drop, "uber_drop");
                const auto *evidence = advancedfx::DemoTimeline::GetField(*drop, "evidence_confidence");
                const auto *alias = advancedfx::DemoTimeline::GetField(*drop, "event_alias");
                Check(drop->Tick == 2 && drop->Kind == advancedfx::DemoTimeline::Category::Deaths,
                      "The derived Über drop retains the player-death tick and death category");
                Check(medic && *medic == "Medic",
                      "The Medigun owner handle resolves through userinfo to the Medic identity");
                Check(charge && *charge == "1.000000" && medigunType && *medigunType == "Medigun" &&
                      itemDefinition && *itemDefinition == "29",
                      "The drop preserves full charge level and standard Medigun item metadata");
                Check(uberDrop && *uberDrop == "1" && evidence &&
                      *evidence == "medigun_item_and_full_charge_observed_at_death" &&
                      alias && *alias == "medic_death",
                      "The derived drop carries the standard Über moment flag, common death alias, and explicit network evidence");
            }

            advancedfx::DemoTimeline::Index reconciled =
                advancedfx::DemoTimeline::Read(medigunFile, cancel, progress);
            Check(reconciled.EntityStateParsed, "Full Medic fixture indexing succeeds");
            Check(reconciled.EntityDerivedEventMerged == 1,
                  "Native medic_death is reconciled with the full-charge Medigun observation");
            int medicDeathCount = 0;
            for (const auto &event : reconciled.Events)
                if (event.Name == "medic_death")
                {
                    ++medicDeathCount;
                    const auto *medigunType = advancedfx::DemoTimeline::GetField(event, "medigun_type");
                    const auto *networkName =
                        advancedfx::DemoTimeline::GetField(event, "network_reconstructed_event");
                    Check(medigunType && *medigunType == "Medigun" &&
                          networkName && *networkName == "derived_medic_uber_drop",
                          "The native Medic death retains standard-Medigun reconstruction context");
                    Check(advancedfx::DemoTimeline::MatchesMoment(event, "uber_drop"),
                          "The reconciled native Medic death remains searchable as a standard Über drop");
                }
            Check(medicDeathCount == 1,
                  "Native and network full-charge Medic death evidence produces one visible event");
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
