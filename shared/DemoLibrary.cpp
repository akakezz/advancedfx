#include "DemoLibrary.h"
#include "DemoLibraryCache.h"
#include "DemoLibraryInternal.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <exception>
#include <system_error>

namespace advancedfx
{
namespace DemoLibrary
{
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
    if (m_RefreshCancel)
        m_RefreshCancel->store(true);
    if (m_Worker.valid())
        m_Worker.wait();
    if (m_RefreshWorker.valid())
        m_RefreshWorker.wait();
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
    const auto root = CacheStorage::Canonical(folder);
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        const auto key = CacheStorage::PathKey(root);
        const bool exists = std::any_of(m_Roots.begin(), m_Roots.end(), [&](const auto &item) {
            return CacheStorage::PathKey(item) == key;
        });
        if (!exists)
            m_Roots.push_back(root);
    }
    SaveManifest();
    if (!StartRefresh() && errorText)
        *errorText = "Folder added, but the catalogue scan could not be started. Use Refresh folders to retry.";
    return true;
}

bool Library::RemoveFolder(const std::filesystem::path &folder, std::string *errorText)
{
    if (IsBusy())
    {
        if (errorText) *errorText = "Wait for the current library operation to finish.";
        return false;
    }
    const auto key = CacheStorage::PathKey(folder);
    bool removed = false;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto found = std::remove_if(m_Roots.begin(), m_Roots.end(), [&](const auto &root) {
            return CacheStorage::PathKey(root) == key;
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
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        // Drop entries whose most-specific provenance was removed. Any files
        // still reachable through another configured root will be rediscovered
        // and reinserted by the background refresh.
        m_Entries.erase(std::remove_if(m_Entries.begin(), m_Entries.end(), [&](const Entry &entry) {
            return CacheStorage::PathKey(entry.SourceRoot) == key;
        }), m_Entries.end());
    }
    if (!StartRefresh() && errorText)
        *errorText = "Folder removed, but the catalogue scan could not be started. Use Refresh folders to retry.";
    return true;
}


bool Library::RelinkFolder(const std::filesystem::path &oldFolder,
                           const std::filesystem::path &newFolder,
                           std::string *errorText)
{
    if (errorText) errorText->clear();
    if (IsBusy())
    {
        if (errorText) *errorText = "Wait for the current library operation to finish.";
        return false;
    }

    std::error_code fsError;
    if (!std::filesystem::is_directory(newFolder, fsError) || fsError)
    {
        if (errorText) *errorText = "The selected replacement path is not an accessible directory.";
        return false;
    }
    const auto oldRoot = CacheStorage::Canonical(oldFolder);
    const auto newRoot = CacheStorage::Canonical(newFolder);
    const auto oldKey = CacheStorage::PathKey(oldRoot);
    const auto newKey = CacheStorage::PathKey(newRoot);
    if (oldKey == newKey)
    {
        if (errorText) *errorText = "The replacement folder is the same as the registered source folder.";
        return false;
    }

    std::vector<std::filesystem::path> roots;
    std::vector<Entry> entries;
    std::unordered_set<std::string> disabledFiles;
    std::filesystem::path cacheDirectory;
    std::uint64_t expectedGeneration = 0;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        roots = m_Roots;
        entries = m_Entries;
        disabledFiles = m_DisabledIndexFiles;
        cacheDirectory = m_CacheDirectory;
        expectedGeneration = m_CatalogGeneration;
    }

    const auto rootIt = std::find_if(roots.begin(), roots.end(), [&](const auto &root) {
        return CacheStorage::PathKey(root) == oldKey;
    });
    if (rootIt == roots.end())
    {
        if (errorText) *errorText = "The old folder is not a registered Demo Library source.";
        return false;
    }

    auto isAtOrBelow = [](const std::filesystem::path &root, const std::filesystem::path &path) {
        return CacheStorage::PathKey(root) == CacheStorage::PathKey(path) ||
            CacheStorage::IsPathWithin(root, path);
    };
    if (isAtOrBelow(oldRoot, newRoot) || isAtOrBelow(newRoot, oldRoot))
    {
        if (errorText) *errorText = "The replacement folder cannot be inside or contain the old source folder.";
        return false;
    }

    auto relativeTo = [](const std::filesystem::path &root, const std::filesystem::path &path) {
        const auto rootCanonical = CacheStorage::Canonical(root);
        const auto pathCanonical = CacheStorage::Canonical(path);
        auto rootPart = rootCanonical.begin();
        const auto rootEnd = rootCanonical.end();
        auto pathPart = pathCanonical.begin();
        for (; rootPart != rootEnd && pathPart != pathCanonical.end(); ++rootPart, ++pathPart)
        {
            auto a = rootPart->u8string();
            auto b = pathPart->u8string();
            std::transform(a.begin(), a.end(), a.begin(), [](unsigned char ch) {
                if (ch >= 'A' && ch <= 'Z') ch = static_cast<unsigned char>(ch - 'A' + 'a');
                return static_cast<char>(ch);
            });
            std::transform(b.begin(), b.end(), b.begin(), [](unsigned char ch) {
                if (ch >= 'A' && ch <= 'Z') ch = static_cast<unsigned char>(ch - 'A' + 'a');
                return static_cast<char>(ch);
            });
            if (a != b)
                return std::filesystem::path();
        }
        if (rootPart != rootEnd)
            return std::filesystem::path();
        std::filesystem::path relative;
        for (; pathPart != pathCanonical.end(); ++pathPart)
            relative /= *pathPart;
        return relative;
    };
    auto relocate = [&](const std::filesystem::path &path) {
        if (CacheStorage::PathKey(path) == oldKey)
            return newRoot;
        const auto relative = relativeTo(oldRoot, path);
        if (relative.empty())
            return CacheStorage::Canonical(path);
        return CacheStorage::Canonical(newRoot / relative);
    };

    // Relocate registered nested roots as a group. Refuse destination overlaps
    // with an unrelated root rather than silently merging two libraries.
    for (const auto &root : roots)
    {
        if (isAtOrBelow(oldRoot, root))
            continue;
        if (isAtOrBelow(root, newRoot) || isAtOrBelow(newRoot, root))
        {
            if (errorText) *errorText = "The replacement folder overlaps another registered source folder.";
            return false;
        }
    }

    std::vector<std::filesystem::path> updatedRoots = roots;
    for (auto &root : updatedRoots)
        if (isAtOrBelow(oldRoot, root))
            root = relocate(root);

    for (std::size_t i = 0; i < updatedRoots.size(); ++i)
        for (std::size_t j = i + 1; j < updatedRoots.size(); ++j)
            if (CacheStorage::PathKey(updatedRoots[i]) == CacheStorage::PathKey(updatedRoots[j]))
            {
                if (errorText) *errorText = "Relinking would create duplicate configured source folders.";
                return false;
            }

    std::unordered_set<std::string> updatedDisabled;
    for (const auto &disabled : disabledFiles)
    {
        const auto oldFile = std::filesystem::u8path(disabled);
        if (isAtOrBelow(oldRoot, oldFile))
            updatedDisabled.insert(CacheStorage::PathKey(relocate(oldFile)));
        else
            updatedDisabled.insert(disabled);
    }

    std::unordered_set<std::string> occupiedFiles;
    for (const auto &entry : entries)
        if (!isAtOrBelow(oldRoot, entry.File))
            occupiedFiles.insert(CacheStorage::PathKey(entry.File));

    const auto optionsFingerprint = GetIndexOptions().Fingerprint();
    for (auto &entry : entries)
    {
        if (!isAtOrBelow(oldRoot, entry.File))
            continue;

        const auto oldFile = entry.File;
        const auto oldSourceRoot = entry.SourceRoot.empty() ? oldRoot : entry.SourceRoot;
        const auto newFile = relocate(oldFile);
        const auto newSourceRoot = isAtOrBelow(oldRoot, oldSourceRoot) ? relocate(oldSourceRoot) : newRoot;
        const auto newFileKey = CacheStorage::PathKey(newFile);
        if (occupiedFiles.count(newFileKey))
        {
            if (errorText) *errorText = "Relinking would overlap a demo that is already indexed from another source: " + newFile.u8string();
            return false;
        }
        occupiedFiles.insert(newFileKey);

        const auto oldState = entry.State;
        entry.File = newFile;
        entry.SourceRoot = newSourceRoot;
        entry.SearchKey = newFileKey;
        entry.SourceRootKey = CacheStorage::PathKey(newSourceRoot);
        fsError.clear();
        const bool exists = std::filesystem::is_regular_file(newFile, fsError) && !fsError;
        if (!exists)
        {
            entry.State = EntryState::Missing;
            entry.Size = 0;
            entry.Modified = 0;
            entry.EventCount = 0;
            entry.Map.clear();
            entry.CategoryCounts = {};
            entry.CacheBytes = 0;
            entry.Error = "The demo was not found at the corresponding path in the replacement folder.";
            continue;
        }

        fsError.clear();
        const auto newSize = std::filesystem::file_size(newFile, fsError);
        if (fsError)
        {
            entry.State = EntryState::Failed;
            entry.Size = 0;
            entry.Modified = 0;
            entry.EventCount = 0;
            entry.Map.clear();
            entry.CategoryCounts = {};
            entry.CacheBytes = 0;
            entry.Error = "The moved demo exists, but its file size could not be read.";
            continue;
        }
        std::int64_t newModified = 0;
        try
        {
            newModified = CacheStorage::ModifiedTime(newFile);
        }
        catch (...)
        {
            entry.State = EntryState::Failed;
            entry.Size = 0;
            entry.Modified = 0;
            entry.EventCount = 0;
            entry.Map.clear();
            entry.CategoryCounts = {};
            entry.CacheBytes = 0;
            entry.Error = "The moved demo exists, but its modification time could not be read.";
            continue;
        }

        bool cacheAvailable = false;
        CacheStorage::CacheHeader header;
        const auto newCacheFile = CacheStorage::CacheFile(cacheDirectory, newFile);
        if (oldState == EntryState::Indexed)
        {
            const auto oldCacheFile = CacheStorage::CacheFile(cacheDirectory, oldFile);
            std::string relinkError;
            cacheAvailable = CacheStorage::RelinkCacheFile(oldCacheFile, newCacheFile,
                oldFile, newFile, optionsFingerprint, &relinkError);
            if (!cacheAvailable)
                cacheAvailable = CacheStorage::ReadCacheFile(newCacheFile, newFile, nullptr,
                    &header, optionsFingerprint);
        }

        entry.Size = newSize;
        entry.Modified = newModified;
        if (cacheAvailable && CacheStorage::ReadCacheFile(newCacheFile, newFile, nullptr,
                &header, optionsFingerprint))
        {
            entry.State = EntryState::Indexed;
            entry.EventCount = header.EventCount;
            entry.Map = header.Map;
            entry.CategoryCounts = header.CategoryCounts;
            fsError.clear();
            entry.CacheBytes = std::filesystem::file_size(newCacheFile, fsError);
            if (fsError) entry.CacheBytes = 0;
            entry.Error.clear();
        }
        else
        {
            entry.State = (oldState == EntryState::Indexed || oldState == EntryState::Stale ||
                           oldState == EntryState::Failed)
                ? EntryState::Stale : EntryState::Discovered;
            entry.EventCount = 0;
            entry.CacheBytes = 0;
            entry.CategoryCounts = {};
            entry.Map.clear();
            entry.Error = oldState == EntryState::Indexed
                ? "The demo moved, but its cached index did not pass source-identity validation; re-index it."
                : std::string();
        }
    }

    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_CatalogGeneration != expectedGeneration)
        {
            if (errorText) *errorText = "The library changed while the folder was being relinked; no catalogue changes were applied.";
            return false;
        }
        m_Roots = std::move(updatedRoots);
        m_Entries = std::move(entries);
        m_DisabledIndexFiles = std::move(updatedDisabled);
        ++m_CatalogGeneration;
        
        m_NetworkDiagnosticsDirty = true;
        m_EventCatalogs.clear();
        m_AutocompleteCatalogs.clear();
    }

    SaveManifest();
    SaveIndexSelection();
    if (!StartRefresh() && errorText)
        *errorText = "The folder was relinked, but the catalogue refresh could not start. Use Refresh folders to retry.";
    return true;
}


