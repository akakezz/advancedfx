#include "DemoLibraryCache.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <functional>
#include <limits>
#include <list>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <unordered_set>

namespace advancedfx
{
namespace DemoLibrary
{
namespace CacheStorage
{
constexpr std::uint32_t LegacyCacheVersion = 20;
constexpr std::uint32_t CompactEventsCacheVersion = 21;
constexpr std::uint32_t FrontCodedDictionaryCacheVersion = 22;
constexpr std::uint32_t NativeParseTimingCacheVersion = 24;
constexpr std::uint32_t CacheWriteTimingCacheVersion = 25;
constexpr std::uint32_t DeathsCategoryCacheVersion = 26;
constexpr std::uint32_t SearchBlocksCacheVersion = 27;
constexpr std::uint32_t SearchLookupCacheVersion = 28;
constexpr std::uint32_t SearchLookupFormatVersion = 1;
constexpr std::uint32_t SearchRowsCacheVersion = 29;
constexpr std::size_t SearchBlockEventCount = 128;
constexpr std::size_t SearchBloomWordCount = 128;
static_assert(CacheVersion == SearchRowsCacheVersion, "Update the public cache version when the stored cache layout changes.");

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
constexpr std::uint64_t MaxCacheBytes = 256ull * 1024ull * 1024ull;
const char CacheMagic[8] = {'H', 'L', 'A', 'E', 'I', 'D', 'X', '1'};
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

bool ReadHeader(std::istream &stream, CacheHeader &header, bool retainPlayerStates = true,
                bool skipPlayerStates = false)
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
    if (skipPlayerStates)
    {
        // Player-state records have a fixed-width on-disk representation. Most
        // catalogue reads and ordinary searches never consult them, so seek over
        // the payload instead of decoding and validating up to one million rows.
        constexpr std::uint64_t recordBytes = sizeof(int) * 2 + sizeof(std::uint8_t) * 4;
        const std::uint64_t skipBytes = std::uint64_t(playerStateCount) * recordBytes;
        if (skipBytes > static_cast<std::uint64_t>((std::numeric_limits<std::streamoff>::max)()))
            return false;
        stream.seekg(static_cast<std::streamoff>(skipBytes), std::ios::cur);
        if (!stream) return false;
    }
    else
    {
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
    }
    if (!ReadStringVector(stream, header.PlayerNames) || !ReadStringVector(stream, header.WeaponValues))
        return false;
    if (version >= 23 && !ReadStringVector(stream, header.ConditionValues))
        return false;
    return header.EventCount <= MaxEventCount && header.TotalTicks >= 0 &&
           header.Interval > 0.0 && header.Interval < 1.0;
}


struct EventBlockDirectoryEntry
{
    std::uint32_t FirstEvent = 0;
    std::uint32_t EventCount = 0;
    std::int32_t MinTick = 0;
    std::int32_t MaxTick = 0;
    std::array<std::uint32_t, DemoTimeline::CategoryCount> CategoryCounts{};
    std::uint32_t RecorderDeathCount = 0;
    std::array<std::uint64_t, SearchBloomWordCount> TextBloom{};
    std::uint32_t PayloadBytes = 0;
    // Runtime-only offset calculated from the validated directory.
    std::uint64_t PayloadOffset = 0;
};

constexpr std::size_t SearchDirectoryCacheBudgetBytes = 96u * 1024u * 1024u;
constexpr std::size_t DecodedEventBlockCacheBudgetBytes = 48u * 1024u * 1024u;

struct ValidatedSearchDirectory
{
    std::vector<EventBlockDirectoryEntry> Blocks;
    SearchLookupIndex Lookup;
    std::uint64_t PayloadOffset = 0;
    std::uint64_t PayloadBytes = 0;
    std::uint64_t DirectoryHash = 0;
};

struct DecodedEventBlockCacheEntry
{
    std::shared_ptr<const std::vector<DemoTimeline::Event>> Events;
    std::string DirectoryKey;
    std::size_t EstimatedBytes = 0;
    std::list<std::string>::iterator LruPosition;
};

std::unordered_map<std::string, DecodedEventBlockCacheEntry> DecodedEventBlockCache;
std::list<std::string> DecodedEventBlockLru;
std::size_t DecodedEventBlockCacheBytes = 0;

struct SearchDirectoryCacheEntry
{
    std::shared_ptr<const ValidatedSearchDirectory> Value;
    std::uintmax_t CacheFileSize = 0;
    std::int64_t CacheFileModified = 0;
    std::uint64_t SourceSize = 0;
    std::int64_t SourceModified = 0;
    std::uint64_t OptionsFingerprint = 0;
    std::uint32_t Version = 0;
    std::uint32_t EventCount = 0;
    std::size_t EstimatedBytes = 0;
    std::list<std::string>::iterator LruPosition;
};

// Search metadata is independent of the selected filters. Keep recently used,
// fully validated directories so a new query can evaluate block predicates in
// memory instead of rereading every per-block bloom filter from disk.
std::unordered_map<std::string, SearchDirectoryCacheEntry> SearchDirectoryCache;
std::list<std::string> SearchDirectoryLru;
std::size_t SearchDirectoryCacheBytes = 0;

void RemoveSearchDirectoryCacheEntry(const std::string &key)
{
    const auto found = SearchDirectoryCache.find(key);
    if (found == SearchDirectoryCache.end()) return;
    SearchDirectoryCacheBytes -= (std::min)(
        SearchDirectoryCacheBytes, found->second.EstimatedBytes);
    SearchDirectoryLru.erase(found->second.LruPosition);
    SearchDirectoryCache.erase(found);
}

void RemoveDecodedEventBlockCacheEntry(const std::string &key)
{
    const auto found = DecodedEventBlockCache.find(key);
    if (found == DecodedEventBlockCache.end()) return;
    DecodedEventBlockCacheBytes -= (std::min)(
        DecodedEventBlockCacheBytes, found->second.EstimatedBytes);
    DecodedEventBlockLru.erase(found->second.LruPosition);
    DecodedEventBlockCache.erase(found);
}

void InvalidateSearchDirectoryCacheForPath(const std::filesystem::path &cacheFile)
{
    try
    {
        const auto directoryKey = PathKey(cacheFile);
        RemoveSearchDirectoryCacheEntry(directoryKey);
        for (auto it = DecodedEventBlockCache.begin(); it != DecodedEventBlockCache.end(); )
        {
            if (it->second.DirectoryKey != directoryKey)
            {
                ++it;
                continue;
            }
            const auto key = it->first;
            ++it;
            RemoveDecodedEventBlockCacheEntry(key);
        }
    }
    catch (...)
    {
        // Cache invalidation is best-effort; file identity checks remain authoritative.
    }
}

std::shared_ptr<const ValidatedSearchDirectory> FindSearchDirectoryCache(
    const std::string &key, std::uintmax_t cacheFileSize, std::int64_t cacheFileModified,
    const CacheHeader &header)
{
    const auto found = SearchDirectoryCache.find(key);
    if (found == SearchDirectoryCache.end()) return {};
    const auto &entry = found->second;
    if (entry.CacheFileSize == cacheFileSize &&
        entry.CacheFileModified == cacheFileModified &&
        entry.SourceSize == header.SourceSize &&
        entry.SourceModified == header.SourceModified &&
        entry.OptionsFingerprint == header.OptionsFingerprint &&
        entry.Version == header.Version &&
        entry.EventCount == header.EventCount &&
        entry.Value)
    {
        SearchDirectoryLru.splice(SearchDirectoryLru.begin(), SearchDirectoryLru,
                                  entry.LruPosition);
        return entry.Value;
    }
    RemoveSearchDirectoryCacheEntry(key);
    return {};
}

void StoreSearchDirectoryCache(
    const std::string &key, const std::shared_ptr<const ValidatedSearchDirectory> &directory,
    std::uintmax_t cacheFileSize, std::int64_t cacheFileModified, const CacheHeader &header)
{
    if (!directory) return;
    std::size_t estimatedBytes = sizeof(ValidatedSearchDirectory) +
        directory->Blocks.capacity() * sizeof(EventBlockDirectoryEntry);
    for (const auto &term : directory->Lookup.Terms)
    {
        const std::size_t termBytes = sizeof(term) + term.first.capacity() + 1 +
            term.second.capacity() * sizeof(std::uint32_t);
        if (termBytes > (std::numeric_limits<std::size_t>::max)() - estimatedBytes)
            return;
        estimatedBytes += termBytes;
    }
    if (estimatedBytes > SearchDirectoryCacheBudgetBytes) return;

    RemoveSearchDirectoryCacheEntry(key);
    while (SearchDirectoryCacheBytes > SearchDirectoryCacheBudgetBytes - estimatedBytes &&
           !SearchDirectoryLru.empty())
    {
        const auto oldestKey = SearchDirectoryLru.back();
        RemoveSearchDirectoryCacheEntry(oldestKey);
    }

    SearchDirectoryLru.push_front(key);
    try
    {
        SearchDirectoryCacheEntry entry;
        entry.Value = directory;
        entry.CacheFileSize = cacheFileSize;
        entry.CacheFileModified = cacheFileModified;
        entry.SourceSize = header.SourceSize;
        entry.SourceModified = header.SourceModified;
        entry.OptionsFingerprint = header.OptionsFingerprint;
        entry.Version = header.Version;
        entry.EventCount = header.EventCount;
        entry.EstimatedBytes = estimatedBytes;
        entry.LruPosition = SearchDirectoryLru.begin();
        const auto inserted = SearchDirectoryCache.emplace(key, std::move(entry));
        if (inserted.second)
            SearchDirectoryCacheBytes += estimatedBytes;
        else
            SearchDirectoryLru.pop_front();
    }
    catch (...)
    {
        SearchDirectoryLru.pop_front();
        throw;
    }
}

std::uint64_t HashDirectory(const std::vector<EventBlockDirectoryEntry> &blocks)
{
    std::uint64_t hash = 14695981039346656037ull;
    const auto addBytes = [&](const void *data, std::size_t size) {
        const auto *bytes = static_cast<const unsigned char *>(data);
        for (std::size_t i = 0; i < size; ++i)
        {
            hash ^= bytes[i];
            hash *= 1099511628211ull;
        }
    };
    for (const auto &block : blocks)
    {
        addBytes(&block.FirstEvent, sizeof(block.FirstEvent));
        addBytes(&block.EventCount, sizeof(block.EventCount));
        addBytes(&block.MinTick, sizeof(block.MinTick));
        addBytes(&block.MaxTick, sizeof(block.MaxTick));
        for (const auto value : block.CategoryCounts) addBytes(&value, sizeof(value));
        addBytes(&block.RecorderDeathCount, sizeof(block.RecorderDeathCount));
        for (const auto value : block.TextBloom) addBytes(&value, sizeof(value));
        addBytes(&block.PayloadBytes, sizeof(block.PayloadBytes));
    }
    return hash;
}

std::uint64_t HashTrigram(unsigned char a, unsigned char b, unsigned char c, std::uint64_t seed)
{
    const auto lower = [](unsigned char value) {
        return static_cast<unsigned char>('A' <= value && value <= 'Z' ? value - 'A' + 'a' : value);
    };
    std::uint64_t hash = seed;
    hash ^= lower(a); hash *= 1099511628211ull;
    hash ^= lower(b); hash *= 1099511628211ull;
    hash ^= lower(c); hash *= 1099511628211ull;
    return hash;
}

void AddBloomTrigram(std::array<std::uint64_t, SearchBloomWordCount> &bloom,
                     unsigned char a, unsigned char b, unsigned char c)
{
    static const std::uint64_t seeds[] = {
        14695981039346656037ull,
        7809847782465536322ull,
        9650029242287828579ull
    };
    for (const auto seed : seeds)
    {
        const auto bit = static_cast<std::size_t>(HashTrigram(a, b, c, seed) & 8191ull);
        bloom[bit / 64] |= std::uint64_t(1) << (bit % 64);
    }
}

class EventBloomBuilder
{
public:
    explicit EventBloomBuilder(std::array<std::uint64_t, SearchBloomWordCount> &bloom)
        : m_Bloom(bloom) {}

