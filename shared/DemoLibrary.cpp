#include "DemoLibrary.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <unordered_map>
#include <system_error>
#include <string_view>
#include <type_traits>

namespace advancedfx
{
namespace DemoLibrary
{
namespace
{
constexpr std::uint32_t LegacyCacheVersion = 20;
constexpr std::uint32_t CompactEventsCacheVersion = 21;
constexpr std::uint32_t FrontCodedDictionaryCacheVersion = 22;
constexpr std::uint32_t NativeParseTimingCacheVersion = 24;
constexpr std::uint32_t CacheWriteTimingCacheVersion = 25;
constexpr std::uint32_t DeathsCategoryCacheVersion = 26;
constexpr std::uint32_t CacheVersion = DeathsCategoryCacheVersion; // Separates Deaths from Combat in the stored category layout.

bool IsDeathsCategoryEventName(const std::string &eventName)
{
    const std::string_view name = eventName.compare(0, 8, "derived_") == 0
        ? std::string_view(eventName).substr(8) : std::string_view(eventName);
    static const char *const names[] = {
        "player_death", "player_became_dead", "medic_death", "environmental_death",
        "medic_uber_drop", "medic_kritzkrieg_charge_drop", "medic_quickfix_charge_drop",
        "medic_vaccinator_charge_drop", "medic_full_charge_drop"
    };
    return std::find(names, names + sizeof(names) / sizeof(names[0]), name) !=
        names + sizeof(names) / sizeof(names[0]);
}

constexpr std::uint32_t MaxStringBytes = 16 * 1024 * 1024;
constexpr std::uint32_t MaxEventCount = 250000;
constexpr std::uint32_t MaxFieldsPerEvent = 128;
constexpr std::uint32_t MaxEventTypes = 8192;
constexpr std::uint32_t MaxPlayerStateChanges = 1000000;
constexpr std::uint32_t MaxEntityPropertyStats = 64;
constexpr std::uint32_t MaxSuggestionValues = 65536;
constexpr std::uint32_t MaxDictionaryStrings = 2000000;
constexpr std::uint64_t MaxCacheBytes = 128ull * 1024ull * 1024ull;
const char CacheMagic[8] = {'H', 'L', 'A', 'E', 'I', 'D', 'X', '1'};
const char ManifestMagic[8] = {'H', 'L', 'I', 'B', 'R', 'O', 'O', 'T'};
const char SelectionMagic[8] = {'H', 'L', 'I', 'B', 'S', 'E', 'L', '1'};
std::mutex CacheIoMutex;

std::string PathText(const std::filesystem::path &path)
{
    return path.u8string();
}

std::filesystem::path Canonical(const std::filesystem::path &path)
{
    std::error_code error;
    auto result = std::filesystem::weakly_canonical(path, error);
    if (!error)
        return result;
    error.clear();
    result = std::filesystem::absolute(path, error);
    return (error ? path : result).lexically_normal();
}

std::string PathKey(const std::filesystem::path &path)
{
    auto value = PathText(Canonical(path));
    for (auto &c : value)
    {
        if (c == '\\')
            c = '/';
        if (c >= 'A' && c <= 'Z')
            c = char(c - 'A' + 'a');
    }
    return value;
}

bool IsPathWithin(const std::filesystem::path &root, const std::filesystem::path &file)
{
    auto rootKey = PathKey(root);
    const auto fileKey = PathKey(file);
    if (rootKey.empty() || fileKey.size() <= rootKey.size())
        return false;
    if (rootKey.back() != '/') rootKey.push_back('/');
    return fileKey.compare(0, rootKey.size(), rootKey) == 0;
}

std::filesystem::path BestMatchingRoot(const std::vector<std::filesystem::path> &roots,
                                       const std::filesystem::path &file)
{
    std::filesystem::path result;
    std::size_t bestLength = 0;
    for (const auto &root : roots)
    {
        if (!IsPathWithin(root, file)) continue;
        const auto length = PathKey(root).size();
        if (length > bestLength)
        {
            bestLength = length;
            result = root;
        }
    }
    return result;
}

std::int64_t ModifiedTime(const std::filesystem::path &path)
{
    return static_cast<std::int64_t>(std::filesystem::last_write_time(path).time_since_epoch().count());
}

std::uint64_t HashPath(const std::filesystem::path &path)
{
    const auto key = PathKey(path);
    std::uint64_t hash = 14695981039346656037ull;
    for (unsigned char c : key)
    {
        hash ^= c;
        hash *= 1099511628211ull;
    }
    return hash;
}

std::filesystem::path CacheFile(const std::filesystem::path &cacheDirectory,
                                const std::filesystem::path &source)
{
    char name[32];
    std::snprintf(name, sizeof(name), "%016llx.didx",
                  static_cast<unsigned long long>(HashPath(source)));
    return cacheDirectory / name;
}

template <typename T>
bool WriteValue(std::ostream &stream, const T &value)
{
    static_assert(std::is_trivially_copyable<T>::value, "Cache values must be trivially copyable");
    stream.write(reinterpret_cast<const char *>(&value), sizeof(value));
    return bool(stream);
}

template <typename T>
bool ReadValue(std::istream &stream, T &value)
{
    static_assert(std::is_trivially_copyable<T>::value, "Cache values must be trivially copyable");
    stream.read(reinterpret_cast<char *>(&value), sizeof(value));
    return bool(stream);
}

bool WriteVarUInt(std::ostream &stream, std::uint32_t value)
{
    do
    {
        std::uint8_t byte = static_cast<std::uint8_t>(value & 0x7fu);
        value >>= 7;
        if (value) byte |= 0x80u;
        if (!WriteValue(stream, byte)) return false;
    } while (value);
    return true;
}

bool ReadVarUInt(std::istream &stream, std::uint32_t &value)
{
    value = 0;
    for (unsigned i = 0; i < 5; ++i)
    {
        std::uint8_t byte = 0;
        if (!ReadValue(stream, byte) || (i == 4 && (byte & 0xf0u)))
            return false;
        value |= std::uint32_t(byte & 0x7fu) << (i * 7);
        if (!(byte & 0x80u))
            return i == 0 || byte != 0; // Reject overlong encodings.
    }
    return false;
}

std::uint32_t EncodeSignedVarInt(int value)
{
    const std::int64_t wide = value;
    return static_cast<std::uint32_t>(wide >= 0 ? wide * 2 : -wide * 2 - 1);
}

bool DecodeSignedVarInt(std::uint32_t encoded, int &value)
{
    const std::int64_t wide = (encoded & 1u)
        ? -static_cast<std::int64_t>((encoded >> 1) + 1u)
        : static_cast<std::int64_t>(encoded >> 1);
    if (wide < (std::numeric_limits<int>::min)() || wide > (std::numeric_limits<int>::max)())
        return false;
    value = static_cast<int>(wide);
    return true;
}

bool ReadCacheUInt(std::istream &stream, std::uint32_t &value, bool compact)
{
    return compact ? ReadVarUInt(stream, value) : ReadValue(stream, value);
}

bool WriteString(std::ostream &stream, const std::string &value)
{
    if (value.size() > MaxStringBytes)
        return false;
    const auto size = static_cast<std::uint32_t>(value.size());
    if (!WriteValue(stream, size))
        return false;
    if (size)
        stream.write(value.data(), size);
    return bool(stream);
}

bool ReadString(std::istream &stream, std::string &value)
{
    std::uint32_t size = 0;
    if (!ReadValue(stream, size) || size > MaxStringBytes)
        return false;
    value.resize(size);
    if (size)
        stream.read(&value[0], size);
    return bool(stream);
}

bool ReadFields(std::istream &stream, std::uint32_t count,
                std::vector<std::string> const &dictionary,
                std::map<std::string, std::string> &fields, bool compact)
{
    if (count > MaxFieldsPerEvent) return false;
    for (std::uint32_t i = 0; i < count; ++i)
    {
        std::uint32_t keyIndex = 0, valueIndex = 0;
        if (!ReadCacheUInt(stream, keyIndex, compact) || !ReadCacheUInt(stream, valueIndex, compact) ||
            keyIndex >= dictionary.size() || valueIndex >= dictionary.size())
            return false;
        if (!fields.emplace(dictionary[keyIndex], dictionary[valueIndex]).second)
            return false;
    }
    return true;
}

bool WriteFields(std::ostream &stream, const std::map<std::string, std::string> &fields,
                 const std::function<std::uint32_t(const std::string &)> &findId)
{
    for (const auto &field : fields)
    {
        const auto keyId = findId(field.first);
        const auto valueId = findId(field.second);
        if (keyId == UINT32_MAX || valueId == UINT32_MAX ||
            !WriteVarUInt(stream, keyId) || !WriteVarUInt(stream, valueId))
            return false;
    }
    return true;
}

bool WriteEnrichedFields(std::ostream &stream, const std::vector<DemoTimeline::EnrichedField> &fields,
                         const std::function<std::uint32_t(const std::string &)> &findId)
{
    for (const auto &field : fields)
    {
        const auto keyId = findId(field.Name);
        const auto valueId = findId(field.Value);
        const auto layer = static_cast<std::uint8_t>(field.Layer);
        if (keyId == UINT32_MAX || valueId == UINT32_MAX ||
            layer > static_cast<std::uint8_t>(DemoTimeline::FieldLayer::Derived) ||
            !WriteVarUInt(stream, keyId) || !WriteVarUInt(stream, valueId) || !WriteValue(stream, layer))
            return false;
    }
    return true;
}

struct CacheHeader
{
    std::uint32_t Version = 0;
    std::uint64_t SourceSize = 0;
    std::int64_t SourceModified = 0;
    std::uint64_t OptionsFingerprint = 0;
    std::string SourcePath, Map, Recorder;
    int TotalTicks = 0;
    double Interval = 1.0 / 66.0;
    std::uint32_t EventCount = 0;
    std::array<std::uint32_t, DemoTimeline::CategoryCount> CategoryCounts{};
    std::vector<DemoTimeline::EventTypeInfo> EventTypes;
    bool EntityStateParsed = false;
    std::uint32_t EntityServerClassCount = 0;
    std::uint32_t EntityChangeCount = 0;
    std::uint32_t EntityPlayerCount = 0;
    std::uint32_t EntityTempEntityCount = 0;
    std::uint32_t EntitySoundCount = 0;
    std::uint32_t EntityDerivedEventCount = 0;
    std::uint32_t EntityDerivedEventMerged = 0;
    std::uint32_t EntityDerivedEventDropped = 0;
    std::uint32_t EntitySubdecodeErrors = 0;
    std::uint32_t EntityUnmappedPropertyChanges = 0;
    std::uint64_t ReadProcessingMilliseconds = 0;
    std::uint64_t CacheWriteMilliseconds = 0;
    std::uint64_t NativeParseMilliseconds = 0;
    std::uint64_t EntityParseMilliseconds = 0;
    std::uint64_t EntityFinalizeMilliseconds = 0;
    std::vector<DemoTimeline::EntityPropertyStat> EntityUnmappedProperties;
    std::string EntityStateError;
    std::vector<DemoTimeline::PlayerStateSnapshot> PlayerStates;
    std::vector<std::string> PlayerNames, WeaponValues, ConditionValues;
};

bool ReadStringVector(std::istream &stream, std::vector<std::string> &values)
{
    std::uint32_t count = 0;
    if (!ReadValue(stream, count) || count > MaxSuggestionValues) return false;
    values.clear();
    values.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i)
    {
        std::string value;
        if (!ReadString(stream, value) || value.empty()) return false;
        values.push_back(std::move(value));
    }
    return true;
}

bool WriteStringVector(std::ostream &stream, const std::vector<std::string> &values)
{
    if (values.size() > MaxSuggestionValues) return false;
    const auto count = static_cast<std::uint32_t>(values.size());
    if (!WriteValue(stream, count)) return false;
    for (const auto &value : values)
        if (!WriteString(stream, value)) return false;
    return true;
}

bool ReadHeader(std::istream &stream, CacheHeader &header, bool retainPlayerStates = true)
{
    char magic[sizeof(CacheMagic)]{};
    std::uint32_t version = 0, eventTypeCount = 0;
    if (!stream.read(magic, sizeof(magic)) || std::memcmp(magic, CacheMagic, sizeof(magic)) ||
        !ReadValue(stream, version) || version < LegacyCacheVersion || version > CacheVersion ||
        !ReadValue(stream, header.SourceSize) || !ReadValue(stream, header.SourceModified) ||
        !ReadValue(stream, header.OptionsFingerprint) || !ReadString(stream, header.SourcePath) ||
        !ReadString(stream, header.Map) || !ReadString(stream, header.Recorder) ||
        !ReadValue(stream, header.TotalTicks) || !ReadValue(stream, header.Interval) ||
        !ReadValue(stream, header.EventCount))
        return false;
    header.Version = version;
    const std::size_t storedCategoryCount = version >= DeathsCategoryCacheVersion
        ? DemoTimeline::CategoryCount : DemoTimeline::CategoryCount - 1;
    for (std::size_t i = 0; i < storedCategoryCount; ++i)
        if (!ReadValue(stream, header.CategoryCounts[i])) return false;
    if (!ReadValue(stream, eventTypeCount) || eventTypeCount > MaxEventTypes)
        return false;
    header.EventTypes.reserve(eventTypeCount);
    for (std::uint32_t i = 0; i < eventTypeCount; ++i)
    {
        DemoTimeline::EventTypeInfo item;
        std::uint8_t kind = 0, descriptorDemoCount = 0;
        if (!ReadString(stream, item.Name) || !ReadValue(stream, kind) ||
            kind > std::uint8_t(DemoTimeline::Category::Other) || !ReadValue(stream, item.Count) ||
            !ReadValue(stream, item.SeenCount) || !ReadValue(stream, descriptorDemoCount) ||
            item.Count > item.SeenCount || descriptorDemoCount > 1)
            return false;
        if (version < DeathsCategoryCacheVersion)
        {
            if (IsDeathsCategoryEventName(item.Name))
                kind = static_cast<std::uint8_t>(DemoTimeline::Category::Deaths);
            // In cache formats 20-25, Support was slot 6. The new Deaths
            // slot occupies 6, so shift the old Support/Movement/Special/Other
            // values from 6 onward by one.
            else if (kind >= 6)
                ++kind;
        }
        item.Kind = static_cast<DemoTimeline::Category>(kind);
        item.DescriptorDemoCount = descriptorDemoCount;
        header.EventTypes.push_back(std::move(item));
    }
    if (version < DeathsCategoryCacheVersion)
    {
        header.CategoryCounts.fill(0);
        for (const auto &item : header.EventTypes)
        {
            const auto category = static_cast<std::size_t>(item.Kind);
            if (category < header.CategoryCounts.size())
            {
                const std::uint64_t total = std::uint64_t(header.CategoryCounts[category]) + item.Count;
                header.CategoryCounts[category] = static_cast<std::uint32_t>((std::min)(
                    total, static_cast<std::uint64_t>((std::numeric_limits<std::uint32_t>::max)())));
            }
        }
    }
    std::uint8_t entityStateParsed = 0;
    std::uint32_t propertyStatCount = 0;
    std::uint32_t playerStateCount = 0;
    if (!ReadValue(stream, entityStateParsed) || entityStateParsed > 1 ||
        !ReadValue(stream, header.EntityServerClassCount) ||
        !ReadValue(stream, header.EntityChangeCount) ||
        !ReadValue(stream, header.EntityPlayerCount) ||
        !ReadValue(stream, header.EntityTempEntityCount) ||
        !ReadValue(stream, header.EntitySoundCount) ||
        !ReadValue(stream, header.EntityDerivedEventCount) ||
        !ReadValue(stream, header.EntityDerivedEventMerged) ||
        !ReadValue(stream, header.EntityDerivedEventDropped) ||
        !ReadValue(stream, header.EntitySubdecodeErrors) ||
        !ReadValue(stream, header.EntityUnmappedPropertyChanges) ||
        !ReadString(stream, header.EntityStateError))
        return false;
    if (version >= 23 && (!ReadValue(stream, header.EntityParseMilliseconds) ||
        !ReadValue(stream, header.EntityFinalizeMilliseconds)))
        return false;
    if (version >= NativeParseTimingCacheVersion && !ReadValue(stream, header.NativeParseMilliseconds))
        return false;
    if (version >= CacheWriteTimingCacheVersion &&
        (!ReadValue(stream, header.ReadProcessingMilliseconds) || !ReadValue(stream, header.CacheWriteMilliseconds)))
        return false;
    if (!ReadValue(stream, propertyStatCount) || propertyStatCount > MaxEntityPropertyStats)
        return false;
    header.EntityStateParsed = entityStateParsed != 0;
    if (header.EntityDerivedEventMerged > header.EntityDerivedEventCount ||
        (!header.EntityStateParsed && (header.EntityServerClassCount != 0 || propertyStatCount != 0 ||
            header.EntityUnmappedPropertyChanges != 0)))
        return false;
    header.EntityUnmappedProperties.clear();
    header.EntityUnmappedProperties.reserve(propertyStatCount);
    for (std::uint32_t i = 0; i < propertyStatCount; ++i)
    {
        DemoTimeline::EntityPropertyStat stat;
        if (!ReadString(stream, stat.Name) || stat.Name.empty() ||
            !ReadValue(stream, stat.ChangeCount) || stat.ChangeCount == 0 ||
            stat.ChangeCount > header.EntityUnmappedPropertyChanges)
            return false;
        header.EntityUnmappedProperties.push_back(std::move(stat));
    }
    if (!ReadValue(stream, playerStateCount) || playerStateCount > MaxPlayerStateChanges)
        return false;
    if (!header.EntityStateParsed && playerStateCount != 0) return false;
    if (header.EntityStateParsed && header.EntityServerClassCount == 0) return false;
    header.PlayerStates.clear();
    if (retainPlayerStates) header.PlayerStates.reserve(playerStateCount);
    int previousUserId = 0;
    int previousTick = -1;
    for (std::uint32_t i = 0; i < playerStateCount; ++i)
    {
        DemoTimeline::PlayerStateSnapshot state;
        if (!ReadValue(stream, state.UserId) || !ReadValue(stream, state.Tick) ||
            !ReadValue(stream, state.Class) || !ReadValue(stream, state.Team) ||
            !ReadValue(stream, state.Alive) || !ReadValue(stream, state.Airborne) ||
            state.UserId <= 0 || state.Tick < -1 || state.Tick > header.TotalTicks ||
            (state.Class != 255 && state.Class > 9) || (state.Team != 255 && state.Team > 3) ||
            (state.Alive != 255 && state.Alive > 1) ||
            (state.Airborne != 255 && state.Airborne > 1) ||
            state.UserId < previousUserId ||
            (state.UserId == previousUserId && state.Tick <= previousTick))
            return false;
        if (state.UserId != previousUserId) previousTick = -1;
        previousUserId = state.UserId;
        previousTick = state.Tick;
        if (retainPlayerStates) header.PlayerStates.push_back(state);
    }
    if (!ReadStringVector(stream, header.PlayerNames) || !ReadStringVector(stream, header.WeaponValues))
        return false;
    if (version >= 23 && !ReadStringVector(stream, header.ConditionValues))
        return false;
    return header.EventCount <= MaxEventCount && header.TotalTicks >= 0 &&
           header.Interval > 0.0 && header.Interval < 1.0;
}

bool ReadCacheFile(const std::filesystem::path &cacheFile, const std::filesystem::path &source,
                   DemoTimeline::Index *index, CacheHeader *metadata, std::uint64_t expectedOptionsFingerprint = 0)
{
    std::lock_guard<std::mutex> cacheLock(CacheIoMutex);
    std::error_code error;
    const auto bytes = std::filesystem::file_size(cacheFile, error);
    if (error || bytes > MaxCacheBytes)
        return false;

    std::ifstream stream(cacheFile, std::ios::binary);
    CacheHeader header;
    if (!stream || !ReadHeader(stream, header, index != nullptr))
        return false;
    if (expectedOptionsFingerprint && header.OptionsFingerprint != expectedOptionsFingerprint)
        return false;

    error.clear();
    const auto sourceSize = std::filesystem::file_size(source, error);
    if (error || sourceSize != header.SourceSize)
        return false;
    try
    {
        if (ModifiedTime(source) != header.SourceModified || PathKey(source) != PathKey(std::filesystem::u8path(header.SourcePath)))
            return false;
    }
    catch (...)
    {
        return false;
    }

    if (metadata)
        *metadata = header;
    if (!index)
        return true;

    std::uint32_t dictionaryCount = 0;
    const bool frontCodedDictionary = header.Version >= FrontCodedDictionaryCacheVersion;
    if (!(frontCodedDictionary ? ReadVarUInt(stream, dictionaryCount) : ReadValue(stream, dictionaryCount)) ||
        !dictionaryCount || dictionaryCount > MaxDictionaryStrings)
        return false;
    std::vector<std::string> dictionary;
    dictionary.reserve(dictionaryCount);
    std::string previousDictionaryValue;
    for (std::uint32_t i = 0; i < dictionaryCount; ++i)
    {
        std::string value;
        if (frontCodedDictionary)
        {
            std::uint32_t prefixLength = 0, suffixLength = 0;
            if (!ReadVarUInt(stream, prefixLength) || !ReadVarUInt(stream, suffixLength) ||
                prefixLength > previousDictionaryValue.size() ||
                suffixLength > MaxStringBytes - prefixLength)
                return false;
            value.assign(previousDictionaryValue.data(), prefixLength);
            value.resize(static_cast<std::size_t>(prefixLength) + suffixLength);
            if (suffixLength)
            {
                stream.read(&value[prefixLength], suffixLength);
                if (!stream) return false;
            }
            if ((i == 0 && prefixLength != 0) || (i != 0 && value <= previousDictionaryValue))
                return false;
        }
        else if (!ReadString(stream, value))
            return false;
        previousDictionaryValue = value;
        dictionary.push_back(std::move(value));
    }

    DemoTimeline::Index result;
    result.File = Canonical(source);
    result.Map = header.Map;
    result.Recorder = header.Recorder;
    result.TotalTicks = header.TotalTicks;
    result.Interval = header.Interval;
    result.OptionsFingerprint = header.OptionsFingerprint;
    result.EventTypes = header.EventTypes;
    result.EntityStateParsed = header.EntityStateParsed;
    result.EntityServerClassCount = header.EntityServerClassCount;
    result.EntityChangeCount = header.EntityChangeCount;
    result.EntityPlayerCount = header.EntityPlayerCount;
    result.EntityTempEntityCount = header.EntityTempEntityCount;
    result.EntitySoundCount = header.EntitySoundCount;
    result.EntityDerivedEventCount = header.EntityDerivedEventCount;
    result.EntityDerivedEventMerged = header.EntityDerivedEventMerged;
    result.EntityDerivedEventDropped = header.EntityDerivedEventDropped;
    result.EntitySubdecodeErrors = header.EntitySubdecodeErrors;
    result.EntityUnmappedPropertyChanges = header.EntityUnmappedPropertyChanges;
    result.ReadProcessingMilliseconds = header.ReadProcessingMilliseconds;
    result.NativeParseMilliseconds = header.NativeParseMilliseconds;
    result.EntityParseMilliseconds = header.EntityParseMilliseconds;
    result.EntityFinalizeMilliseconds = header.EntityFinalizeMilliseconds;
    result.EntityUnmappedProperties = header.EntityUnmappedProperties;
    result.EntityStateError = header.EntityStateError;
    result.PlayerStates = header.PlayerStates;
    result.PlayerNames = header.PlayerNames;
    result.WeaponValues = header.WeaponValues;
    result.ConditionValues = header.ConditionValues;
    result.Events.reserve(header.EventCount);
    for (std::uint32_t i = 0; i < header.EventCount; ++i)
    {
        DemoTimeline::Event event;
        std::uint8_t kind = 0, recorderDeath = 0;
        std::uint32_t nameIndex = 0, summaryIndex = 0;
        std::uint32_t rawFields = 0, enrichedFields = 0;
        const bool compact = header.Version >= CompactEventsCacheVersion;
        if (compact)
        {
            std::uint32_t encodedTick = 0;
            std::uint8_t flags = 0;
            if (!ReadVarUInt(stream, encodedTick) || !DecodeSignedVarInt(encodedTick, event.Tick) ||
                !ReadValue(stream, flags) || (flags & 0x70u) ||
                !ReadVarUInt(stream, nameIndex) || !ReadVarUInt(stream, summaryIndex) ||
                !ReadVarUInt(stream, rawFields) || !ReadVarUInt(stream, enrichedFields))
                return false;
            kind = flags & 0x0fu;
            recorderDeath = (flags & 0x80u) ? 1 : 0;
        }
        else if (!ReadValue(stream, event.Tick) || !ReadValue(stream, kind) ||
            !ReadValue(stream, recorderDeath) || !ReadValue(stream, nameIndex) || !ReadValue(stream, summaryIndex) ||
            !ReadValue(stream, rawFields) || !ReadValue(stream, enrichedFields))
            return false;
        if (kind > std::uint8_t(DemoTimeline::Category::Other) ||
            nameIndex >= dictionary.size() || summaryIndex >= dictionary.size() ||
            std::uint64_t(rawFields) + enrichedFields > MaxFieldsPerEvent)
            return false;
        if (header.Version < DeathsCategoryCacheVersion)
        {
            if (IsDeathsCategoryEventName(dictionary[nameIndex]))
                kind = static_cast<std::uint8_t>(DemoTimeline::Category::Deaths);
            else if (kind >= 6)
                ++kind;
        }
        event.Kind = static_cast<DemoTimeline::Category>(kind);
        event.RecorderDeath = recorderDeath != 0;
        event.Name = dictionary[nameIndex];
        event.Summary = dictionary[summaryIndex];
        if (!ReadFields(stream, rawFields, dictionary, event.Fields, compact))
            return false;
        event.EnrichedFields.reserve(enrichedFields);
        for (std::uint32_t fieldIndex = 0; fieldIndex < enrichedFields; ++fieldIndex)
        {
            std::uint32_t keyIndex = 0, valueIndex = 0;
            std::uint8_t layer = 0;
            if (!ReadCacheUInt(stream, keyIndex, compact) || !ReadCacheUInt(stream, valueIndex, compact) ||
                !ReadValue(stream, layer) ||
                keyIndex >= dictionary.size() || valueIndex >= dictionary.size() ||
                layer > static_cast<std::uint8_t>(DemoTimeline::FieldLayer::Derived))
                return false;
            event.EnrichedFields.push_back({dictionary[keyIndex], dictionary[valueIndex],
                static_cast<DemoTimeline::FieldLayer>(layer)});
        }
        result.Events.push_back(std::move(event));
    }
    if (!stream)
        return false;
    *index = std::move(result);
    return true;
}

bool WriteCacheFile(const std::filesystem::path &cacheFile, const DemoTimeline::Index &index,
                    std::string *failureReason)
{
    std::lock_guard<std::mutex> cacheLock(CacheIoMutex);
    const auto cacheWriteStart = std::chrono::steady_clock::now();
    if (failureReason) failureReason->clear();
    auto fail = [&](const std::string &reason) {
        if (failureReason) *failureReason = reason;
        return false;
    };
    if (!index.Error.empty()) return fail("Index contains an error: " + index.Error);
    if (index.Events.size() > MaxEventCount)
        return fail("Cache event limit exceeded: " + std::to_string(index.Events.size()) + " > " + std::to_string(MaxEventCount));
    if (index.EventTypes.size() > MaxEventTypes)
        return fail("Cache event-type limit exceeded: " + std::to_string(index.EventTypes.size()) + " > " + std::to_string(MaxEventTypes));

    std::error_code error;
    std::filesystem::create_directories(cacheFile.parent_path(), error);
    if (error)
        return fail("Cannot create cache directory: " + error.message());

    const auto source = Canonical(index.File);
    const auto size = std::filesystem::file_size(source, error);
    if (error)
        return fail("Cannot read source demo size: " + error.message());
    std::int64_t modified = 0;
    try { modified = ModifiedTime(source); }
    catch (const std::exception &e) { return fail(std::string("Cannot read source demo timestamp: ") + e.what()); }
    catch (...) { return fail("Cannot read source demo timestamp."); }

    std::deque<std::string> dictionary(1);
    std::unordered_map<std::string_view, std::uint32_t> dictionaryIds;
    dictionaryIds.emplace(std::string_view(dictionary.front()), 0);
    auto intern = [&](const std::string &value) -> std::uint32_t {
        auto found = dictionaryIds.find(std::string_view(value));
        if (found != dictionaryIds.end()) return found->second;
        if (dictionary.size() >= MaxDictionaryStrings) return UINT32_MAX;
        const auto id = static_cast<std::uint32_t>(dictionary.size());
        dictionary.emplace_back(value);
        dictionaryIds.emplace(std::string_view(dictionary.back()), id);
        return id;
    };
    auto findId = [&](const std::string &value) -> std::uint32_t {
        auto found = dictionaryIds.find(std::string_view(value));
        return found == dictionaryIds.end() ? UINT32_MAX : found->second;
    };
    std::array<std::uint32_t, DemoTimeline::CategoryCount> categoryCounts{};
    for (std::size_t eventIndex = 0; eventIndex < index.Events.size(); ++eventIndex)
    {
        const auto &event = index.Events[eventIndex];
        const auto category = static_cast<std::size_t>(event.Kind);
        if (category >= categoryCounts.size())
            return fail("Event " + std::to_string(eventIndex) + " (" + event.Name + ") has an invalid category.");
        ++categoryCounts[category];
        if (intern(event.Name) == UINT32_MAX || intern(event.Summary) == UINT32_MAX)
            return fail("Cache string dictionary limit exceeded at event " + std::to_string(eventIndex) + " (" + event.Name + ").");
        for (const auto &field : event.Fields)
        {
            if (intern(field.first) == UINT32_MAX || intern(field.second) == UINT32_MAX)
                return fail("Cache string dictionary limit exceeded at raw field '" + field.first + "' in event " + event.Name + ".");
        }
        for (const auto &field : event.EnrichedFields)
        {
            if (intern(field.Name) == UINT32_MAX || intern(field.Value) == UINT32_MAX)
                return fail("Cache string dictionary limit exceeded at enriched field '" + field.Name + "' in event " + event.Name + ".");
            if (static_cast<std::uint8_t>(field.Layer) > static_cast<std::uint8_t>(DemoTimeline::FieldLayer::Derived))
                return fail("Event " + event.Name + " has an invalid enriched-field layer.");
        }
    }

    // Sort the dictionary before assigning IDs. Front-coding adjacent strings
    // then stores only their differing suffixes, while the in-memory index and
    // all event fields remain unchanged.
    std::sort(dictionary.begin(), dictionary.end());
    dictionaryIds.clear();
    for (std::uint32_t i = 0; i < dictionary.size(); ++i)
        dictionaryIds.emplace(std::string_view(dictionary[i]), i);

    auto temporary = cacheFile;
    temporary += ".tmp";
    std::filesystem::remove(temporary, error);
    std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
    if (!stream)
        return fail("Cannot open temporary cache file for writing: " + temporary.string());
    auto failTemp = [&](const std::string &reason) {
        stream.close();
        std::error_code removeError;
        std::filesystem::remove(temporary, removeError);
        return fail(reason);
    };

    const auto sourcePath = PathText(source);
    const auto eventCount = static_cast<std::uint32_t>(index.Events.size());
    const auto eventTypeCount = static_cast<std::uint32_t>(index.EventTypes.size());
    stream.write(CacheMagic, sizeof(CacheMagic));
    const std::uint64_t sourceSize = size;
    if (!WriteValue(stream, CacheVersion) || !WriteValue(stream, sourceSize) ||
        !WriteValue(stream, modified) || !WriteValue(stream, index.OptionsFingerprint) ||
        !WriteString(stream, sourcePath) || !WriteString(stream, index.Map) || !WriteString(stream, index.Recorder) ||
        !WriteValue(stream, index.TotalTicks) || !WriteValue(stream, index.Interval) || !WriteValue(stream, eventCount))
        return failTemp("Failed while writing the cache header.");
    for (auto count : categoryCounts)
        if (!WriteValue(stream, count)) return failTemp("Failed while writing cache category counts.");
    if (!WriteValue(stream, eventTypeCount)) return failTemp("Failed while writing the cache event-type count.");
    for (std::size_t typeIndex = 0; typeIndex < index.EventTypes.size(); ++typeIndex)
    {
        const auto &item = index.EventTypes[typeIndex];
        const auto category = static_cast<std::size_t>(item.Kind);
        if (item.Name.empty() || category >= DemoTimeline::CategoryCount ||
            item.Count > item.SeenCount || item.DescriptorDemoCount > 1)
            return failTemp("Invalid event-type metadata at entry " + std::to_string(typeIndex) + " ('" + item.Name + "'): count=" +
                std::to_string(item.Count) + ", seen=" + std::to_string(item.SeenCount) + ", descriptor demos=" +
                std::to_string(item.DescriptorDemoCount) + ".");
        const auto kind = static_cast<std::uint8_t>(item.Kind);
        const auto descriptorDemoCount = static_cast<std::uint8_t>(item.DescriptorDemoCount);
        if (!WriteString(stream, item.Name) || !WriteValue(stream, kind) ||
            !WriteValue(stream, item.Count) || !WriteValue(stream, item.SeenCount) ||
            !WriteValue(stream, descriptorDemoCount))
            return failTemp("Failed while writing event-type metadata for '" + item.Name + "'.");
    }

    const std::uint8_t entityStateParsed = index.EntityStateParsed ? 1 : 0;
    if (index.PlayerStates.size() > MaxPlayerStateChanges)
        return failTemp("Player-state transition limit exceeded: " + std::to_string(index.PlayerStates.size()) + ".");
    const auto playerStateCount = static_cast<std::uint32_t>(index.PlayerStates.size());
    if (index.EntityUnmappedProperties.size() > MaxEntityPropertyStats)
        return failTemp("Entity-property coverage list exceeds its limit: " +
            std::to_string(index.EntityUnmappedProperties.size()) + ".");
    if (index.EntityDerivedEventMerged > index.EntityDerivedEventCount ||
        (!index.EntityStateParsed && (playerStateCount != 0 || !index.EntityUnmappedProperties.empty() ||
            index.EntityUnmappedPropertyChanges != 0)) ||
        (index.EntityStateParsed && index.EntityServerClassCount == 0))
        return failTemp("Inconsistent entity-state metadata (parsed=" + std::to_string(entityStateParsed) +
            ", server classes=" + std::to_string(index.EntityServerClassCount) +
            ", player snapshots=" + std::to_string(playerStateCount) + ").");
    if (!WriteValue(stream, entityStateParsed) ||
        !WriteValue(stream, index.EntityServerClassCount) ||
        !WriteValue(stream, index.EntityChangeCount) ||
        !WriteValue(stream, index.EntityPlayerCount) ||
        !WriteValue(stream, index.EntityTempEntityCount) ||
        !WriteValue(stream, index.EntitySoundCount) ||
        !WriteValue(stream, index.EntityDerivedEventCount) ||
        !WriteValue(stream, index.EntityDerivedEventMerged) ||
        !WriteValue(stream, index.EntityDerivedEventDropped) ||
        !WriteValue(stream, index.EntitySubdecodeErrors) ||
        !WriteValue(stream, index.EntityUnmappedPropertyChanges) ||
        !WriteString(stream, index.EntityStateError) ||
        !WriteValue(stream, index.EntityParseMilliseconds) ||
        !WriteValue(stream, index.EntityFinalizeMilliseconds) ||
        !WriteValue(stream, index.NativeParseMilliseconds))
        return failTemp("Failed while writing entity-state metadata.");
    if (!WriteValue(stream, index.ReadProcessingMilliseconds))
        return failTemp("Failed while writing read-processing timing.");
    const std::streampos cacheWriteMillisecondsPosition = stream.tellp();
    if (cacheWriteMillisecondsPosition < std::streampos(0) || !WriteValue(stream, std::uint64_t(0)))
        return failTemp("Failed while writing cache-write timing placeholder.");
    const auto propertyStatCount = static_cast<std::uint32_t>(index.EntityUnmappedProperties.size());
    if (!WriteValue(stream, propertyStatCount))
        return failTemp("Failed while writing entity-property coverage count.");
    for (std::size_t i = 0; i < index.EntityUnmappedProperties.size(); ++i)
    {
        const auto &stat = index.EntityUnmappedProperties[i];
        if (stat.Name.empty() || stat.ChangeCount == 0 ||
            stat.ChangeCount > index.EntityUnmappedPropertyChanges)
            return failTemp("Invalid entity-property coverage entry " + std::to_string(i) + ".");
        if (!WriteString(stream, stat.Name) || !WriteValue(stream, stat.ChangeCount))
            return failTemp("Failed while writing entity-property coverage entry " + std::to_string(i) + ".");
    }
    if (!WriteValue(stream, playerStateCount))
        return failTemp("Failed while writing player-state transition count.");
    int previousUserId = 0;
    int previousTick = -1;
    for (std::size_t stateIndex = 0; stateIndex < index.PlayerStates.size(); ++stateIndex)
    {
        const auto &state = index.PlayerStates[stateIndex];
        const bool valid = state.UserId > 0 && state.Tick >= -1 && state.Tick <= index.TotalTicks &&
            (state.Class == 255 || state.Class <= 9) && (state.Team == 255 || state.Team <= 3) &&
            (state.Alive == 255 || state.Alive <= 1) && (state.Airborne == 255 || state.Airborne <= 1) &&
            state.UserId >= previousUserId && !(state.UserId == previousUserId && state.Tick <= previousTick);
        if (!valid)
            return failTemp("Invalid player-state snapshot " + std::to_string(stateIndex) + ": userid=" +
                std::to_string(state.UserId) + ", tick=" + std::to_string(state.Tick) + "/" +
                std::to_string(index.TotalTicks) + ", class=" + std::to_string(state.Class) +
                ", team=" + std::to_string(state.Team) + ", alive=" + std::to_string(state.Alive) +
                ", airborne=" + std::to_string(state.Airborne) + ", previous userid/tick=" +
                std::to_string(previousUserId) + "/" + std::to_string(previousTick) + ".");
        if (!WriteValue(stream, state.UserId) || !WriteValue(stream, state.Tick) ||
            !WriteValue(stream, state.Class) || !WriteValue(stream, state.Team) ||
            !WriteValue(stream, state.Alive) || !WriteValue(stream, state.Airborne))
            return failTemp("Failed while writing player-state snapshot " + std::to_string(stateIndex) + ".");
        if (state.UserId != previousUserId) previousTick = -1;
        previousUserId = state.UserId;
        previousTick = state.Tick;
    }
    if (!WriteStringVector(stream, index.PlayerNames) || !WriteStringVector(stream, index.WeaponValues) ||
        !WriteStringVector(stream, index.ConditionValues))
        return failTemp("Failed while writing player/weapon/condition suggestion lists.");
    const auto dictionaryCount = static_cast<std::uint32_t>(dictionary.size());
    if (!WriteVarUInt(stream, dictionaryCount))
        return failTemp("Failed while writing the cache string-dictionary count.");
    std::string previousDictionaryValue;
    for (const auto &value : dictionary)
    {
        std::size_t prefixLength = 0;
        const std::size_t maxPrefix = (std::min)(previousDictionaryValue.size(), value.size());
        while (prefixLength < maxPrefix && previousDictionaryValue[prefixLength] == value[prefixLength])
            ++prefixLength;
        const auto prefix = static_cast<std::uint32_t>(prefixLength);
        const auto suffix = static_cast<std::uint32_t>(value.size() - prefixLength);
        if (!WriteVarUInt(stream, prefix) || !WriteVarUInt(stream, suffix) ||
            (suffix && !stream.write(value.data() + prefixLength, suffix)))
            return failTemp("Failed while writing the front-coded cache string dictionary.");
        previousDictionaryValue = value;
    }

    for (std::size_t eventIndex = 0; eventIndex < index.Events.size(); ++eventIndex)
    {
        const auto &event = index.Events[eventIndex];
        const auto kind = static_cast<std::uint8_t>(event.Kind);
        const std::uint8_t recorderDeath = event.RecorderDeath ? 1 : 0;
        const auto rawFields = static_cast<std::uint32_t>(event.Fields.size());
        const auto enrichedFields = static_cast<std::uint32_t>(event.EnrichedFields.size());
        const std::uint64_t totalFields = std::uint64_t(rawFields) + enrichedFields;
        const auto nameId = findId(event.Name);
        const auto summaryId = findId(event.Summary);
        if (totalFields > MaxFieldsPerEvent)
            return failTemp("Event field limit exceeded for '" + event.Name + "' at tick " +
                std::to_string(event.Tick) + ": " + std::to_string(totalFields) + " > " + std::to_string(MaxFieldsPerEvent) + ".");
        if (nameId == UINT32_MAX || summaryId == UINT32_MAX)
            return failTemp("Event name/summary missing from cache dictionary for '" + event.Name + "'.");
        const std::uint8_t eventFlags = static_cast<std::uint8_t>(kind | (recorderDeath ? 0x80u : 0u));
        if (!WriteVarUInt(stream, EncodeSignedVarInt(event.Tick)) || !WriteValue(stream, eventFlags) ||
            !WriteVarUInt(stream, nameId) || !WriteVarUInt(stream, summaryId) ||
            !WriteVarUInt(stream, rawFields) || !WriteVarUInt(stream, enrichedFields) ||
            !WriteFields(stream, event.Fields, findId) ||
            !WriteEnrichedFields(stream, event.EnrichedFields, findId))
            return failTemp("Failed while writing event " + std::to_string(eventIndex) + " ('" + event.Name + "') at tick " +
                std::to_string(event.Tick) + ".");
    }
    stream.flush();
    if (!stream)
    {
        stream.close();
        std::filesystem::remove(temporary, error);
        return fail("The cache file could not be flushed to disk (disk space or filesystem error).");
    }
    const std::streampos cacheEndPosition = stream.tellp();
    const auto cacheWriteMilliseconds = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - cacheWriteStart).count());
    stream.seekp(cacheWriteMillisecondsPosition);
    if (!stream || !WriteValue(stream, cacheWriteMilliseconds))
    {
        stream.close();
        std::filesystem::remove(temporary, error);
        return fail("The cache-write timing could not be recorded.");
    }
    stream.seekp(cacheEndPosition);
    stream.flush();
    const bool ok = bool(stream);
    stream.close();
    if (!ok)
    {
        std::filesystem::remove(temporary, error);
        return fail("The cache file could not be finalized on disk (disk space or filesystem error).");
    }
    std::filesystem::remove(cacheFile, error);
    if (error)
    {
        const std::string message = error.message();
        std::error_code cleanupError;
        std::filesystem::remove(temporary, cleanupError);
        return fail("Cannot replace the previous cache file: " + message);
    }
    error.clear();
    std::filesystem::rename(temporary, cacheFile, error);
    if (error)
    {
        std::filesystem::remove(temporary, error);
        return fail("Cannot rename the temporary cache file: " + error.message());
    }
    return true;
}

