#include "DemoCollections.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <set>
#include <system_error>
#include <utility>

namespace advancedfx
{
namespace DemoCollections
{
namespace
{
constexpr char FileMagic[8] = {'A', 'F', 'X', 'D', 'C', 'U', 'R', '1'};
constexpr std::uint32_t FileVersion = 3;
constexpr std::uintmax_t MaxStoreBytes = 64u * 1024u * 1024u;
constexpr std::uint32_t MaxCollections = 4096;
constexpr std::uint32_t MaxReferencesPerCollection = 100000;
constexpr std::uint32_t MaxTotalReferences = 250000;
constexpr std::uint32_t MaxNameBytes = 256;
constexpr std::uint32_t MaxDemoNameBytes = 1024;
constexpr std::uint32_t MaxDescriptionBytes = 8192;
constexpr std::uint32_t MaxSourceLabelBytes = 256;
constexpr std::uint32_t MaxPathBytes = 131072;
constexpr std::uint32_t MaxNoteBytes = 16384;

std::int64_t NowSeconds()
{
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string LowerAscii(std::string value)
{
    for (auto &c : value)
        if ('A' <= c && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return value;
}

bool SamePath(const std::filesystem::path &a, const std::filesystem::path &b)
{
    auto left = a.lexically_normal().u8string();
    auto right = b.lexically_normal().u8string();
#ifdef _WIN32
    return LowerAscii(std::move(left)) == LowerAscii(std::move(right));
#else
    return left == right;
#endif
}

std::filesystem::path NormalizePath(const std::filesystem::path &path)
{
    std::error_code error;
    auto result = std::filesystem::weakly_canonical(path, error);
    if (error)
    {
        error.clear();
        result = std::filesystem::absolute(path, error);
        if (error) result = path;
    }
    return result.lexically_normal();
}

bool PathComponentEqual(const std::filesystem::path &left, const std::filesystem::path &right)
{
    auto a = left.u8string();
    auto b = right.u8string();
#ifdef _WIN32
    return LowerAscii(std::move(a)) == LowerAscii(std::move(b));
#else
    return a == b;
#endif
}

std::filesystem::path RelativePathUnderRoot(const std::filesystem::path &root,
                                            const std::filesystem::path &path)
{
    const auto canonicalRoot = NormalizePath(root);
    const auto canonicalPath = NormalizePath(path);
    auto rootPart = canonicalRoot.begin();
    const auto rootEnd = canonicalRoot.end();
    auto pathPart = canonicalPath.begin();
    if (rootPart == rootEnd || pathPart == canonicalPath.end())
        return {};
    for (; rootPart != rootEnd && pathPart != canonicalPath.end(); ++rootPart, ++pathPart)
        if (!PathComponentEqual(*rootPart, *pathPart))
            return {};
    if (rootPart != rootEnd)
        return {};
    std::filesystem::path relative;
    for (; pathPart != canonicalPath.end(); ++pathPart)
        relative /= *pathPart;
    return relative;
}

bool IsAtOrBelowRoot(const std::filesystem::path &root, const std::filesystem::path &path)
{
    return SamePath(NormalizePath(root), NormalizePath(path)) ||
        !RelativePathUnderRoot(root, path).empty();
}

std::filesystem::path MovePathUnderRoot(const std::filesystem::path &oldRoot,
                                        const std::filesystem::path &newRoot,
                                        const std::filesystem::path &path)
{
    if (SamePath(NormalizePath(oldRoot), NormalizePath(path)))
        return NormalizePath(newRoot);
    const auto relative = RelativePathUnderRoot(oldRoot, path);
    return relative.empty() ? NormalizePath(path) : NormalizePath(newRoot / relative);
}

bool IsValidText(const std::string &value, std::size_t maxBytes, bool allowEmpty)
{
    if ((!allowEmpty && value.empty()) || value.size() > maxBytes)
        return false;
    for (unsigned char c : value)
        if (c == 0)
            return false;
    return true;
}

bool IsValidSingleLineText(const std::string &value, std::size_t maxBytes, bool allowEmpty)
{
    if (!IsValidText(value, maxBytes, allowEmpty)) return false;
    for (unsigned char c : value)
        if (c < 0x20u || c == 0x7fu)
            return false;
    return true;
}

bool IsAbsoluteStoredPath(const std::filesystem::path &path)
{
    return !path.empty() && path.is_absolute();
}

bool WriteU8(std::ostream &stream, std::uint8_t value)
{
    const char byte = static_cast<char>(value);
    stream.write(&byte, 1);
    return !!stream;
}

bool ReadU8(std::istream &stream, std::uint8_t &value)
{
    char byte = 0;
    if (!stream.read(&byte, 1)) return false;
    value = static_cast<std::uint8_t>(static_cast<unsigned char>(byte));
    return true;
}

bool WriteU32(std::ostream &stream, std::uint32_t value)
{
    char bytes[4] = {
        static_cast<char>(value & 0xffu),
        static_cast<char>((value >> 8) & 0xffu),
        static_cast<char>((value >> 16) & 0xffu),
        static_cast<char>((value >> 24) & 0xffu)};
    stream.write(bytes, sizeof(bytes));
    return !!stream;
}

bool ReadU32(std::istream &stream, std::uint32_t &value)
{
    unsigned char bytes[4]{};
    if (!stream.read(reinterpret_cast<char *>(bytes), sizeof(bytes))) return false;
    value = std::uint32_t(bytes[0]) | (std::uint32_t(bytes[1]) << 8) |
            (std::uint32_t(bytes[2]) << 16) | (std::uint32_t(bytes[3]) << 24);
    return true;
}

bool WriteU64(std::ostream &stream, std::uint64_t value)
{
    char bytes[8];
    for (unsigned i = 0; i < 8; ++i)
        bytes[i] = static_cast<char>((value >> (i * 8)) & 0xffu);
    stream.write(bytes, sizeof(bytes));
    return !!stream;
}

bool ReadU64(std::istream &stream, std::uint64_t &value)
{
    unsigned char bytes[8]{};
    if (!stream.read(reinterpret_cast<char *>(bytes), sizeof(bytes))) return false;
    value = 0;
    for (unsigned i = 0; i < 8; ++i)
        value |= std::uint64_t(bytes[i]) << (i * 8);
    return true;
}

bool WriteI32(std::ostream &stream, std::int32_t value)
{
    return WriteU32(stream, static_cast<std::uint32_t>(value));
}

bool ReadI32(std::istream &stream, std::int32_t &value)
{
    std::uint32_t raw = 0;
    if (!ReadU32(stream, raw)) return false;
    value = static_cast<std::int32_t>(raw);
    return true;
}

bool WriteI64(std::ostream &stream, std::int64_t value)
{
    return WriteU64(stream, static_cast<std::uint64_t>(value));
}

bool ReadI64(std::istream &stream, std::int64_t &value)
{
    std::uint64_t raw = 0;
    if (!ReadU64(stream, raw)) return false;
    value = static_cast<std::int64_t>(raw);
    return true;
}

bool WriteDouble(std::ostream &stream, double value)
{
    static_assert(sizeof(double) == sizeof(std::uint64_t), "Unexpected double size");
    std::uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return WriteU64(stream, bits);
}

bool ReadDouble(std::istream &stream, double &value)
{
    std::uint64_t bits = 0;
    if (!ReadU64(stream, bits)) return false;
    std::memcpy(&value, &bits, sizeof(value));
    return std::isfinite(value);
}

bool WriteString(std::ostream &stream, const std::string &value, std::uint32_t maxBytes)
{
    if (value.size() > maxBytes || value.size() > std::numeric_limits<std::uint32_t>::max())
        return false;
    if (!WriteU32(stream, static_cast<std::uint32_t>(value.size()))) return false;
    if (!value.empty()) stream.write(value.data(), static_cast<std::streamsize>(value.size()));
    return !!stream;
}

bool ReadString(std::istream &stream, std::string &value, std::uint32_t maxBytes)
{
    std::uint32_t length = 0;
    if (!ReadU32(stream, length) || length > maxBytes) return false;
    value.assign(length, '\0');
    if (length && !stream.read(&value[0], static_cast<std::streamsize>(length))) return false;
    return value.find('\0') == std::string::npos;
}

bool WritePath(std::ostream &stream, const std::filesystem::path &path)
{
    return WriteString(stream, path.empty() ? std::string() : path.u8string(), MaxPathBytes);
}

bool ReadPath(std::istream &stream, std::filesystem::path &path)
{
    std::string value;
    if (!ReadString(stream, value, MaxPathBytes)) return false;
    path = value.empty() ? std::filesystem::path() : std::filesystem::u8path(value);
    return true;
}

bool WriteReference(std::ostream &stream, const Reference &reference)
{
    return WriteU64(stream, reference.Id) &&
        WriteU8(stream, static_cast<std::uint8_t>(reference.Kind)) &&
        WriteU8(stream, static_cast<std::uint8_t>(reference.Origin)) &&
        WritePath(stream, reference.DemoFile) && WritePath(stream, reference.SourceRoot) &&
        WriteString(stream, reference.DemoName, MaxDemoNameBytes) &&
        WriteString(stream, reference.Map, MaxNameBytes) &&
        WriteString(stream, reference.Title, MaxNameBytes) &&
        WriteString(stream, reference.Note, MaxNoteBytes) &&
        WriteI32(stream, reference.StartTick) && WriteI32(stream, reference.EndTick) &&
        WriteI32(stream, reference.Rating) && WriteI32(stream, reference.TotalTicks) &&
        WriteDouble(stream, reference.TickInterval) && WriteU64(stream, reference.SourceSize) &&
        WriteI64(stream, reference.SourceModified) && WriteI64(stream, reference.AddedAt);
}

bool ReadReference(std::istream &stream, Reference &reference)
{
    std::uint8_t kind = 0, origin = 0;
    std::int32_t start = 0, end = -1, rating = 0, totalTicks = 0;
    if (!ReadU64(stream, reference.Id) || !ReadU8(stream, kind) || !ReadU8(stream, origin) ||
        !ReadPath(stream, reference.DemoFile) || !ReadPath(stream, reference.SourceRoot) ||
        !ReadString(stream, reference.DemoName, MaxDemoNameBytes) ||
        !ReadString(stream, reference.Map, MaxNameBytes) ||
        !ReadString(stream, reference.Title, MaxNameBytes) ||
        !ReadString(stream, reference.Note, MaxNoteBytes) ||
        !ReadI32(stream, start) || !ReadI32(stream, end) || !ReadI32(stream, rating) ||
        !ReadI32(stream, totalTicks) || !ReadDouble(stream, reference.TickInterval) ||
        !ReadU64(stream, reference.SourceSize) || !ReadI64(stream, reference.SourceModified) ||
        !ReadI64(stream, reference.AddedAt))
        return false;
    if (kind < static_cast<std::uint8_t>(ReferenceKind::Demo) ||
        kind > static_cast<std::uint8_t>(ReferenceKind::Moment) ||
        origin > static_cast<std::uint8_t>(ReferenceOrigin::Playhead) ||
        !IsValidSingleLineText(reference.DemoName, MaxDemoNameBytes, false) ||
        !IsValidSingleLineText(reference.Title, MaxNameBytes, true) ||
        !IsValidText(reference.Note, MaxNoteBytes, true) ||
        !IsValidSingleLineText(reference.Map, MaxNameBytes, true) ||
        rating < 0 || rating > 5 || totalTicks < 0 || reference.Id == 0 ||
        reference.TickInterval < 0.0 || !IsAbsoluteStoredPath(reference.DemoFile))
        return false;
    reference.Kind = static_cast<ReferenceKind>(kind);
    reference.Origin = static_cast<ReferenceOrigin>(origin);
    reference.StartTick = start;
    reference.EndTick = end;
    reference.Rating = rating;
    reference.TotalTicks = totalTicks;
    if (reference.SourceRoot.empty()) reference.SourceRoot = reference.DemoFile.parent_path();
    if (!IsAbsoluteStoredPath(reference.SourceRoot)) return false;
    if (reference.Kind == ReferenceKind::Demo)
    {
        if (start != -1 || end != -1) return false;
    }
    else if (start < 0 || (end != -1 && end < start))
        return false;
    return true;
}

bool ValidateCollectionText(const std::string &name, const std::string &description,
                            const std::string &sourceLabel, std::string *error);

bool ReadStoreFile(const std::filesystem::path &file,
                   std::vector<Collection> &collections,
                   std::uint64_t &nextId,
                   std::string *error)
{
    std::error_code fsError;
    const auto bytes = std::filesystem::file_size(file, fsError);
    if (fsError || bytes > MaxStoreBytes)
    {
        if (error) *error = fsError ? "Could not read the collection store size." : "The collection store exceeds the 64 MiB safety limit.";
        return false;
    }
    std::ifstream stream(file, std::ios::binary);
    char magic[sizeof(FileMagic)]{};
    std::uint32_t version = 0, count = 0;
    if (!stream.read(magic, sizeof(magic)) || std::memcmp(magic, FileMagic, sizeof(magic)) != 0 ||
        !ReadU32(stream, version) || (version < 1 || version > FileVersion) || !ReadU64(stream, nextId) ||
        nextId == 0 || !ReadU32(stream, count) || count > MaxCollections)
    {
        if (error) *error = "The collection store has an invalid header or unsupported version.";
        return false;
    }

    std::vector<Collection> loaded;
    loaded.reserve(count);
    std::set<std::uint64_t> collectionIds, referenceIds;
    std::set<std::string> collectionNames;
    std::uint64_t totalReferences = 0;
    std::uint64_t maximumStoredId = 0;
    for (std::uint32_t i = 0; i < count; ++i)
    {
        Collection collection;
        std::uint32_t references = 0;
        if (!ReadU64(stream, collection.Id) || collection.Id == 0 ||
            !collectionIds.insert(collection.Id).second ||
            !ReadString(stream, collection.Name, MaxNameBytes) ||
            !ReadString(stream, collection.Description, MaxDescriptionBytes) ||
            (version >= 2 && !ReadString(stream, collection.SourceLabel, MaxSourceLabelBytes)) ||
            (version >= 3 && !ReadPath(stream, collection.SourceRoot)) ||
            (!collection.SourceRoot.empty() && !IsAbsoluteStoredPath(collection.SourceRoot)) ||
            !ValidateCollectionText(collection.Name, collection.Description, collection.SourceLabel, nullptr) ||
            !collectionNames.insert(LowerAscii(collection.Name)).second ||
            !ReadI64(stream, collection.CreatedAt) || !ReadI64(stream, collection.UpdatedAt) ||
            !ReadU32(stream, references) || references > MaxReferencesPerCollection)
        {
            if (error) *error = "The collection store contains a malformed collection record.";
            return false;
        }
        totalReferences += references;
        if (totalReferences > MaxTotalReferences)
        {
            if (error) *error = "The collection store contains too many references.";
            return false;
        }
        collection.References.reserve(references);
        for (std::uint32_t n = 0; n < references; ++n)
        {
            Reference reference;
            if (!ReadReference(stream, reference) || !referenceIds.insert(reference.Id).second)
            {
                if (error) *error = "The collection store contains a malformed or duplicate reference.";
                return false;
            }
            collection.References.emplace_back(std::move(reference));
        }
        maximumStoredId = (std::max)(maximumStoredId, collection.Id);
        for (const auto &reference : collection.References)
            maximumStoredId = (std::max)(maximumStoredId, reference.Id);
        loaded.emplace_back(std::move(collection));
    }
    if (nextId <= maximumStoredId)
    {
        if (error) *error = "The collection store's next identifier is inconsistent with its records.";
        return false;
    }
    if (stream.peek() != std::char_traits<char>::eof())
    {
        if (error) *error = "The collection store contains unexpected trailing data.";
        return false;
    }
    collections = std::move(loaded);
    return true;
}

bool EquivalentReference(const Reference &a, const Reference &b)
{
    if (a.Kind != b.Kind || !SamePath(a.DemoFile, b.DemoFile)) return false;
    if (a.Kind == ReferenceKind::Demo) return true;
    return a.StartTick == b.StartTick && a.EndTick == b.EndTick;
}

bool ValidateCollectionText(const std::string &name, const std::string &description,
                            const std::string &sourceLabel, std::string *error)
{
    const bool hasVisibleNameCharacter = std::any_of(name.begin(), name.end(), [](unsigned char c) {
        return c > 0x20u;
    });
    const bool hasForbiddenNameControl = std::any_of(name.begin(), name.end(), [](unsigned char c) {
        return c < 0x20u || c == 0x7fu;
    });
    if (!IsValidText(name, MaxNameBytes, false) || !hasVisibleNameCharacter || hasForbiddenNameControl)
    {
        if (error) *error = "Collection names must contain 1-256 visible bytes and cannot contain control characters.";
        return false;
    }
    if (!IsValidText(description, MaxDescriptionBytes, true))
    {
        if (error) *error = "Collection descriptions are limited to 8192 bytes.";
        return false;
    }
    if (!IsValidSingleLineText(sourceLabel, MaxSourceLabelBytes, true))
    {
        if (error) *error = "Source labels are limited to 256 single-line UTF-8 bytes.";
        return false;
    }
    return true;
}

bool ValidateReference(const Reference &reference, std::string *error)
{
    if (reference.DemoFile.empty())
    {
        if (error) *error = "A collection reference must identify a demo file.";
        return false;
    }
    if (!IsValidSingleLineText(reference.DemoName, MaxDemoNameBytes, false) ||
        !IsValidSingleLineText(reference.Title, MaxNameBytes, true) ||
        !IsValidText(reference.Note, MaxNoteBytes, true) ||
        !IsValidSingleLineText(reference.Map, MaxNameBytes, true))
    {
        if (error) *error = "Demo names are limited to 1024 UTF-8 bytes, titles/maps to 256 single-line bytes, and notes to 16384.";
        return false;
    }
    if (reference.Rating < 0 || reference.Rating > 5 || reference.TotalTicks < 0 ||
        !std::isfinite(reference.TickInterval) || reference.TickInterval < 0.0)
    {
        if (error) *error = "Reference rating, duration, or tick interval is invalid.";
        return false;
    }
    if (reference.Kind == ReferenceKind::Demo)
    {
        if (reference.StartTick != -1 || reference.EndTick != -1)
        {
            if (error) *error = "Full-demo references cannot have in/out ticks.";
            return false;
        }
    }
    else if (reference.Kind == ReferenceKind::Moment)
    {
        if (reference.StartTick < 0 || (reference.EndTick != -1 && reference.EndTick < reference.StartTick))
        {
            if (error) *error = "Moment references need a nonnegative start tick and an end tick no earlier than the start.";
            return false;
        }
    }
    else
    {
        if (error) *error = "Unknown collection reference type.";
        return false;
    }
    return true;
}

} // namespace

bool CaptureFileIdentity(Reference &reference,
                         const std::filesystem::path &demoFile,
                         const std::filesystem::path &sourceRoot,
                         std::string *error)
{
    if (error) error->clear();
    if (demoFile.empty())
    {
        if (error) *error = "Choose a demo file first.";
        return false;
    }
    std::error_code fsError;
    const auto canonical = NormalizePath(demoFile);
    if (!std::filesystem::is_regular_file(canonical, fsError) || fsError)
    {
        if (error) *error = "The selected demo file does not exist or cannot be read: " + demoFile.u8string();
        return false;
    }
    const auto size = std::filesystem::file_size(canonical, fsError);
    if (fsError)
    {
        if (error) *error = "Could not read the selected demo file size.";
        return false;
    }
    const auto modified = std::filesystem::last_write_time(canonical, fsError);
    if (fsError)
    {
        if (error) *error = "Could not read the selected demo file modification time.";
        return false;
    }
    reference.DemoFile = canonical;
    reference.SourceRoot = sourceRoot.empty() ? canonical.parent_path() : NormalizePath(sourceRoot);
    reference.DemoName = canonical.filename().u8string();
    reference.SourceSize = size;
    reference.SourceModified = static_cast<std::int64_t>(modified.time_since_epoch().count());
    if (!reference.AddedAt) reference.AddedAt = NowSeconds();
    return true;
}

FileStatus InspectFile(const Reference &reference)
{
    FileStatus result;
    std::error_code error;
    result.Exists = std::filesystem::is_regular_file(reference.DemoFile, error) && !error;
    if (!result.Exists)
    {
        result.Message = "Missing source demo";
        return result;
    }
    const auto size = std::filesystem::file_size(reference.DemoFile, error);
    if (error)
    {
        result.Message = "Source demo exists, but its size cannot be read";
        return result;
    }
    const auto modified = std::filesystem::last_write_time(reference.DemoFile, error);
    if (error)
    {
        result.Message = "Source demo exists, but its modification time cannot be read";
        return result;
    }
    result.Changed = size != reference.SourceSize ||
        static_cast<std::int64_t>(modified.time_since_epoch().count()) != reference.SourceModified;
    result.Message = result.Changed ? "Source file changed since this reference was added" : "Source demo available";
    return result;
}

bool Store::Initialize(const std::filesystem::path &directory, std::string *status)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (m_Initialized)
    {
        if (status) *status = m_Status;
        return true;
    }
    m_Directory = directory;
    std::error_code fsError;
    std::filesystem::create_directories(m_Directory, fsError);
    if (fsError)
    {
        m_Status = "Could not create the curation directory: " + fsError.message();
        if (status) *status = m_Status;
        return false;
    }

    const auto file = m_Directory / "collections.dat";
    const auto backup = m_Directory / "collections.dat.bak";
    fsError.clear();
    bool fileExists = std::filesystem::exists(file, fsError);
    if (fsError)
    {
        m_Status = "Could not inspect the collection store path: " + fsError.message();
        if (status) *status = m_Status;
        return false;
    }
    fsError.clear();
    bool backupExists = std::filesystem::exists(backup, fsError);
    if (fsError)
    {
        m_Status = "Could not inspect the collection recovery backup: " + fsError.message();
        if (status) *status = m_Status;
        return false;
    }
    if (!fileExists && backupExists)
    {
        fsError.clear();
        std::filesystem::rename(backup, file, fsError);
        if (fsError)
        {
            m_Status = "A recovery backup exists but could not be restored: " + backup.u8string();
            if (status) *status = m_Status;
            return false;
        }
        m_Status = "Recovered the collection store from its interrupted-save backup.";
        fileExists = true;
        backupExists = false;
    }
    if (fileExists)
    {
        std::string loadError;
        if (!ReadStoreFile(file, m_Collections, m_NextId, &loadError))
        {
            m_Status = "Could not load the collection store: " + loadError;
            if (status) *status = m_Status;
            return false;
        }
        if (backupExists)
            m_Status = "The collection store loaded, but a recovery backup remains: " + backup.u8string();
    }
    else if (m_Status.empty())
        m_Status = "Collection store ready. Data is stored separately from indexed demo caches.";

    m_Initialized = true;
    if (status) *status = m_Status;
    return true;
}

bool Store::IsInitialized() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Initialized;
}

std::string Store::Status() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Status;
}

std::filesystem::path Store::Directory() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Directory;
}