    void Add(unsigned char value)
    {
        if ('A' <= value && value <= 'Z')
            value = static_cast<unsigned char>(value - 'A' + 'a');
        if (m_Count >= 2)
            AddBloomTrigram(m_Bloom, m_First, m_Second, value);
        if (m_Count == 0) m_First = value;
        else if (m_Count == 1) m_Second = value;
        else
        {
            m_First = m_Second;
            m_Second = value;
        }
        ++m_Count;
    }

    void AddPart(const std::string &value)
    {
        if (m_HavePart) Add(' ');
        m_HavePart = true;
        for (unsigned char character : value) Add(character);
    }

private:
    std::array<std::uint64_t, SearchBloomWordCount> &m_Bloom;
    unsigned char m_First = 0;
    unsigned char m_Second = 0;
    std::size_t m_Count = 0;
    bool m_HavePart = false;
};

void AddEventTextBloom(const DemoTimeline::Event &event,
                       std::array<std::uint64_t, SearchBloomWordCount> &bloom)
{
    EventBloomBuilder builder(bloom);
    builder.AddPart(event.Name);
    builder.AddPart(event.Summary);
    for (const auto &field : event.Fields)
    {
        builder.AddPart(field.first);
        builder.AddPart(field.second);
    }
    for (const auto &field : event.EnrichedFields)
    {
        builder.AddPart(field.Name);
        builder.AddPart(field.Value);
    }
}

bool BloomMayContain(const std::array<std::uint64_t, SearchBloomWordCount> &bloom,
                     const std::string &needle)
{
    if (needle.size() < 3) return true;
    for (std::size_t i = 0; i + 2 < needle.size(); ++i)
    {
        static const std::uint64_t seeds[] = {
            14695981039346656037ull,
            7809847782465536322ull,
            9650029242287828579ull
        };
        for (const auto seed : seeds)
        {
            const auto bit = static_cast<std::size_t>(HashTrigram(
                static_cast<unsigned char>(needle[i]),
                static_cast<unsigned char>(needle[i + 1]),
                static_cast<unsigned char>(needle[i + 2]), seed) & 8191ull);
            if ((bloom[bit / 64] & (std::uint64_t(1) << (bit % 64))) == 0)
                return false;
        }
    }
    return true;
}

bool BuildEventBlockDirectory(const std::vector<DemoTimeline::Event> &events,
                              std::vector<EventBlockDirectoryEntry> &blocks,
                              std::string *failureReason)
{
    blocks.clear();
    if (events.size() > MaxEventCount)
    {
        if (failureReason) *failureReason = "Cache event limit exceeded while preparing search blocks.";
        return false;
    }
    const auto blockCount = (events.size() + SearchBlockEventCount - 1) / SearchBlockEventCount;
    blocks.resize(blockCount);
    int previousTick = (std::numeric_limits<int>::min)();
    for (std::size_t blockIndex = 0; blockIndex < blockCount; ++blockIndex)
    {
        auto &block = blocks[blockIndex];
        const std::size_t first = blockIndex * SearchBlockEventCount;
        const std::size_t end = (std::min)(events.size(), first + SearchBlockEventCount);
        block.FirstEvent = static_cast<std::uint32_t>(first);
        block.EventCount = static_cast<std::uint32_t>(end - first);
        block.MinTick = events[first].Tick;
        block.MaxTick = events[end - 1].Tick;
        for (std::size_t eventIndex = first; eventIndex < end; ++eventIndex)
        {
            const auto &event = events[eventIndex];
            if (event.Tick < previousTick)
            {
                if (failureReason) *failureReason =
                    "The event index is not tick-sorted; it cannot be written with searchable blocks.";
                return false;
            }
            previousTick = event.Tick;
            const auto category = static_cast<std::size_t>(event.Kind);
            if (category >= block.CategoryCounts.size())
            {
                if (failureReason) *failureReason = "An event has an invalid category while preparing search blocks.";
                return false;
            }
            ++block.CategoryCounts[category];
            if (event.RecorderDeath) ++block.RecorderDeathCount;
            AddEventTextBloom(event, block.TextBloom);
        }
    }
    return true;
}


const char SearchLookupMagic[8] = {'H', 'L', 'A', 'E', 'L', 'K', '0', '1'};
constexpr std::uint32_t MaxSearchLookupTerms = 500000;
constexpr std::uint64_t MaxSearchLookupPostings = 16000000;
constexpr std::uint64_t MaxSearchTextPostings = 12000000;
constexpr std::size_t MaxSearchTextBytesPerEvent = 65536;

std::string LowerLookupValue(std::string value)
{
    for (char &c : value)
        if ('A' <= c && c <= 'Z') c = char(c - 'A' + 'a');
    return value;
}

std::string RoleLookupKey(const char *role, char kind, const std::string &value)
{
    return std::string("R:") + role + ":" + kind + ":" + value;
}

bool ParseLookupUserId(const DemoTimeline::Event &event, const std::string &field, int &userId)
{
    const auto *value = DemoTimeline::GetField(event, field);
    if (!value || value->empty()) return false;
    char *end = nullptr;
    const long parsed = std::strtol(value->c_str(), &end, 10);
    if (end == value->c_str() || *end != '\0' || parsed <= 0 ||
        parsed > (std::numeric_limits<int>::max)()) return false;
    userId = static_cast<int>(parsed);
    return true;
}

std::string LookupClassName(std::uint8_t value)
{
    static const char *const names[] = {
        "", "scout", "sniper", "soldier", "demoman", "medic", "heavy", "pyro", "spy", "engineer"
    };
    return value > 0 && value < sizeof(names) / sizeof(names[0]) ? names[value] : "";
}

std::string LookupTeamName(std::uint8_t value)
{
    switch (value)
    {
    case 0: return "unassigned";
    case 1: return "spectator";
    case 2: return "red";
    case 3: return "blue";
    default: return "";
    }
}

void AddRoleLookupTerms(const DemoTimeline::Event &event,
                        const DemoTimeline::Index &index,
                        std::unordered_set<std::string> &terms,
                        const char *role)
{
    const std::string roleName(role);
    const auto *knownClass = DemoTimeline::GetField(event, roleName + "_class");
    const auto *knownTeam = DemoTimeline::GetField(event, roleName + "_team");

    auto addKnownValues = [&](const std::string *known, char kind) {
        if (!known) return;
        std::size_t begin = 0;
        while (begin <= known->size())
        {
            const auto end = known->find(';', begin);
            const auto value = known->substr(begin, end == std::string::npos ? end : end - begin);
            if (!value.empty())
                terms.insert(RoleLookupKey(role, kind, LowerLookupValue(value)));
            if (end == std::string::npos) break;
            begin = end + 1;
        }
    };

    addKnownValues(knownClass, 'C');
    addKnownValues(knownTeam, 'T');
    if (knownClass && knownTeam) return;
    if ((knownClass && knownClass->empty()) && (knownTeam && knownTeam->empty())) return;

    std::string idField = roleName;
    if (roleName == "victim" || roleName == "player")
        idField = "userid";
    if (roleName == "player" && !DemoTimeline::GetField(event, idField))
        idField = "player_userid";
    int userId = 0;
    if (!ParseLookupUserId(event, idField, userId)) return;
    const auto *state = DemoTimeline::FindPlayerStateAt(index.PlayerStates, userId, event.Tick);
    if (!state) return;
    if (!knownClass)
    {
        const auto className = LookupClassName(state->Class);
        if (!className.empty())
            terms.insert(RoleLookupKey(role, 'C', className));
    }
    if (!knownTeam)
    {
        const auto teamName = LookupTeamName(state->Team);
        if (!teamName.empty())
            terms.insert(RoleLookupKey(role, 'T', teamName));
    }
}

std::string BuildEventSearchText(const DemoTimeline::Event &event)
{
    std::string text;
    bool havePart = false;
    auto append = [&](const std::string &part) {
        if (havePart) text.push_back(' ');
        havePart = true;
        text += part;
    };
    append(event.Name);
    append(event.Summary);
    for (const auto &field : event.Fields)
    {
        append(field.first);
        append(field.second);
    }
    for (const auto &field : event.EnrichedFields)
    {
        append(field.Name);
        append(field.Value);
    }
    return text;
}

bool IsSearchRowField(const std::string &name)
{
    if (DemoTimeline::IsPlayerNameField(name)) return true;
    static const std::unordered_set<std::string> fields = {
        "event_alias", "network_reconstructed_event",
        "weapon", "weapon_name", "weapon_logclassname", "weapon_def_index",
        "projectile_weapon_id", "deflection_weapon_id", "weaponid", "itemdefindex",
        "attacker", "victim", "assister", "userid", "player_userid",
        "attacker_class", "victim_class", "assister_class", "player_class",
        "attacker_team", "victim_team", "assister_team", "player_team",
        "attacker_name", "victim_name", "assister_name", "attached_entity_name",
        "attacker_life_state", "victim_life_state", "assister_life_state", "player_life_state",
        "attacker_life_number", "victim_life_number", "assister_life_number", "player_life_number",
        "attacker_life_ticks", "victim_life_ticks", "assister_life_ticks", "player_life_ticks",
        "attacker_airborne", "victim_airborne", "assister_airborne", "player_airborne",
        "special_kill", "death_cause", "death_crit_type", "death_cause_label", "death_crit_label",
        "medigun_type", "charged", "medic_had_full_charge", "condition_label", "condition_name",
        "condition_id", "condition_state", "inflictor_entity_kind", "inflictor_building_type",
        "inflictor_building_age_ticks", "achievement_id", "evidence_source", "projectile_class",
        "projectile_kind", "network_reconstruction_corroborated", "victim_rocket_jumping",
        "projectileType", "projectile_entindex", "deflected_object_entindex", "num_hit", "num_direct_hit",
        "vaccinator_charge_segments_ready", "vaccinator_resist_type", "medic_pick", "player_push",
        "deflection_kill", "airshot", "moment_airshot", "uber_drop", "moment_uber_drop",
        "medigun_charge_drop", "moment_medigun_charge_drop", "direct_hit", "moment_direct_hit",
        "deflection", "moment_deflection", "projectile_reflect", "shield_charge_impact", "moment_shield_charge"
    };
    if (fields.find(name) != fields.end()) return true;

    // The hover summary presents these additional actor roles alongside the
    // primary attacker/victim/player roles. Keep their context columns in the
    // compact result row so the tooltip remains unchanged after lazy loading.
    static const char *const contextRoles[] = {
        "shooter", "attached_entity", "deflector", "projectile_owner",
        "pushed", "builder", "owner", "healer", "patient"
    };
    static const char *const contextSuffixes[] = {
        "_class", "_team", "_life_state", "_life_number", "_life_ticks", "_airborne"
    };
    for (const auto *role : contextRoles)
        for (const auto *suffix : contextSuffixes)
        {
            const auto roleLength = std::char_traits<char>::length(role);
            const auto suffixLength = std::char_traits<char>::length(suffix);
            if (name.size() == roleLength + suffixLength &&
                name.compare(0, roleLength, role) == 0 &&
                name.compare(roleLength, suffixLength, suffix) == 0)
                return true;
        }
    return false;
}

DemoTimeline::SearchEventRow MakeSearchEventRow(const DemoTimeline::Event &event,
                                                std::uint32_t eventIndex)
{
    DemoTimeline::SearchEventRow row;
    row.EventIndex = eventIndex;
    row.EventValue.Tick = event.Tick;
    row.EventValue.Kind = event.Kind;
    row.EventValue.RecorderDeath = event.RecorderDeath;
    row.EventValue.Name = event.Name;
    row.EventValue.Summary = event.Summary;
    for (const auto &field : event.Fields)
        if (IsSearchRowField(field.first))
            row.EventValue.Fields.emplace(field);
    for (const auto &field : event.EnrichedFields)
        if (IsSearchRowField(field.Name))
            row.EventValue.EnrichedFields.push_back(field);
    row.SearchText = LowerLookupValue(BuildEventSearchText(event));
    row.DisplaySummary = DemoTimeline::DisplaySummary(event);
    return row;
}

bool WriteSearchRows(std::ostream &stream, const DemoTimeline::Index &index)
{
    if (index.Events.size() > MaxEventCount ||
        !WriteVarUInt(stream, static_cast<std::uint32_t>(index.Events.size())))
        return false;
    for (std::uint32_t eventIndex = 0; eventIndex < index.Events.size(); ++eventIndex)
    {
        const auto row = MakeSearchEventRow(index.Events[eventIndex], eventIndex);
        const auto kind = static_cast<std::uint8_t>(row.EventValue.Kind);
        if (kind > static_cast<std::uint8_t>(DemoTimeline::Category::Other) ||
            row.EventValue.Fields.size() + row.EventValue.EnrichedFields.size() > MaxFieldsPerEvent ||
            !WriteVarUInt(stream, row.EventIndex) ||
            !WriteVarUInt(stream, EncodeSignedVarInt(row.EventValue.Tick)) ||
            !WriteValue(stream, static_cast<std::uint8_t>(kind | (row.EventValue.RecorderDeath ? 0x80u : 0u))) ||
            !WriteString(stream, row.EventValue.Name) ||
            !WriteString(stream, row.EventValue.Summary) ||
            !WriteString(stream, row.DisplaySummary) ||
            !WriteString(stream, row.SearchText) ||
            !WriteVarUInt(stream, static_cast<std::uint32_t>(row.EventValue.Fields.size())))
            return false;
        for (const auto &field : row.EventValue.Fields)
            if (!WriteString(stream, field.first) || !WriteString(stream, field.second))
                return false;
        if (!WriteVarUInt(stream, static_cast<std::uint32_t>(row.EventValue.EnrichedFields.size())))
            return false;
        for (const auto &field : row.EventValue.EnrichedFields)
            if (!WriteString(stream, field.Name) || !WriteString(stream, field.Value) ||
                !WriteValue(stream, static_cast<std::uint8_t>(field.Layer)))
                return false;
    }
    return bool(stream);
}

bool ReadSearchRowsPayload(std::istream &stream, std::uint32_t expectedCount,
                           std::vector<DemoTimeline::SearchEventRow> &rows)
{
    std::uint32_t rowCount = 0;
    if (!ReadVarUInt(stream, rowCount) || rowCount != expectedCount || rowCount > MaxEventCount)
        return false;
    rows.clear();
    rows.reserve(rowCount);
    for (std::uint32_t i = 0; i < rowCount; ++i)
    {
        DemoTimeline::SearchEventRow row;
        std::uint32_t eventIndex = 0, encodedTick = 0, rawCount = 0, enrichedCount = 0;
        std::uint8_t flags = 0;
        if (!ReadVarUInt(stream, eventIndex) || eventIndex != i ||
            !ReadVarUInt(stream, encodedTick) || !DecodeSignedVarInt(encodedTick, row.EventValue.Tick) ||
            !ReadValue(stream, flags) || (flags & 0x70u))
            return false;
        const auto kind = flags & 0x0fu;
        if (kind > static_cast<std::uint8_t>(DemoTimeline::Category::Other))
            return false;
        row.EventIndex = eventIndex;
        row.EventValue.Kind = static_cast<DemoTimeline::Category>(kind);
        row.EventValue.RecorderDeath = (flags & 0x80u) != 0;
        if (!ReadString(stream, row.EventValue.Name) ||
            !ReadString(stream, row.EventValue.Summary) ||
            !ReadString(stream, row.DisplaySummary) ||
            !ReadString(stream, row.SearchText) ||
            !ReadVarUInt(stream, rawCount) || rawCount > MaxFieldsPerEvent)
            return false;
        for (std::uint32_t fieldIndex = 0; fieldIndex < rawCount; ++fieldIndex)
        {
            std::string name, value;
            if (!ReadString(stream, name) || name.empty() ||
                !ReadString(stream, value) ||
                !row.EventValue.Fields.emplace(std::move(name), std::move(value)).second)
                return false;
        }
        if (!ReadVarUInt(stream, enrichedCount) ||
            std::uint64_t(rawCount) + enrichedCount > MaxFieldsPerEvent)
            return false;
        row.EventValue.EnrichedFields.reserve(enrichedCount);
        for (std::uint32_t fieldIndex = 0; fieldIndex < enrichedCount; ++fieldIndex)
        {
            DemoTimeline::EnrichedField field;
            std::uint8_t layer = 0;
            if (!ReadString(stream, field.Name) || field.Name.empty() ||
                !ReadString(stream, field.Value) || !ReadValue(stream, layer) ||
                layer > static_cast<std::uint8_t>(DemoTimeline::FieldLayer::Derived))
                return false;
            field.Layer = static_cast<DemoTimeline::FieldLayer>(layer);
            row.EventValue.EnrichedFields.push_back(std::move(field));
        }
        rows.push_back(std::move(row));
    }
    return bool(stream);
}


bool BuildSearchLookupIndex(const DemoTimeline::Index &index,
                            SearchLookupIndex &lookup,
                            std::string *failureReason)
{
    lookup = SearchLookupIndex{};
    bool collectText = true;
    bool textIndexCleared = false;
    std::uint64_t textPostings = 0;
    std::uint64_t totalPostings = 0;
    static const char *const roles[] = {"attacker", "victim", "assister", "player"};
    static const char *const moments[] = {
        "airshot", "uber_drop", "medigun_charge_drop", "direct_hit", "deflection", "shield_charge"
    };

    for (std::uint32_t eventIndex = 0; eventIndex < index.Events.size(); ++eventIndex)
    {
        const auto &event = index.Events[eventIndex];
        std::unordered_set<std::string> eventTerms;
        eventTerms.reserve(96);
        const auto category = static_cast<std::size_t>(event.Kind);
        if (category < DemoTimeline::CategoryCount)
            eventTerms.insert("C:" + std::to_string(category));
        if (event.RecorderDeath) eventTerms.insert("RD");
        if (event.Kind == DemoTimeline::Category::StatusEffects ||
            event.Name == "derived_player_condition_changed")
            eventTerms.insert("COND");
        if (!event.Name.empty())
            eventTerms.insert("N:" + LowerLookupValue(event.Name));

        if (const auto *value = DemoTimeline::GetField(event, "death_cause"))
            eventTerms.insert("D:" + LowerLookupValue(*value));
        if (const auto *value = DemoTimeline::GetField(event, "death_crit_type"))
            eventTerms.insert("K:" + *value);
        if (const auto *value = DemoTimeline::GetField(event, "medigun_type"))
            eventTerms.insert("G:" + LowerLookupValue(*value));
        static const char *const weaponIdentifierFields[] = {
            "weapon_logclassname", "weapon_def_index", "projectile_weapon_id",
            "deflection_weapon_id", "weaponid", "itemdefindex"
        };
        for (const auto *fieldName : weaponIdentifierFields)
            if (const auto *value = DemoTimeline::GetField(event, fieldName))
                eventTerms.insert("WID:" + LowerLookupValue(*value));

        // Weapon-name matching intentionally ignores whitespace, underscores,
        // and hyphens. Keep that normalization in its own posting namespace so
        // the generic text trigram index cannot reject valid compact-name hits.
        for (const auto *fieldName : {"weapon", "weapon_name"})
        {
            const auto *value = DemoTimeline::GetField(event, fieldName);
            if (!value) continue;
            std::string compact = LowerLookupValue(*value);
            compact.erase(std::remove_if(compact.begin(), compact.end(), [](unsigned char c) {
                return c == ' ' || c == '_' || c == '-' || c == '\t';
            }), compact.end());
            if (compact.empty()) continue;
            if (compact != "deflector" && compact.compare(0, 7, "deflect") == 0)
                continue;
            std::unordered_set<std::string> weaponTerms;
            if (compact.size() >= 3)
            {
                weaponTerms.reserve(compact.size());
                for (std::size_t i = 0; i + 2 < compact.size(); ++i)
                    weaponTerms.insert("WN:" + compact.substr(i, 3));
            }
            eventTerms.insert(weaponTerms.begin(), weaponTerms.end());
        }

        for (const auto *role : roles)
            AddRoleLookupTerms(event, index, eventTerms, role);
        for (const auto *moment : moments)
            if (DemoTimeline::MatchesMoment(event, moment))
                eventTerms.insert(std::string("M:") + moment);

        if (collectText)
        {
            const auto corpus = BuildEventSearchText(event);
            if (corpus.size() > MaxSearchTextBytesPerEvent)
            {
                collectText = false;
            }
            else
            {
                std::unordered_set<std::string> textTerms;
                if (corpus.size() >= 3)
                {
                    textTerms.reserve((std::min)(corpus.size(), std::size_t(512)));
                    for (std::size_t i = 0; i + 2 < corpus.size(); ++i)
                    {
                        std::string key(1, 'T');
                        for (std::size_t j = 0; j < 3; ++j)
                        {
                            unsigned char c = static_cast<unsigned char>(corpus[i + j]);
                            if ('A' <= c && c <= 'Z') c = static_cast<unsigned char>(c - 'A' + 'a');
                            key.push_back(static_cast<char>(c));
                        }
                        textTerms.insert(std::move(key));
                    }
                }
                if (textPostings + textTerms.size() > MaxSearchTextPostings)
                    collectText = false;
                else
                {
                    textPostings += textTerms.size();
                    eventTerms.insert(textTerms.begin(), textTerms.end());
                }
            }
        }

        if (totalPostings + eventTerms.size() > MaxSearchLookupPostings)
        {
            if (failureReason) *failureReason =
                "The searchable lookup table exceeded its safety limit while indexing this demo.";
            return false;
        }
        totalPostings += eventTerms.size();
        for (const auto &term : eventTerms)
            lookup.Terms[term].push_back(eventIndex);

        if (!collectText && !textIndexCleared)
        {
            // Once the text portion exceeds its conservative storage budget,
            // remove it entirely rather than persist incomplete postings that
            // could cause false-negative substring searches.
            for (auto it = lookup.Terms.begin(); it != lookup.Terms.end(); )
            {
                if (!it->first.empty() && it->first[0] == 'T')
                {
                    totalPostings -= it->second.size();
                    it = lookup.Terms.erase(it);
                }
                else ++it;
            }
            textPostings = 0;
            textIndexCleared = true;
        }
    }

    lookup.TextComplete = collectText;
    if (lookup.Terms.size() > MaxSearchLookupTerms)
    {
        if (failureReason) *failureReason = "The searchable lookup table has too many distinct terms.";
        return false;
    }
    return true;
}

std::uint64_t HashSearchLookupIndex(const SearchLookupIndex &lookup)
{
    std::uint64_t hash = 14695981039346656037ull;
    const auto addBytes = [&](const void *data, std::size_t size) {
        const auto *bytes = static_cast<const unsigned char *>(data);
        for (std::size_t i = 0; i < size; ++i)
        {
            hash ^= bytes[i];
            hash *= 1099511628211ull;
        }
    };
    const std::uint8_t textComplete = lookup.TextComplete ? 1 : 0;
    addBytes(&textComplete, sizeof(textComplete));
    for (const auto &term : lookup.Terms)
    {
        const auto keySize = static_cast<std::uint32_t>(term.first.size());
        const auto postingCount = static_cast<std::uint32_t>(term.second.size());
        addBytes(&keySize, sizeof(keySize));
        addBytes(term.first.data(), term.first.size());
        addBytes(&postingCount, sizeof(postingCount));
        for (const auto position : term.second)
            addBytes(&position, sizeof(position));
    }
    return hash;
}


bool WriteSearchLookupIndex(std::ostream &stream, const SearchLookupIndex &lookup)
{
    stream.write(SearchLookupMagic, sizeof(SearchLookupMagic));
    const std::uint8_t textComplete = lookup.TextComplete ? 1 : 0;
    const auto termCount = static_cast<std::uint32_t>(lookup.Terms.size());
    const auto lookupHash = HashSearchLookupIndex(lookup);
    if (!WriteValue(stream, SearchLookupFormatVersion) ||
        !WriteValue(stream, textComplete) || !WriteValue(stream, termCount) ||
        !WriteValue(stream, lookupHash))
        return false;

    for (const auto &term : lookup.Terms)
    {
        const auto postingCount = static_cast<std::uint32_t>(term.second.size());
        if (term.first.empty() || term.first.size() > 256 || !postingCount ||
            !WriteString(stream, term.first) || !WriteValue(stream, postingCount))
            return false;
        std::uint32_t previous = 0;
        for (std::size_t i = 0; i < term.second.size(); ++i)
        {
            const auto position = term.second[i];
            if ((i && position <= previous) ||
                !WriteVarUInt(stream, i ? position - previous : position + 1))
                return false;
            previous = position;
        }
    }
    return bool(stream);
}

bool ReadSearchLookupIndex(std::istream &stream, std::uint32_t eventCount,
                           SearchLookupIndex &lookup)
{
    char magic[sizeof(SearchLookupMagic)]{};
    std::uint32_t version = 0, termCount = 0;
    std::uint64_t expectedHash = 0;
    std::uint8_t textComplete = 0;
    if (!stream.read(magic, sizeof(magic)) ||
        std::memcmp(magic, SearchLookupMagic, sizeof(magic)) ||
        !ReadValue(stream, version) || version != SearchLookupFormatVersion ||
        !ReadValue(stream, textComplete) || textComplete > 1 ||
        !ReadValue(stream, termCount) || termCount > MaxSearchLookupTerms ||
        !ReadValue(stream, expectedHash))
        return false;

    SearchLookupIndex decoded;
    decoded.TextComplete = textComplete != 0;
    std::string previousTerm;
    std::uint64_t totalPostings = 0;
    for (std::uint32_t termIndex = 0; termIndex < termCount; ++termIndex)
    {
        std::string key;
        std::uint32_t postingCount = 0;
        if (!ReadString(stream, key) || key.empty() || key.size() > 256 ||
            (!previousTerm.empty() && key <= previousTerm) ||
            !ReadValue(stream, postingCount) || !postingCount ||
            postingCount > eventCount)
            return false;
        if (postingCount > MaxSearchLookupPostings - totalPostings)
            return false;
        totalPostings += postingCount;
        auto &positions = decoded.Terms[key];
        positions.reserve(postingCount);
        std::uint32_t previous = 0;
        for (std::uint32_t i = 0; i < postingCount; ++i)
        {
            std::uint32_t delta = 0;
            if (!ReadVarUInt(stream, delta) || !delta)
                return false;
            const std::uint64_t position = i
                ? std::uint64_t(previous) + delta
                : std::uint64_t(delta) - 1;
            if (position >= eventCount || (i && position <= previous))
                return false;
            previous = static_cast<std::uint32_t>(position);
            positions.push_back(previous);
        }
        previousTerm = std::move(key);
    }
    if (HashSearchLookupIndex(decoded) != expectedHash)
        return false;
    lookup = std::move(decoded);
    return true;
}


void IntersectSortedPositions(std::vector<std::uint32_t> &left,
                              const std::vector<std::uint32_t> &right)
{
    std::vector<std::uint32_t> intersection;
    intersection.reserve((std::min)(left.size(), right.size()));
    std::set_intersection(left.begin(), left.end(), right.begin(), right.end(),
        std::back_inserter(intersection));
    left.swap(intersection);
}

void BuildCandidatePositions(const SearchLookupIndex &lookup,
                             const SearchBlockFilter &filter,
                             std::uint32_t eventCount,
                             std::vector<std::uint32_t> &candidates)
{
    candidates.clear();
    std::vector<const std::vector<std::uint32_t> *> categoryLists;
    categoryLists.reserve(DemoTimeline::CategoryCount);
    for (std::size_t category = 0; category < filter.Categories.size(); ++category)
    {
        if (!filter.Categories[category]) continue;
        const auto found = lookup.Terms.find("C:" + std::to_string(category));
        if (found != lookup.Terms.end())
            categoryLists.push_back(&found->second);
    }
    if (categoryLists.empty()) return;

    // Start with the narrowest AND constraint (usually a text trigram) rather
    // than first materializing a union of nearly every selected category.
    std::vector<const std::vector<std::uint32_t> *> constraints;
    constraints.reserve(filter.LookupTerms.size() + (filter.RecorderDeathsOnly ? 1u : 0u));
    for (const auto &key : filter.LookupTerms)
    {
        if (key.size() == 4 && key[0] == 'T' && !lookup.TextComplete)
            continue;
        const auto found = lookup.Terms.find(key);
        if (found == lookup.Terms.end()) return;
        constraints.push_back(&found->second);
    }
    if (filter.RecorderDeathsOnly)
    {
        const auto found = lookup.Terms.find("RD");
        if (found == lookup.Terms.end()) return;
        constraints.push_back(&found->second);
    }

    if (constraints.empty())
    {
        // An unqualified search genuinely needs the selected category union.
        for (const auto *positions : categoryLists)
        {
            if (candidates.empty())
                candidates = *positions;
            else
            {
                std::vector<std::uint32_t> merged;
                merged.reserve(candidates.size() + positions->size());
                std::set_union(candidates.begin(), candidates.end(),
                    positions->begin(), positions->end(), std::back_inserter(merged));
                candidates.swap(merged);
            }
        }
    }
    else
    {
        const auto smallest = std::min_element(constraints.begin(), constraints.end(),
            [](const auto *left, const auto *right) { return left->size() < right->size(); });
        candidates = **smallest;
        for (const auto *constraint : constraints)
        {
            if (constraint == *smallest) continue;
            IntersectSortedPositions(candidates, *constraint);
            if (candidates.empty()) return;
        }

        // Category is an OR constraint. Apply it to the narrowed candidate
        // stream using binary searches instead of allocating a large union.
        candidates.erase(std::remove_if(candidates.begin(), candidates.end(),
            [&](std::uint32_t position) {
                for (const auto *category : categoryLists)
                    if (std::binary_search(category->begin(), category->end(), position))
                        return false;
                return true;
            }), candidates.end());
    }

    candidates.erase(std::remove_if(candidates.begin(), candidates.end(),
        [&](std::uint32_t position) { return position >= eventCount; }), candidates.end());
}

bool BlockMatchesSearch(const EventBlockDirectoryEntry &block, const SearchBlockFilter &filter)
{
    bool selectedCategoryPresent = false;
    for (std::size_t i = 0; i < DemoTimeline::CategoryCount; ++i)
        if (filter.Categories[i] && block.CategoryCounts[i] != 0)
        {
            selectedCategoryPresent = true;
            break;
        }
    if (!selectedCategoryPresent) return false;
    if (filter.MinTick >= 0 && block.MaxTick < filter.MinTick) return false;
    if (filter.MaxTick >= 0 && block.MinTick > filter.MaxTick) return false;
    if (filter.RecorderDeathsOnly && block.RecorderDeathCount == 0) return false;
    for (const auto &needle : filter.TextNeedles)
        if (!needle.empty() && !BloomMayContain(block.TextBloom, needle))
            return false;
    return true;
}

bool ReadCachedEvent(std::istream &stream, DemoTimeline::Event &event,
                     const std::vector<std::string> &dictionary, std::uint32_t version)
{
    std::uint8_t kind = 0, recorderDeath = 0;
    std::uint32_t nameIndex = 0, summaryIndex = 0;
    std::uint32_t rawFields = 0, enrichedFields = 0;
    const bool compact = version >= CompactEventsCacheVersion;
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

    if (kind > std::uint8_t(DemoTimeline::Category::Other) || recorderDeath > 1 ||
        nameIndex >= dictionary.size() || summaryIndex >= dictionary.size() ||
        std::uint64_t(rawFields) + enrichedFields > MaxFieldsPerEvent)
        return false;
    if (version < DeathsCategoryCacheVersion)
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
            !ReadValue(stream, layer) || keyIndex >= dictionary.size() || valueIndex >= dictionary.size() ||
            layer > static_cast<std::uint8_t>(DemoTimeline::FieldLayer::Derived))
            return false;
        event.EnrichedFields.push_back({dictionary[keyIndex], dictionary[valueIndex],
            static_cast<DemoTimeline::FieldLayer>(layer)});
    }
    return bool(stream);
}