void Library::SetEntryIndexEnabled(const std::filesystem::path &file, bool enabled)
{
    if (IsBusy())
        return;
    const auto key = CacheStorage::PathKey(file);
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        bool changed = false;
        const auto disabled = m_DisabledIndexFiles.find(key);
        const bool wasEnabled = disabled == m_DisabledIndexFiles.end();
        if (wasEnabled != enabled)
        {
            if (enabled) m_DisabledIndexFiles.erase(key);
            else m_DisabledIndexFiles.insert(key);
            changed = true;
        }
        for (auto &entry : m_Entries)
            if (CacheStorage::PathKey(entry.File) == key)
            {
                if (entry.IndexEnabled != enabled)
                {
                    entry.IndexEnabled = enabled;
                    changed = true;
                }
                break;
            }
        if (changed)
        {
            ++m_CatalogGeneration;
            
            m_NetworkDiagnosticsDirty = true;
        }
    }
    SaveIndexSelection();
}

void Library::SetFolderIndexEnabled(const std::filesystem::path &folder, bool enabled)
{
    if (IsBusy())
        return;
    const auto key = CacheStorage::PathKey(folder);
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        bool changed = false;
        for (auto &entry : m_Entries)
            if (CacheStorage::PathKey(entry.SourceRoot) == key)
            {
                const auto fileKey = CacheStorage::PathKey(entry.File);
                const auto disabled = m_DisabledIndexFiles.find(fileKey);
                const bool wasEnabled = disabled == m_DisabledIndexFiles.end();
                if (wasEnabled != enabled)
                {
                    if (enabled) m_DisabledIndexFiles.erase(fileKey);
                    else m_DisabledIndexFiles.insert(fileKey);
                    changed = true;
                }
                if (entry.IndexEnabled != enabled)
                {
                    entry.IndexEnabled = enabled;
                    changed = true;
                }
            }
        if (changed)
        {
            ++m_CatalogGeneration;
            
            m_NetworkDiagnosticsDirty = true;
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
    const auto cacheFile = CacheStorage::CacheFile(directory, file);
    const bool removed = std::filesystem::remove(cacheFile, error);
    if (error)
    {
        if (errorText) *errorText = "Could not delete cache file: " + error.message();
        return false;
    }
    error.clear();
    std::filesystem::remove(CacheStorage::SearchRowsCacheFile(cacheFile), error);
    if (error)
    {
        if (errorText) *errorText = "Could not delete compact search sidecar: " + error.message();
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
        auto updatedSearchCatalog = std::make_shared<SearchCatalog>(
            m_SearchCatalog ? *m_SearchCatalog : SearchCatalog{});
        updatedSearchCatalog->erase(CacheStorage::PathKey(file));
        m_SearchCatalog = std::move(updatedSearchCatalog);
        for (auto &entry : m_Entries)
            if (CacheStorage::PathKey(entry.File) == CacheStorage::PathKey(file))
            {
                entry.State = newState;
                entry.EventCount = 0;
                entry.CacheBytes = 0;
                entry.CacheModified = 0;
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
    const auto key = CacheStorage::PathKey(folder);
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        for (const auto &entry : m_Entries)
            if (CacheStorage::PathKey(entry.SourceRoot) == key)
                files.push_back(entry.File);
    }
    std::size_t removed = 0;
    for (const auto &file : files)
    {
        std::error_code error;
        const bool hadCache = std::filesystem::exists(CacheStorage::CacheFile(m_CacheDirectory, file), error) && !error;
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
        const bool hadCache = std::filesystem::exists(CacheStorage::CacheFile(m_CacheDirectory, file), error) && !error;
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
    Poll();
    if (IsBusy())
        return;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_RefreshError.clear();
    }
    try
    {
        RefreshImpl(nullptr);
    }
    catch (const std::exception &error)
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_RefreshError = error.what();
    }
    catch (...)
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_RefreshError = "Unexpected error while refreshing the demo catalogue.";
    }
}