std::vector<Collection> Store::Collections() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Collections;
}

bool Store::Persist(const std::vector<Collection> &collections, std::uint64_t nextId,
                    std::string *error) const
{
    if (error) error->clear();
    const auto destination = m_Directory / "collections.dat";
    const auto backup = m_Directory / "collections.dat.bak";
    const auto tempToken = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto temp = m_Directory / ("collections.dat.tmp." + std::to_string(tempToken) + "." + std::to_string(nextId));
    std::error_code fsError;
    const bool backupExists = std::filesystem::exists(backup, fsError);
    if (fsError)
    {
        m_Status = "Could not inspect the collection recovery backup: " + fsError.message();
        if (error) *error = m_Status;
        return false;
    }
    if (backupExists)
    {
        m_Status = "A recovery backup already exists; inspect " + backup.u8string() + " before saving again.";
        if (error) *error = m_Status;
        return false;
    }

    std::ofstream stream(temp, std::ios::binary | std::ios::trunc);
    if (!stream)
    {
        if (error) *error = "Could not create the temporary collection store: " + temp.u8string();
        return false;
    }
    stream.write(FileMagic, sizeof(FileMagic));
    bool ok = WriteU32(stream, FileVersion) && WriteU64(stream, nextId) &&
              WriteU32(stream, static_cast<std::uint32_t>(collections.size()));
    for (const auto &collection : collections)
    {
        ok = ok && WriteU64(stream, collection.Id) &&
            WriteString(stream, collection.Name, MaxNameBytes) &&
            WriteString(stream, collection.Description, MaxDescriptionBytes) &&
            WriteString(stream, collection.SourceLabel, MaxSourceLabelBytes) &&
            WritePath(stream, collection.SourceRoot) &&
            WriteI64(stream, collection.CreatedAt) && WriteI64(stream, collection.UpdatedAt) &&
            WriteU32(stream, static_cast<std::uint32_t>(collection.References.size()));
        for (const auto &reference : collection.References)
            ok = ok && WriteReference(stream, reference);
        if (!ok) break;
    }
    stream.flush();
    ok = ok && !!stream;
    stream.close();
    ok = ok && !!stream;
    if (!ok)
    {
        std::filesystem::remove(temp, fsError);
        if (error) *error = "Writing the collection store failed; the previous store was left untouched.";
        return false;
    }
    const auto temporarySize = std::filesystem::file_size(temp, fsError);
    const bool sizeReadFailed = static_cast<bool>(fsError);
    const bool sizeTooLarge = !sizeReadFailed && temporarySize > MaxStoreBytes;
    if (sizeReadFailed || sizeTooLarge)
    {
        std::error_code removeError;
        std::filesystem::remove(temp, removeError);
        if (error) *error = sizeReadFailed
            ? "Could not verify the temporary collection store size; the previous store was left untouched."
            : "The collection store would exceed the 64 MiB safety limit; the previous store was left untouched.";
        return false;
    }

    fsError.clear();
    const bool hadDestination = std::filesystem::exists(destination, fsError);
    if (fsError)
    {
        std::error_code removeError;
        std::filesystem::remove(temp, removeError);
        if (error) *error = "Could not inspect the current collection store before replacement.";
        return false;
    }
    if (hadDestination)
    {
        std::filesystem::rename(destination, backup, fsError);
        if (fsError)
        {
            std::filesystem::remove(temp, fsError);
            if (error) *error = "Could not preserve the previous collection store as a recovery backup.";
            return false;
        }
    }
    std::filesystem::rename(temp, destination, fsError);
    if (fsError)
    {
        if (hadDestination)
        {
            std::error_code rollbackError;
            std::filesystem::rename(backup, destination, rollbackError);
            if (rollbackError && error)
                *error = "Could not install the new collection store or restore the old one. Recovery file: " + backup.u8string();
            else if (error)
                *error = "Could not install the new collection store; the previous store was restored.";
        }
        else if (error)
            *error = "Could not install the new collection store.";
        std::error_code removeError;
        std::filesystem::remove(temp, removeError);
        return false;
    }
    if (hadDestination)
    {
        std::error_code removeBackupError;
        std::filesystem::remove(backup, removeBackupError);
        if (removeBackupError)
        {
            m_Status = "Collection store saved, but its recovery backup could not be removed: " + backup.u8string();
            if (error) *error = m_Status;
            return true;
        }
    }
    m_Status = "Collection store saved. Data remains separate from indexed demo caches and native bookmarks.";
    return true;
}

