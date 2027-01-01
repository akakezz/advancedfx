#pragma once

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace advancedfx
{
namespace DemoCollections
{
enum class ReferenceKind : std::uint8_t
{
    Demo = 1,
    Moment = 2
};

enum class ReferenceOrigin : std::uint8_t
{
    Manual = 0,
    NativeBookmark = 1,
    IndexedEvent = 2,
    Playhead = 3
};

struct Reference
{
    std::uint64_t Id = 0;
    ReferenceKind Kind = ReferenceKind::Moment;
    ReferenceOrigin Origin = ReferenceOrigin::Manual;
    std::filesystem::path DemoFile;
    std::filesystem::path SourceRoot;
    std::string DemoName;
    std::string Map;
    std::string Title;
    std::string Note;
    int StartTick = 0;
    // -1 means a point moment; otherwise this is the inclusive final tick.
    int EndTick = -1;
    int Rating = 0; // 0 = unrated, 1..5 = user rating.
    int TotalTicks = 0;
    double TickInterval = 0.0;
    std::uint64_t SourceSize = 0;
    std::int64_t SourceModified = 0;
    std::int64_t AddedAt = 0;
};

struct Collection
{
    std::uint64_t Id = 0;
    std::string Name;
    std::string Description;
    // Optional presentation override. Empty means infer from referenced source folders.
    std::string SourceLabel;
    // Initial source scope for an empty collection; reference paths remain authoritative once populated.
    std::filesystem::path SourceRoot;
    std::int64_t CreatedAt = 0;
    std::int64_t UpdatedAt = 0;
    std::vector<Reference> References;
};

struct FileStatus
{
    bool Exists = false;
    bool Changed = false;
    std::string Message;
};

// Captures a normalized absolute path, source-root identity, and a lightweight
// source-file fingerprint. This never reads or modifies demo contents.
bool CaptureFileIdentity(Reference &reference,
                         const std::filesystem::path &demoFile,
                         const std::filesystem::path &sourceRoot,
                         std::string *error = nullptr);
FileStatus InspectFile(const Reference &reference);

class Store
{
public:
    Store() = default;
    Store(const Store &) = delete;
    Store &operator=(const Store &) = delete;

    // Stores collections.dat beneath the supplied curation directory. The
    // caller should pass a directory separate from the .didx cache files.
    bool Initialize(const std::filesystem::path &directory, std::string *status = nullptr);
    bool IsInitialized() const;
    std::string Status() const;
    std::filesystem::path Directory() const;

    std::vector<Collection> Collections() const;
    bool CreateCollection(const std::string &name, const std::string &description,
                          std::uint64_t *collectionId = nullptr, std::string *error = nullptr);
    bool CreateCollection(const std::string &name, const std::string &description,
                          const std::filesystem::path &sourceRoot,
                          std::uint64_t *collectionId = nullptr, std::string *error = nullptr);
    bool UpdateCollection(std::uint64_t collectionId, const std::string &name,
                          const std::string &description, std::string *error = nullptr);
    bool UpdateCollection(std::uint64_t collectionId, const std::string &name,
                          const std::string &description, const std::string &sourceLabel,
                          std::string *error = nullptr);
    bool DeleteCollection(std::uint64_t collectionId, std::string *error = nullptr);

    bool AddReference(std::uint64_t collectionId, Reference reference,
                      std::uint64_t *referenceId = nullptr, bool *alreadyPresent = nullptr,
                      std::string *error = nullptr);
    bool UpdateReference(std::uint64_t collectionId, const Reference &reference,
                         std::string *error = nullptr);
    bool RemoveReference(std::uint64_t collectionId, std::uint64_t referenceId,
                         std::string *error = nullptr);
    bool MoveReference(std::uint64_t collectionId, std::uint64_t referenceId,
                       int direction, std::string *error = nullptr);
    bool RelinkReference(std::uint64_t collectionId, std::uint64_t referenceId,
                         const std::filesystem::path &newDemoFile,
                         const std::filesystem::path &newSourceRoot,
                         std::string *error = nullptr);
    // Rewrites all collection/reference paths beneath a moved source root without
    // discarding titles, notes, ratings, tick ranges, or source fingerprints.
    bool RelinkSourceRoot(const std::filesystem::path &oldRoot,
                          const std::filesystem::path &newRoot,
                          std::string *error = nullptr);

private:
    bool Persist(const std::vector<Collection> &collections, std::uint64_t nextId,
                 std::string *error) const;

    mutable std::mutex m_Mutex;
    std::filesystem::path m_Directory;
    std::vector<Collection> m_Collections;
    std::uint64_t m_NextId = 1;
    bool m_Initialized = false;
    mutable std::string m_Status;
};

} // namespace DemoCollections
} // namespace advancedfx