bool Library::StartRefresh()
{
    Poll();
    if (IsBusy())
        return false;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_RefreshError.clear();
    }
    auto cancel = std::make_shared<std::atomic_bool>(false);
    m_RefreshCancel = cancel;
    try
    {
        m_RefreshWorker = std::async(std::launch::async, [this, cancel]() {
            try
            {
                RefreshImpl(cancel);
            }
            catch (const std::exception &error)
            {
                std::lock_guard<std::mutex> lock(m_Mutex);
                m_RefreshError = error.what();
            }
            catch (...)
            {
                std::lock_guard<std::mutex> lock(m_Mutex);
                m_RefreshError = "Unexpected error while refreshing the demo catalogue.";
            }
        });
    }
    catch (...)
    {
        m_RefreshCancel.reset();
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_RefreshError = "Could not start the Demo Library catalogue scan.";
        return false;
    }
    return true;
}

void Library::RefreshImpl(const std::shared_ptr<std::atomic_bool> &cancel)
{
    std::vector<std::filesystem::path> roots;
    std::unordered_set<std::string> disabledFiles;
    std::filesystem::path cacheDirectory;
    std::uint64_t optionsFingerprint = 0;
    std::vector<Entry> previousRefreshEntries;
    std::shared_ptr<const SearchCatalog> previousSearchCatalog;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        roots = m_Roots;
        disabledFiles = m_DisabledIndexFiles;
        cacheDirectory = m_CacheDirectory;
        optionsFingerprint = m_IndexOptions.Fingerprint();
        previousRefreshEntries = m_Entries;
        previousSearchCatalog = m_SearchCatalog;
    }
    std::unordered_map<std::string, Entry> previousEntriesByKey;
    previousEntriesByKey.reserve(previousRefreshEntries.size());
    for (auto &entry : previousRefreshEntries)
    {
        const auto key = entry.SearchKey.empty()
            ? CacheStorage::PathKey(entry.File) : entry.SearchKey;
        previousEntriesByKey.emplace(key, entry);
    }
    // PathKey() canonicalizes through the filesystem. Normalize configured
    // roots once, not once per root for every discovered demo.
    std::vector<std::pair<std::filesystem::path, std::string>> rootKeys;
    rootKeys.reserve(roots.size());
    for (const auto &root : roots)
        rootKeys.emplace_back(root, CacheStorage::PathKey(root));

    std::map<std::string, Entry> discovered;
    std::map<std::string, std::shared_ptr<const SearchCatalogItem>> discoveredSearchCatalog;
    for (const auto &root : roots)
    {
        if (cancel && cancel->load())
            return;
        std::error_code error;
        if (!std::filesystem::is_directory(root, error) || error)
            continue;
        std::filesystem::recursive_directory_iterator it(
            root, std::filesystem::directory_options::skip_permission_denied, error), end;
        for (; it != end; it.increment(error))
        {
            if (cancel && cancel->load())
                return;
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
            auto extension = Internal::Lower(it->path().extension().string());
            if (extension != ".dem")
                continue;
            Entry entry;
            entry.File = CacheStorage::Canonical(it->path());
            const auto entryKey = CacheStorage::PathKeyFromCanonical(entry.File);
            entry.SearchKey = entryKey;
            // The best matching root is selected from the complete configured
            // root list below. Overlapping root scans therefore discover the
            // same canonical demo with identical provenance; do not hydrate its
            // cache and compact search rows more than once.
            if (discovered.find(entryKey) != discovered.end())
                continue;
            std::size_t bestRootKeyLength = 0;
            std::string bestRootKey;
            for (const auto &candidateRoot : rootKeys)
            {
                const auto &rootKey = candidateRoot.second;
                if (rootKey.empty() || entryKey.size() <= rootKey.size()) continue;
                const std::string prefix = rootKey.back() == '/' ? rootKey : rootKey + "/";
                if (entryKey.compare(0, prefix.size(), prefix) != 0) continue;
                if (rootKey.size() > bestRootKeyLength)
                {
                    bestRootKeyLength = rootKey.size();
                    bestRootKey = rootKey;
                    entry.SourceRoot = candidateRoot.first;
                }
            }
            entry.SourceRootKey = std::move(bestRootKey);
            entry.IndexEnabled = disabledFiles.count(entryKey) == 0;
            try
            {
                entry.Size = std::filesystem::file_size(entry.File);
                entry.Modified = CacheStorage::ModifiedTime(entry.File);
                const auto cacheFile = CacheStorage::CacheFile(cacheDirectory, entry.File);
                std::error_code cacheError;
                const auto cacheBytes = std::filesystem::file_size(cacheFile, cacheError);
                std::int64_t cacheModified = 0;
                bool cacheStampReady = !cacheError;
                if (cacheStampReady)
                {
                    try { cacheModified = CacheStorage::ModifiedTime(cacheFile); }
                    catch (...) { cacheStampReady = false; }
                }

                CacheStorage::CacheHeader cacheHeader;
                const bool cacheHeaderReady = cacheStampReady &&
                    CacheStorage::ReadCacheFile(cacheFile, entry.File, nullptr, &cacheHeader,
                        optionsFingerprint, false);
                if (cacheHeaderReady)
                {
                    // Publish source/cache metadata as soon as the lightweight header
                    // validates. Compact search rows are hydrated in a later pass.
                    entry.State = EntryState::Indexed;
                    entry.EventCount = cacheHeader.EventCount;
                    entry.Map = cacheHeader.Map;
                    entry.CategoryCounts = cacheHeader.CategoryCounts;
                    entry.CacheBytes = cacheBytes;
                    entry.CacheModified = cacheModified;

                    const auto oldEntry = previousEntriesByKey.find(entryKey);
                    const auto oldItem = previousSearchCatalog
                        ? previousSearchCatalog->find(entryKey) : SearchCatalog::const_iterator{};
                    const bool reusable = oldEntry != previousEntriesByKey.end() &&
                        oldEntry->second.State == EntryState::Indexed &&
                        oldEntry->second.Size == entry.Size &&
                        oldEntry->second.Modified == entry.Modified &&
                        oldEntry->second.CacheBytes == cacheBytes &&
                        oldEntry->second.CacheModified == cacheModified &&
                        previousSearchCatalog && oldItem != previousSearchCatalog->end() &&
                        oldItem->second &&
                        oldItem->second->OptionsFingerprint == optionsFingerprint;
                    if (reusable)
                        discoveredSearchCatalog.emplace(entryKey, oldItem->second);
                }
                else
                {
                    entry.State = std::filesystem::exists(cacheFile)
                        ? EntryState::Stale : EntryState::Discovered;
                    if (entry.State == EntryState::Stale)
                        entry.Error = "The cached index header could not be validated; re-index this demo.";
                }
            }
            catch (const std::exception &e)
            {
                entry.State = EntryState::Failed;
                entry.Error = e.what();
            }
            catch (...)
            {
                entry.State = EntryState::Failed;
                entry.Error = "Unexpected error while discovering this demo.";
            }
            discovered.emplace(entryKey, std::move(entry));
        }
    }

    if (cancel && cancel->load())
        return;

    auto publishSnapshot = [&](bool searchCatalogReady) {
        // Catalogue discovery may involve thousands of recursive filesystem
        // entries. Prepare the merged, path-keyed snapshot outside m_Mutex so UI
        // readers never wait for weakly_canonical() or an O(n^2) vector merge.
        // If a concurrent catalogue mutation occurs, rebuild against its snapshot.
        for (;;)
        {
            std::vector<Entry> previousEntries;
            std::unordered_set<std::string> disabledFiles;
            std::uint64_t expectedGeneration = 0;
            {
                std::lock_guard<std::mutex> lock(m_Mutex);
                previousEntries = m_Entries;
                disabledFiles = m_DisabledIndexFiles;
                expectedGeneration = m_CatalogGeneration;
            }

            std::map<std::string, Entry> merged;
            for (auto &old : previousEntries)
            {
                const auto key = old.SearchKey.empty() ? CacheStorage::PathKey(old.File) : old.SearchKey;
                if (discovered.find(key) == discovered.end())
                {
                    old.State = EntryState::Missing;
                    old.Error.clear();
                }
                merged.emplace(key, std::move(old));
            }

            for (const auto &item : discovered)
            {
                Entry entry = item.second;
                entry.IndexEnabled = disabledFiles.count(item.first) == 0;
                merged[item.first] = std::move(entry);
            }

            std::vector<Entry> publishedEntries;
            publishedEntries.reserve(merged.size());
            for (auto &item : merged)
                publishedEntries.emplace_back(std::move(item.second));
            auto publishedSearchCatalog = std::make_shared<SearchCatalog>();
            for (const auto &entry : publishedEntries)
            {
                if (entry.State != EntryState::Indexed) continue;
                const auto key = entry.SearchKey.empty() ? CacheStorage::PathKey(entry.File) : entry.SearchKey;
                const auto found = discoveredSearchCatalog.find(key);
                if (found != discoveredSearchCatalog.end())
                    publishedSearchCatalog->emplace(key, found->second);
            }

            {
                std::lock_guard<std::mutex> lock(m_Mutex);
                if (m_CatalogGeneration != expectedGeneration)
                    continue;

                m_Entries.swap(publishedEntries);
                m_SearchCatalog = std::move(publishedSearchCatalog);
                m_SearchCatalogReady = searchCatalogReady;
                ++m_CatalogGeneration;

                m_NetworkDiagnosticsDirty = true;
            }
            break;
        }
    };

    // The visible demo list only depends on directory entries and cache headers.
    // Publish it before rebuilding any missing compact search sidecars.
    publishSnapshot(false);

    auto restorePreviousSnapshot = [&]() {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (!m_SearchCatalogReady)
        {
            m_Entries = previousRefreshEntries;
            m_SearchCatalog = previousSearchCatalog
                ? previousSearchCatalog : std::make_shared<const SearchCatalog>();
            m_SearchCatalogReady = true;
            ++m_CatalogGeneration;
            m_NetworkDiagnosticsDirty = true;
        }
    };

    try
    {
        for (auto &item : discovered)
        {
            if (cancel && cancel->load())
            {
                restorePreviousSnapshot();
                return;
            }

            Entry &entry = item.second;
            if (entry.State != EntryState::Indexed ||
                discoveredSearchCatalog.find(item.first) != discoveredSearchCatalog.end())
                continue;

            try
            {
                const auto cacheFile = CacheStorage::CacheFile(cacheDirectory, entry.File);
                std::vector<std::string> strings;
                std::vector<DemoTimeline::SearchFieldRef> fields;
                std::vector<DemoTimeline::SearchEventRow> rows;
                CacheStorage::CacheHeader searchHeader;
                bool searchRowsReady = CacheStorage::ReadSearchRows(
                    cacheFile, entry.File, strings, fields, rows, &searchHeader, optionsFingerprint);
                if (!searchRowsReady)
                {
                    // Upgrade older compatible cache formats from their cached
                    // event payloads. This does not reparse the original .dem.
                    DemoTimeline::Index upgradeIndex;
                    CacheStorage::CacheHeader upgradeHeader;
                    if (CacheStorage::ReadCacheFile(cacheFile, entry.File, &upgradeIndex,
                            &upgradeHeader, optionsFingerprint) &&
                        CacheStorage::WriteCacheFile(cacheFile, upgradeIndex, nullptr))
                    {
                        searchRowsReady = CacheStorage::BuildSearchRows(
                            upgradeIndex, strings, fields, rows);
                        if (searchRowsReady)
                            CacheStorage::WriteSearchRows(cacheFile, entry.File,
                                strings, fields, rows, nullptr, optionsFingerprint);
                        std::vector<DemoTimeline::PlayerStateSnapshot>().swap(
                            upgradeHeader.PlayerStates);
                        searchHeader = std::move(upgradeHeader);
                        searchHeader.PlayerStates = std::move(upgradeIndex.PlayerStates);
                    }
                }
                if (searchRowsReady)
                {
                    entry.State = EntryState::Indexed;
                    entry.EventCount = searchHeader.EventCount;
                    entry.Map = searchHeader.Map;
                    entry.CategoryCounts = searchHeader.CategoryCounts;
                    std::error_code sizeError;
                    entry.CacheBytes = std::filesystem::file_size(cacheFile, sizeError);
                    try { entry.CacheModified = CacheStorage::ModifiedTime(cacheFile); }
                    catch (...) { entry.CacheModified = 0; }
                    auto catalogItem = std::make_shared<SearchCatalogItem>();
                    catalogItem->TotalTicks = searchHeader.TotalTicks;
                    catalogItem->Interval = searchHeader.Interval;
                    catalogItem->OptionsFingerprint = searchHeader.OptionsFingerprint;
                    catalogItem->Strings = std::move(strings);
                    catalogItem->Fields = std::move(fields);
                    catalogItem->Rows = std::move(rows);
                    catalogItem->RoleIndex.PlayerStates = std::move(searchHeader.PlayerStates);
                    catalogItem->RoleIndex.TotalTicks = catalogItem->TotalTicks;
                    catalogItem->RoleIndex.Interval = catalogItem->Interval;
                    discoveredSearchCatalog.emplace(item.first, std::move(catalogItem));
                }
                else
                {
                    entry.State = std::filesystem::exists(cacheFile)
                        ? EntryState::Stale : EntryState::Discovered;
                    if (entry.State == EntryState::Stale)
                        entry.Error = "The cached index could not provide a valid compact search catalogue; re-index this demo.";
                }
            }
            catch (const std::exception &e)
            {
                entry.State = EntryState::Failed;
                entry.Error = e.what();
            }
            catch (...)
            {
                entry.State = EntryState::Failed;
                entry.Error = "Unexpected error while loading this demo's search catalogue.";
            }
        }
    }
    catch (...)
    {
        restorePreviousSnapshot();
        throw;
    }

    if (cancel && cancel->load())
    {
        restorePreviousSnapshot();
        return;
    }

    // Search is enabled only after every indexed demo has either hydrated
    // successfully or been marked stale/failed in the final published snapshot.
    try
    {
        publishSnapshot(true);
    }
    catch (...)
    {
        restorePreviousSnapshot();
        throw;
    }
}