bool Store::CreateCollection(const std::string &name, const std::string &description,
                             std::uint64_t *collectionId, std::string *error)
{
    return CreateCollection(name, description, std::filesystem::path(), collectionId, error);
}

bool Store::CreateCollection(const std::string &name, const std::string &description,
                             const std::filesystem::path &sourceRoot,
                             std::uint64_t *collectionId, std::string *error)
{
    if (error) error->clear();
    if (!ValidateCollectionText(name, description, std::string(), error)) return false;
    if (!sourceRoot.empty() && !sourceRoot.is_absolute())
    {
        if (error) *error = "A collection's initial source folder must be an absolute path.";
        return false;
    }
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Initialized) { if (error) *error = "The collection store is not initialized."; return false; }
    const auto lowerName = LowerAscii(name);
    for (const auto &collection : m_Collections)
        if (LowerAscii(collection.Name) == lowerName)
        { if (error) *error = "A collection with that name already exists."; return false; }
    if (m_Collections.size() >= MaxCollections || m_NextId == 0 || m_NextId > std::numeric_limits<std::uint64_t>::max() - 2)
    { if (error) *error = "The collection limit has been reached."; return false; }

    auto updated = m_Collections;
    Collection collection;
    collection.Id = m_NextId;
    collection.Name = name;
    collection.Description = description;
    collection.SourceRoot = sourceRoot.empty() ? std::filesystem::path() : NormalizePath(sourceRoot);
    collection.CreatedAt = collection.UpdatedAt = NowSeconds();
    updated.emplace_back(collection);
    const auto next = m_NextId + 1;
    if (!Persist(updated, next, error)) return false;
    m_Collections = std::move(updated);
    m_NextId = next;
    if (collectionId) *collectionId = collection.Id;
    return true;
}