std::string Lower(std::string value)
{
    for (auto &c : value)
        if ('A' <= c && c <= 'Z')
            c = char(c - 'A' + 'a');
    return value;
}

bool IsWeaponSuggestionValue(const std::string &value)
{
    // player_death.weapon can contain a kill-icon token rather than an actual
    // weapon classname. For example, deflect_rocket describes how the kill
    // happened; presenting it as "Deflect Rocket" makes the weapon catalogue
    // misleading. Keep the original field in the index/search data, but omit
    // these deflection kill-icon values from weapon-name suggestions.
    std::string compact = Lower(value);
    compact.erase(std::remove_if(compact.begin(), compact.end(), [](unsigned char c) {
        return c == ' ' || c == '_' || c == '-' || c == '\t';
    }), compact.end());
    if (compact.empty()) return false;
    // "Deflector" can be a real item label; only filter the kill-icon family
    // whose names begin with "deflect" followed by a projectile descriptor.
    return compact == "deflector" || compact.compare(0, 7, "deflect") != 0;
}

std::uint64_t SearchFilterFingerprint(const SearchFilters &filters)
{
    std::uint64_t hash = 14695981039346656037ull;
    auto add = [&](const std::string &value) {
        for (unsigned char c : value) { hash ^= c; hash *= 1099511628211ull; }
        hash ^= 0xff; hash *= 1099511628211ull;
    };
    add(filters.Text); add(filters.Demo); add(filters.Map); add(filters.Event);
    add(filters.SourceRoot.empty() ? std::string() : PathKey(filters.SourceRoot));
    add(filters.Player); add(filters.Weapon); add(filters.AttackerClass); add(filters.VictimClass);
    add(filters.AssisterClass); add(filters.AttackerTeam); add(filters.VictimTeam); add(filters.AssisterTeam);
    add(filters.SpecialKill); add(filters.DeathType); add(filters.DeathCritical); add(filters.Condition);
    add(filters.MedigunType); add(filters.Moment); add(filters.PlayerClass); add(filters.PlayerTeam);
    hash ^= filters.AirshotsOnly ? 1 : 0; hash *= 1099511628211ull;
    add(filters.Attacker); add(filters.Victim); add(filters.Assister);
    for (bool enabled : filters.Categories) { hash ^= enabled ? 1 : 0; hash *= 1099511628211ull; }
    hash ^= filters.RecorderDeathsOnly ? 1 : 0; hash *= 1099511628211ull;
    hash ^= static_cast<std::uint32_t>(filters.MinTick); hash *= 1099511628211ull;
    hash ^= static_cast<std::uint32_t>(filters.MaxTick); hash *= 1099511628211ull;
    return hash;
}

} // namespace

