#pragma once

#include "DemoTimeline.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <istream>
#include <memory>
#include <map>
#include <ostream>
#include <type_traits>
#include <string>
#include <vector>

namespace advancedfx
{
namespace DemoLibrary
{
namespace CacheStorage
{
inline constexpr std::uint32_t CacheVersion = 30;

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

bool WriteString(std::ostream &stream, const std::string &value);
bool ReadString(std::istream &stream, std::string &value);
// Metadata read from a .didx header. Kept separate from Library so cache I/O
// can be tested and maintained without coupling it to folder/index workers.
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

struct SearchLookupIndex
{
    bool TextComplete = false;
    std::map<std::string, std::vector<std::uint32_t>> Terms;
};

struct SearchBlockFilter
{
    std::array<bool, DemoTimeline::CategoryCount> Categories{};
    int MinTick = -1;
    int MaxTick = -1;
    bool RecorderDeathsOnly = false;
    // Substring filters whose matching values are represented in indexed
    // event text. Other structured filters remain authoritative after decoding.
    std::vector<std::string> TextNeedles;
    // Sorted posting-list keys. Every supplied key is an AND constraint.
    // Category selection remains a union across Categories above.
    std::vector<std::string> LookupTerms;
};

struct DecodedEventBlock
{
    std::uint32_t FirstEvent = 0;
    std::shared_ptr<const std::vector<DemoTimeline::Event>> Events;
};

struct BlockReadDiagnostics
{
    std::size_t BlocksTotal = 0;
    // BlocksRead counts actual .didx payload reads; cache hits are separate.
    std::size_t BlocksRead = 0;
    std::size_t BlocksSkipped = 0;
    std::size_t EventsDecoded = 0;
    std::size_t LookupCandidates = 0;
    std::size_t DirectoryCacheHits = 0;
    std::size_t DirectoryCacheMisses = 0;
    std::size_t DecodedBlockCacheHits = 0;
    std::size_t DecodedBlockCacheMisses = 0;
    std::uint64_t DecodedBlockCacheMemoryBytes = 0;
    bool Partial = false;
};

std::string PathText(const std::filesystem::path &path);
std::filesystem::path Canonical(const std::filesystem::path &path);
// Build a normalized lookup key for a path already returned by Canonical().
// Use this when the caller has already resolved the filesystem path.
std::string PathKeyFromCanonical(const std::filesystem::path &canonicalPath);
std::string PathKey(const std::filesystem::path &path);
bool IsPathWithin(const std::filesystem::path &root, const std::filesystem::path &file);
std::filesystem::path BestMatchingRoot(const std::vector<std::filesystem::path> &roots,
                                       const std::filesystem::path &file);
std::int64_t ModifiedTime(const std::filesystem::path &path);
std::filesystem::path CacheFile(const std::filesystem::path &cacheDirectory,
                                const std::filesystem::path &source);

bool ReadCacheFile(const std::filesystem::path &cacheFile, const std::filesystem::path &source,
                   DemoTimeline::Index *index, CacheHeader *metadata,
                   std::uint64_t expectedOptionsFingerprint = 0,
                   bool retainPlayerStates = true,
                   const SearchBlockFilter *blockFilter = nullptr,
                   std::vector<std::uint32_t> *eventIndices = nullptr,
                   BlockReadDiagnostics *blockDiagnostics = nullptr,
                   std::vector<DecodedEventBlock> *decodedEventBlocks = nullptr);
// Rewrites only the cached source-path header and copies the indexed payload byte-for-byte.
// Returns false unless the old header identity, indexing options, and moved file fingerprint agree.
bool RelinkCacheFile(const std::filesystem::path &oldCacheFile,
                     const std::filesystem::path &newCacheFile,
                     const std::filesystem::path &oldSource,
                     const std::filesystem::path &newSource,
                     std::uint64_t expectedOptionsFingerprint,
                     std::string *failureReason = nullptr);
// Path to the compact search-row sidecar associated with a .didx cache.
std::filesystem::path SearchRowsCacheFile(const std::filesystem::path &cacheFile);
// Load the persisted compact search representation, rebuilding it from the
// authoritative event payload and writing a sidecar when one is absent or stale.
bool ReadSearchRows(const std::filesystem::path &cacheFile, const std::filesystem::path &source,
                    std::vector<std::string> &strings,
                    std::vector<DemoTimeline::SearchFieldRef> &fields,
                    std::vector<DemoTimeline::SearchEventRow> &rows,
                    CacheHeader *metadata = nullptr,
                    std::uint64_t expectedOptionsFingerprint = 0);
bool WriteSearchRows(const std::filesystem::path &cacheFile, const std::filesystem::path &source,
                     const std::vector<std::string> &strings,
                     const std::vector<DemoTimeline::SearchFieldRef> &fields,
                     const std::vector<DemoTimeline::SearchEventRow> &rows,
                     std::string *failureReason = nullptr,
                     std::uint64_t expectedOptionsFingerprint = 0);
// Load only the cached block containing a selected event for the details inspector.
bool ReadEventAt(const std::filesystem::path &cacheFile, const std::filesystem::path &source,
                 std::uint32_t eventIndex, int tick, const std::string &eventName,
                 DemoTimeline::Event &event,
                 std::uint64_t expectedOptionsFingerprint = 0);
bool BuildSearchRows(const DemoTimeline::Index &index,
                     std::vector<std::string> &strings,
                     std::vector<DemoTimeline::SearchFieldRef> &fields,
                     std::vector<DemoTimeline::SearchEventRow> &rows);
bool WriteCacheFile(const std::filesystem::path &cacheFile, const DemoTimeline::Index &index,
                    std::string *failureReason,
                    std::array<std::uint32_t, DemoTimeline::CategoryCount> *categoryCounts = nullptr);

} // namespace CacheStorage
} // namespace DemoLibrary
} // namespace advancedfx