bool Library::StartIndexing()
{
    Poll();
    if (IsBusy())
        return false;
    std::vector<std::filesystem::path> files;
    std::vector<std::size_t> entryIndices;
    DemoTimeline::IndexOptions options;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_Worker.valid() || (m_RefreshWorker.valid() &&
            m_RefreshWorker.wait_for(std::chrono::seconds(0)) != std::future_status::ready))
            return false;
        for (std::size_t entryIndex = 0; entryIndex < m_Entries.size(); ++entryIndex)
        {
            const auto &entry = m_Entries[entryIndex];
            if (entry.IndexEnabled && (entry.State == EntryState::Discovered ||
                entry.State == EntryState::Stale || entry.State == EntryState::Failed))
            {
                files.push_back(entry.File);
                entryIndices.push_back(entryIndex);
            }
        }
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
        m_Worker = std::async(std::launch::async, [this, files, entryIndices, cancel, progress, options]() {
            IndexFiles(files, entryIndices, cancel, progress, options);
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
                         const std::vector<std::size_t> &entryIndices,
                         const std::shared_ptr<std::atomic_bool> &cancel,
                         const std::shared_ptr<std::atomic<float>> &progress,
                         const DemoTimeline::IndexOptions &options)
{
    for (std::size_t i = 0; i < files.size(); ++i)
    {
        if (cancel->load())
            break;
        const auto &file = files[i];
        const std::size_t entryIndex = i < entryIndices.size()
            ? entryIndices[i] : static_cast<std::size_t>(-1);
        const auto fileKey = CacheStorage::PathKeyFromCanonical(file);
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_CurrentFile = CacheStorage::PathText(file);
            if (entryIndex < m_Entries.size() &&
                (m_Entries[entryIndex].SearchKey.empty()
                ? CacheStorage::PathKey(m_Entries[entryIndex].File)
                : m_Entries[entryIndex].SearchKey) == fileKey)
            {
                auto &entry = m_Entries[entryIndex];
                entry.State = EntryState::Indexing;
                entry.Error.clear();
            }
            else
            {
                // Catalogue mutations are blocked during indexing. Retain a
                // defensive fallback for unexpected callers or stale indices.
                for (auto &entry : m_Entries)
                    if ((entry.SearchKey.empty() ? CacheStorage::PathKey(entry.File) : entry.SearchKey) == fileKey)
                    {
                        entry.State = EntryState::Indexing;
                        entry.Error.clear();
                        break;
                    }
            }
        }
        progress->store(0.0f);
        try
        {
            auto index = DemoTimeline::Read(file, *cancel, *progress, options);
            if (cancel->load() || index.Error == "Indexing cancelled")
            {
                UpdateEntry(file, EntryState::Stale, 0, std::string(), "Cancelled", entryIndex);
                break;
            }
            if (!index.Error.empty())
            {
                UpdateEntry(file, EntryState::Failed, 0, std::string(), index.Error, entryIndex);
            }
            else
            {
                std::string cacheError;
                std::array<std::uint32_t, DemoTimeline::CategoryCount> categoryCounts{};
                if (SaveCached(index, &cacheError, &categoryCounts))
                    UpdateEntry(file, EntryState::Indexed, index.Events.size(), index.Map, std::string(),
                        entryIndex, &index, &categoryCounts);
                else
                    UpdateEntry(file, EntryState::Failed, 0, std::string(), cacheError.empty()
                        ? "Could not write the persistent event index (unspecified cache error)." : cacheError, entryIndex);
            }
        }
        catch (const std::exception &error)
        {
            // A filesystem/allocation exception outside DemoTimeline::Read's
            // parser guard must fail this file, not strand it as Indexing while
            // the async worker exits and Poll() suppresses the exception.
            UpdateEntry(file, EntryState::Failed, 0, std::string(), error.what(), entryIndex);
        }
        catch (...)
        {
            UpdateEntry(file, EntryState::Failed, 0, std::string(), "Unexpected error while indexing this demo.", entryIndex);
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
                          std::size_t eventCount, const std::string &map, const std::string &error,
                          std::size_t knownEntryIndex, const DemoTimeline::Index *indexedIndex,
                          const std::array<std::uint32_t, DemoTimeline::CategoryCount> *indexedCategoryCounts)
{
    std::filesystem::path cacheDirectory;
    std::uint64_t fingerprint = 0;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        cacheDirectory = m_CacheDirectory;
        fingerprint = m_IndexOptions.Fingerprint();
    }
    std::array<std::uint32_t, DemoTimeline::CategoryCount> categoryCounts{};
    std::string indexedMap = map;
    std::uint64_t cacheBytes = 0;
    std::int64_t cacheModified = 0;
    bool haveHeader = false;
    if (state == EntryState::Indexed && indexedIndex)
    {
        indexedMap = indexedIndex->Map;
        if (indexedCategoryCounts)
            categoryCounts = *indexedCategoryCounts;
        else
            for (const auto &event : indexedIndex->Events)
            {
                const auto category = static_cast<std::size_t>(event.Kind);
                if (category < categoryCounts.size()) ++categoryCounts[category];
            }
        std::error_code ec;
        const auto cacheFile = CacheStorage::CacheFile(cacheDirectory, file);
        cacheBytes = std::filesystem::file_size(cacheFile, ec);
        if (ec) cacheBytes = 0;
        try { cacheModified = CacheStorage::ModifiedTime(cacheFile); } catch (...) {}
        haveHeader = true;
    }
    else if (state == EntryState::Indexed)
    {
        CacheStorage::CacheHeader header;
        haveHeader = CacheStorage::ReadCacheFile(
            CacheStorage::CacheFile(cacheDirectory, file), file, nullptr, &header, fingerprint);
        if (haveHeader)
        {
            categoryCounts = header.CategoryCounts;
            if (!header.Map.empty()) indexedMap = header.Map;
            std::error_code ec;
            const auto cacheFile = CacheStorage::CacheFile(cacheDirectory, file);
            cacheBytes = std::filesystem::file_size(cacheFile, ec);
            if (ec) cacheBytes = 0;
            try { cacheModified = CacheStorage::ModifiedTime(cacheFile); } catch (...) {}
        }
    }
    std::lock_guard<std::mutex> lock(m_Mutex);
    ++m_CatalogGeneration;
    
    m_NetworkDiagnosticsDirty = true;
    const auto fileKey = CacheStorage::PathKeyFromCanonical(file);
    Entry *target = nullptr;
    if (knownEntryIndex < m_Entries.size() &&
        (m_Entries[knownEntryIndex].SearchKey.empty()
            ? CacheStorage::PathKey(m_Entries[knownEntryIndex].File)
            : m_Entries[knownEntryIndex].SearchKey) == fileKey)
        target = &m_Entries[knownEntryIndex];
    else
        for (auto &entry : m_Entries)
            if ((entry.SearchKey.empty() ? CacheStorage::PathKey(entry.File) : entry.SearchKey) == fileKey)
            {
                target = &entry;
                break;
            }
    if (target)
    {
        auto &entry = *target;
        entry.SearchKey = fileKey;
        entry.State = state;
        entry.EventCount = eventCount;
        if (!indexedMap.empty()) entry.Map = indexedMap;
        entry.Error = error;
        entry.CacheBytes = haveHeader ? cacheBytes : 0;
        entry.CacheModified = haveHeader ? cacheModified : 0;
        entry.CategoryCounts = haveHeader ? categoryCounts : std::array<std::uint32_t, DemoTimeline::CategoryCount>{};
        if (state == EntryState::Indexed)
        {
            std::error_code ec;
            entry.Size = std::filesystem::file_size(file, ec);
            try { entry.Modified = CacheStorage::ModifiedTime(file); } catch (...) {}
        }
    }
}

void Library::Cancel()
{
    auto cancel = m_Cancel;
    if (cancel)
        cancel->store(true);
    auto refreshCancel = m_RefreshCancel;
    if (refreshCancel)
        refreshCancel->store(true);
}

void Library::Poll()
{
    if (m_Worker.valid() && m_Worker.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
    {
        try { m_Worker.get(); }
        catch (...) {}
    }
    if (m_RefreshWorker.valid() &&
        m_RefreshWorker.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
    {
        try { m_RefreshWorker.get(); }
        catch (const std::exception &error)
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_RefreshError = error.what();
        }
        catch (...)
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_RefreshError = "Unexpected error while finishing the Demo Library catalogue scan.";
        }
        m_RefreshCancel.reset();
    }
}

bool Library::IsIndexing() const
{
    return m_Worker.valid() && m_Worker.wait_for(std::chrono::seconds(0)) != std::future_status::ready;
}

bool Library::IsRefreshing() const
{
    return m_RefreshWorker.valid() &&
        m_RefreshWorker.wait_for(std::chrono::seconds(0)) != std::future_status::ready;
}

bool Library::IsBusy() const
{
    return IsIndexing() || IsRefreshing();
}

std::string Library::RefreshError() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_RefreshError;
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

std::uint64_t Library::CatalogGeneration() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_CatalogGeneration;
}