const char *StateName(EntryState state)
{
    switch (state)
    {
    case EntryState::Discovered: return "Not indexed";
    case EntryState::Indexed: return "Indexed";
    case EntryState::Stale: return "Needs re-index";
    case EntryState::Indexing: return "Indexing";
    case EntryState::Failed: return "Failed";
    case EntryState::Missing: return "Missing";
    }
    return "Unknown";
}

Library::~Library()
{
    Cancel();
    if (m_Worker.valid())
        m_Worker.wait();
}

void Library::Initialize(const std::filesystem::path &cacheDirectory)
{
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (!m_CacheDirectory.empty())
            return;
        m_CacheDirectory = cacheDirectory;
    }
    std::error_code error;
    std::filesystem::create_directories(cacheDirectory, error);
    LoadManifest();
    LoadIndexSelection();
    LoadIndexOptions();
}

void Library::LoadManifest()
{
    std::ifstream stream(m_CacheDirectory / "library.roots", std::ios::binary);
    if (!stream)
        return;
    char magic[sizeof(ManifestMagic)]{};
    std::uint32_t count = 0;
    if (!stream.read(magic, sizeof(magic)) || std::memcmp(magic, ManifestMagic, sizeof(magic)) ||
        !ReadValue(stream, count) || count > 4096)
        return;
    std::vector<std::filesystem::path> roots;
    for (std::uint32_t i = 0; i < count; ++i)
    {
        std::string value;
        if (!ReadString(stream, value))
            return;
        roots.push_back(std::filesystem::u8path(value));
    }
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_Roots = std::move(roots);
}

