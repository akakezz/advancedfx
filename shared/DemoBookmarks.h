#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace advancedfx
{
namespace DemoBookmarks
{
struct Bookmark
{
    int Tick = 0;
    std::string Label = "General";
    // Timestamp from the master _events.txt listing. This is the time the
    // bookmark was recorded, not the demo tick's wall-clock time.
    std::string RecordedAt;
    // Original JSON event-array index. NoIndex means this bookmark came only
    // from _events.txt or was added in the library.
    std::size_t JsonEventIndex = static_cast<std::size_t>(-1);
    // Original line in the folder-wide _events.txt file, used to update the
    // record in place and preserve chronology across different demos.
    std::size_t MasterLineIndex = static_cast<std::size_t>(-1);
    int OriginalTick = 0;
    std::string OriginalLabel;
};

struct FolderBookmark
{
    std::filesystem::path DemoFile;
    std::string Label;
    std::string RecordedAt;
    int Tick = 0;
    std::size_t MasterLineIndex = static_cast<std::size_t>(-1);
    std::size_t JsonEventIndex = static_cast<std::size_t>(-1);
};

struct Document
{
    std::filesystem::path DemoFile;
    std::filesystem::path JsonFile;
    std::filesystem::path MasterFile;
    std::vector<Bookmark> Bookmarks;
    std::string Warning;
    std::string Error;
    std::uint64_t JsonFingerprint = 0;
    std::uint64_t MasterFingerprint = 0;
    bool JsonExisted = false;
    bool MasterExisted = false;
    bool Loaded = false;
};

// Read TF2's per-demo JSON bookmark records, attaching their master-listing
// timestamps when available. If the JSON file is absent, _events.txt is used
// as a recovery/fallback source for this demo.
bool Load(const std::filesystem::path &demoFile, Document &document,
          std::string *error = nullptr);

// Read the folder-wide _events.txt and per-demo JSON files and return every
// bookmark in the folder, including JSON-only entries and demos that have not
// been indexed by DemoLibrary. Entries present in both files are returned once.
bool ListFolderBookmarks(const std::filesystem::path &demoFolder,
                         std::vector<FolderBookmark> &bookmarks,
                         std::string *error = nullptr);

// Persist the current bookmark list to both the per-demo JSON and the folder's
// _events.txt. Refuses to overwrite either file if it changed since Load().
// Non-bookmark JSON events and unrecognized master-listing lines are preserved.
bool Save(Document &document, std::string *error = nullptr);

} // namespace DemoBookmarks
} // namespace advancedfx