bool Library::FindEntry(const std::filesystem::path &file, Entry &entry) const
{
    const auto key = CacheStorage::PathKey(file);
    std::lock_guard<std::mutex> lock(m_Mutex);
    const auto found = std::find_if(m_Entries.begin(), m_Entries.end(), [&](const Entry &candidate) {
        return CacheStorage::PathKey(candidate.File) == key;
    });
    if (found == m_Entries.end()) return false;
    entry = *found;
    return true;
}



bool Library::LoadCached(const std::filesystem::path &file, DemoTimeline::Index &out,
                         bool retainPlayerStates) const
{
    std::filesystem::path directory;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        directory = m_CacheDirectory;
    }
    const auto fingerprint = GetIndexOptions().Fingerprint();
    CacheStorage::CacheHeader header;
    const auto cacheFile = CacheStorage::CacheFile(directory, file);
    if (!CacheStorage::ReadCacheFile(cacheFile, file, &out, &header, fingerprint, retainPlayerStates))
        return false;
    // Versions 20 through 26 remain readable when their index fingerprint still
    // matches. Rewrite a compatible cache in the current format without reparsing.
    if (retainPlayerStates && header.Version < CacheStorage::CacheVersion)
    {
        std::string ignoredFailure;
        CacheStorage::WriteCacheFile(cacheFile, out, &ignoredFailure);
    }
    return true;
}