void Library::SaveManifest() const
{
    std::vector<std::filesystem::path> roots;
    std::filesystem::path directory;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        roots = m_Roots;
        directory = m_CacheDirectory;
    }
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (error)
        return;
    auto temporary = directory / "library.roots.tmp";
    std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
    if (!stream)
        return;
    stream.write(ManifestMagic, sizeof(ManifestMagic));
    const auto count = static_cast<std::uint32_t>(roots.size());
    if (!WriteValue(stream, count))
        return;
    for (const auto &root : roots)
        if (!WriteString(stream, PathText(root)))
            return;
    stream.close();
    if (!stream)
        return;
    auto destination = directory / "library.roots";
    std::filesystem::remove(destination, error);
    error.clear();
    std::filesystem::rename(temporary, destination, error);
}

void Library::LoadIndexSelection()
{
    std::ifstream stream(m_CacheDirectory / "library.index-selection", std::ios::binary);
    if (!stream) return;
    char magic[sizeof(SelectionMagic)]{};
    std::uint32_t count = 0;
    if (!stream.read(magic, sizeof(magic)) || std::memcmp(magic, SelectionMagic, sizeof(magic)) ||
        !ReadValue(stream, count) || count > 1000000)
        return;
    std::unordered_set<std::string> disabled;
    for (std::uint32_t i = 0; i < count; ++i)
    {
        std::string path;
        if (!ReadString(stream, path)) return;
        disabled.insert(PathKey(std::filesystem::u8path(path)));
    }
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_DisabledIndexFiles = std::move(disabled);
}