bool ReadBlockDirectoryEntry(std::istream &stream, EventBlockDirectoryEntry &block)
{
    if (!ReadValue(stream, block.FirstEvent) || !ReadValue(stream, block.EventCount) ||
        !ReadValue(stream, block.MinTick) || !ReadValue(stream, block.MaxTick))
        return false;
    for (auto &count : block.CategoryCounts)
        if (!ReadValue(stream, count)) return false;
    if (!ReadValue(stream, block.RecorderDeathCount)) return false;
    for (auto &word : block.TextBloom)
        if (!ReadValue(stream, word)) return false;
    return ReadValue(stream, block.PayloadBytes);
}


bool ReadStringDictionary(std::istream &stream, std::vector<std::string> &dictionary,
                          bool frontCoded)
{
    std::uint32_t dictionaryCount = 0;
    if (!(frontCoded ? ReadVarUInt(stream, dictionaryCount) : ReadValue(stream, dictionaryCount)) ||
        !dictionaryCount || dictionaryCount > MaxDictionaryStrings)
        return false;
    dictionary.clear();
    dictionary.reserve(dictionaryCount);
    std::string previousDictionaryValue;
    for (std::uint32_t i = 0; i < dictionaryCount; ++i)
    {
        std::string value;
        if (frontCoded)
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
    return true;
}

std::string DecodedEventBlockCacheKey(const std::string &directoryKey,
                                    std::uintmax_t cacheFileSize,
                                    std::int64_t cacheFileModified,
                                    std::uint64_t directoryHash,
                                    std::size_t blockIndex)
{
    std::string key = directoryKey;
    key.push_back('\0');
    key += std::to_string(cacheFileSize);
    key.push_back(':');
    key += std::to_string(cacheFileModified);
    key.push_back(':');
    key += std::to_string(directoryHash);
    key.push_back(':');
    key += std::to_string(blockIndex);
    return key;
}

std::size_t EstimateDecodedEventBlockMemory(const std::vector<DemoTimeline::Event> &events)
{
    std::size_t bytes = sizeof(events) + events.capacity() * sizeof(DemoTimeline::Event);
    const auto add = [&](std::size_t amount) {
        if (amount > (std::numeric_limits<std::size_t>::max)() - bytes)
            bytes = (std::numeric_limits<std::size_t>::max)();
        else
            bytes += amount;
    };
    const auto addString = [&](const std::string &value) { add(value.capacity() + 1); };
    for (const auto &event : events)
    {
        addString(event.Name);
        addString(event.Summary);
        add(event.Fields.size() *
            (sizeof(std::pair<const std::string, std::string>) + 4 * sizeof(void *)));
        for (const auto &field : event.Fields)
        {
            addString(field.first);
            addString(field.second);
        }
        add(event.EnrichedFields.capacity() * sizeof(DemoTimeline::EnrichedField));
        for (const auto &field : event.EnrichedFields)
        {
            addString(field.Name);
            addString(field.Value);
        }
    }
    return bytes;
}

std::shared_ptr<const std::vector<DemoTimeline::Event>> FindDecodedEventBlock(
    const std::string &key)
{
    const auto found = DecodedEventBlockCache.find(key);
    if (found == DecodedEventBlockCache.end()) return {};
    DecodedEventBlockLru.splice(DecodedEventBlockLru.begin(), DecodedEventBlockLru,
                                found->second.LruPosition);
    return found->second.Events;
}

void StoreDecodedEventBlock(
    const std::string &key, const std::string &directoryKey,
    const std::shared_ptr<const std::vector<DemoTimeline::Event>> &events)
{
    if (!events) return;
    const auto estimatedBytes = EstimateDecodedEventBlockMemory(*events);
    if (estimatedBytes > DecodedEventBlockCacheBudgetBytes) return;

    RemoveDecodedEventBlockCacheEntry(key);
    while (DecodedEventBlockCacheBytes > DecodedEventBlockCacheBudgetBytes - estimatedBytes &&
           !DecodedEventBlockLru.empty())
    {
        const auto oldestKey = DecodedEventBlockLru.back();
        RemoveDecodedEventBlockCacheEntry(oldestKey);
    }

    DecodedEventBlockLru.push_front(key);
    try
    {
        DecodedEventBlockCacheEntry entry;
        entry.Events = events;
        entry.DirectoryKey = directoryKey;
        entry.EstimatedBytes = estimatedBytes;
        entry.LruPosition = DecodedEventBlockLru.begin();
        const auto inserted = DecodedEventBlockCache.emplace(key, std::move(entry));
        if (inserted.second)
            DecodedEventBlockCacheBytes += estimatedBytes;
        else
            DecodedEventBlockLru.pop_front();
    }
    catch (...)
    {
        DecodedEventBlockLru.pop_front();
        throw;
    }
}

bool DecodeEventBlock(std::istream &stream, const EventBlockDirectoryEntry &block,
                      std::uint32_t version,
                      std::vector<DemoTimeline::Event> &decodedEvents)
{
    stream.clear();
    stream.seekg(static_cast<std::streamoff>(block.PayloadOffset), std::ios::beg);
    if (!stream) return false;
    const auto blockStart = stream.tellg();
    if (blockStart < std::streampos(0)) return false;

    std::vector<std::string> dictionary;
    if (!ReadStringDictionary(stream, dictionary, true)) return false;

    decodedEvents.clear();
    decodedEvents.reserve(block.EventCount);
    EventBlockDirectoryEntry observed;
    observed.FirstEvent = block.FirstEvent;
    int previousTick = (std::numeric_limits<int>::min)();
    for (std::uint32_t localIndex = 0; localIndex < block.EventCount; ++localIndex)
    {
        DemoTimeline::Event event;
        if (!ReadCachedEvent(stream, event, dictionary, version) ||
            event.Tick < previousTick || event.Tick < block.MinTick || event.Tick > block.MaxTick)
            return false;
        previousTick = event.Tick;
        if (localIndex == 0) observed.MinTick = event.Tick;
        observed.MaxTick = event.Tick;
        const auto category = static_cast<std::size_t>(event.Kind);
        if (category >= observed.CategoryCounts.size()) return false;
        ++observed.CategoryCounts[category];
        if (event.RecorderDeath) ++observed.RecorderDeathCount;
        AddEventTextBloom(event, observed.TextBloom);
        decodedEvents.push_back(std::move(event));
    }

    const auto blockEnd = stream.tellg();
    if (blockEnd < blockStart ||
        static_cast<std::uint64_t>(static_cast<std::streamoff>(blockEnd - blockStart)) != block.PayloadBytes ||
        observed.MinTick != block.MinTick || observed.MaxTick != block.MaxTick ||
        observed.CategoryCounts != block.CategoryCounts ||
        observed.RecorderDeathCount != block.RecorderDeathCount ||
        observed.TextBloom != block.TextBloom)
        return false;

    return bool(stream);
}

bool ReadCacheFile(const std::filesystem::path &cacheFile, const std::filesystem::path &source,
                   DemoTimeline::Index *index, CacheHeader *metadata, std::uint64_t expectedOptionsFingerprint,
                   bool retainPlayerStates, const SearchBlockFilter *blockFilter,
                   std::vector<std::uint32_t> *eventIndices, BlockReadDiagnostics *blockDiagnostics,
                   std::vector<DecodedEventBlock> *decodedEventBlocks)
{
    std::lock_guard<std::mutex> cacheLock(CacheIoMutex);
    if (eventIndices) eventIndices->clear();
    if (decodedEventBlocks) decodedEventBlocks->clear();
    if (blockDiagnostics) *blockDiagnostics = BlockReadDiagnostics{};

    std::error_code error;
    const auto bytes = std::filesystem::file_size(cacheFile, error);
    if (error || bytes > MaxCacheBytes)
        return false;

    std::ifstream stream(cacheFile, std::ios::binary);
    CacheHeader header;
    if (!stream || !ReadHeader(stream, header, index != nullptr && retainPlayerStates,
                                index == nullptr || !retainPlayerStates))
        return false;
    if (expectedOptionsFingerprint && header.OptionsFingerprint != expectedOptionsFingerprint)
        return false;

    error.clear();
    const auto sourceSize = std::filesystem::file_size(source, error);
    if (error || sourceSize != header.SourceSize)
        return false;
    try
    {
        if (ModifiedTime(source) != header.SourceModified ||
            PathKey(source) != PathKey(std::filesystem::u8path(header.SourcePath)))
            return false;
    }
    catch (...)
    {
        return false;
    }

    if (metadata) *metadata = header;
    if (!index) return true;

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

    if (header.Version < SearchBlocksCacheVersion)
    {
        // Versions 20-26 keep the original file-wide dictionary and event
        // payload. Preserve that layout and decode the complete legacy index.
        std::vector<std::string> dictionary;
        if (!ReadStringDictionary(stream, dictionary,
                header.Version >= FrontCodedDictionaryCacheVersion))
            return false;
        result.Events.reserve(header.EventCount);
        for (std::uint32_t i = 0; i < header.EventCount; ++i)
        {
            DemoTimeline::Event event;
            if (!ReadCachedEvent(stream, event, dictionary, header.Version))
                return false;
            result.Events.push_back(std::move(event));
        }
        if (!stream) return false;
        if (blockDiagnostics)
        {
            blockDiagnostics->BlocksTotal = result.Events.empty() ? 0 : 1;
            blockDiagnostics->BlocksRead = result.Events.empty() ? 0 : 1;
            blockDiagnostics->EventsDecoded = result.Events.size();
            blockDiagnostics->DecodedBlockCacheMemoryBytes = DecodedEventBlockCacheBytes;
        }
        if (decodedEventBlocks && !result.Events.empty())
        {
            auto events = std::make_shared<std::vector<DemoTimeline::Event>>(
                result.Events);
            decodedEventBlocks->push_back({0, std::move(events)});
        }
        if (eventIndices)
        {
            eventIndices->reserve(result.Events.size());
            for (std::uint32_t i = 0; i < result.Events.size(); ++i)
                eventIndices->push_back(i);
        }
        *index = std::move(result);
        return true;
    }

    // The block directory is independent of the active query. Reuse a
    // previously validated copy for a different filter combination when the
    // cache file and source identity have not changed.
    std::shared_ptr<const ValidatedSearchDirectory> cachedDirectory;
    std::vector<EventBlockDirectoryEntry> uncachedBlocks;
    const std::vector<EventBlockDirectoryEntry> *blockEntries = nullptr;
    std::uint64_t payloadOffset = 0;
    std::uint64_t totalPayloadBytes = 0;
    std::uint64_t directoryHashFromFile = 0;
    std::string directoryCacheKey;
    std::int64_t cacheFileModified = 0;
    try
    {
        directoryCacheKey = PathKey(cacheFile);
        cacheFileModified = ModifiedTime(cacheFile);
        cachedDirectory = FindSearchDirectoryCache(
            directoryCacheKey, bytes, cacheFileModified, header);
    }
    catch (...)
    {
        return false;
    }

    if (cachedDirectory)
    {
        payloadOffset = cachedDirectory->PayloadOffset;
        totalPayloadBytes = cachedDirectory->PayloadBytes;
        if (payloadOffset > bytes || totalPayloadBytes != bytes - payloadOffset ||
            cachedDirectory->Blocks.size() !=
                (header.EventCount + SearchBlockEventCount - 1) / SearchBlockEventCount)
            return false;
        blockEntries = &cachedDirectory->Blocks;
        if (blockDiagnostics) ++blockDiagnostics->DirectoryCacheHits;
    }
    else
    {
        if (blockDiagnostics) ++blockDiagnostics->DirectoryCacheMisses;
        // A directory miss is fully validated before it is eligible for reuse.
        std::uint32_t blockCount = 0;
        std::uint64_t storedDirectoryHash = 0;
        if (!ReadValue(stream, blockCount) || !ReadValue(stream, storedDirectoryHash) ||
            blockCount != (header.EventCount + SearchBlockEventCount - 1) / SearchBlockEventCount)
            return false;
        uncachedBlocks.reserve(blockCount);
        std::uint64_t measuredPayloadBytes = 0;
        std::uint32_t expectedFirstEvent = 0;
        int previousBlockMaxTick = (std::numeric_limits<int>::min)();
        for (std::uint32_t i = 0; i < blockCount; ++i)
        {
            EventBlockDirectoryEntry block;
            if (!ReadBlockDirectoryEntry(stream, block) ||
                block.FirstEvent != expectedFirstEvent ||
                !block.EventCount || block.EventCount > SearchBlockEventCount ||
                (i + 1 < blockCount && block.EventCount != SearchBlockEventCount) ||
                block.MinTick > block.MaxTick || (i && block.MinTick < previousBlockMaxTick) ||
                !block.PayloadBytes || block.RecorderDeathCount > block.EventCount)
                return false;
            std::uint64_t categoryTotal = 0;
            for (const auto count : block.CategoryCounts) categoryTotal += count;
            if (categoryTotal != block.EventCount)
                return false;
            if (block.PayloadBytes > (std::numeric_limits<std::uint64_t>::max)() - measuredPayloadBytes)
                return false;
            measuredPayloadBytes += block.PayloadBytes;
            expectedFirstEvent += block.EventCount;
            previousBlockMaxTick = block.MaxTick;
            uncachedBlocks.push_back(std::move(block));
        }
        if (expectedFirstEvent != header.EventCount ||
            HashDirectory(uncachedBlocks) != storedDirectoryHash)
            return false;
        directoryHashFromFile = storedDirectoryHash;
        SearchLookupIndex uncachedLookup;
        if (header.Version >= SearchLookupCacheVersion &&
            !ReadSearchLookupIndex(stream, header.EventCount, uncachedLookup))
            return false;
        if (header.Version >= SearchRowsCacheVersion)
        {
            std::uint32_t searchRowsBytes = 0;
            if (!ReadValue(stream, searchRowsBytes)) return false;
            const auto rowsStart = stream.tellg();
            if (rowsStart < std::streampos(0)) return false;
            const auto rowsOffset = static_cast<std::uint64_t>(static_cast<std::streamoff>(rowsStart));
            if (rowsOffset > bytes || searchRowsBytes > bytes - rowsOffset)
                return false;
            stream.seekg(static_cast<std::streamoff>(searchRowsBytes), std::ios::cur);
            if (!stream) return false;
        }
        const auto payloadStart = stream.tellg();
        if (payloadStart < std::streampos(0))
            return false;
        payloadOffset = static_cast<std::uint64_t>(static_cast<std::streamoff>(payloadStart));
        totalPayloadBytes = measuredPayloadBytes;
        if (payloadOffset > bytes || totalPayloadBytes != bytes - payloadOffset)
            return false;
        std::uint64_t nextPayloadOffset = payloadOffset;
        for (auto &block : uncachedBlocks)
        {
            block.PayloadOffset = nextPayloadOffset;
            nextPayloadOffset += block.PayloadBytes;
        }

        // Caching is optional; a memory allocation failure must not invalidate
        // an otherwise readable .didx file or interrupt this search.
        try
        {
            auto directory = std::make_shared<ValidatedSearchDirectory>();
            directory->Blocks = std::move(uncachedBlocks);
            directory->Lookup = std::move(uncachedLookup);
            directory->PayloadOffset = payloadOffset;
            directory->PayloadBytes = totalPayloadBytes;
            directory->DirectoryHash = storedDirectoryHash;
            cachedDirectory = std::move(directory);
            blockEntries = &cachedDirectory->Blocks;
            try
            {
                StoreSearchDirectoryCache(
                    directoryCacheKey, cachedDirectory, bytes, cacheFileModified, header);
            }
            catch (...)
            {
                // Keep the validated directory locally even if LRU retention fails.
            }
        }
        catch (...)
        {
            blockEntries = &uncachedBlocks;
        }
    }

    if (!blockEntries)
        return false;
    const auto &blocks = *blockEntries;
    const SearchLookupIndex *searchLookup = cachedDirectory
        ? &cachedDirectory->Lookup : nullptr;
    std::vector<std::uint32_t> candidatePositions;
    const bool lookupSearch = blockFilter && header.Version >= SearchLookupCacheVersion && searchLookup;
    if (lookupSearch)
        BuildCandidatePositions(*searchLookup, *blockFilter, header.EventCount, candidatePositions);

    std::vector<bool> selected(blocks.size(), true);
    std::size_t selectedEventCount = 0;
    std::size_t skippedBlocks = 0;
    for (std::size_t i = 0; i < blocks.size(); ++i)
    {
        const auto &block = blocks[i];
        bool containsCandidate = true;
        if (lookupSearch)
        {
            const auto first = std::lower_bound(candidatePositions.begin(), candidatePositions.end(), block.FirstEvent);
            containsCandidate = first != candidatePositions.end() &&
                *first < block.FirstEvent + block.EventCount;
        }
        selected[i] = containsCandidate && (!blockFilter || BlockMatchesSearch(block, *blockFilter));
        if (selected[i]) selectedEventCount += block.EventCount;
        else ++skippedBlocks;
    }
    const bool partial = skippedBlocks != 0;
    if (blockDiagnostics)
    {
        blockDiagnostics->BlocksTotal = blocks.size();
        blockDiagnostics->BlocksSkipped = skippedBlocks;
        blockDiagnostics->LookupCandidates = lookupSearch ? candidatePositions.size() : selectedEventCount;
        blockDiagnostics->Partial = partial;
    }
    if (decodedEventBlocks)
        decodedEventBlocks->reserve(blocks.size() - skippedBlocks);
    else
        result.Events.reserve(selectedEventCount);
    if (eventIndices) eventIndices->reserve(lookupSearch ? candidatePositions.size() : selectedEventCount);
    if (eventIndices)
    {
        if (lookupSearch)
        {
            for (const auto position : candidatePositions)
            {
                const auto block = std::upper_bound(blocks.begin(), blocks.end(), position,
                    [](std::uint32_t event, const EventBlockDirectoryEntry &candidate) {
                        return event < candidate.FirstEvent;
                    });
                if (block == blocks.begin()) continue;
                const auto &owner = *std::prev(block);
                const auto blockIndex = static_cast<std::size_t>(std::distance(blocks.begin(), std::prev(block)));
                if (position >= owner.FirstEvent + owner.EventCount || !selected[blockIndex]) continue;
                eventIndices->push_back(position);
            }
        }
        else
        {
            for (std::size_t i = 0; i < blocks.size(); ++i)
                if (selected[i])
                    for (std::uint32_t local = 0; local < blocks[i].EventCount; ++local)
                        eventIndices->push_back(blocks[i].FirstEvent + local);
        }
    }

    const std::uint64_t directoryHash = cachedDirectory
        ? cachedDirectory->DirectoryHash : directoryHashFromFile;
    for (std::size_t blockIndex = 0; blockIndex < blocks.size(); ++blockIndex)
    {
        const auto &block = blocks[blockIndex];
        if (!selected[blockIndex])
            continue;

        if (decodedEventBlocks)
        {
            const auto decodedKey = DecodedEventBlockCacheKey(
                directoryCacheKey, bytes, cacheFileModified, directoryHash, blockIndex);
            auto decoded = FindDecodedEventBlock(decodedKey);
            if (decoded)
            {
                if (blockDiagnostics) ++blockDiagnostics->DecodedBlockCacheHits;
            }
            else
            {
                if (blockDiagnostics) ++blockDiagnostics->DecodedBlockCacheMisses;
                auto decodedValues = std::make_shared<std::vector<DemoTimeline::Event>>();
                if (!DecodeEventBlock(stream, block, header.Version, *decodedValues))
                    return false;
                if (blockDiagnostics)
                {
                    ++blockDiagnostics->BlocksRead;
                    blockDiagnostics->EventsDecoded += decodedValues->size();
                }
                decoded = decodedValues;
                try
                {
                    StoreDecodedEventBlock(decodedKey, directoryCacheKey, decoded);
                }
                catch (...)
                {
                    // Keep the successfully decoded block for this search even
                    // when retaining it in the bounded cache cannot be completed.
                }
            }
            decodedEventBlocks->push_back({block.FirstEvent, std::move(decoded)});
        }
        else
        {
            std::vector<DemoTimeline::Event> decoded;
            if (!DecodeEventBlock(stream, block, header.Version, decoded))
                return false;
            for (auto &event : decoded)
                result.Events.push_back(std::move(event));
            if (blockDiagnostics)
            {
                ++blockDiagnostics->BlocksRead;
                blockDiagnostics->EventsDecoded += decoded.size();
            }

        }
    }
    if (blockDiagnostics)
        blockDiagnostics->DecodedBlockCacheMemoryBytes = DecodedEventBlockCacheBytes;
    if (!decodedEventBlocks && !stream)
        return false;
    if (!decodedEventBlocks && !partial && result.Events.size() != header.EventCount)
        return false;
    *index = std::move(result);
    return true;
}


bool ReadSearchRows(const std::filesystem::path &cacheFile, const std::filesystem::path &source,
                    std::vector<DemoTimeline::SearchEventRow> &rows,
                    SearchLookupIndex &lookup, CacheHeader *metadata,
                    std::uint64_t expectedOptionsFingerprint)
{
    std::lock_guard<std::mutex> cacheLock(CacheIoMutex);
    rows.clear();
    lookup = SearchLookupIndex{};
    std::error_code error;
    const auto bytes = std::filesystem::file_size(cacheFile, error);
    if (error || bytes > MaxCacheBytes) return false;
    std::ifstream stream(cacheFile, std::ios::binary);
    CacheHeader header;
    if (!stream || !ReadHeader(stream, header, true, false) ||
        header.Version < SearchRowsCacheVersion ||
        (expectedOptionsFingerprint && header.OptionsFingerprint != expectedOptionsFingerprint))
        return false;
    error.clear();
    const auto sourceSize = std::filesystem::file_size(source, error);
    if (error || sourceSize != header.SourceSize) return false;
    try
    {
        if (ModifiedTime(source) != header.SourceModified ||
            PathKey(source) != PathKey(std::filesystem::u8path(header.SourcePath)))
            return false;
    }
    catch (...) { return false; }

    std::uint32_t blockCount = 0;
    std::uint64_t storedDirectoryHash = 0;
    const std::uint32_t expectedBlocks = static_cast<std::uint32_t>(
        (header.EventCount + SearchBlockEventCount - 1) / SearchBlockEventCount);
    if (!ReadValue(stream, blockCount) || !ReadValue(stream, storedDirectoryHash) ||
        blockCount != expectedBlocks)
        return false;
    std::vector<EventBlockDirectoryEntry> blocks;
    blocks.reserve(blockCount);
    std::uint32_t expectedFirstEvent = 0;
    int previousBlockMaxTick = (std::numeric_limits<int>::min)();
    std::uint64_t eventPayloadBytes = 0;
    for (std::uint32_t i = 0; i < blockCount; ++i)
    {
        EventBlockDirectoryEntry block;
        if (!ReadBlockDirectoryEntry(stream, block) ||
            block.FirstEvent != expectedFirstEvent || !block.EventCount ||
            block.EventCount > SearchBlockEventCount ||
            (i + 1 < blockCount && block.EventCount != SearchBlockEventCount) ||
            block.MinTick > block.MaxTick || (i && block.MinTick < previousBlockMaxTick) ||
            !block.PayloadBytes || block.RecorderDeathCount > block.EventCount)
            return false;
        std::uint64_t categoryTotal = 0;
        for (const auto count : block.CategoryCounts) categoryTotal += count;
        if (categoryTotal != block.EventCount ||
            block.PayloadBytes > (std::numeric_limits<std::uint64_t>::max)() - eventPayloadBytes)
            return false;
        eventPayloadBytes += block.PayloadBytes;
        expectedFirstEvent += block.EventCount;
        previousBlockMaxTick = block.MaxTick;
        blocks.push_back(std::move(block));
    }
    if (expectedFirstEvent != header.EventCount || HashDirectory(blocks) != storedDirectoryHash)
        return false;
    if (!ReadSearchLookupIndex(stream, header.EventCount, lookup))
        return false;
    std::uint32_t rowBytes = 0;
    if (!ReadValue(stream, rowBytes)) return false;
    const auto rowStart = stream.tellg();
    if (rowStart < std::streampos(0)) return false;
    const auto rowOffset = static_cast<std::uint64_t>(static_cast<std::streamoff>(rowStart));
    if (rowOffset > bytes || rowBytes > bytes - rowOffset ||
        eventPayloadBytes != bytes - rowOffset - rowBytes)
        return false;
    if (!ReadSearchRowsPayload(stream, header.EventCount, rows))
        return false;
    const auto rowEnd = stream.tellg();
    if (rowEnd < rowStart ||
        static_cast<std::uint64_t>(static_cast<std::streamoff>(rowEnd - rowStart)) != rowBytes)
    {
        rows.clear();
        return false;
    }
    if (metadata) *metadata = std::move(header);
    return true;
}

bool ReadEventAt(const std::filesystem::path &cacheFile, const std::filesystem::path &source,
                 std::uint32_t eventIndex, int tick, const std::string &eventName,
                 DemoTimeline::Event &event, std::uint64_t expectedOptionsFingerprint)
{
    SearchBlockFilter filter;
    filter.Categories.fill(true);
    if (!eventName.empty()) filter.LookupTerms.push_back("N:" + LowerLookupValue(eventName));
    filter.MinTick = tick;
    filter.MaxTick = tick;
    DemoTimeline::Index headerOnlyIndex;
    std::vector<std::uint32_t> candidateIndices;
    std::vector<DecodedEventBlock> decodedBlocks;
    BlockReadDiagnostics diagnostics;
    if (!ReadCacheFile(cacheFile, source, &headerOnlyIndex, nullptr,
            expectedOptionsFingerprint, false, &filter, &candidateIndices,
            &diagnostics, &decodedBlocks))
        return false;
    for (const auto &block : decodedBlocks)
    {
        if (!block.Events || eventIndex < block.FirstEvent) continue;
        const auto localIndex = static_cast<std::size_t>(eventIndex - block.FirstEvent);
        if (localIndex >= block.Events->size()) continue;
        if ((*block.Events)[localIndex].Tick != tick) return false;
        event = (*block.Events)[localIndex];
        return true;
    }
    return false;
}

void BuildSearchRows(const DemoTimeline::Index &index,
                     std::vector<DemoTimeline::SearchEventRow> &rows)
{
    rows.clear();
    rows.reserve(index.Events.size());
    for (std::uint32_t i = 0; i < index.Events.size(); ++i)
        rows.push_back(MakeSearchEventRow(index.Events[i], i));
}

void BuildSearchCandidatePositions(const SearchLookupIndex &lookup,
                                   const SearchBlockFilter &filter,
                                   std::uint32_t eventCount,
                                   std::vector<std::uint32_t> &candidates)
{
    BuildCandidatePositions(lookup, filter, eventCount, candidates);
}

bool RelinkCacheFile(const std::filesystem::path &oldCacheFile,
                     const std::filesystem::path &newCacheFile,
                     const std::filesystem::path &oldSource,
                     const std::filesystem::path &newSource,
                     std::uint64_t expectedOptionsFingerprint,
                     std::string *failureReason)
{
    std::lock_guard<std::mutex> cacheLock(CacheIoMutex);
    if (failureReason) failureReason->clear();
    auto fail = [&](const std::string &message) {
        if (failureReason) *failureReason = message;
        return false;
    };

    if (PathKey(oldSource) == PathKey(newSource))
        return true;
    std::error_code error;
    if (!std::filesystem::is_regular_file(newSource, error) || error)
        return fail("The moved demo is missing or cannot be inspected.");
    const auto newSize = std::filesystem::file_size(newSource, error);
    if (error)
        return fail("The moved demo's size could not be read.");
    std::int64_t newModified = 0;
    try
    {
        newModified = ModifiedTime(newSource);
    }
    catch (...)
    {
        return fail("The moved demo's modification time could not be read.");
    }

    const auto oldBytes = std::filesystem::file_size(oldCacheFile, error);
    if (error || oldBytes > MaxCacheBytes)
        return fail("The previous cache file is unavailable or exceeds the cache safety limit.");

    std::ifstream input(oldCacheFile, std::ios::binary);
    if (!input)
        return fail("The previous cache file could not be opened.");

    // Read the small identity prefix separately so the source path can be replaced
    // without decoding or rewriting the (potentially large) indexed event payload.
    char magic[sizeof(CacheMagic)]{};
    std::uint32_t version = 0;
    std::uint64_t sourceSize = 0, optionsFingerprint = 0;
    std::int64_t sourceModified = 0;
    std::string storedSource;
    if (!input.read(magic, sizeof(magic)) || std::memcmp(magic, CacheMagic, sizeof(magic)) ||
        !ReadValue(input, version) || version < LegacyCacheVersion || version > CacheVersion ||
        !ReadValue(input, sourceSize) || !ReadValue(input, sourceModified) ||
        !ReadValue(input, optionsFingerprint) || !ReadString(input, storedSource))
        return fail("The previous cache header is invalid.");

    const auto payloadOffset = input.tellg();
    if (payloadOffset < std::streampos(0))
        return fail("The previous cache header position is invalid.");

    CacheHeader header;
    input.clear();
    input.seekg(0);
    if (!input || !ReadHeader(input, header, false))
        return fail("The previous cache metadata failed validation.");
    if (PathKey(std::filesystem::u8path(storedSource)) != PathKey(oldSource) ||
        PathKey(std::filesystem::u8path(header.SourcePath)) != PathKey(oldSource))
        return fail("The previous cache belongs to a different source path.");
    if (expectedOptionsFingerprint && header.OptionsFingerprint != expectedOptionsFingerprint)
        return fail("The previous cache was built with different indexing options.");
    if (newSize != header.SourceSize || newModified != header.SourceModified)
        return fail("The moved demo's size or modification time changed; its cache will need re-indexing.");

    // A destination cache may already exist if the destination was previously
    // indexed. Never replace it with an unverified cache from another source.
    error.clear();
    if (std::filesystem::exists(newCacheFile, error) && !error)
        return fail("A cache already exists for the destination path; it was left untouched.");
    if (error)
        return fail("The destination cache path could not be inspected: " + error.message());

    error.clear();
    std::filesystem::create_directories(newCacheFile.parent_path(), error);
    if (error)
        return fail("Could not create the destination cache directory: " + error.message());

    auto temporary = newCacheFile;
    temporary += ".relink.tmp";
    error.clear();
    std::filesystem::remove(temporary, error);
    error.clear();

    std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
    if (!output)
        return fail("Could not create a temporary destination cache.");

    input.clear();
    input.seekg(0);
    const bool prefixRead = input.read(magic, sizeof(magic)).good() &&
        ReadValue(input, version) && ReadValue(input, sourceSize) &&
        ReadValue(input, sourceModified) && ReadValue(input, optionsFingerprint);
    bool ok = prefixRead;
    if (ok)
    {
        output.write(magic, sizeof(magic));
        ok = WriteValue(output, version) && WriteValue(output, sourceSize) &&
            WriteValue(output, sourceModified) && WriteValue(output, optionsFingerprint) &&
            WriteString(output, PathText(Canonical(newSource)));
    }
    input.clear();
    input.seekg(payloadOffset);
    if (!input)
        ok = false;

    std::array<char, 64 * 1024> buffer{};
    while (ok && input)
    {
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const auto count = input.gcount();
        if (count > 0)
            output.write(buffer.data(), count);
        if (!output)
            ok = false;
    }
    if (!input.eof())
        ok = false;
    output.flush();
    ok = ok && bool(output);
    output.close();
    ok = ok && bool(output);
    if (!ok)
    {
        std::error_code removeError;
        std::filesystem::remove(temporary, removeError);
        return fail("Copying the cached event payload failed; the original cache was preserved.");
    }

    error.clear();
    const auto rewrittenBytes = std::filesystem::file_size(temporary, error);
    if (error || rewrittenBytes > MaxCacheBytes)
    {
        std::error_code removeError;
        std::filesystem::remove(temporary, removeError);
        return fail("The rekeyed cache exceeds the cache safety limit or its size could not be verified.");
    }
    error.clear();
    std::filesystem::rename(temporary, newCacheFile, error);
    if (error)
    {
        std::error_code removeError;
        std::filesystem::remove(temporary, removeError);
        return fail("Could not install the rekeyed cache: " + error.message());
    }
    InvalidateSearchDirectoryCacheForPath(oldCacheFile);
    InvalidateSearchDirectoryCacheForPath(newCacheFile);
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

    std::array<std::uint32_t, DemoTimeline::CategoryCount> categoryCounts{};
    for (std::size_t eventIndex = 0; eventIndex < index.Events.size(); ++eventIndex)
    {
        const auto &event = index.Events[eventIndex];
        const auto category = static_cast<std::size_t>(event.Kind);
        if (category >= categoryCounts.size())
            return fail("Event " + std::to_string(eventIndex) + " (" + event.Name + ") has an invalid category.");
        ++categoryCounts[category];
        for (const auto &field : event.EnrichedFields)
            if (static_cast<std::uint8_t>(field.Layer) >
                static_cast<std::uint8_t>(DemoTimeline::FieldLayer::Derived))
                return fail("Event " + event.Name + " has an invalid enriched-field layer.");
    }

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
    std::vector<EventBlockDirectoryEntry> blocks;
    if (!BuildEventBlockDirectory(index.Events, blocks, failureReason))
    {
        stream.close();
        std::filesystem::remove(temporary, error);
        return false;
    }
    SearchLookupIndex searchLookup;
    if (!BuildSearchLookupIndex(index, searchLookup, failureReason))
    {
        stream.close();
        std::filesystem::remove(temporary, error);
        return false;
    }

    const auto blockCount = static_cast<std::uint32_t>(blocks.size());
    if (!WriteValue(stream, blockCount))
        return failTemp("Failed while writing the cache search-block count.");
    const std::streampos directoryHashPosition = stream.tellp();
    if (directoryHashPosition < std::streampos(0) || !WriteValue(stream, std::uint64_t(0)))
        return failTemp("Failed while reserving the cache search-directory checksum.");
    std::vector<std::streampos> blockPayloadSizePositions;
    blockPayloadSizePositions.reserve(blocks.size());
    for (const auto &block : blocks)
    {
        if (!WriteValue(stream, block.FirstEvent) || !WriteValue(stream, block.EventCount) ||
            !WriteValue(stream, block.MinTick) || !WriteValue(stream, block.MaxTick))
            return failTemp("Failed while writing a cache search-block range.");
        for (const auto count : block.CategoryCounts)
            if (!WriteValue(stream, count)) return failTemp("Failed while writing cache block category counts.");
        if (!WriteValue(stream, block.RecorderDeathCount))
            return failTemp("Failed while writing cache block recorder-death count.");
        for (const auto word : block.TextBloom)
            if (!WriteValue(stream, word)) return failTemp("Failed while writing cache block text prefilter.");
        const auto sizePosition = stream.tellp();
        if (sizePosition < std::streampos(0) || !WriteValue(stream, std::uint32_t(0)))
            return failTemp("Failed while reserving a cache block payload length.");
        blockPayloadSizePositions.push_back(sizePosition);
    }

    if (!WriteSearchLookupIndex(stream, searchLookup))
        return failTemp("Failed while writing the searchable lookup table.");

    const auto searchRowsSizePosition = stream.tellp();
    if (searchRowsSizePosition < std::streampos(0) || !WriteValue(stream, std::uint32_t(0)))
        return failTemp("Failed while reserving the compact search-row table size.");
    const auto searchRowsStart = stream.tellp();
    if (searchRowsStart < std::streampos(0) || !WriteSearchRows(stream, index))
        return failTemp("Failed while writing the compact search-row table.");
    const auto searchRowsEnd = stream.tellp();
    if (searchRowsEnd < searchRowsStart)
        return failTemp("Could not determine the compact search-row table size.");
    const auto searchRowsBytes = static_cast<std::uint64_t>(
        static_cast<std::streamoff>(searchRowsEnd - searchRowsStart));
    if (!searchRowsBytes || searchRowsBytes > (std::numeric_limits<std::uint32_t>::max)())
        return failTemp("The compact search-row table exceeds its supported size.");
    stream.seekp(searchRowsSizePosition);
    if (!stream || !WriteValue(stream, static_cast<std::uint32_t>(searchRowsBytes)))
        return failTemp("Could not finalize the compact search-row table size.");
    stream.seekp(searchRowsEnd);
    if (!stream)
        return failTemp("Could not return to the end of the compact search-row table.");

    for (std::size_t blockIndex = 0; blockIndex < blocks.size(); ++blockIndex)
    {
        auto &block = blocks[blockIndex];
        const auto blockStart = stream.tellp();
        if (blockStart < std::streampos(0))
            return failTemp("Could not determine the start of a cache search block.");
        const std::size_t blockEnd = static_cast<std::size_t>(block.FirstEvent) + block.EventCount;

        // Keep each block's dictionary local. The reader can now reject blocks
        // using only directory metadata without allocating strings belonging
        // exclusively to skipped blocks.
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
        for (std::size_t eventIndex = block.FirstEvent; eventIndex < blockEnd; ++eventIndex)
        {
            const auto &event = index.Events[eventIndex];
            if (intern(event.Name) == UINT32_MAX || intern(event.Summary) == UINT32_MAX)
                return failTemp("Cache block string dictionary limit exceeded at event " + std::to_string(eventIndex) + ".");
            for (const auto &field : event.Fields)
                if (intern(field.first) == UINT32_MAX || intern(field.second) == UINT32_MAX)
                    return failTemp("Cache block string dictionary limit exceeded by a raw event field.");
            for (const auto &field : event.EnrichedFields)
                if (intern(field.Name) == UINT32_MAX || intern(field.Value) == UINT32_MAX)
                    return failTemp("Cache block string dictionary limit exceeded by an enriched event field.");
        }
        std::sort(dictionary.begin(), dictionary.end());
        dictionaryIds.clear();
        for (std::uint32_t i = 0; i < dictionary.size(); ++i)
            dictionaryIds.emplace(std::string_view(dictionary[i]), i);
        auto findId = [&](const std::string &value) -> std::uint32_t {
            const auto found = dictionaryIds.find(std::string_view(value));
            return found == dictionaryIds.end() ? UINT32_MAX : found->second;
        };

        const auto dictionaryCount = static_cast<std::uint32_t>(dictionary.size());
        if (!WriteVarUInt(stream, dictionaryCount))
            return failTemp("Failed while writing a block-local string dictionary count.");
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
                return failTemp("Failed while writing a block-local front-coded string dictionary.");
            previousDictionaryValue = value;
        }

        for (std::size_t eventIndex = block.FirstEvent; eventIndex < blockEnd; ++eventIndex)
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
                    std::to_string(event.Tick) + ": " + std::to_string(totalFields) + " > " +
                    std::to_string(MaxFieldsPerEvent) + ".");
            if (nameId == UINT32_MAX || summaryId == UINT32_MAX)
                return failTemp("Event name/summary missing from cache dictionary for '" + event.Name + "'.");
            const std::uint8_t eventFlags = static_cast<std::uint8_t>(kind | (recorderDeath ? 0x80u : 0u));
            if (!WriteVarUInt(stream, EncodeSignedVarInt(event.Tick)) || !WriteValue(stream, eventFlags) ||
                !WriteVarUInt(stream, nameId) || !WriteVarUInt(stream, summaryId) ||
                !WriteVarUInt(stream, rawFields) || !WriteVarUInt(stream, enrichedFields) ||
                !WriteFields(stream, event.Fields, findId) ||
                !WriteEnrichedFields(stream, event.EnrichedFields, findId))
                return failTemp("Failed while writing event " + std::to_string(eventIndex) + " ('" +
                    event.Name + "') at tick " + std::to_string(event.Tick) + ".");
        }
        const auto blockEndPosition = stream.tellp();
        if (blockEndPosition < blockStart)
            return failTemp("Could not determine a cache search-block payload length.");
        const auto payloadBytes = static_cast<std::uint64_t>(
            static_cast<std::streamoff>(blockEndPosition - blockStart));
        if (!payloadBytes || payloadBytes > (std::numeric_limits<std::uint32_t>::max)())
            return failTemp("A cache search-block payload exceeds its supported size.");
        block.PayloadBytes = static_cast<std::uint32_t>(payloadBytes);
    }

    const auto eventPayloadEndPosition = stream.tellp();
    if (eventPayloadEndPosition < std::streampos(0))
        return failTemp("Could not determine the end of the cache event payload.");
    for (std::size_t i = 0; i < blocks.size(); ++i)
    {
        stream.seekp(blockPayloadSizePositions[i]);
        if (!stream || !WriteValue(stream, blocks[i].PayloadBytes))
            return failTemp("Could not finalize a cache search-block payload length.");
    }
    stream.seekp(directoryHashPosition);
    if (!stream || !WriteValue(stream, HashDirectory(blocks)))
        return failTemp("Could not finalize the cache search-directory checksum.");
    stream.seekp(eventPayloadEndPosition);
    if (!stream)
        return failTemp("Could not return to the end of the cache event payload.");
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
    error.clear();
    const auto finalBytes = std::filesystem::file_size(temporary, error);
    if (error || finalBytes > MaxCacheBytes)
    {
        std::filesystem::remove(temporary, error);
        return fail("The completed cache exceeds the cache safety limit or its size could not be verified.");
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
    InvalidateSearchDirectoryCacheForPath(cacheFile);
    return true;
}

} // namespace CacheStorage
} // namespace DemoLibrary
} // namespace advancedfx