bool Store::UpdateCollection(std::uint64_t collectionId, const std::string &name,
                             const std::string &description, std::string *error)
{
    if (error) error->clear();
    if (!ValidateCollectionText(name, description, std::string(), error)) return false;
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Initialized) { if (error) *error = "The collection store is not initialized."; return false; }
    for (const auto &collection : m_Collections)
        if (collection.Id != collectionId && LowerAscii(collection.Name) == LowerAscii(name))
        { if (error) *error = "A collection with that name already exists."; return false; }
    auto updated = m_Collections;
    auto found = std::find_if(updated.begin(), updated.end(), [collectionId](const Collection &c) { return c.Id == collectionId; });
    if (found == updated.end()) { if (error) *error = "The selected collection no longer exists."; return false; }
    found->Name = name;
    found->Description = description;
    found->UpdatedAt = NowSeconds();
    if (!Persist(updated, m_NextId, error)) return false;
    m_Collections = std::move(updated);
    return true;
}

bool Store::UpdateCollection(std::uint64_t collectionId, const std::string &name,
                             const std::string &description, const std::string &sourceLabel,
                             std::string *error)
{
    if (error) error->clear();
    if (!ValidateCollectionText(name, description, sourceLabel, error)) return false;
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Initialized) { if (error) *error = "The collection store is not initialized."; return false; }
    for (const auto &collection : m_Collections)
        if (collection.Id != collectionId && LowerAscii(collection.Name) == LowerAscii(name))
        { if (error) *error = "A collection with that name already exists."; return false; }
    auto updated = m_Collections;
    auto found = std::find_if(updated.begin(), updated.end(), [collectionId](const Collection &c) { return c.Id == collectionId; });
    if (found == updated.end()) { if (error) *error = "The selected collection no longer exists."; return false; }
    found->Name = name;
    found->Description = description;
    found->SourceLabel = sourceLabel;
    found->UpdatedAt = NowSeconds();
    if (!Persist(updated, m_NextId, error)) return false;
    m_Collections = std::move(updated);
    return true;
}