void Library::SaveIndexSelection() const
{
    std::unordered_set<std::string> disabled;
    std::filesystem::path directory;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        disabled = m_DisabledIndexFiles;
        directory = m_CacheDirectory;
    }
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (error) return;
    const auto temporary = directory / "library.index-selection.tmp";
    std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
    if (!stream) return;
    stream.write(SelectionMagic, sizeof(SelectionMagic));
    const auto count = static_cast<std::uint32_t>(disabled.size());
    if (!WriteValue(stream, count)) return;
    std::vector<std::string> ordered(disabled.begin(), disabled.end());
    std::sort(ordered.begin(), ordered.end());
    for (const auto &path : ordered)
        if (!WriteString(stream, path)) return;
    stream.close();
    if (!stream) return;
    const auto destination = directory / "library.index-selection";
    std::filesystem::remove(destination, error);
    error.clear();
    std::filesystem::rename(temporary, destination, error);
}

void Library::LoadIndexOptions()
{
    std::filesystem::path directory;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        directory = m_CacheDirectory;
    }
    std::ifstream stream(directory / "library.index-options", std::ios::binary);
    if (!stream) return;
    const char magic[8] = {'H', 'L', 'I', 'D', 'X', 'O', 'P', 'T'};
    char actual[8]{};
    std::uint32_t version = 0;
    if (!stream.read(actual, sizeof(actual)) || std::memcmp(actual, magic, sizeof(magic)) ||
        !ReadValue(stream, version) || version < 1 || version > 6) return;

    DemoTimeline::IndexOptions options;
    const std::size_t storedCategoryCount = version >= 6 ? DemoTimeline::CategoryCount :
        version >= 3 ? DemoTimeline::CategoryCount - 1 : 9;
    const std::size_t optionCount = 3 + (version >= 4 ? 1 : 0) + (version >= 6 ? 1 : 0);
    std::uint8_t values[DemoTimeline::CategoryCount + 5]{};
    if (!stream.read(reinterpret_cast<char *>(values),
        static_cast<std::streamsize>(storedCategoryCount + optionCount))) return;

    if (version >= 6)
    {
        for (std::size_t i = 0; i < DemoTimeline::CategoryCount; ++i)
            options.Categories[i] = values[i] != 0;
    }
    else if (version >= 5)
    {
        // v5 stored: Status, Rounds, Objectives, Players, Buildings, Combat,
        // Support, Movement, Special, Other. Deaths now has its own slot.
        for (std::size_t i = 0; i < 6; ++i) options.Categories[i] = values[i] != 0;
        options.Categories[6] = true;
        for (std::size_t i = 6; i < storedCategoryCount; ++i)
            options.Categories[i + 1] = values[i] != 0;
    }
    else
    {
        // Older files put Deaths in slot 0 and did not have Status effects.
        options.Categories[0] = true;
        options.Categories[1] = values[1] != 0;
        options.Categories[2] = values[2] != 0;
        options.Categories[3] = values[3] != 0;
        options.Categories[4] = values[4] != 0;
        options.Categories[5] = values[5] != 0;
        options.Categories[6] = values[0] != 0;
        for (std::size_t i = 6; i < storedCategoryCount; ++i)
            options.Categories[i + 1] = values[i] != 0;
        if (storedCategoryCount == 9) options.Categories[10] = true;
    }

    const std::size_t optionOffset = storedCategoryCount;
    options.IncludeRoutineDamage = values[optionOffset] != 0;
    options.IncludeRoutineHealing = values[optionOffset + 1] != 0;
    options.IncludeFrequentEvents = values[optionOffset + 2] != 0;
    options.EnableNetworkReconstruction = version < 4 || values[optionOffset + 3] != 0;
    options.CollectPropertyCoverageDiagnostics = version >= 6 && values[optionOffset + 4] != 0;
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_IndexOptions = options;
    ++m_CatalogGeneration;
    m_NetworkDiagnosticsDirty = true;
}

void Library::SaveIndexOptions() const
{
    std::filesystem::path directory;
    DemoTimeline::IndexOptions options;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        directory = m_CacheDirectory;
        options = m_IndexOptions;
    }
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (error) return;

    const auto temporary = directory / "library.index-options.tmp";
    std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
    if (!stream) return;
    const char magic[8] = {'H', 'L', 'I', 'D', 'X', 'O', 'P', 'T'};
    const std::uint32_t version = 6;
    const std::uint8_t values[DemoTimeline::CategoryCount + 5] = {
        std::uint8_t(options.Categories[0]), std::uint8_t(options.Categories[1]),
        std::uint8_t(options.Categories[2]), std::uint8_t(options.Categories[3]),
        std::uint8_t(options.Categories[4]), std::uint8_t(options.Categories[5]),
        std::uint8_t(options.Categories[6]), std::uint8_t(options.Categories[7]),
        std::uint8_t(options.Categories[8]), std::uint8_t(options.Categories[9]),
        std::uint8_t(options.Categories[10]),
        std::uint8_t(options.IncludeRoutineDamage),
        std::uint8_t(options.IncludeRoutineHealing), std::uint8_t(options.IncludeFrequentEvents),
        std::uint8_t(options.EnableNetworkReconstruction),
        std::uint8_t(options.CollectPropertyCoverageDiagnostics)
    };
    stream.write(magic, sizeof(magic));
    if (!WriteValue(stream, version)) return;
    stream.write(reinterpret_cast<const char *>(values), sizeof(values));
    stream.close();
    if (!stream) return;

    const auto destination = directory / "library.index-options";
    std::filesystem::remove(destination, error);
    error.clear();
    std::filesystem::rename(temporary, destination, error);
    if (error) std::filesystem::remove(temporary, error);
}

DemoTimeline::IndexOptions Library::GetIndexOptions() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_IndexOptions;
}

void Library::SetIndexOptions(const DemoTimeline::IndexOptions &options)
{
    if (IsBusy()) return;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_IndexOptions.Fingerprint() == options.Fingerprint()) return;
        m_IndexOptions = options;
        ++m_CatalogGeneration;
        m_NetworkDiagnosticsDirty = true;
        m_SearchSessionIndex.reset();
        m_SearchSessionEntryIndex = static_cast<std::size_t>(-1);
    }
    SaveIndexOptions();
    Refresh();
}

std::vector<DemoTimeline::EventTypeInfo> Library::EventCatalog(const std::filesystem::path &sourceRoot) const
{
    const auto scopeKey = sourceRoot.empty() ? std::string() : PathKey(sourceRoot);
    std::vector<Entry> entries;
    std::filesystem::path cacheDirectory;
    std::uint64_t generation = 0;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        generation = m_CatalogGeneration;
        auto cached = m_EventCatalogs.find(scopeKey);
        if (cached != m_EventCatalogs.end() && cached->second.first == generation)
            return cached->second.second;
        entries = m_Entries;
        cacheDirectory = m_CacheDirectory;
    }
    const auto fingerprint = GetIndexOptions().Fingerprint();
    std::map<std::string, DemoTimeline::EventTypeInfo> merged;
    for (const auto &entry : entries)
    {
        if (entry.State != EntryState::Indexed ||
            (!scopeKey.empty() && PathKey(entry.SourceRoot) != scopeKey))
            continue;
        CacheHeader header;
        if (!ReadCacheFile(CacheFile(cacheDirectory, entry.File), entry.File, nullptr, &header, fingerprint))
            continue;
        for (const auto &item : header.EventTypes)
        {
            auto &target = merged[item.Name];
            target.Name = item.Name;
            target.Kind = item.Kind;
            auto addSaturated = [](std::uint32_t &total, std::uint32_t value) {
                total = value > (std::numeric_limits<std::uint32_t>::max)() - total
                    ? (std::numeric_limits<std::uint32_t>::max)() : total + value;
            };
            addSaturated(target.Count, item.Count);
            addSaturated(target.SeenCount, item.SeenCount);
            addSaturated(target.DescriptorDemoCount, item.DescriptorDemoCount);
        }
    }
    std::vector<DemoTimeline::EventTypeInfo> result;
    result.reserve(merged.size());
    for (auto &item : merged) result.push_back(std::move(item.second));
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_CatalogGeneration == generation)
            m_EventCatalogs[scopeKey] = std::make_pair(generation, result);
    }
    return result;
}