bool Library::LoadEventAt(const std::filesystem::path &file, std::uint32_t eventIndex,
                           int tick, const std::string &eventName, DemoTimeline::Event &out) const
{
    std::filesystem::path directory;
    std::uint64_t fingerprint = 0;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        directory = m_CacheDirectory;
        fingerprint = m_IndexOptions.Fingerprint();
    }
    return CacheStorage::ReadEventAt(CacheStorage::CacheFile(directory, file), file,
        eventIndex, tick, eventName, out, fingerprint);
}

bool Library::SaveCached(const DemoTimeline::Index &index, std::string *failureReason,
                         std::array<std::uint32_t, DemoTimeline::CategoryCount> *categoryCountsOut)
{
    std::filesystem::path directory;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        directory = m_CacheDirectory;
    }
    const auto cacheFile = CacheStorage::CacheFile(directory, index.File);
    std::array<std::uint32_t, DemoTimeline::CategoryCount> categoryCounts{};
    if (!CacheStorage::WriteCacheFile(cacheFile, index, failureReason, &categoryCounts))
        return false;

    auto item = std::make_shared<SearchCatalogItem>();
    item->TotalTicks = index.TotalTicks;
    item->Interval = index.Interval;
    item->OptionsFingerprint = index.OptionsFingerprint;
    if (!CacheStorage::BuildSearchRows(index, item->Strings, item->Fields, item->Rows) ||
        item->Rows.size() != index.Events.size())
    {
        if (failureReason) *failureReason = "The cache was written, but its compact search catalogue could not be built.";
        return false;
    }
    // The sidecar is an optimization: keep the current session searchable even
    // when the filesystem cannot persist it; the next refresh can rebuild it.
    CacheStorage::WriteSearchRows(cacheFile, index.File, item->Strings, item->Fields,
        item->Rows, nullptr, index.OptionsFingerprint);
    item->RoleIndex.PlayerStates = index.PlayerStates;
    item->RoleIndex.TotalTicks = item->TotalTicks;
    item->RoleIndex.Interval = item->Interval;
    const auto key = CacheStorage::PathKey(index.File);
    std::lock_guard<std::mutex> lock(m_Mutex);
    auto updatedSearchCatalog = std::make_shared<SearchCatalog>(
        m_SearchCatalog ? *m_SearchCatalog : SearchCatalog{});
    (*updatedSearchCatalog)[key] = std::move(item);
    m_SearchCatalog = std::move(updatedSearchCatalog);
    ++m_CatalogGeneration;
    if (categoryCountsOut) *categoryCountsOut = categoryCounts;

    return true;
}

std::filesystem::path Library::CacheDirectory() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_CacheDirectory;
}

} // namespace DemoLibrary
} // namespace advancedfx