bool Store::DeleteCollection(std::uint64_t collectionId, std::string *error)
{
    if (error) error->clear();
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Initialized) { if (error) *error = "The collection store is not initialized."; return false; }
    auto updated = m_Collections;
    const auto found = std::find_if(updated.begin(), updated.end(), [collectionId](const Collection &c) { return c.Id == collectionId; });
    if (found == updated.end()) { if (error) *error = "The selected collection no longer exists."; return false; }
    updated.erase(found);
    if (!Persist(updated, m_NextId, error)) return false;
    m_Collections = std::move(updated);
    return true;
}

bool Store::AddReference(std::uint64_t collectionId, Reference reference,
                         std::uint64_t *referenceId, bool *alreadyPresent,
                         std::string *error)
{
    if (error) error->clear();
    if (alreadyPresent) *alreadyPresent = false;
    reference.DemoFile = NormalizePath(reference.DemoFile);
    if (!reference.SourceRoot.empty()) reference.SourceRoot = NormalizePath(reference.SourceRoot);
    else reference.SourceRoot = reference.DemoFile.parent_path();
    if (!ValidateReference(reference, error)) return false;
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Initialized) { if (error) *error = "The collection store is not initialized."; return false; }
    auto updated = m_Collections;
    auto found = std::find_if(updated.begin(), updated.end(), [collectionId](const Collection &c) { return c.Id == collectionId; });
    if (found == updated.end()) { if (error) *error = "The selected collection no longer exists."; return false; }
    for (const auto &existing : found->References)
        if (EquivalentReference(existing, reference))
        {
            if (referenceId) *referenceId = existing.Id;
            if (alreadyPresent) *alreadyPresent = true;
            return true;
        }
    std::uint64_t totalReferences = 0;
    for (const auto &collection : updated) totalReferences += collection.References.size();
    if (found->References.size() >= MaxReferencesPerCollection || totalReferences >= MaxTotalReferences ||
        m_NextId == 0 || m_NextId > std::numeric_limits<std::uint64_t>::max() - 2)
    { if (error) *error = "The reference limit has been reached."; return false; }
    reference.Id = m_NextId;
    if (!reference.AddedAt) reference.AddedAt = NowSeconds();
    found->References.emplace_back(reference);
    found->UpdatedAt = NowSeconds();
    const auto next = m_NextId + 1;
    if (!Persist(updated, next, error)) return false;
    m_Collections = std::move(updated);
    m_NextId = next;
    if (referenceId) *referenceId = reference.Id;
    return true;
}

