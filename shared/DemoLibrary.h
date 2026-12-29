#pragma once

#include "DemoTimeline.h"

#include <array>
#include <atomic>
#include <filesystem>
#include <future>
#include <memory>
#include <cstdint>
#include <map>
#include <list>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace advancedfx
{
namespace DemoLibrary
{
enum class EntryState
{
    Discovered,
    Indexed,
    Stale,
    Indexing,
    Failed,
    Missing
};

struct Entry
{
    std::filesystem::path File;
    // The deepest configured library root containing this demo. Keeping this
    // provenance on the entry avoids flattening different game installations
    // into an indistinguishable list.
    std::filesystem::path SourceRoot;
    // Disabled entries remain visible/searchable when already indexed, but
    // are excluded from future indexing batches until explicitly re-enabled.
    bool IndexEnabled = true;
    EntryState State = EntryState::Discovered;
    std::uintmax_t Size = 0;
    std::int64_t Modified = 0;
    std::size_t EventCount = 0;
    std::uint64_t CacheBytes = 0;
    std::array<std::uint32_t, DemoTimeline::CategoryCount> CategoryCounts{};
    std::string Map;
    std::string Error;
};

struct SearchFilters
{
    // General substring search across event names, summaries and all indexed fields.
    std::string Text;
    std::string Demo;
    // Exact configured source root; empty means search all configured roots.
    std::filesystem::path SourceRoot;
    std::string Map;
    std::string Event;
    std::string Player;
    std::string Weapon;
    std::string AttackerClass;
    std::string VictimClass;
    std::string AssisterClass;
    std::string AttackerTeam;
    std::string VictimTeam;
    std::string AssisterTeam;
    std::string SpecialKill;
    // User-facing facets that sit above broad native/reconstructed event types.
    std::string DeathType;
    std::string DeathCritical;
    std::string Condition;
    std::string MedigunType;
    bool AirshotsOnly = false;
    // Gameplay moments are parent events; subtype qualifiers live in dedicated filters.
    std::string Moment;
    std::string PlayerClass;
    std::string PlayerTeam;
    std::string Attacker;
    std::string Victim;
    std::string Assister;
    bool Categories[DemoTimeline::CategoryCount] = {true, true, true, true, true, true, true, true, true, true, false};
    bool RecorderDeathsOnly = false;
    // Negative values leave a boundary unrestricted.
    int MinTick = -1;
    int MaxTick = -1;
};

struct SuggestionCatalog
{
    std::vector<std::string> Demos, Maps, Players, Weapons, Conditions;
};

struct SearchCursor
{
    std::size_t EntryIndex = 0;
    std::size_t EventIndex = 0;
    bool Complete = false;
};

struct SearchResult
{
    std::filesystem::path File;
    std::filesystem::path SourceRoot;
    std::string Map;
    int TotalTicks = 0;
    double Interval = 1.0 / 66.0;
    std::uintmax_t SourceSize = 0;
    std::int64_t SourceModified = 0;
    DemoTimeline::Event EventValue;
};

struct SearchDiagnostics
{
    std::size_t EntriesVisited = 0;
    // Event-payload load counts include only blocks read and deserialized
    // from disk; directory and decoded-block LRU reuse are tracked separately.
    std::size_t CacheHeaderReads = 0;
    std::size_t FullIndexLoads = 0;
    std::size_t PartialIndexLoads = 0;
    std::size_t EventBlocksRead = 0;
    std::size_t EventBlocksSkipped = 0;
    std::size_t EventsDecoded = 0;
    std::size_t DirectoryCacheHits = 0;
    std::size_t DirectoryCacheMisses = 0;
    std::size_t DecodedBlockCacheHits = 0;
    std::size_t DecodedBlockCacheMisses = 0;
    std::uint64_t DecodedBlockCacheMemoryBytes = 0;
    std::uint64_t CacheHeaderReadMilliseconds = 0;
    std::uint64_t FullIndexLoadMilliseconds = 0;
    std::size_t IndexCacheHits = 0;
    std::size_t IndexCacheMisses = 0;
    std::size_t ResultCacheHits = 0;
    std::uint64_t IndexCacheMemoryBytes = 0;
    std::uint64_t TotalMilliseconds = 0;
};

struct SearchBatch
{
    std::vector<SearchResult> Results;
    SearchCursor Next;
    SearchDiagnostics Diagnostics;
};

// Aggregate diagnostics read from the indexed cache headers. These are counts
// across the indexed library, not per-demo event records.
struct NetworkDiagnosticsSummary
{
    std::uint64_t IndexedDemos = 0;
    std::uint64_t ParsedDemos = 0;
    std::uint64_t DisabledDemos = 0;
    std::uint64_t UnavailableDemos = 0;
    std::uint64_t ServerClasses = 0;
    std::uint64_t EntityChanges = 0;
    std::uint64_t TrackedPlayers = 0;
    std::uint64_t DerivedEventsGenerated = 0;
    std::uint64_t DerivedEventsMerged = 0;
    std::uint64_t DerivedEventsDropped = 0;
    std::uint64_t TemporaryEntitiesDecoded = 0;
    std::uint64_t SoundsDecoded = 0;
    std::uint64_t SubdecodeWarnings = 0;
    std::uint64_t UnmappedPropertyChanges = 0;
    std::uint64_t ReadProcessingMilliseconds = 0;
    std::uint64_t CacheWriteMilliseconds = 0;
    std::uint64_t NativeParseMilliseconds = 0;
    std::uint64_t NetworkParseMilliseconds = 0;
    std::uint64_t NetworkFinalizeMilliseconds = 0;
    std::vector<DemoTimeline::EntityPropertyStat> UnmappedProperties;
};

// A persistent collection of demo event indexes. Catalogue discovery and event indexing
// are separate background operations, serialized against each other by the owning UI thread.
class Library
{
public:
    Library() = default;
    ~Library();
    Library(const Library &) = delete;
    Library &operator=(const Library &) = delete;

    void Initialize(const std::filesystem::path &cacheDirectory);
    bool AddFolder(const std::filesystem::path &folder, std::string *error = nullptr);
    // Re-associate a moved registered source root with its new directory while
    // preserving curation and only reusing caches whose source identity still matches.
    bool RelinkFolder(const std::filesystem::path &oldFolder,
                      const std::filesystem::path &newFolder,
                      std::string *error = nullptr);
    bool RemoveFolder(const std::filesystem::path &folder, std::string *error = nullptr);
    // Refresh() is retained for synchronous callers/tests. UI callers should
    // use StartRefresh() so recursive filesystem discovery never blocks rendering.
    void Refresh();
    bool StartRefresh();
    void SetEntryIndexEnabled(const std::filesystem::path &file, bool enabled);
    void SetFolderIndexEnabled(const std::filesystem::path &folder, bool enabled);
    bool DeleteCacheForFile(const std::filesystem::path &file, std::string *error = nullptr);
    std::size_t DeleteCachesForFolder(const std::filesystem::path &folder,
                                     std::size_t *failed = nullptr);
    std::size_t DeleteCachesForEnabledDemos(std::size_t *failed = nullptr);

    bool StartIndexing();
    // Cancels the active indexing batch and/or catalogue discovery worker.
    void Cancel();
    void Poll();
    bool IsBusy() const;
    bool IsIndexing() const;
    bool IsRefreshing() const;
    std::string RefreshError() const;
    float Progress() const;
    std::string CurrentFile() const;
    std::size_t CompletedCount() const;
    std::size_t TotalCount() const;

    std::vector<std::filesystem::path> Roots() const;
    std::vector<Entry> Entries() const;
    std::uint64_t CatalogGeneration() const;
    bool FindEntry(const std::filesystem::path &file, Entry &entry) const;
    std::vector<SearchResult> Search(const std::string &query, std::size_t limit = 2000);
    std::vector<SearchResult> Search(const SearchFilters &filters, std::size_t limit = 2000);
    SearchBatch SearchNext(const SearchFilters &filters, const SearchCursor &cursor, std::size_t limit = 2000);
    DemoTimeline::IndexOptions GetIndexOptions() const;
    void SetIndexOptions(const DemoTimeline::IndexOptions &options);
    std::vector<DemoTimeline::EventTypeInfo> EventCatalog(
        const std::filesystem::path &sourceRoot = {}) const;
    NetworkDiagnosticsSummary NetworkDiagnostics() const;
    SuggestionCatalog AutocompleteCatalog(
        const std::filesystem::path &sourceRoot = {}) const;

    bool LoadCached(const std::filesystem::path &file, DemoTimeline::Index &out,
                    bool retainPlayerStates = true) const;
    bool SaveCached(const DemoTimeline::Index &index, std::string *failureReason = nullptr) const;
    std::filesystem::path CacheDirectory() const;

private:
    void LoadManifest();
    void SaveManifest() const;
    void LoadIndexSelection();
    void SaveIndexSelection() const;
    void LoadIndexOptions();
    void SaveIndexOptions() const;
    void UpdateEntry(const std::filesystem::path &file, EntryState state,
                     std::size_t eventCount = 0, const std::string &map = std::string(),
                     const std::string &error = std::string(),
                     std::size_t knownEntryIndex = static_cast<std::size_t>(-1),
                     const DemoTimeline::Index *indexedIndex = nullptr);
    void IndexFiles(const std::vector<std::filesystem::path> &files,
                    const std::vector<std::size_t> &entryIndices,
                    const std::shared_ptr<std::atomic_bool> &cancel,
                    const std::shared_ptr<std::atomic<float>> &progress,
                    const DemoTimeline::IndexOptions &options);
    void RefreshImpl(const std::shared_ptr<std::atomic_bool> &cancel);

    mutable std::mutex m_Mutex;
    std::filesystem::path m_CacheDirectory;
    std::vector<std::filesystem::path> m_Roots;
    std::unordered_set<std::string> m_DisabledIndexFiles;
    std::vector<Entry> m_Entries;
    DemoTimeline::IndexOptions m_IndexOptions;
    std::uint64_t m_CatalogGeneration = 1;
    mutable std::map<std::string,
        std::pair<std::uint64_t, std::vector<DemoTimeline::EventTypeInfo>>> m_EventCatalogs;
    mutable bool m_NetworkDiagnosticsDirty = true;
    mutable NetworkDiagnosticsSummary m_NetworkDiagnostics;
    mutable std::map<std::string, std::pair<std::uint64_t, SuggestionCatalog>> m_AutocompleteCatalogs;
    struct SearchIndexCacheEntry
    {
        std::shared_ptr<DemoTimeline::Index> Value;
        std::uintmax_t SourceSize = 0;
        std::int64_t SourceModified = 0;
        std::uint64_t OptionsFingerprint = 0;
        bool PlayerStatesLoaded = false;
        bool Partial = false;
        std::string SourceKey;
        std::shared_ptr<const std::vector<std::uint32_t>> OriginalEventIndices;
        std::size_t EstimatedBytes = 0;
        std::list<std::string>::iterator LruPosition;
    };
    // Reuse parsed event indexes across different filter queries. Cache use is
    // bounded by an estimated memory budget and validated against source identity
    // and the active indexing profile before every reuse.
    std::unordered_map<std::string, SearchIndexCacheEntry> m_SearchIndexCache;
    std::list<std::string> m_SearchIndexLru;
    std::size_t m_SearchIndexCacheBytes = 0;
    // Remove every cached full/partial view belonging to one source demo.
    void RemoveSearchIndexCacheLocked(const std::string &fileKey);
    // Remove one exact LRU entry, whose key may include a block-filter signature.
    void RemoveSearchIndexCacheEntryLocked(const std::string &cacheKey);
    void ClearSearchIndexCacheLocked();

    struct SearchSourceStamp
    {
        std::filesystem::path File;
        std::uintmax_t Size = 0;
        std::int64_t Modified = 0;
        std::filesystem::path CacheFile;
        std::uintmax_t CacheSize = 0;
        std::int64_t CacheModified = 0;
    };
    struct SearchResultPageCacheEntry
    {
        std::shared_ptr<const SearchBatch> Value;
        std::shared_ptr<const std::vector<SearchSourceStamp>> Sources;
        std::size_t EstimatedBytes = 0;
        std::list<std::string>::iterator LruPosition;
    };
    std::unordered_map<std::string, SearchResultPageCacheEntry> m_SearchResultPageCache;
    std::list<std::string> m_SearchResultPageLru;
    std::size_t m_SearchResultPageCacheBytes = 0;
    void RemoveSearchResultPageCacheEntryLocked(const std::string &cacheKey);
    void ClearSearchResultPageCacheLocked();
    // StartIndexing, Cancel, Poll and Progress are controlled by the owning
    // UI thread. The worker consumes immutable inputs and communicates through
    // the shared cancellation/progress atomics and m_Mutex; do not call these
    // lifecycle methods concurrently from arbitrary threads.
    std::future<void> m_Worker;
    std::shared_ptr<std::atomic_bool> m_Cancel;
    std::shared_ptr<std::atomic<float>> m_Progress;
    std::string m_CurrentFile;
    std::size_t m_Completed = 0;
    std::size_t m_Total = 0;

    // Catalogue discovery is independent of demo event indexing. The worker
    // scans immutable root/options snapshots and publishes under m_Mutex.
    std::future<void> m_RefreshWorker;
    std::shared_ptr<std::atomic_bool> m_RefreshCancel;
    std::string m_RefreshError;
};

const char *StateName(EntryState state);
} // namespace DemoLibrary
} // namespace advancedfx