NetworkDiagnosticsSummary Library::NetworkDiagnostics() const
{
    std::vector<Entry> entries;
    std::filesystem::path cacheDirectory;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (!m_NetworkDiagnosticsDirty) return m_NetworkDiagnostics;
        entries = m_Entries;
        cacheDirectory = m_CacheDirectory;
    }

    NetworkDiagnosticsSummary result;
    std::map<std::string, std::uint64_t> properties;
    const auto fingerprint = GetIndexOptions().Fingerprint();
    auto add = [](std::uint64_t &total, std::uint64_t value) {
        total = value > (std::numeric_limits<std::uint64_t>::max)() - total
            ? (std::numeric_limits<std::uint64_t>::max)() : total + value;
    };
    for (const auto &entry : entries)
    {
        if (entry.State != EntryState::Indexed) continue;
        CacheHeader header;
        if (!ReadCacheFile(CacheFile(cacheDirectory, entry.File), entry.File, nullptr, &header, fingerprint))
            continue;
        add(result.IndexedDemos, 1);
        add(result.ReadProcessingMilliseconds, header.ReadProcessingMilliseconds);
        add(result.CacheWriteMilliseconds, header.CacheWriteMilliseconds);
        add(result.NativeParseMilliseconds, header.NativeParseMilliseconds);
        if (!header.EntityStateParsed)
        {
            if (header.EntityStateError == DemoTimeline::NetworkReconstructionDisabledMessage)
                add(result.DisabledDemos, 1);
            else
                add(result.UnavailableDemos, 1);
            continue;
        }
        add(result.ParsedDemos, 1);
        add(result.ServerClasses, header.EntityServerClassCount);
        add(result.EntityChanges, header.EntityChangeCount);
        add(result.TrackedPlayers, header.EntityPlayerCount);
        add(result.DerivedEventsGenerated, header.EntityDerivedEventCount);
        add(result.DerivedEventsMerged, header.EntityDerivedEventMerged);
        add(result.DerivedEventsDropped, header.EntityDerivedEventDropped);
        add(result.TemporaryEntitiesDecoded, header.EntityTempEntityCount);
        add(result.SoundsDecoded, header.EntitySoundCount);
        add(result.SubdecodeWarnings, header.EntitySubdecodeErrors);
        add(result.UnmappedPropertyChanges, header.EntityUnmappedPropertyChanges);
        add(result.NetworkParseMilliseconds, header.EntityParseMilliseconds);
        add(result.NetworkFinalizeMilliseconds, header.EntityFinalizeMilliseconds);
        for (const auto &property : header.EntityUnmappedProperties)
            add(properties[property.Name], property.ChangeCount);
    }

    std::vector<std::pair<std::string, std::uint64_t>> ranked(properties.begin(), properties.end());
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto &a, const auto &b) {
        if (a.second != b.second) return a.second > b.second;
        return a.first < b.first;
    });
    const std::size_t propertyLimit = (std::min)(ranked.size(), std::size_t(12));
    result.UnmappedProperties.reserve(propertyLimit);
    for (std::size_t i = 0; i < propertyLimit; ++i)
    {
        DemoTimeline::EntityPropertyStat item;
        item.Name = ranked[i].first;
        item.ChangeCount = static_cast<std::uint32_t>((std::min)(ranked[i].second,
            static_cast<std::uint64_t>((std::numeric_limits<std::uint32_t>::max)())));
        result.UnmappedProperties.push_back(std::move(item));
    }

    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_NetworkDiagnostics = result;
        m_NetworkDiagnosticsDirty = false;
    }
    return result;
}

SuggestionCatalog Library::AutocompleteCatalog(const std::filesystem::path &sourceRoot) const
{
    const auto scopeKey = sourceRoot.empty() ? std::string() : PathKey(sourceRoot);
    std::vector<Entry> entries;
    std::filesystem::path cacheDirectory;
    std::uint64_t generation = 0;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        generation = m_CatalogGeneration;
        auto cached = m_AutocompleteCatalogs.find(scopeKey);
        if (cached != m_AutocompleteCatalogs.end() && cached->second.first == generation)
            return cached->second.second;
        entries = m_Entries;
        cacheDirectory = m_CacheDirectory;
    }

    std::map<std::string, std::string> demos, maps, players, weapons, conditions;
    const auto fingerprint = GetIndexOptions().Fingerprint();
    for (const auto &entry : entries)
    {
        if (entry.State != EntryState::Indexed ||
            (!scopeKey.empty() && PathKey(entry.SourceRoot) != scopeKey))
            continue;
        CacheHeader header;
        if (!ReadCacheFile(CacheFile(cacheDirectory, entry.File), entry.File, nullptr, &header, fingerprint))
            continue;
        const auto filename = entry.File.filename().u8string();
        if (!filename.empty()) demos.emplace(Lower(filename), filename);
        if (!header.Map.empty()) maps.emplace(Lower(header.Map), header.Map);
        auto addPlayerSuggestion = [&](const std::string &value) {
            if (!DemoTimeline::IsPlayerNameValue(value)) return;
            const std::string lowered = Lower(value);
            const bool weaponValue = std::any_of(header.WeaponValues.begin(), header.WeaponValues.end(),
                [&](const std::string &weapon) { return Lower(weapon) == lowered; });
            if (!weaponValue) players.emplace(lowered, value);
        };
        for (const auto &value : header.PlayerNames)
        {
            // Version-7 caches may have been built by the old broad "*_name"
            // collector. Remove kill-feed sentences and weapon labels, and split
            // old comma-joined capper names, without invalidating existing caches.
            std::size_t begin = 0;
            while (begin < value.size())
            {
                const auto end = value.find(", ", begin);
                addPlayerSuggestion(value.substr(begin, end == std::string::npos ? end : end - begin));
                if (end == std::string::npos) break;
                begin = end + 2;
            }
        }
        for (const auto &value : header.WeaponValues)
            if (IsWeaponSuggestionValue(value)) weapons.emplace(Lower(value), value);
        for (const auto &value : header.ConditionValues)
            if (!value.empty()) conditions.emplace(Lower(value), value);
    }

    SuggestionCatalog result;
    for (const auto &item : demos) result.Demos.push_back(item.second);
    for (const auto &item : maps) result.Maps.push_back(item.second);
    for (const auto &item : players) result.Players.push_back(item.second);
    for (const auto &item : weapons) result.Weapons.push_back(item.second);
    for (const auto &item : conditions) result.Conditions.push_back(item.second);
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_CatalogGeneration == generation)
            m_AutocompleteCatalogs[scopeKey] = std::make_pair(generation, result);
    }
    return result;
}

bool Library::AddFolder(const std::filesystem::path &folder, std::string *errorText)
{
    if (IsBusy())
    {
        if (errorText) *errorText = "Wait for the current library operation to finish.";
        return false;
    }
    std::error_code error;
    if (!std::filesystem::is_directory(folder, error) || error)
    {
        if (errorText) *errorText = "The selected path is not an accessible directory.";
        return false;
    }
    const auto root = Canonical(folder);
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        const auto key = PathKey(root);
        const bool exists = std::any_of(m_Roots.begin(), m_Roots.end(), [&](const auto &item) {
            return PathKey(item) == key;
        });
        if (!exists)
            m_Roots.push_back(root);
    }
    SaveManifest();
    Refresh();
    return true;
}

bool Library::RemoveFolder(const std::filesystem::path &folder, std::string *errorText)
{
    if (IsBusy())
    {
        if (errorText) *errorText = "Wait for the current library operation to finish.";
        return false;
    }
    const auto key = PathKey(folder);
    bool removed = false;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto found = std::remove_if(m_Roots.begin(), m_Roots.end(), [&](const auto &root) {
            return PathKey(root) == key;
        });
        removed = found != m_Roots.end();
        m_Roots.erase(found, m_Roots.end());
    }
    if (!removed)
    {
        if (errorText) *errorText = "That folder is not registered in the demo library.";
        return false;
    }
    SaveManifest();
    Refresh();
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        // Entries that are still found through another configured root remain
        // in the refreshed list. Remove only the now-untracked missing entries.
        m_Entries.erase(std::remove_if(m_Entries.begin(), m_Entries.end(), [&](const Entry &entry) {
            return PathKey(entry.SourceRoot) == key && entry.State == EntryState::Missing;
        }), m_Entries.end());
    }
    return true;
}

void Library::SetEntryIndexEnabled(const std::filesystem::path &file, bool enabled)
{
    const auto key = PathKey(file);
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (enabled) m_DisabledIndexFiles.erase(key);
        else m_DisabledIndexFiles.insert(key);
        for (auto &entry : m_Entries)
            if (PathKey(entry.File) == key)
            {
                entry.IndexEnabled = enabled;
                break;
            }
    }
    SaveIndexSelection();
}

void Library::SetFolderIndexEnabled(const std::filesystem::path &folder, bool enabled)
{
    const auto key = PathKey(folder);
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        for (auto &entry : m_Entries)
            if (PathKey(entry.SourceRoot) == key)
            {
                const auto fileKey = PathKey(entry.File);
                if (enabled) m_DisabledIndexFiles.erase(fileKey);
                else m_DisabledIndexFiles.insert(fileKey);
                entry.IndexEnabled = enabled;
            }
    }
    SaveIndexSelection();
}

bool Library::DeleteCacheForFile(const std::filesystem::path &file, std::string *errorText)
{
    if (IsBusy())
    {
        if (errorText) *errorText = "Wait for the current library operation to finish.";
        return false;
    }
    std::filesystem::path directory;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        directory = m_CacheDirectory;
    }
    std::error_code error;
    const auto cacheFile = CacheFile(directory, file);
    const bool removed = std::filesystem::remove(cacheFile, error);
    if (error)
    {
        if (errorText) *errorText = "Could not delete cache file: " + error.message();
        return false;
    }
    (void)removed; // An already absent cache is also a successful clear operation.
    EntryState newState = EntryState::Missing;
    error.clear();
    if (std::filesystem::is_regular_file(file, error) && !error)
        newState = EntryState::Discovered;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        ++m_CatalogGeneration;
        m_NetworkDiagnosticsDirty = true;
        m_SearchSessionIndex.reset();
        m_SearchSessionEntryIndex = static_cast<std::size_t>(-1);
        for (auto &entry : m_Entries)
            if (PathKey(entry.File) == PathKey(file))
            {
                entry.State = newState;
                entry.EventCount = 0;
                entry.CacheBytes = 0;
                entry.CategoryCounts = {};
                entry.Map.clear();
                entry.Error.clear();
                break;
            }
    }
    return true;
}

std::size_t Library::DeleteCachesForFolder(const std::filesystem::path &folder, std::size_t *failed)
{
    if (failed) *failed = 0;
    if (IsBusy())
    {
        if (failed) *failed = 1;
        return 0;
    }
    std::vector<std::filesystem::path> files;
    const auto key = PathKey(folder);
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        for (const auto &entry : m_Entries)
            if (PathKey(entry.SourceRoot) == key)
                files.push_back(entry.File);
    }
    std::size_t removed = 0;
    for (const auto &file : files)
    {
        std::error_code error;
        const bool hadCache = std::filesystem::exists(CacheFile(m_CacheDirectory, file), error) && !error;
        std::string reason;
        if (!DeleteCacheForFile(file, &reason))
        {
            if (failed) ++*failed;
        }
        else if (hadCache)
            ++removed;
    }
    return removed;
}

std::size_t Library::DeleteCachesForEnabledDemos(std::size_t *failed)
{
    if (failed) *failed = 0;
    if (IsBusy())
    {
        if (failed) *failed = 1;
        return 0;
    }
    std::vector<std::filesystem::path> files;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        for (const auto &entry : m_Entries)
            if (entry.IndexEnabled)
                files.push_back(entry.File);
    }
    std::size_t removed = 0;
    for (const auto &file : files)
    {
        std::error_code error;
        const bool hadCache = std::filesystem::exists(CacheFile(m_CacheDirectory, file), error) && !error;
        std::string reason;
        if (!DeleteCacheForFile(file, &reason))
        {
            if (failed) ++*failed;
        }
        else if (hadCache)
            ++removed;
    }
    return removed;
}

