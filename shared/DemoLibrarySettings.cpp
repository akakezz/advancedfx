#include "DemoLibrary.h"
#include "DemoLibraryCache.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <system_error>
#include <utility>

namespace advancedfx
{
namespace DemoLibrary
{
namespace
{
const char ManifestMagic[8] = {'H', 'L', 'I', 'B', 'R', 'O', 'O', 'T'};
const char SelectionMagic[8] = {'H', 'L', 'I', 'B', 'S', 'E', 'L', '1'};
} // namespace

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
        !CacheStorage::ReadValue(stream, count) || count > 4096)
        return;
    std::vector<std::filesystem::path> roots;
    for (std::uint32_t i = 0; i < count; ++i)
    {
        std::string value;
        if (!CacheStorage::ReadString(stream, value))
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
    if (!CacheStorage::WriteValue(stream, count))
        return;
    for (const auto &root : roots)
        if (!CacheStorage::WriteString(stream, CacheStorage::PathText(root)))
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
        !CacheStorage::ReadValue(stream, count) || count > 1000000)
        return;
    std::unordered_set<std::string> disabled;
    for (std::uint32_t i = 0; i < count; ++i)
    {
        std::string path;
        if (!CacheStorage::ReadString(stream, path)) return;
        disabled.insert(CacheStorage::PathKey(std::filesystem::u8path(path)));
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
    if (!CacheStorage::WriteValue(stream, count)) return;
    std::vector<std::string> ordered(disabled.begin(), disabled.end());
    std::sort(ordered.begin(), ordered.end());
    for (const auto &path : ordered)
        if (!CacheStorage::WriteString(stream, path)) return;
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
        !CacheStorage::ReadValue(stream, version) || version < 1 || version > 6) return;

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
    ClearSearchResultPageCacheLocked();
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
    if (!CacheStorage::WriteValue(stream, version)) return;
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
        ClearSearchResultPageCacheLocked();
        m_NetworkDiagnosticsDirty = true;
        ClearSearchIndexCacheLocked();
    }
    SaveIndexOptions();
    StartRefresh();
}

} // namespace DemoLibrary
} // namespace advancedfx