bool Store::UpdateReference(std::uint64_t collectionId, const Reference &reference,
                            std::string *error)
{
    if (error) error->clear();
    if (!ValidateReference(reference, error)) return false;
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Initialized) { if (error) *error = "The collection store is not initialized."; return false; }
    auto updated = m_Collections;
    auto collection = std::find_if(updated.begin(), updated.end(), [collectionId](const Collection &c) { return c.Id == collectionId; });
    if (collection == updated.end()) { if (error) *error = "The selected collection no longer exists."; return false; }
    auto found = std::find_if(collection->References.begin(), collection->References.end(),
        [&](const Reference &item) { return item.Id == reference.Id; });
    if (found == collection->References.end()) { if (error) *error = "The selected reference no longer exists."; return false; }
    for (const auto &other : collection->References)
        if (other.Id != reference.Id && EquivalentReference(other, reference))
        { if (error) *error = "This collection already contains an equivalent demo/moment reference."; return false; }
    found->Title = reference.Title;
    found->Note = reference.Note;
    found->Rating = reference.Rating;
    found->StartTick = reference.StartTick;
    found->EndTick = reference.EndTick;
    found->Map = reference.Map;
    found->TotalTicks = reference.TotalTicks;
    found->TickInterval = reference.TickInterval;
    collection->UpdatedAt = NowSeconds();
    if (!Persist(updated, m_NextId, error)) return false;
    m_Collections = std::move(updated);
    return true;
}