void Library::Refresh()
{
    if (IsBusy())
        return;
    const auto roots = Roots();
    const auto optionsFingerprint = GetIndexOptions().Fingerprint();
    std::unordered_set<std::string> disabledFiles;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        disabledFiles = m_DisabledIndexFiles;
    }
    std::map<std::string, Entry> discovered;
    for (const auto &root : roots)
    {
        std::error_code error;
        if (!std::filesystem::is_directory(root, error) || error)
            continue;
        std::filesystem::recursive_directory_iterator it(
            root, std::filesystem::directory_options::skip_permission_denied, error), end;
        for (; it != end; it.increment(error))
        {
            if (error)
            {
                error.clear();
                continue;
            }
            if (!it->is_regular_file(error) || error)
            {
                error.clear();
                continue;
            }
            auto extension = Lower(it->path().extension().string());
            if (extension != ".dem")
                continue;
            Entry entry;
            entry.File = Canonical(it->path());
            entry.SourceRoot = BestMatchingRoot(roots, entry.File);
            entry.IndexEnabled = disabledFiles.count(PathKey(entry.File)) == 0;
            try
            {
                entry.Size = std::filesystem::file_size(entry.File);
                entry.Modified = ModifiedTime(entry.File);
                CacheHeader header;
                const auto cacheFile = CacheFile(m_CacheDirectory, entry.File);
                if (ReadCacheFile(cacheFile, entry.File, nullptr, &header, optionsFingerprint))
                {
                    entry.State = EntryState::Indexed;
                    entry.EventCount = header.EventCount;
                    entry.Map = header.Map;
                    entry.CategoryCounts = header.CategoryCounts;
                    entry.CacheBytes = std::filesystem::file_size(cacheFile);
                }
                else
                {
                    entry.State = std::filesystem::exists(CacheFile(m_CacheDirectory, entry.File))
                                      ? EntryState::Stale : EntryState::Discovered;
                }
            }
            catch (const std::exception &e)
            {
                entry.State = EntryState::Failed;
                entry.Error = e.what();
            }
            const auto entryKey = PathKey(entry.File);
            auto existing = discovered.find(entryKey);
            if (existing == discovered.end() ||
                PathKey(entry.SourceRoot).size() > PathKey(existing->second.SourceRoot).size())
                discovered[entryKey] = std::move(entry);
        }
    }

    std::lock_guard<std::mutex> lock(m_Mutex);
    ++m_CatalogGeneration;
    m_NetworkDiagnosticsDirty = true;
    m_SearchSessionIndex.reset();
    m_SearchSessionEntryIndex = static_cast<std::size_t>(-1);
    for (auto &old : m_Entries)
        if (!discovered.count(PathKey(old.File)))
        {
            old.State = EntryState::Missing;
            old.Error.clear();
        }
    for (auto &item : discovered)
    {
        auto found = std::find_if(m_Entries.begin(), m_Entries.end(), [&](const Entry &entry) {
            return PathKey(entry.File) == item.first;
        });
        if (found == m_Entries.end())
            m_Entries.push_back(std::move(item.second));
        else
            *found = std::move(item.second);
    }
    std::sort(m_Entries.begin(), m_Entries.end(), [](const Entry &a, const Entry &b) {
        return PathKey(a.File) < PathKey(b.File);
    });
}

bool Library::StartIndexing()
{
    Poll();
    std::vector<std::filesystem::path> files;
    DemoTimeline::IndexOptions options;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_Worker.valid())
            return false;
        for (const auto &entry : m_Entries)
            if (entry.IndexEnabled && (entry.State == EntryState::Discovered ||
                entry.State == EntryState::Stale || entry.State == EntryState::Failed))
                files.push_back(entry.File);
        if (files.empty())
            return false;
        m_Cancel = std::make_shared<std::atomic_bool>(false);
        m_Progress = std::make_shared<std::atomic<float>>(0.0f);
        m_CurrentFile.clear();
        m_Completed = 0;
        m_Total = files.size();
        options = m_IndexOptions;
    }
    auto cancel = m_Cancel;
    auto progress = m_Progress;
    try
    {
        m_Worker = std::async(std::launch::async, [this, files, cancel, progress, options]() {
            IndexFiles(files, cancel, progress, options);
        });
    }
    catch (...)
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_CurrentFile = "Could not start the indexing worker.";
        m_Total = 0;
        return false;
    }
    return true;
}

void Library::IndexFiles(const std::vector<std::filesystem::path> &files,
                         const std::shared_ptr<std::atomic_bool> &cancel,
                         const std::shared_ptr<std::atomic<float>> &progress,
                         const DemoTimeline::IndexOptions &options)
{
    for (std::size_t i = 0; i < files.size(); ++i)
    {
        if (cancel->load())
            break;
        const auto &file = files[i];
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_CurrentFile = PathText(file);
            for (auto &entry : m_Entries)
                if (PathKey(entry.File) == PathKey(file))
                {
                    entry.State = EntryState::Indexing;
                    entry.Error.clear();
                    break;
                }
        }
        progress->store(0.0f);
        try
        {
            auto index = DemoTimeline::Read(file, *cancel, *progress, options);
            if (cancel->load() || index.Error == "Indexing cancelled")
            {
                UpdateEntry(file, EntryState::Stale, 0, std::string(), "Cancelled");
                break;
            }
            if (!index.Error.empty())
            {
                UpdateEntry(file, EntryState::Failed, 0, std::string(), index.Error);
            }
            else
            {
                std::string cacheError;
                if (SaveCached(index, &cacheError))
                    UpdateEntry(file, EntryState::Indexed, index.Events.size(), index.Map);
                else
                    UpdateEntry(file, EntryState::Failed, 0, std::string(), cacheError.empty()
                        ? "Could not write the persistent event index (unspecified cache error)." : cacheError);
            }
        }
        catch (const std::exception &error)
        {
            // A filesystem/allocation exception outside DemoTimeline::Read's
            // parser guard must fail this file, not strand it as Indexing while
            // the async worker exits and Poll() suppresses the exception.
            UpdateEntry(file, EntryState::Failed, 0, std::string(), error.what());
        }
        catch (...)
        {
            UpdateEntry(file, EntryState::Failed, 0, std::string(), "Unexpected error while indexing this demo.");
        }
        progress->store(1.0f);
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_Completed = i + 1;
        }
    }
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_CurrentFile.clear();
}

void Library::UpdateEntry(const std::filesystem::path &file, EntryState state,
                          std::size_t eventCount, const std::string &map, const std::string &error)
{
    std::filesystem::path cacheDirectory;
    std::uint64_t fingerprint = 0;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        cacheDirectory = m_CacheDirectory;
        fingerprint = m_IndexOptions.Fingerprint();
    }
    CacheHeader header;
    std::uint64_t cacheBytes = 0;
    const bool haveHeader = state == EntryState::Indexed &&
        ReadCacheFile(CacheFile(cacheDirectory, file), file, nullptr, &header, fingerprint);
    if (haveHeader)
    {
        std::error_code ec;
        cacheBytes = std::filesystem::file_size(CacheFile(cacheDirectory, file), ec);
        if (ec) cacheBytes = 0;
    }
    std::lock_guard<std::mutex> lock(m_Mutex);
    ++m_CatalogGeneration;
    m_NetworkDiagnosticsDirty = true;
    for (auto &entry : m_Entries)
        if (PathKey(entry.File) == PathKey(file))
        {
            entry.State = state;
            entry.EventCount = eventCount;
            if (!map.empty()) entry.Map = map;
            entry.Error = error;
            entry.CacheBytes = haveHeader ? cacheBytes : 0;
            entry.CategoryCounts = haveHeader ? header.CategoryCounts : std::array<std::uint32_t, DemoTimeline::CategoryCount>{};
            if (haveHeader && !header.Map.empty()) entry.Map = header.Map;
            if (state == EntryState::Indexed)
            {
                std::error_code ec;
                entry.Size = std::filesystem::file_size(file, ec);
                try { entry.Modified = ModifiedTime(file); } catch (...) {}
            }
            break;
        }
}

void Library::Cancel()
{
    auto cancel = m_Cancel;
    if (cancel)
        cancel->store(true);
}

void Library::Poll()
{
    if (m_Worker.valid() && m_Worker.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
    {
        try { m_Worker.get(); }
        catch (...) {}
    }
}

bool Library::IsBusy() const
{
    return m_Worker.valid() && m_Worker.wait_for(std::chrono::seconds(0)) != std::future_status::ready;
}

float Library::Progress() const
{
    auto progress = m_Progress;
    return progress ? progress->load() : 0.0f;
}

std::string Library::CurrentFile() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_CurrentFile;
}

std::size_t Library::CompletedCount() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Completed;
}

std::size_t Library::TotalCount() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Total;
}

std::vector<std::filesystem::path> Library::Roots() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Roots;
}

std::vector<Entry> Library::Entries() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Entries;
}

std::vector<SearchResult> Library::Search(const std::string &query, std::size_t limit)
{
    if (query.empty())
        return {};
    SearchFilters filters;
    filters.Text = query;
    return Search(filters, limit);
}