bool Store::RemoveReference(std::uint64_t collectionId, std::uint64_t referenceId,
                            std::string *error)
{
    if (error) error->clear();
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Initialized) { if (error) *error = "The collection store is not initialized."; return false; }
    auto updated = m_Collections;
    auto collection = std::find_if(updated.begin(), updated.end(), [collectionId](const Collection &c) { return c.Id == collectionId; });
    if (collection == updated.end()) { if (error) *error = "The selected collection no longer exists."; return false; }
    auto reference = std::find_if(collection->References.begin(), collection->References.end(),
        [referenceId](const Reference &item) { return item.Id == referenceId; });
    if (reference == collection->References.end()) { if (error) *error = "The selected reference no longer exists."; return false; }
    collection->References.erase(reference);
    collection->UpdatedAt = NowSeconds();
    if (!Persist(updated, m_NextId, error)) return false;
    m_Collections = std::move(updated);
    return true;
}

bool Store::MoveReference(std::uint64_t collectionId, std::uint64_t referenceId,
                          int direction, std::string *error)
{
    if (error) error->clear();
    if (direction != -1 && direction != 1) { if (error) *error = "Reference movement must be -1 or 1."; return false; }
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Initialized) { if (error) *error = "The collection store is not initialized."; return false; }
    auto updated = m_Collections;
    auto collection = std::find_if(updated.begin(), updated.end(), [collectionId](const Collection &c) { return c.Id == collectionId; });
    if (collection == updated.end()) { if (error) *error = "The selected collection no longer exists."; return false; }
    auto reference = std::find_if(collection->References.begin(), collection->References.end(),
        [referenceId](const Reference &item) { return item.Id == referenceId; });
    if (reference == collection->References.end()) { if (error) *error = "The selected reference no longer exists."; return false; }
    const auto index = static_cast<std::ptrdiff_t>(reference - collection->References.begin());
    const auto target = index + direction;
    if (target < 0 || target >= static_cast<std::ptrdiff_t>(collection->References.size())) return true;
    std::swap(collection->References[static_cast<std::size_t>(index)], collection->References[static_cast<std::size_t>(target)]);
    collection->UpdatedAt = NowSeconds();
    if (!Persist(updated, m_NextId, error)) return false;
    m_Collections = std::move(updated);
    return true;
}

bool Store::RelinkReference(std::uint64_t collectionId, std::uint64_t referenceId,
                            const std::filesystem::path &newDemoFile,
                            const std::filesystem::path &newSourceRoot,
                            std::string *error)
{
    if (error) error->clear();
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Initialized) { if (error) *error = "The collection store is not initialized."; return false; }
    auto updated = m_Collections;
    auto collection = std::find_if(updated.begin(), updated.end(), [collectionId](const Collection &c) { return c.Id == collectionId; });
    if (collection == updated.end()) { if (error) *error = "The selected collection no longer exists."; return false; }
    auto reference = std::find_if(collection->References.begin(), collection->References.end(),
        [referenceId](const Reference &item) { return item.Id == referenceId; });
    if (reference == collection->References.end()) { if (error) *error = "The selected reference no longer exists."; return false; }
    Reference relinked = *reference;
    const auto oldDemoFile = relinked.DemoFile;
    if (!CaptureFileIdentity(relinked, newDemoFile, newSourceRoot, error)) return false;
    if (!SamePath(oldDemoFile, relinked.DemoFile))
    {
        // Tick ranges and curation text intentionally survive relinking, but
        // map/duration metadata belongs to the old source and must not be shown
        // as though it described the replacement demo.
        relinked.Map.clear();
        relinked.TotalTicks = 0;
        relinked.TickInterval = 0.0;
    }
    for (const auto &other : collection->References)
        if (other.Id != referenceId && EquivalentReference(other, relinked))
        { if (error) *error = "This collection already contains an equivalent reference to that demo/moment."; return false; }
    *reference = std::move(relinked);
    collection->UpdatedAt = NowSeconds();
    if (!Persist(updated, m_NextId, error)) return false;
    m_Collections = std::move(updated);
    return true;
}


bool Store::RelinkSourceRoot(const std::filesystem::path &oldRoot,
                             const std::filesystem::path &newRoot,
                             std::string *error)
{
    if (error) error->clear();
    if (SamePath(NormalizePath(oldRoot), NormalizePath(newRoot)))
    {
        if (error) *error = "The replacement folder is the same as the existing source folder.";
        return false;
    }
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Initialized)
    {
        if (error) *error = "The collection store is not initialized.";
        return false;
    }

    auto updated = m_Collections;
    bool changed = false;
    for (auto &collection : updated)
    {
        bool collectionChanged = false;
        if (!collection.SourceRoot.empty() && IsAtOrBelowRoot(oldRoot, collection.SourceRoot))
        {
            collection.SourceRoot = MovePathUnderRoot(oldRoot, newRoot, collection.SourceRoot);
            collectionChanged = true;
        }
        for (auto &reference : collection.References)
        {
            if (IsAtOrBelowRoot(oldRoot, reference.DemoFile))
            {
                reference.DemoFile = MovePathUnderRoot(oldRoot, newRoot, reference.DemoFile);
                collectionChanged = true;
            }
            if (!reference.SourceRoot.empty() && IsAtOrBelowRoot(oldRoot, reference.SourceRoot))
            {
                reference.SourceRoot = MovePathUnderRoot(oldRoot, newRoot, reference.SourceRoot);
                collectionChanged = true;
            }
        }
        if (collectionChanged)
        {
            collection.UpdatedAt = NowSeconds();
            changed = true;
        }
    }

    if (!changed)
        return true;

    for (const auto &collection : updated)
        for (std::size_t i = 0; i < collection.References.size(); ++i)
            for (std::size_t j = i + 1; j < collection.References.size(); ++j)
                if (EquivalentReference(collection.References[i], collection.References[j]))
                {
                    if (error) *error = "Relinking would create duplicate demo/moment references in collection '" +
                        collection.Name + "'. No curation data was changed.";
                    return false;
                }

    if (!Persist(updated, m_NextId, error))
        return false;
    m_Collections = std::move(updated);
    return true;
}


} // namespace DemoCollections
} // namespace advancedfx