SearchBatch Library::SearchNext(const SearchFilters &filters, const SearchCursor &cursor, std::size_t limit)
{
    SearchBatch batch;
    batch.Next = cursor;
    if (!limit || cursor.Complete)
        return batch;

    const auto textNeedle = Lower(filters.Text);
    DemoTimeline::TextMatcher textMatcher(textNeedle);
    const auto demoNeedle = Lower(filters.Demo);
    const auto sourceRootKey = filters.SourceRoot.empty() ? std::string() : PathKey(filters.SourceRoot);
    const auto mapNeedle = Lower(filters.Map);
    const auto eventNeedle = Lower(filters.Event);
    const auto playerNeedle = Lower(filters.Player);
    const auto weaponNeedle = Lower(filters.Weapon);
    const auto attackerClass = Lower(filters.AttackerClass);
    const auto victimClass = Lower(filters.VictimClass);
    const auto assisterClass = Lower(filters.AssisterClass);
    const auto attackerTeam = Lower(filters.AttackerTeam);
    const auto victimTeam = Lower(filters.VictimTeam);
    const auto assisterTeam = Lower(filters.AssisterTeam);
    const auto specialKill = Lower(filters.SpecialKill);
    const auto deathType = Lower(filters.DeathType);
    const auto deathCritical = Lower(filters.DeathCritical);
    const auto condition = filters.Condition;
    const auto medigunType = Lower(filters.MedigunType);
    const auto playerClass = Lower(filters.PlayerClass);
    const auto playerTeam = Lower(filters.PlayerTeam);
    const auto attackerNeedle = Lower(filters.Attacker);
    const auto victimNeedle = Lower(filters.Victim);
    const auto assisterNeedle = Lower(filters.Assister);
    const auto entries = Entries();
    const auto filterFingerprint = SearchFilterFingerprint(filters);
    const auto optionsFingerprint = GetIndexOptions().Fingerprint();
    std::shared_ptr<DemoTimeline::Index> reusableIndex;
    std::uintmax_t reusableSize = 0;
    std::int64_t reusableModified = 0;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (cursor.EventIndex == 0)
        {
            m_SearchSessionIndex.reset();
            m_SearchSessionEntryIndex = static_cast<std::size_t>(-1);
        }
        else if (m_SearchSessionIndex && m_SearchSessionEntryIndex == cursor.EntryIndex &&
                 m_SearchSessionFilterFingerprint == filterFingerprint &&
                 m_SearchSessionIndex->OptionsFingerprint == optionsFingerprint)
        {
            reusableIndex = m_SearchSessionIndex;
            reusableSize = m_SearchSessionSourceSize;
            reusableModified = m_SearchSessionSourceModified;
        }
    }

    const auto firstEntry = (std::min)(cursor.EntryIndex, entries.size());
    for (std::size_t entryIndex = firstEntry; entryIndex < entries.size(); ++entryIndex)
    {
        const auto &entry = entries[entryIndex];
        if (entry.State != EntryState::Indexed)
        {
            batch.Next.EntryIndex = entryIndex + 1;
            batch.Next.EventIndex = 0;
            continue;
        }
        const auto demoName = Lower(entry.File.filename().u8string());
        if (!demoNeedle.empty() && demoName.find(demoNeedle) == std::string::npos)
            continue;
        // Scope by the exact canonical configured root, never by a folder-name
        // substring (for example, TF2 must not match TF2C).
        if (!sourceRootKey.empty() && PathKey(entry.SourceRoot) != sourceRootKey)
            continue;

        std::uintmax_t sourceSize = 0;
        std::int64_t sourceModified = 0;
        std::shared_ptr<DemoTimeline::Index> index;
        try
        {
            sourceSize = std::filesystem::file_size(entry.File);
            sourceModified = ModifiedTime(entry.File);
            if (entryIndex == cursor.EntryIndex && reusableIndex &&
                sourceSize == reusableSize && sourceModified == reusableModified)
            {
                index = reusableIndex;
                reusableIndex.reset();
            }
            else
            {
                index = std::make_shared<DemoTimeline::Index>();
                if (!LoadCached(entry.File, *index))
                {
                    UpdateEntry(entry.File, EntryState::Stale, 0, std::string(),
                                "Cached event index is missing, stale, unreadable, or the demo changed during search.");
                    batch.Next.EntryIndex = entryIndex + 1;
                    batch.Next.EventIndex = 0;
                    continue;
                }
            }
            if (sourceSize != std::filesystem::file_size(entry.File) || sourceModified != ModifiedTime(entry.File))
            {
                UpdateEntry(entry.File, EntryState::Stale, 0, std::string(),
                            "The demo changed while its event index was being searched.");
                batch.Next.EntryIndex = entryIndex + 1;
                batch.Next.EventIndex = 0;
                continue;
            }
        }
        catch (...)
        {
            UpdateEntry(entry.File, EntryState::Stale, 0, std::string(),
                        "Cached event index is unavailable or the demo file could not be checked.");
            batch.Next.EntryIndex = entryIndex + 1;
            batch.Next.EventIndex = 0;
            continue;
        }

        if (!mapNeedle.empty() && Lower(index->Map).find(mapNeedle) == std::string::npos)
            continue;

        const std::size_t firstEvent = entryIndex == cursor.EntryIndex
            ? (std::min)(cursor.EventIndex, index->Events.size()) : 0;
        for (std::size_t eventIndex = firstEvent; eventIndex < index->Events.size(); ++eventIndex)
        {
            const auto &event = index->Events[eventIndex];
            const auto category = static_cast<std::size_t>(event.Kind);
            if (category >= DemoTimeline::CategoryCount || !filters.Categories[category])
                continue;
            if (filters.RecorderDeathsOnly && !event.RecorderDeath)
                continue;
            if (filters.MinTick >= 0 && event.Tick < filters.MinTick)
                continue;
            if (filters.MaxTick >= 0 && event.Tick > filters.MaxTick)
                continue;
            if (!textMatcher.Matches(event))
                continue;
            if (!eventNeedle.empty())
            {
                const auto *eventAlias = DemoTimeline::GetField(event, "event_alias");
                const auto *reconstructedName = DemoTimeline::GetField(event, "network_reconstructed_event");
                const bool matchesName = event.Name.find(eventNeedle) != std::string::npos;
                const bool matchesAlias = eventAlias && Lower(*eventAlias).find(eventNeedle) != std::string::npos;
                const bool matchesReconstruction = reconstructedName &&
                    Lower(*reconstructedName).find(eventNeedle) != std::string::npos;
                if (!matchesName && !matchesAlias && !matchesReconstruction) continue;
            }
            if (!weaponNeedle.empty())
            {
                bool foundWeapon = false;
                static const char *const weaponFields[] = {
                    "weapon", "weapon_name", "weapon_logclassname", "weapon_def_index", "projectile_weapon_id",
                    "deflection_weapon_id", "weaponid", "itemdefindex"
                };
                const bool numericIdentifierQuery = !weaponNeedle.empty() && weaponNeedle[0] == '#';
                std::string needle = numericIdentifierQuery ? weaponNeedle.substr(1) : weaponNeedle;
                if (needle.empty()) continue;
                auto compact = [](std::string value) {
                    value = Lower(std::move(value));
                    value.erase(std::remove_if(value.begin(), value.end(), [](unsigned char c) {
                        return c == ' ' || c == '_' || c == '-' || c == '\t';
                    }), value.end());
                    return value;
                };
                const auto compactNeedle = compact(needle);
                for (const char *fieldName : weaponFields)
                {
                    const auto *weapon = DemoTimeline::GetField(event, fieldName);
                    if (!weapon) continue;
                    const auto candidate = Lower(*weapon);
                    if (numericIdentifierQuery)
                    {
                        // #N explicitly opts into the raw numeric identifier
                        // catalog. Match the whole value: #1 must not also hit
                        // weapon ID 10, 11, 100, etc. Keep the supported fields
                        // together because their source-specific namespaces are
                        // not yet represented separately in the UI.
                        if (std::string(fieldName) != "weapon" && std::string(fieldName) != "weapon_name" &&
                            candidate == needle)
                        { foundWeapon = true; break; }
                    }
                    else if ((std::string(fieldName) == "weapon" || std::string(fieldName) == "weapon_name") &&
                             IsWeaponSuggestionValue(*weapon) &&
                             (candidate.find(needle) != std::string::npos ||
                              compact(candidate).find(compactNeedle) != std::string::npos))
                    {
                        // Unprefixed searches are for human-readable weapon
                        // names. Numeric identifiers are deliberately kept in
                        // their own #N namespace so searching "1" does not
                        // match unrelated weapon/item definition IDs.
                        foundWeapon = true;
                        break;
                    }
                }
                if (!foundWeapon) continue;
            }
            if (!DemoTimeline::MatchesRoleStateFilters(event, *index, "attacker", attackerClass, attackerTeam) ||
                !DemoTimeline::MatchesRoleStateFilters(event, *index, "victim", victimClass, victimTeam) ||
                !DemoTimeline::MatchesRoleStateFilters(event, *index, "assister", assisterClass, assisterTeam) ||
                !DemoTimeline::MatchesRoleStateFilters(event, *index, "player", playerClass, playerTeam))
                continue;
            auto fieldContains = [&](const char *name, const std::string &needle) {
                if (needle.empty()) return true;
                const auto *value = DemoTimeline::GetField(event, name);
                return value && Lower(*value).find(needle) != std::string::npos;
            };
            if (!fieldContains("attacker_name", attackerNeedle) ||
                !fieldContains("victim_name", victimNeedle) ||
                !fieldContains("assister_name", assisterNeedle))
                continue;
            if (!specialKill.empty() && !DemoTimeline::MatchesSpecialKill(event, specialKill))
                continue;
            if (!deathType.empty() && !DemoTimeline::MatchesDeathType(event, deathType))
                continue;
            if (!deathCritical.empty() && !DemoTimeline::MatchesDeathCritical(event, deathCritical))
                continue;
            if (!condition.empty() && !DemoTimeline::MatchesCondition(event, condition))
                continue;
            if (!filters.Moment.empty() && !DemoTimeline::MatchesMoment(event, filters.Moment))
                continue;
            if (filters.AirshotsOnly && !DemoTimeline::MatchesMoment(event, "airshot"))
                continue;
            if (!medigunType.empty() &&
                (!DemoTimeline::MatchesMoment(event, "medigun_charge_drop") ||
                 !DemoTimeline::MatchesMedigunType(event, medigunType)))
                continue;
            if (!playerNeedle.empty())
            {
                bool foundPlayer = false;
                auto matchPlayerFields = [&](const std::map<std::string, std::string> &fields) {
                    for (const auto &field : fields)
                        if (DemoTimeline::IsPlayerNameField(field.first) &&
                            DemoTimeline::IsPlayerNameValue(field.second) &&
                            Lower(field.second).find(playerNeedle) != std::string::npos)
                            return true;
                    return false;
                };
                foundPlayer = matchPlayerFields(event.Fields);
                if (!foundPlayer)
                    for (const auto &field : event.EnrichedFields)
                        if (field.Layer == DemoTimeline::FieldLayer::Context &&
                            DemoTimeline::IsPlayerNameField(field.Name) &&
                            DemoTimeline::IsPlayerNameValue(field.Value) &&
                            Lower(field.Value).find(playerNeedle) != std::string::npos)
                        { foundPlayer = true; break; }
                if (!foundPlayer)
                    continue;
            }

            SearchResult result;
            result.File = index->File;
            result.SourceRoot = entry.SourceRoot;
            result.Map = index->Map;
            result.TotalTicks = index->TotalTicks;
            result.Interval = index->Interval;
            result.SourceSize = sourceSize;
            result.SourceModified = sourceModified;
            result.EventValue = event;
            batch.Results.push_back(std::move(result));
            if (batch.Results.size() >= limit)
            {
                batch.Next.EntryIndex = entryIndex;
                batch.Next.EventIndex = eventIndex + 1;
                if (batch.Next.EventIndex >= index->Events.size())
                {
                    batch.Next.EntryIndex = entryIndex + 1;
                    batch.Next.EventIndex = 0;
                }
                batch.Next.Complete = batch.Next.EntryIndex >= entries.size();
                {
                    std::lock_guard<std::mutex> lock(m_Mutex);
                    if (!batch.Next.Complete && batch.Next.EventIndex > 0)
                    {
                        m_SearchSessionIndex = index;
                        m_SearchSessionEntryIndex = entryIndex;
                        m_SearchSessionFilterFingerprint = filterFingerprint;
                        m_SearchSessionSourceSize = sourceSize;
                        m_SearchSessionSourceModified = sourceModified;
                    }
                    else
                    {
                        m_SearchSessionIndex.reset();
                        m_SearchSessionEntryIndex = static_cast<std::size_t>(-1);
                    }
                }
                return batch;
            }
        }
        batch.Next.EntryIndex = entryIndex + 1;
        batch.Next.EventIndex = 0;
    }
    batch.Next.EntryIndex = entries.size();
    batch.Next.EventIndex = 0;
    batch.Next.Complete = true;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_SearchSessionIndex.reset();
        m_SearchSessionEntryIndex = static_cast<std::size_t>(-1);
    }
    return batch;
}

std::vector<SearchResult> Library::Search(const SearchFilters &filters, std::size_t limit)
{
    SearchCursor cursor;
    auto batch = SearchNext(filters, cursor, limit);
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_SearchSessionIndex.reset();
        m_SearchSessionEntryIndex = static_cast<std::size_t>(-1);
    }
    return std::move(batch.Results);
}

bool Library::LoadCached(const std::filesystem::path &file, DemoTimeline::Index &out) const
{
    std::filesystem::path directory;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        directory = m_CacheDirectory;
    }
    const auto fingerprint = GetIndexOptions().Fingerprint();
    CacheHeader header;
    const auto cacheFile = CacheFile(directory, file);
    if (!ReadCacheFile(cacheFile, file, &out, &header, fingerprint))
        return false;
    // Versions 20 through 25 remain readable when their index fingerprint still
    // matches. Rewrite a compatible cache in the current format without reparsing.
    if (header.Version < CacheVersion)
    {
        std::string ignoredFailure;
        WriteCacheFile(cacheFile, out, &ignoredFailure);
    }
    return true;
}

bool Library::SaveCached(const DemoTimeline::Index &index, std::string *failureReason) const
{
    std::filesystem::path directory;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        directory = m_CacheDirectory;
    }
    return WriteCacheFile(CacheFile(directory, index.File), index, failureReason);
}

std::filesystem::path Library::CacheDirectory() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_CacheDirectory;
}

} // namespace DemoLibrary
} // namespace advancedfx
