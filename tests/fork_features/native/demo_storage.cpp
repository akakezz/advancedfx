#include "shared/DemoBookmarks.h"
#include "shared/DemoCollections.h"
#include "shared/DemoLibrary.h"
#include "shared/DemoLibraryCache.h"
#include "shared/DemoTimeline.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

// These storage tests do not exercise network parsing. Keep the two optional
// parser-backed entry points explicitly inert rather than pulling the external
// Source parser into this independent persistence test executable.
namespace advancedfx
{
namespace DemoTimeline
{
bool EnrichEntityState(const std::filesystem::path &, Index &, const std::atomic_bool &,
                       std::atomic<float> &, bool, NativeEventSink *)
{
    throw std::runtime_error("The test unexpectedly invoked network entity reconstruction.");
}
void EnrichNetworkEventContext(Index &)
{
    throw std::runtime_error("The storage test unexpectedly invoked network event enrichment.");
}
} // namespace DemoTimeline
} // namespace advancedfx

namespace
{
int g_Checks = 0;

void Check(bool condition, const char *message)
{
    ++g_Checks;
    if (!condition) throw std::runtime_error(message);
}

struct TemporaryDirectory
{
    std::filesystem::path Path;

    TemporaryDirectory()
    {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        Path = std::filesystem::temp_directory_path() /
            ("hlae-demo-storage-tests-" + std::to_string(stamp));
        std::filesystem::create_directories(Path);
    }

    ~TemporaryDirectory()
    {
        std::error_code ignored;
        std::filesystem::remove_all(Path, ignored);
    }
};

void WriteText(const std::filesystem::path &path, const std::string &text)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!stream || !(stream << text))
        throw std::runtime_error("Could not write test fixture: " + path.u8string());
}

void WaitForRefresh(advancedfx::DemoLibrary::Library &library)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (library.IsRefreshing() && std::chrono::steady_clock::now() < deadline)
    {
        library.Poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    library.Poll();
    Check(!library.IsRefreshing(), "The asynchronous Demo Library refresh completes before its deadline");
    Check(library.RefreshError().empty(), "The asynchronous Demo Library refresh reports no error");
}

std::string ReadText(const std::filesystem::path &path)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream) throw std::runtime_error("Could not read test fixture: " + path.u8string());
    return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
}

void TestBookmarks(const std::filesystem::path &root)
{
    using namespace advancedfx::DemoBookmarks;
    const auto folder = root / "bookmarks";
    const auto demo = folder / "match.dem";
    WriteText(demo, "demo fixture");
    const auto json = folder / "match.json";
    const auto master = folder / "_events.txt";

    WriteText(json,
        "{\n"
        "  \"metadata\": {\"owner\": \"test\", \"keep\": true},\n"
        "  \"events\": [\n"
        "    {\"name\": \"Bookmark\", \"value\": \"General\", \"tick\": 10},\n"
        "    {\"name\": \"player_death\", \"tick\": 11, \"userid\": 7, \"custom\": \"preserve-me\"}\n"
        "  ]\n"
        "}\n");
    WriteText(master,
        "[2026/12/10 12:00] Bookmark Opening duel (\"match\" at 10)\n"
        "[2026/12/10 12:01] Bookmark Other demo (\"another-demo\" at 12)\n"
        "unrecognized user line must remain\n");

    Document document;
    std::string error;
    Check(Load(demo, document, &error), "Existing TF2 bookmark files load");
    Check(document.Bookmarks.size() == 1, "The native bookmark list contains the expected bookmark");
    Check(document.Bookmarks[0].Tick == 10 && document.Bookmarks[0].Label == "Opening duel",
          "The folder-wide master file supplies the user-facing bookmark label");
    Check(document.Bookmarks[0].RecordedAt == "2026/12/10 12:00",
          "The bookmark retains its original recording timestamp");

    Bookmark added;
    added.Tick = 30;
    added.Label = "Late round";
    document.Bookmarks.push_back(added);
    Check(Save(document, &error), "A bookmark can be added to both native files");
    Check(document.Bookmarks.size() == 2, "Saving refreshes the in-memory bookmark document");

    const auto savedJson = ReadText(json);
    const auto savedMaster = ReadText(master);
    Check(savedJson.find("player_death") != std::string::npos &&
          savedJson.find("preserve-me") != std::string::npos,
          "Saving bookmarks preserves unrelated per-demo JSON events and properties");
    Check(savedJson.find("\"metadata\"") != std::string::npos,
          "Saving bookmarks preserves unrelated top-level JSON metadata");
    Check(savedMaster.find("another-demo") != std::string::npos &&
          savedMaster.find("unrecognized user line must remain") != std::string::npos,
          "Saving one demo preserves other demos and unrecognized master-listing lines");
    Check(savedMaster.find("Late round") != std::string::npos,
          "The new bookmark is appended to the master listing");

    Document reloaded;
    Check(Load(demo, reloaded, &error), "The saved native bookmark files can be reloaded");
    Check(reloaded.Bookmarks.size() == 2 &&
          reloaded.Bookmarks[0].Label == "Opening duel" &&
          reloaded.Bookmarks[1].Tick == 30 && reloaded.Bookmarks[1].Label == "Late round",
          "Bookmark labels and ticks survive a save/load round trip");

    Document conflicted;
    Check(Load(demo, conflicted, &error), "The conflict fixture loads before external modification");
    WriteText(master, ReadText(master) + "external TF2 edit\n");
    conflicted.Bookmarks[0].Label = "Must not overwrite external edit";
    Check(!Save(conflicted, &error), "Saving refuses to overwrite a bookmark file changed externally");
    Check(error.find("changed outside HLAE") != std::string::npos,
          "The external-edit conflict reports why saving was refused");
    Check(ReadText(master).find("external TF2 edit") != std::string::npos,
          "Conflict detection leaves the external bookmark edit untouched");

    // Missing per-demo JSON must be recoverable from the folder-wide listing.
    const auto recoveredDemo = folder / "recovered.dem";
    WriteText(recoveredDemo, "another demo fixture");
    WriteText(master, ReadText(master) +
        "[2026/12/10 12:02] Bookmark Recovered mark (\"recovered\" at 44)\n");
    Document recovered;
    Check(Load(recoveredDemo, recovered, &error), "A missing per-demo JSON file can use the master-list recovery path");
    Check(recovered.Bookmarks.size() == 1 && recovered.Bookmarks[0].Tick == 44 &&
          recovered.Bookmarks[0].Label == "Recovered mark",
          "Master-list recovery reconstructs the missing demo bookmark");
    Check(Save(recovered, &error), "Saving recovered bookmarks creates the missing per-demo JSON file");
    Check(std::filesystem::exists(folder / "recovered.json"),
          "The recovery save materializes a per-demo JSON bookmark file");

    WriteText(folder / "json-only.json",
        "{\n"
        "  \"events\": [\n"
        "    {\"name\": \"Bookmark\", \"value\": \"Orphaned mark\", \"tick\": 99}\n"
        "  ]\n"
        "}\n");

    std::vector<FolderBookmark> folderBookmarks;
    Check(ListFolderBookmarks(folder, folderBookmarks, &error),
          "The normal folder bookmark browser reads the master file without scanning per-demo JSON");
    Check(folderBookmarks.size() == 4,
          "The normal bookmark listing contains all four master-file records and excludes per-demo JSON-only rows");
    Check(folderBookmarks[0].DemoFile == demo && folderBookmarks[0].Tick == 10 &&
          folderBookmarks[0].RecordedAt == "2026/12/10 12:00" &&
          folderBookmarks[0].MasterLineIndex == 0,
          "The master-file listing preserves its original row and line order");
    Check(std::any_of(folderBookmarks.begin(), folderBookmarks.end(),
              [&](const FolderBookmark &item) { return item.DemoFile.filename() == "another-demo.dem"; }),
          "The listing preserves master records for demos that are not currently indexed");
    Check(std::none_of(folderBookmarks.begin(), folderBookmarks.end(),
              [&](const FolderBookmark &item) { return item.DemoFile.filename() == "json-only.dem"; }),
          "JSON-only bookmarks are excluded from the normal browser listing");

    std::vector<FolderBookmark> jsonOnlyBookmarks;
    Check(ListFolderJsonOnlyBookmarks(folder, jsonOnlyBookmarks, &error),
          "The explicit recovery operation can scan per-demo JSON files");
    Check(jsonOnlyBookmarks.size() == 1 &&
          jsonOnlyBookmarks[0].DemoFile.filename() == "json-only.dem" &&
          jsonOnlyBookmarks[0].Label == "Orphaned mark" &&
          jsonOnlyBookmarks[0].Tick == 99 &&
          jsonOnlyBookmarks[0].RecordedAt.empty(),
          "The recovery operation returns only genuine JSON-only bookmarks");

    // TF2 bookmark JSON can also omit the optional ds_mark description.
    // In that case recovery should retain TF2's normal "General" fallback.
    const auto defaultValueFolder = root / "bookmark-json-default-value";
    WriteText(defaultValueFolder / "default.json",
        "{\n"
        "  \"events\": [\n"
        "    {\"name\": \"Bookmark\", \"tick\": 7}\n"
        "  ]\n"
        "}\n");
    std::vector<FolderBookmark> defaultValueBookmarks;
    Check(ListFolderJsonOnlyBookmarks(defaultValueFolder, defaultValueBookmarks, &error) &&
          defaultValueBookmarks.size() == 1 &&
          defaultValueBookmarks[0].Label == "General" &&
          defaultValueBookmarks[0].Tick == 7,
          "JSON-only bookmarks without a value use TF2's default General description");

    // Windows demo filenames are case-insensitive for ordinary ASCII names,
    // while master and per-demo JSON filenames can retain different casing. Duplicate ticks must
    // still reconcile one-to-one in their original master-list order.
    const auto caseFolder = root / "bookmark-case-match";
    WriteText(caseFolder / "CaseDemo.dem", "case-sensitive demo fixture");
    WriteText(caseFolder / "CaseDemo.json",
        "{\n"
        "  \"events\": [\n"
        "    {\"name\": \"Bookmark\", \"value\": \"General\", \"tick\": 55},\n"
        "    {\"name\": \"Bookmark\", \"value\": \"General\", \"tick\": 55}\n"
        "  ]\n"
        "}\n");
    WriteText(caseFolder / "_events.txt",
        "[2026/12/10 12:03] Bookmark First case mark (\"casedemo\" at 55)\n"
        "[2026/12/10 12:04] Bookmark Second case mark (\"casedemo\" at 55)\n");
    std::vector<FolderBookmark> caseBookmarks;
    Check(ListFolderBookmarks(caseFolder, caseBookmarks, &error),
          "Mixed-case master and per-demo names can be reconciled");
    Check(caseBookmarks.size() == 2 &&
          caseBookmarks[0].RecordedAt == "2026/12/10 12:03" &&
          caseBookmarks[1].RecordedAt == "2026/12/10 12:04",
          "Mixed-case bookmark reconciliation retains both master timestamps without JSON-only duplicates");
    Check(caseBookmarks[0].MasterLineIndex == 0 && caseBookmarks[1].MasterLineIndex == 1,
          "Duplicate-tick bookmarks retain the exact order of the master file");
    Check(caseBookmarks[0].DemoFile.filename() == "casedemo.dem" &&
          caseBookmarks[1].DemoFile.filename() == "casedemo.dem",
          "The normal browser derives demo paths directly from the master-file stem");
    std::vector<FolderBookmark> caseJsonOnly;
    Check(ListFolderJsonOnlyBookmarks(caseFolder, caseJsonOnly, &error) && caseJsonOnly.empty(),
          "Explicit recovery does not misclassify JSON events whose ticks are already in the master file");

    // Direct editor loads may use the demo/JSON filename casing while _events.txt
    // uses another casing. Saving must still update the correct records.
    Document differentlyCasedDocument;
    Check(Load(caseFolder / "CaseDemo.dem", differentlyCasedDocument, &error),
          "A direct editor load reconciles master records with different demo-name casing");
    differentlyCasedDocument.Bookmarks[0].Label = "First case mark updated";
    Check(Save(differentlyCasedDocument, &error),
          "Saving bookmarks tolerates case differences between the demo filename and master records");
    const auto caseMasterAfterSave = ReadText(caseFolder / "_events.txt");
    Check(caseMasterAfterSave.find("First case mark updated") != std::string::npos &&
          caseMasterAfterSave.find("Second case mark") != std::string::npos,
          "Case-insensitive saving updates the selected record and preserves other bookmarks");

    // Some TF2C workflows update the folder-wide master record while leaving
    // the original per-demo JSON tick and value untouched.
    const auto staleFolder = root / "bookmark-stale-json";
    const auto staleDemo = staleFolder / "updated-demo.dem";
    WriteText(staleDemo, "stale bookmark reconciliation fixture");
    WriteText(staleFolder / "updated-demo.json",
        "{\n"
        "  \"events\": [\n"
        "    {\"name\": \"Bookmark\", \"value\": \"original description\", \"tick\": 7337}\n"
        "  ]\n"
        "}\n");
    WriteText(staleFolder / "orphan-demo.json",
        "{\n"
        "  \"events\": [\n"
        "    {\"name\": \"Bookmark\", \"value\": \"JSON-only note\", \"tick\": 8000}\n"
        "  ]\n"
        "}\n");
    WriteText(staleFolder / "_events.txt",
        "[2026/09/14 01:40] Bookmark dropped_their_uber (\"updated-demo\" at 6337)\n");

    Document staleDocument;
    Check(Load(staleDemo, staleDocument, &error),
          "A stale per-demo JSON bookmark can be reconciled with its updated master record");
    Check(staleDocument.Bookmarks.size() == 1 &&
          staleDocument.Bookmarks[0].Tick == 6337 &&
          staleDocument.Bookmarks[0].Label == "dropped_their_uber" &&
          staleDocument.Bookmarks[0].RecordedAt == "2026/09/14 01:40" &&
          staleDocument.Bookmarks[0].JsonEventIndex == 0,
          "The master record supplies the current tick, label and date without duplicating the stale JSON event");

    std::vector<FolderBookmark> staleFolderBookmarks;
    Check(ListFolderBookmarks(staleFolder, staleFolderBookmarks, &error),
          "The folder bookmark browser can reconcile stale JSON metadata");
    Check(staleFolderBookmarks.size() == 1 &&
          staleFolderBookmarks[0].Tick == 6337 &&
          staleFolderBookmarks[0].Label == "dropped_their_uber" &&
          staleFolderBookmarks[0].RecordedAt == "2026/09/14 01:40" &&
          staleFolderBookmarks[0].MasterLineIndex == 0 &&
          staleFolderBookmarks[0].JsonEventIndex == static_cast<std::size_t>(-1),
          "The normal browser lists the updated master record without reading stale JSON metadata");

    std::vector<FolderBookmark> staleJsonOnly;
    Check(ListFolderJsonOnlyBookmarks(staleFolder, staleJsonOnly, &error),
          "The explicit recovery operation can inspect the stale-record fixture");
    Check(staleJsonOnly.size() == 1 &&
          staleJsonOnly[0].DemoFile.filename() == "orphan-demo.dem" &&
          staleJsonOnly[0].Tick == 8000 &&
          staleJsonOnly[0].Label == "JSON-only note",
          "Recovery excludes the stale JSON bookmark paired to a master record and returns only the orphan");
}

advancedfx::DemoCollections::Reference MakeMoment(
    const std::filesystem::path &demo, const std::filesystem::path &sourceRoot,
    int start, int end, const std::string &title)
{
    advancedfx::DemoCollections::Reference reference;
    reference.Kind = advancedfx::DemoCollections::ReferenceKind::Moment;
    reference.StartTick = start;
    reference.EndTick = end;
    reference.Title = title;
    reference.Note = "Curated note";
    reference.Map = "cp_test";
    reference.TotalTicks = 1200;
    reference.TickInterval = 1.0 / 66.0;
    std::string error;
    Check(advancedfx::DemoCollections::CaptureFileIdentity(reference, demo, sourceRoot, &error),
          "A collection moment captures source-file identity");
    return reference;
}

void TestCollections(const std::filesystem::path &root)
{
    using namespace advancedfx::DemoCollections;
    const auto sourceRoot = root / "demos";
    const auto demoA = sourceRoot / "match-a.dem";
    const auto demoB = sourceRoot / "match-b.dem";
    WriteText(demoA, "demo A original");
    WriteText(demoB, "demo B replacement");

    const auto storeDirectory = root / "curation";
    std::string status, error;
    std::uint64_t favorites = 0, highlights = 0;
    std::uint64_t firstReference = 0, secondReference = 0, crossCollectionReference = 0;
    {
        Store store;
        Check(store.Initialize(storeDirectory, &status), "The collection store initializes");
        Check(store.IsInitialized(), "The initialized state is exposed");

        Check(store.CreateCollection("Favorites", "Useful demos", sourceRoot, &favorites, &error),
              "A collection can be created with its source scope");
        Check(store.CreateCollection("Highlights", "Best moments", sourceRoot, &highlights, &error),
              "A second collection can be created");
        Check(favorites != 0 && highlights != 0 && favorites != highlights,
              "Collections receive distinct stable identifiers");

        auto first = MakeMoment(demoA, sourceRoot, 100, 120, "First fight");
        Check(store.AddReference(favorites, first, &firstReference, nullptr, &error),
              "A moment can be added to a collection");
        Check(firstReference != 0, "A stored moment receives a stable reference identifier");

        bool alreadyPresent = false;
        std::uint64_t duplicateId = 0;
        Check(store.AddReference(favorites, first, &duplicateId, &alreadyPresent, &error),
              "Adding an equivalent moment is treated as a successful no-op");
        Check(alreadyPresent && duplicateId == firstReference,
              "An equivalent moment reuses its existing reference rather than creating a duplicate");

        auto second = MakeMoment(demoA, sourceRoot, 200, 230, "Second fight");
        Check(store.AddReference(favorites, second, &secondReference, nullptr, &error),
              "A collection can contain multiple moments from one demo");
        Check(secondReference != firstReference, "Different moments receive different identifiers");

        Check(store.AddReference(highlights, first, &crossCollectionReference, nullptr, &error),
              "The same moment can belong to more than one collection");
        Check(crossCollectionReference != firstReference,
              "Each collection owns its own stable reference record");

        auto edited = store.Collections();
        auto found = std::find_if(edited.begin(), edited.end(),
            [favorites](const Collection &item) { return item.Id == favorites; });
        Check(found != edited.end() && found->References.size() == 2,
              "The collection exposes both stored moments");
        auto firstRecord = *std::find_if(found->References.begin(), found->References.end(),
            [firstReference](const Reference &item) { return item.Id == firstReference; });
        firstRecord.Rating = 5;
        firstRecord.Note = "Keep this shot";
        Check(store.UpdateReference(favorites, firstRecord, &error),
              "A collection reference can be edited");
        Check(store.MoveReference(favorites, firstReference, 1, &error),
              "A reference can be reordered within its collection");
        auto reordered = store.Collections();
        auto reorderedFavorites = std::find_if(reordered.begin(), reordered.end(),
            [favorites](const Collection &item) { return item.Id == favorites; });
        Check(reorderedFavorites != reordered.end() &&
              reorderedFavorites->References.front().Id == secondReference &&
              reorderedFavorites->References.back().Id == firstReference,
              "Reference ordering survives the move operation");

        auto firstAfterEdit = reorderedFavorites->References.back();
        Check(firstAfterEdit.Rating == 5 && firstAfterEdit.Note == "Keep this shot",
              "Reference edits retain the rating and curation note");

        // Source edits are detected without reading or modifying demo contents.
        WriteText(demoA, "demo A replaced with different content");
        Check(InspectFile(firstAfterEdit).Exists && InspectFile(firstAfterEdit).Changed,
              "The store reports an existing source demo whose fingerprint changed");

        Check(store.RelinkReference(favorites, firstReference, demoB, sourceRoot, &error),
              "A reference can be relinked to another demo file");
        auto relinkedCollections = store.Collections();
        auto relinkedFavorite = std::find_if(relinkedCollections.begin(), relinkedCollections.end(),
            [favorites](const Collection &item) { return item.Id == favorites; });
        auto relinked = std::find_if(relinkedFavorite->References.begin(), relinkedFavorite->References.end(),
            [firstReference](const Reference &item) { return item.Id == firstReference; });
        Check(relinked != relinkedFavorite->References.end() && relinked->DemoFile == std::filesystem::weakly_canonical(demoB),
              "Relinking updates the stored absolute source path");
        Check(relinked->Title == "First fight" && relinked->Note == "Keep this shot" &&
              relinked->StartTick == 100 && relinked->EndTick == 120 && relinked->Rating == 5,
              "Relinking preserves user-authored title, note, tick range, and rating");
        Check(relinked->Map.empty() && relinked->TotalTicks == 0 && relinked->TickInterval == 0.0,
              "Relinking clears source-specific map and duration metadata");
        Check(!InspectFile(*relinked).Changed,
              "The relinked reference records the replacement source fingerprint");
        std::filesystem::remove(demoB);
        const auto missingSource = InspectFile(*relinked);
        Check(!missingSource.Exists && missingSource.Message == "Missing source demo",
              "A deleted source demo is reported as missing without discarding its curated reference");

        Check(store.UpdateCollection(favorites, "Favorites", "Updated description", "Local tests", &error),
              "Collection metadata and display source label can be updated");
    }

    {
        Store reopened;
        Check(reopened.Initialize(storeDirectory, &status), "The collection store reopens after a process-like restart");
        const auto collections = reopened.Collections();
        Check(collections.size() == 2, "Both collections survive persistence and reload");
        auto favoritesCollection = std::find_if(collections.begin(), collections.end(),
            [favorites](const Collection &item) { return item.Id == favorites; });
        Check(favoritesCollection != collections.end() && favoritesCollection->Name == "Favorites" &&
              favoritesCollection->SourceLabel == "Local tests" && favoritesCollection->References.size() == 2,
              "Collection metadata and ordered references survive reload");
        auto highlightsCollection = std::find_if(collections.begin(), collections.end(),
            [highlights](const Collection &item) { return item.Id == highlights; });
        Check(highlightsCollection != collections.end() && highlightsCollection->References.size() == 1,
              "Cross-collection membership survives reload");

        Check(reopened.RemoveReference(highlights, crossCollectionReference, &error),
              "A reference can be removed without deleting its peer in another collection");
        Check(reopened.DeleteCollection(highlights, &error),
              "A collection can be deleted");
        Check(reopened.Collections().size() == 1,
              "Deleting one collection leaves the other collection intact");
    }

    // Simulate a crash after the previous store was backed up but before the
    // replacement file was installed. Initialize must recover the backup.
    const auto storeFile = storeDirectory / "collections.dat";
    const auto backupFile = storeDirectory / "collections.dat.bak";
    std::filesystem::copy_file(storeFile, backupFile);
    std::filesystem::remove(storeFile);
    Store recovered;
    Check(recovered.Initialize(storeDirectory, &status),
          "An interrupted collection save can recover its backup");
    Check(recovered.Collections().size() == 1 && std::filesystem::exists(storeFile) &&
          !std::filesystem::exists(backupFile),
          "Backup recovery restores the previous valid collection store");

    const auto corruptDirectory = root / "corrupt-curation";
    WriteText(corruptDirectory / "collections.dat", "not a valid collection store");
    Store corrupt;
    Check(!corrupt.Initialize(corruptDirectory, &status) && !corrupt.IsInitialized(),
          "A corrupt collection store fails closed instead of presenting empty data");
}



void TestCollectionSourceRootRelink(const std::filesystem::path &root)
{
    using namespace advancedfx::DemoCollections;
    const auto oldRoot = root / "curation-source-old";
    const auto newRoot = root / "curation-source-new";
    const auto oldDemo = oldRoot / "match.dem";
    const auto newDemo = newRoot / "match.dem";
    WriteText(oldDemo, "stable demo source bytes");

    const auto storeDirectory = root / "curation-relink";
    Store store;
    std::string status, error;
    std::uint64_t collectionId = 0, referenceId = 0;
    Check(store.Initialize(storeDirectory, &status), "The root-relink collection store initializes");
    Check(store.CreateCollection("Moved demos", "Keep curated moments", oldRoot, &collectionId, &error),
          "A collection can be created for a source root that will later move");

    auto reference = MakeMoment(oldDemo, oldRoot, 150, 210, "Opening duel");
    reference.Rating = 5;
    reference.Note = "Keep this authored note";
    Check(store.AddReference(collectionId, reference, &referenceId, nullptr, &error),
          "A curated moment can be stored before its source root moves");

    const auto size = reference.SourceSize;
    const auto modified = reference.SourceModified;
    std::filesystem::rename(oldRoot, newRoot);
    Check(store.RelinkSourceRoot(oldRoot, newRoot, &error),
          ("The collection store relinks a moved source root: " + error).c_str());

    const auto collections = store.Collections();
    Check(collections.size() == 1 && collections.front().SourceRoot == std::filesystem::weakly_canonical(newRoot),
          "Collection source-folder identity follows the moved directory");
    Check(collections.front().References.size() == 1,
          "The moved collection retains its existing reference");
    const auto &moved = collections.front().References.front();
    Check(moved.Id == referenceId && moved.DemoFile == std::filesystem::weakly_canonical(newDemo) &&
          moved.SourceRoot == std::filesystem::weakly_canonical(newRoot),
          "Reference IDs and absolute demo/source paths are updated to the moved directory");
    Check(moved.Title == "Opening duel" && moved.Note == "Keep this authored note" &&
          moved.Rating == 5 && moved.StartTick == 150 && moved.EndTick == 210,
          "Relinking preserves the title, note, rating, and curated tick range");
    Check(moved.SourceSize == size && moved.SourceModified == modified &&
          moved.Map == "cp_test" && moved.TotalTicks == 1200 && moved.TickInterval > 0.0,
          "Relinking preserves source fingerprints and source-specific metadata for the unchanged file");
    Check(InspectFile(moved).Exists && !InspectFile(moved).Changed,
          "A moved but unchanged demo remains a valid, unchanged collection reference");

    Store reopened;
    Check(reopened.Initialize(storeDirectory, &status),
          "The collection store reopens after its source folder has been relinked");
    const auto persisted = reopened.Collections();
    Check(persisted.size() == 1 && persisted.front().SourceRoot == std::filesystem::weakly_canonical(newRoot) &&
          persisted.front().References.size() == 1 &&
          persisted.front().References.front().DemoFile == std::filesystem::weakly_canonical(newDemo) &&
          persisted.front().References.front().Note == moved.Note,
          "The relinked collection paths and authored note survive persistence and reload");

    // A changed file remains associated with the existing curated moment, but its
    // old fingerprint must continue to warn the user rather than being refreshed silently.
    WriteText(newDemo, "changed source bytes which are deliberately longer");
    Check(InspectFile(persisted.front().References.front()).Exists &&
          InspectFile(persisted.front().References.front()).Changed,
          "A changed source file remains visibly changed after the folder relink");
}

void TestLibraryFolderRelink(const std::filesystem::path &root)
{
    using namespace advancedfx;
    const auto oldRoot = root / "library-source-old";
    const auto oldNestedRoot = oldRoot / "tf2c";
    const auto oldDemo = oldRoot / "parent.dem";
    const auto oldNestedDemo = oldNestedRoot / "nested.dem";
    const auto oldChangedDemo = oldRoot / "changed.dem";
    const auto oldMissingDemo = oldRoot / "missing.dem";
    WriteText(oldDemo, "stable parent demo bytes");
    WriteText(oldNestedDemo, "stable nested demo bytes");
    WriteText(oldChangedDemo, "old content");
    WriteText(oldMissingDemo, "demo to remove after moving");
    const auto cacheDirectory = root / "library-relink-cache";
    const auto newRoot = root / "library-source-new";
    const auto newNestedRoot = newRoot / "tf2c";
    const auto newDemo = newRoot / "parent.dem";
    const auto newNestedDemo = newNestedRoot / "nested.dem";
    const auto newChangedDemo = newRoot / "changed.dem";
    const auto newMissingDemo = newRoot / "missing.dem";

    DemoTimeline::IndexOptions options;
    options.EnableNetworkReconstruction = false;
    options.IncludeFrequentEvents = true;

    auto makeIndex = [&](const std::filesystem::path &file, const std::string &summary) {
        DemoTimeline::Index index;
        index.File = file;
        index.Map = "cp_relink_test";
        index.Recorder = "storage test";
        index.TotalTicks = 900;
        index.Interval = 1.0 / 66.0;
        index.OptionsFingerprint = options.Fingerprint();
        DemoTimeline::Event event;
        event.Tick = 120;
        event.Kind = DemoTimeline::Category::Combat;
        event.Name = "player_death";
        event.Summary = summary;
        event.Fields.emplace("attacker_name", "Scout");
        event.EnrichedFields.push_back({"attacker_name", "Scout", DemoTimeline::FieldLayer::Context});
        index.Events.push_back(event);
        return index;
    };

    DemoLibrary::Library library;
    library.Initialize(cacheDirectory);
    library.SetIndexOptions(options);
    WaitForRefresh(library);
    std::string error;
    Check(library.AddFolder(oldRoot, &error), "The source root for the folder-relink test can be registered");
    WaitForRefresh(library);
    Check(library.AddFolder(oldNestedRoot, &error), "A nested source root can be registered independently");
    WaitForRefresh(library);

    library.SetEntryIndexEnabled(oldDemo, false);
    std::array<std::uint32_t, DemoTimeline::CategoryCount> parentCategoryCounts{};
    Check(library.SaveCached(makeIndex(oldDemo, "Parent root event"), &error, &parentCategoryCounts) &&
          parentCategoryCounts[static_cast<std::size_t>(DemoTimeline::Category::Combat)] == 1,
          "The cache writer returns correct category totals from its block-directory pass");
    Check(library.SaveCached(makeIndex(oldNestedDemo, "Nested TF2C event"), &error),
          "The nested demo cache can be created before moving its folder");
    Check(library.SaveCached(makeIndex(oldChangedDemo, "Changed source event"), &error),
          "A cache can be created for the demo that will change during the move");
    Check(library.SaveCached(makeIndex(oldMissingDemo, "Missing source event"), &error),
          "A cache can be created for the demo that will be missing after the move");
    library.Refresh();

    DemoLibrary::Entry before;
    Check(library.FindEntry(oldDemo, before) && before.State == DemoLibrary::EntryState::Indexed &&
          !before.IndexEnabled &&
          before.CategoryCounts[static_cast<std::size_t>(DemoTimeline::Category::Combat)] == 1,
          "The parent demo's header category totals survive refresh with its indexing exclusion");

    const auto oldDemoCache = DemoLibrary::CacheStorage::CacheFile(cacheDirectory, oldDemo);
    const auto oldNestedCache = DemoLibrary::CacheStorage::CacheFile(cacheDirectory, oldNestedDemo);
    const auto oldChangedCache = DemoLibrary::CacheStorage::CacheFile(cacheDirectory, oldChangedDemo);
    std::filesystem::rename(oldRoot, newRoot);
    WriteText(newChangedDemo, "the replacement has different content and size");
    std::filesystem::remove(newMissingDemo);

    Check(library.RelinkFolder(oldRoot, newRoot, &error),
          ("The library relinks a moved folder: " + error).c_str());
    WaitForRefresh(library);

    const auto roots = library.Roots();
    Check(std::find(roots.begin(), roots.end(), std::filesystem::weakly_canonical(newRoot)) != roots.end() &&
          std::find(roots.begin(), roots.end(), std::filesystem::weakly_canonical(newNestedRoot)) != roots.end() &&
          std::find(roots.begin(), roots.end(), std::filesystem::weakly_canonical(oldRoot)) == roots.end(),
          "The parent and nested configured roots are relocated together");

    DemoLibrary::Entry movedParent, movedNested, changed, missing;
    Check(library.FindEntry(newDemo, movedParent) &&
          movedParent.SourceRoot == std::filesystem::weakly_canonical(newRoot),
          "The parent demo's catalogue path and source-root identity follow the new folder");
    Check(movedParent.State == DemoLibrary::EntryState::Indexed && !movedParent.IndexEnabled,
          "An unchanged demo keeps its indexed cache and per-demo indexing exclusion after the move");
    Check(library.FindEntry(newNestedDemo, movedNested) &&
          movedNested.SourceRoot == std::filesystem::weakly_canonical(newNestedRoot) &&
          movedNested.State == DemoLibrary::EntryState::Indexed,
          "Nested TF2C demos retain their deepest source-root identity and reusable index");
    Check(library.FindEntry(newChangedDemo, changed) &&
          changed.State != DemoLibrary::EntryState::Indexed,
          "A demo whose source fingerprint changed is not silently assigned its previous cache");
    Check(library.FindEntry(newMissingDemo, missing) &&
          missing.State == DemoLibrary::EntryState::Missing,
          "A demo absent from the moved directory remains visible as a missing entry");
    Check(missing.EventCount == 0 && missing.Map.empty() && missing.Size == 0 &&
          missing.Modified == 0 && missing.CacheBytes == 0 &&
          std::all_of(missing.CategoryCounts.begin(), missing.CategoryCounts.end(),
              [](std::uint32_t count) { return count == 0; }),
          "A missing moved demo does not retain stale indexed metadata");

    DemoTimeline::Index loaded;
    Check(library.LoadCached(newDemo, loaded) && loaded.Events.size() == 1 &&
          loaded.Events.front().Summary == "Parent root event" &&
          loaded.File == std::filesystem::weakly_canonical(newDemo),
          "A successfully rekeyed cache loads with its original event payload and the new source path");
    Check(library.LoadCached(newNestedDemo, loaded) && loaded.Events.size() == 1 &&
          loaded.Events.front().Summary == "Nested TF2C event",
          "A nested-root cache remains searchable after the parent folder move");

    Check(std::filesystem::exists(oldDemoCache) && std::filesystem::exists(oldNestedCache) &&
          std::filesystem::exists(oldChangedCache),
          "Original cache files are retained as recoverable history instead of being deleted during relinking");
    Check(std::filesystem::exists(DemoLibrary::CacheStorage::CacheFile(cacheDirectory, newDemo)) &&
          std::filesystem::exists(DemoLibrary::CacheStorage::CacheFile(cacheDirectory, newNestedDemo)),
          "Verified caches are also present under their new path-derived cache keys");

    DemoLibrary::Library reopened;
    reopened.Initialize(cacheDirectory);
    reopened.Refresh();
    const auto reopenedRoots = reopened.Roots();
    Check(std::find(reopenedRoots.begin(), reopenedRoots.end(), std::filesystem::weakly_canonical(newRoot)) != reopenedRoots.end() &&
          std::find(reopenedRoots.begin(), reopenedRoots.end(), std::filesystem::weakly_canonical(newNestedRoot)) != reopenedRoots.end(),
          "Relinked parent/nested source roots survive a library restart");
    DemoLibrary::Entry reopenedParent;
    Check(reopened.FindEntry(newDemo, reopenedParent) && !reopenedParent.IndexEnabled &&
          reopenedParent.State == DemoLibrary::EntryState::Indexed,
          "The new per-demo path and indexing exclusion survive restart and catalogue refresh");
}

void TestDemoLibraryCache(const std::filesystem::path &root)
{
    using namespace advancedfx;
    const auto pathKeyDirectory = root / "path-key-probe";
    const auto pathKeyFile = pathKeyDirectory / "probe.dem";
    WriteText(pathKeyFile, "path-key fixture");
    const auto nonCanonicalPath = pathKeyDirectory / "." / ".." / "path-key-probe" / "probe.dem";
    const auto canonicalPath = DemoLibrary::CacheStorage::Canonical(nonCanonicalPath);
    Check(DemoLibrary::CacheStorage::PathKey(nonCanonicalPath) ==
              DemoLibrary::CacheStorage::PathKeyFromCanonical(canonicalPath),
          "A path normalized once produces the same lookup key as the canonicalizing path-key helper");
    Check(DemoLibrary::CacheStorage::CacheVersion == 30u,
          "The Demo Library .didx cache format keeps compact search rows in memory and persists only event blocks");
    const auto sourceDirectory = root / "library-source";
    const auto nestedSourceDirectory = sourceDirectory / "tf2c";
    const auto demo = sourceDirectory / "cache-source.dem";
    const auto nestedDemo = nestedSourceDirectory / "nested-cache-source.dem";
    WriteText(demo, "synthetic demo source for cache identity");
    WriteText(nestedDemo, "synthetic TF2C demo source for root identity");
    const auto cacheDirectory = root / "demo-cache";

    DemoTimeline::IndexOptions options;
    options.EnableNetworkReconstruction = true;
    options.IncludeFrequentEvents = true;
    options.Categories[static_cast<std::size_t>(DemoTimeline::Category::StatusEffects)] = false;

    DemoTimeline::Index original;
    original.File = demo;
    original.Map = "cp_test";
    original.Recorder = "test-recorder";
    original.TotalTicks = 1200;
    original.Interval = 1.0 / 66.0;
    original.OptionsFingerprint = options.Fingerprint();
    original.EntityStateParsed = true;
    original.EntityServerClassCount = 1;
    original.EntityChangeCount = 1;
    original.EntityPlayerCount = 1;
    original.ReadProcessingMilliseconds = 12;
    original.NativeParseMilliseconds = 8;

    DemoTimeline::Event event;
    event.Tick = 100;
    event.Kind = DemoTimeline::Category::Deaths;
    event.Name = "player_death";
    event.Summary = "Scout eliminated Soldier";
    event.RecorderDeath = true;
    event.Fields["attacker"] = "2";
    event.Fields["victim"] = "1";
    event.EnrichedFields.push_back({"attacker_name", "Scout", DemoTimeline::FieldLayer::Context});
    event.EnrichedFields.push_back({"death_type", "rocket", DemoTimeline::FieldLayer::Derived});
    original.Events.push_back(event);

    DemoTimeline::EventTypeInfo eventType;
    eventType.Name = "player_death";
    eventType.Kind = DemoTimeline::Category::Deaths;
    eventType.Count = 1;
    eventType.SeenCount = 1;
    eventType.DescriptorDemoCount = 1;
    original.EventTypes.push_back(eventType);

    DemoTimeline::PlayerStateSnapshot player;
    player.UserId = 1;
    player.Tick = 100;
    player.Class = 3;
    player.Team = 2;
    player.Alive = 0;
    player.Airborne = 1;
    original.PlayerStates.push_back(player);
    original.PlayerNames = {"Scout", "Soldier"};
    original.WeaponValues = {"Rocket Launcher"};
    original.ConditionValues = {"Afterburn"};

    {
        DemoLibrary::Library library;
        library.Initialize(cacheDirectory);
        library.SetIndexOptions(options);
        WaitForRefresh(library);
        std::string error;
        Check(library.AddFolder(sourceDirectory, &error),
              "A demo source folder can be added to the persistent library manifest");
        WaitForRefresh(library);
        Check(library.AddFolder(nestedSourceDirectory, &error),
              "A nested game folder can be registered as an independent source root");
        WaitForRefresh(library);
        Check(library.StartRefresh(),
              "A catalogue refresh can be started without blocking the caller");
        WaitForRefresh(library);
        Check(library.StartRefresh(),
              "A second catalogue refresh can be started after the first completes");
        library.Cancel();
        WaitForRefresh(library);
        auto afterCancellation = library.Entries();
        Check(std::any_of(afterCancellation.begin(), afterCancellation.end(),
            [&](const DemoLibrary::Entry &entry) { return entry.File == std::filesystem::weakly_canonical(demo); }),
            "Cancelling a catalogue refresh preserves the last published catalogue");
        auto discovered = library.Entries();
        auto discoveredDemo = std::find_if(discovered.begin(), discovered.end(),
            [&](const DemoLibrary::Entry &entry) { return entry.File == std::filesystem::weakly_canonical(demo); });
        Check(discoveredDemo != discovered.end() && discoveredDemo->SourceRoot == std::filesystem::weakly_canonical(sourceDirectory),
              "Folder refresh retains the parent source-root identity for its own demos");
        auto discoveredNested = std::find_if(discovered.begin(), discovered.end(),
            [&](const DemoLibrary::Entry &entry) { return entry.File == std::filesystem::weakly_canonical(nestedDemo); });
        Check(discoveredNested != discovered.end() &&
              discoveredNested->SourceRoot == std::filesystem::weakly_canonical(nestedSourceDirectory),
              "Overlapping roots assign nested TF2C demos to the deepest configured source root");
        Check(std::count_if(discovered.begin(), discovered.end(),
              [&](const DemoLibrary::Entry &entry) { return entry.File == std::filesystem::weakly_canonical(nestedDemo); }) == 1,
              "Overlapping source roots do not duplicate a demo in the library listing");
        const auto beforeFolderDisable = library.CatalogGeneration();
        library.SetFolderIndexEnabled(sourceDirectory, false);
        Check(library.CatalogGeneration() > beforeFolderDisable,
              "Changing a folder's indexing selection invalidates cached catalogue snapshots");
        const auto beforeFolderEnable = library.CatalogGeneration();
        library.SetFolderIndexEnabled(sourceDirectory, true);
        Check(library.CatalogGeneration() > beforeFolderEnable,
              "Re-enabling a folder's indexing selection invalidates cached catalogue snapshots");
        // Apply an explicit per-demo exclusion after the folder-wide enable-all
        // operation. The individual choice must remain disabled across refresh
        // and restart, while the other demos in the folder stay enabled.
        const auto beforeEntrySelection = library.CatalogGeneration();
        library.SetEntryIndexEnabled(demo, false);
        Check(library.CatalogGeneration() > beforeEntrySelection,
              "Changing one demo's indexing selection invalidates cached catalogue snapshots");
        advancedfx::DemoLibrary::Entry selectedEntry;
        Check(library.FindEntry(demo, selectedEntry) && !selectedEntry.IndexEnabled,
              "The single-entry lookup observes updated indexing selection without copying the full catalogue");
        const bool saved = library.SaveCached(original, &error);
        Check(saved, ("A valid synthetic timeline index can be written to the persistent cache: " + error).c_str());
        DemoTimeline::Index loaded;
        Check(library.LoadCached(demo, loaded), "The persistent cache can be loaded for an unchanged source demo");
        DemoTimeline::Index withoutPlayerStates;
        Check(library.LoadCached(demo, withoutPlayerStates, false) && withoutPlayerStates.PlayerStates.empty() &&
              withoutPlayerStates.PlayerNames == original.PlayerNames,
              "A lightweight cache load skips player-state records while preserving later catalogue data");
        Check(library.LoadCached(demo, loaded) && loaded.PlayerStates.size() == original.PlayerStates.size(),
              "A subsequent full cache load still validates and restores player-state records");

        auto nestedIndex = original;
        nestedIndex.File = nestedDemo;
        nestedIndex.Events[0].Summary = "TF2C nested moment";
        Check(library.SaveCached(nestedIndex, &error),
              "A second source root can retain its own event index");
        library.Refresh();

        DemoLibrary::SearchFilters parentSearch;
        parentSearch.Text = "Scout eliminated Soldier";
        parentSearch.SourceRoot = sourceDirectory;
        const auto parentResults = library.SearchNext(parentSearch, DemoLibrary::SearchCursor{}, 16);
        Check(parentResults.Results.size() == 1 &&
              parentResults.Results.front().SourceRoot == std::filesystem::weakly_canonical(sourceDirectory),
              "Event search scoped to a parent TF2 root returns only that root's indexed event");

        DemoLibrary::SearchFilters nestedSearch;
        nestedSearch.Text = "Scout eliminated Soldier";
        nestedSearch.SourceRoot = nestedSourceDirectory;
        const auto nestedMismatch = library.SearchNext(nestedSearch, DemoLibrary::SearchCursor{}, 16);
        Check(nestedMismatch.Results.empty(),
              "An event in a parent TF2 root cannot leak into a nested TF2C source filter");
        nestedSearch.Text = "TF2C nested moment";
        const auto nestedResults = library.SearchNext(nestedSearch, DemoLibrary::SearchCursor{}, 16);
        Check(nestedResults.Results.size() == 1 &&
              nestedResults.Results.front().SourceRoot == std::filesystem::weakly_canonical(nestedSourceDirectory),
              "Event search returns the nested TF2C source only when that root is selected");

        // A separate synthetic demo exercises the filter and pagination surface
        // against real cache-backed Library::Search/SearchNext implementations.
        const auto searchDemo = sourceDirectory / "zz-search-fixture.dem";
        WriteText(searchDemo, "synthetic demo for paginated search tests");
        DemoTimeline::Index searchIndex = original;
        searchIndex.File = searchDemo;
        searchIndex.Events.clear();

        DemoTimeline::Event searchDeath;
        searchDeath.Tick = 100;
        searchDeath.Kind = DemoTimeline::Category::Deaths;
        searchDeath.Name = "player_death";
        searchDeath.Summary = "Scout wins first duel";
        searchDeath.Fields = {
            {"attacker_name", "Scout"}, {"victim_name", "Soldier"},
            {"attacker", "84"}, {"userid", "7"},
            {"weapon", "Rocket Launcher"}, {"weaponid", "42"}
        };
        searchIndex.Events.push_back(searchDeath);

        DemoTimeline::Event searchIgnite;
        searchIgnite.Tick = 200;
        searchIgnite.Kind = DemoTimeline::Category::StatusEffects;
        searchIgnite.Name = "player_ignited";
        searchIgnite.Summary = "Medic catches fire";
        searchIgnite.Fields = {{"player_name", "Medic"}, {"condition", "Afterburn"}};
        searchIndex.Events.push_back(searchIgnite);

        DemoTimeline::Event searchDeflect;
        searchDeflect.Tick = 300;
        searchDeflect.Kind = DemoTimeline::Category::Combat;
        searchDeflect.Name = "object_deflected";
        searchDeflect.Summary = "Pyro reflects a rocket";
        searchDeflect.Fields = {
            {"player_name", "Pyro"}, {"weapon", "Deflect Rocket"}, {"weaponid", "8"}
        };
        searchIndex.Events.push_back(searchDeflect);
        searchIndex.PlayerStates = {
            {7, 100, 3, 2, 0, 0}, {84, 100, 1, 2, 1, 0}
        };
        searchIndex.WeaponValues = {"Rocket Launcher", "Deflect Rocket"};
        Check(library.SaveCached(searchIndex, &error),
              "A synthetic three-event index can be saved for search regressions");
        library.Refresh();

        DemoLibrary::SearchFilters scopedSearch;
        scopedSearch.Demo = searchDemo.filename().u8string();
        scopedSearch.SourceRoot = sourceDirectory;
        const auto allSearchResults = library.Search(scopedSearch, 16);
        Check(allSearchResults.size() == 3 &&
              allSearchResults[0].EventTick() == 100 &&
              allSearchResults[1].EventTick() == 200 &&
              allSearchResults[2].EventTick() == 300,
              "Search returns every matching event in stable tick order");

        const auto convenienceResults = library.Search("Pyro reflects a rocket", 16);
        Check(convenienceResults.size() == 1 && convenienceResults.front().EventTick() == 300,
              "The text-query convenience overload uses the same production search implementation");

        auto oneFilter = [&](DemoLibrary::SearchFilters filters) {
            filters.Demo = searchDemo.filename().u8string();
            filters.SourceRoot = sourceDirectory;
            return library.Search(filters, 16);
        };
        DemoLibrary::SearchFilters textFilter;
        textFilter.Text = "Scout wins first duel";
        textFilter.Demo = searchDemo.filename().u8string();
        textFilter.SourceRoot = sourceDirectory;
        const auto textLookupBatch = library.SearchNext(
            textFilter, DemoLibrary::SearchCursor{}, 16);
        Check(textLookupBatch.Results.size() == 1 &&
              textLookupBatch.Diagnostics.SearchRowsExamined == 3,
              "A direct compact-row scan resolves text matches without decoding event payload blocks");
        DemoLibrary::SearchFilters eventFilter;
        eventFilter.Event = "object_deflected";
        const auto deflectResults = oneFilter(eventFilter);
        Check(deflectResults.size() == 1 && deflectResults.front().EventTick() == 300,
              "Event-name filters match native event names");
        DemoLibrary::SearchFilters playerFilter;
        playerFilter.Player = "Pyro";
        Check(oneFilter(playerFilter).size() == 1,
              "Player filters match validated player-name fields");
        DemoLibrary::SearchFilters attackerFilter;
        attackerFilter.Attacker = "Scout";
        Check(oneFilter(attackerFilter).size() == 1,
              "Attacker filters match the named attacker");
        DemoLibrary::SearchFilters victimFilter;
        victimFilter.Victim = "Soldier";
        Check(oneFilter(victimFilter).size() == 1,
              "Victim filters match the named victim");
        DemoLibrary::SearchFilters weaponFilter;
        weaponFilter.Weapon = "Rocket Launcher";
        Check(oneFilter(weaponFilter).size() == 1,
              "Human-readable weapon filters match weapon fields");
        DemoLibrary::SearchFilters compactWeaponFilter;
        compactWeaponFilter.Demo = searchDemo.filename().u8string();
        compactWeaponFilter.SourceRoot = sourceDirectory;
        compactWeaponFilter.Weapon = "RocketLauncher";
        const auto compactWeaponBatch = library.SearchNext(
            compactWeaponFilter, DemoLibrary::SearchCursor{}, 16);
        Check(compactWeaponBatch.Results.size() == 1 &&
              compactWeaponBatch.Diagnostics.SearchRowsExamined == 3,
              "Direct compact-row scans preserve space-insensitive weapon matching");
        DemoLibrary::SearchFilters numericWeaponFilter;
        numericWeaponFilter.Demo = searchDemo.filename().u8string();
        numericWeaponFilter.SourceRoot = sourceDirectory;
        numericWeaponFilter.Weapon = "#42";
        const auto numericWeaponBatch = library.SearchNext(
            numericWeaponFilter, DemoLibrary::SearchCursor{}, 16);
        Check(numericWeaponBatch.Results.size() == 1 &&
              numericWeaponBatch.Diagnostics.SearchRowsExamined == 3,
              "Prefixed numeric weapon filters retain exact identifier matching during a compact-row scan");
        DemoLibrary::SearchFilters killIconFilter;
        killIconFilter.Weapon = "Deflect Rocket";
        Check(oneFilter(killIconFilter).empty(),
              "Kill-icon deflection labels are not treated as human-readable weapon names");
        DemoLibrary::SearchFilters categoryFilter;
        categoryFilter.Categories[static_cast<std::size_t>(DemoTimeline::Category::Deaths)] = true;
        for (std::size_t i = 0; i < DemoTimeline::CategoryCount; ++i)
            if (i != static_cast<std::size_t>(DemoTimeline::Category::Deaths))
                categoryFilter.Categories[i] = false;
        const auto deathOnly = oneFilter(categoryFilter);
        Check(deathOnly.size() == 1 && deathOnly.front().EventTick() == 100,
              "Category filters isolate the selected event category");
        DemoLibrary::SearchFilters absentCategoryFilter;
        absentCategoryFilter.SourceRoot = sourceDirectory;
        absentCategoryFilter.Demo = searchDemo.filename().u8string();
        for (std::size_t i = 0; i < DemoTimeline::CategoryCount; ++i)
            absentCategoryFilter.Categories[i] = i == static_cast<std::size_t>(DemoTimeline::Category::Round);
        const auto absentCategoryBatch = library.SearchNext(
            absentCategoryFilter, DemoLibrary::SearchCursor{}, 16);
        Check(absentCategoryBatch.Results.empty() &&
              absentCategoryBatch.Diagnostics.FullIndexLoads == 0 &&
              absentCategoryBatch.Diagnostics.EventBlocksRead == 0,
              "Category counts skip demos that cannot contain a selected event category");
        DemoLibrary::SearchFilters tickFilter;
        tickFilter.MinTick = 200;
        tickFilter.MaxTick = 200;
        const auto tickMatch = oneFilter(tickFilter);
        Check(tickMatch.size() == 1 && tickMatch.front().EventTick() == 200,
              "Inclusive min/max tick filters select the matching event");

        auto caseInsensitiveText = scopedSearch;
        caseInsensitiveText.Text = "sCoUt WINS FIRST dUeL";
        const auto caseInsensitiveResults = library.SearchNext(
            caseInsensitiveText, DemoLibrary::SearchCursor{}, 16);
        Check(caseInsensitiveResults.Results.size() == 1 &&
              caseInsensitiveResults.Results.front().EventTick() == 100,
              "Search text remains case-insensitive with allocation-free streaming matching");

        auto fieldBoundaryText = scopedSearch;
        fieldBoundaryText.Text = "attacker_name Scout";
        const auto fieldBoundaryResults = library.SearchNext(
            fieldBoundaryText, DemoLibrary::SearchCursor{}, 16);
        Check(fieldBoundaryResults.Results.size() == 1 &&
              fieldBoundaryResults.Results.front().EventTick() == 100,
              "Streaming text matching preserves phrases across adjacent event fields");

        auto mapMismatch = scopedSearch;
        mapMismatch.Map = "cp_relink_test";
        const auto mapMismatchBatch = library.SearchNext(mapMismatch, DemoLibrary::SearchCursor{}, 16);
        Check(mapMismatchBatch.Results.empty() &&
              mapMismatchBatch.Diagnostics.CacheHeaderReads == 0 &&
              mapMismatchBatch.Diagnostics.FullIndexLoads == 0 &&
              mapMismatchBatch.Diagnostics.EventBlocksRead == 0,
              "A non-matching map filter is rejected from the refreshed catalogue without opening event payloads");

        auto mapMatch = scopedSearch;
        mapMatch.Map = "CP_TEST";
        const auto mapMatchBatch = library.SearchNext(mapMatch, DemoLibrary::SearchCursor{}, 16);
        Check(mapMatchBatch.Results.size() == 3 &&
              mapMatchBatch.Diagnostics.CacheHeaderReads == 0 &&
              mapMatchBatch.Diagnostics.FullIndexLoads == 0 &&
              mapMatchBatch.Diagnostics.SearchRowsExamined == 3 &&
              mapMatchBatch.Diagnostics.EventBlocksRead == 0 &&
              mapMatchBatch.Diagnostics.EventsDecoded == 0,
              "A matching map filter evaluates compact rows without loading full event records");

        auto victimStateSearch = scopedSearch;
        victimStateSearch.VictimClass = "soldier";
        const auto victimStateBatch = library.SearchNext(
            victimStateSearch, DemoLibrary::SearchCursor{}, 16);
        Check(victimStateBatch.Results.size() == 1 &&
              victimStateBatch.Results.front().EventTick() == 100 &&
              victimStateBatch.Diagnostics.FullIndexLoads == 0 &&
              victimStateBatch.Diagnostics.SearchRowsExamined == 3 &&
              victimStateBatch.Diagnostics.EventBlocksRead == 0 && victimStateBatch.Diagnostics.EventsDecoded == 0,
              "A role-state scan resolves class filters from the preloaded player-state snapshot");

        auto emptyTickWindow = scopedSearch;
        emptyTickWindow.MinTick = 300;
        emptyTickWindow.MaxTick = 200;
        const auto emptyTickPage = library.SearchNext(
            emptyTickWindow, DemoLibrary::SearchCursor{}, 16);
        Check(emptyTickPage.Results.empty() && emptyTickPage.Diagnostics.SearchRowsExamined == 0,
              "A reversed tick window produces no candidates without examining search rows");

        auto boundedSearch = scopedSearch;
        boundedSearch.MinTick = 100;
        boundedSearch.MaxTick = 200;
        auto boundedPage = library.SearchNext(boundedSearch, DemoLibrary::SearchCursor{}, 1);
        Check(boundedPage.Results.size() == 1 && boundedPage.Results.front().EventTick() == 100 &&
              boundedPage.Next.EventIndex == 1,
              "Tick-window pagination begins at the first event inside the inclusive range");
        boundedPage = library.SearchNext(boundedSearch, boundedPage.Next, 1);
        Check(boundedPage.Results.size() == 1 && boundedPage.Results.front().EventTick() == 200 &&
              boundedPage.Next.EventIndex == 0,
              "Tick-window pagination advances past the range without visiting later events");

        auto page = library.SearchNext(scopedSearch, DemoLibrary::SearchCursor{}, 1);
        Check(page.Results.size() == 1 && page.Results.front().EventTick() == 100 &&
              page.Next.EventIndex == 1 && !page.Next.Complete,
              "The first paginated search call returns one event and a continuation cursor");
        auto differentQuery = scopedSearch;
        differentQuery.Text = "Medic catches fire";
        const auto reusedIndexBatch = library.SearchNext(
            differentQuery, DemoLibrary::SearchCursor{}, 16);
        Check(reusedIndexBatch.Results.size() == 1 &&
              reusedIndexBatch.Results.front().EventTick() == 200 &&
              reusedIndexBatch.Diagnostics.FullIndexLoads == 0 &&
              reusedIndexBatch.Diagnostics.SearchRowsExamined == 3 &&
              reusedIndexBatch.Diagnostics.EventBlocksRead == 0 &&
              reusedIndexBatch.Diagnostics.EventsDecoded == 0,
              "Different filter queries reuse the hydrated search catalogue");
        page = library.SearchNext(scopedSearch, page.Next, 1);
        Check(page.Results.size() == 1 && page.Results.front().EventTick() == 200 &&
              page.Next.EventIndex == 2,
              "The search cursor resumes at the next event without rescanning the first page");
        page = library.SearchNext(scopedSearch, page.Next, 1);
        Check(page.Results.size() == 1 && page.Results.front().EventTick() == 300,
              "The final matching event is returned on the third search page");
        if (!page.Next.Complete)
        {
            page = library.SearchNext(scopedSearch, page.Next, 1);
            Check(page.Results.empty() && page.Next.Complete,
                  "A completed search advances through remaining entries without duplicates");
        }

        // A multi-block cache exercises the compact in-memory row catalogue rather than
        // relying on decoded event blocks for ordinary searches.
        const auto blockSearchDemo = sourceDirectory / "zz-block-search-fixture.dem";
        WriteText(blockSearchDemo, "synthetic source for block-selective search");
        DemoTimeline::Index blockIndex = original;
        blockIndex.File = blockSearchDemo;
        blockIndex.Map = "cp_block_test";
        blockIndex.TotalTicks = 16383;
        blockIndex.Events.clear();
        blockIndex.EventTypes.clear();
        DemoTimeline::EventTypeInfo blockEventType;
        blockEventType.Name = "block_probe";
        blockEventType.Kind = DemoTimeline::Category::Combat;
        blockEventType.Count = 16256;
        blockEventType.SeenCount = 16256;
        blockEventType.DescriptorDemoCount = 1;
        blockIndex.EventTypes.push_back(blockEventType);
        DemoTimeline::EventTypeInfo statusEventType;
        statusEventType.Name = "block_status_probe";
        statusEventType.Kind = DemoTimeline::Category::StatusEffects;
        statusEventType.Count = 128;
        statusEventType.SeenCount = 128;
        statusEventType.DescriptorDemoCount = 1;
        blockIndex.EventTypes.push_back(statusEventType);
        for (int tick = 0; tick < 16384; ++tick)
        {
            DemoTimeline::Event blockEvent;
            blockEvent.Tick = tick;
            blockEvent.Kind = tick >= 128 && tick < 256
                ? DemoTimeline::Category::StatusEffects : DemoTimeline::Category::Combat;
            blockEvent.Name = tick >= 128 && tick < 256 ? "block_status_probe" : "block_probe";
            blockEvent.Summary = tick >= 15000 && tick <= 15002
                ? "Rare phrase appears in this block" : "Ordinary filler record";
            blockEvent.Fields = {{"player_name", "Scout"}, {"payload", "common event data"}};
            if (tick >= 15000 && tick <= 15002)
            {
                blockEvent.Fields["attacker_name"] = "Scout";
                blockEvent.Fields["victim_name"] = "Soldier";
                blockEvent.Fields["attached_entity_name"] = "Sentry Gun";
                blockEvent.Fields["shooter_class"] = "sniper";
                blockEvent.Fields["shooter_team"] = "blue";
                blockEvent.Fields["shooter_life_state"] = "alive";
                blockEvent.Fields["attached_entity_airborne"] = "1";
            }
            blockEvent.RecorderDeath = tick == 15001;
            blockIndex.Events.push_back(std::move(blockEvent));
        }
        Check(library.SaveCached(blockIndex, &error),
              ("A 16,384-event synthetic index can be written as 128 searchable blocks: " + error).c_str());
        DemoTimeline::Index completeBlockIndex;
        DemoLibrary::CacheStorage::BlockReadDiagnostics completeBlockDiagnostics;
        Check(DemoLibrary::CacheStorage::ReadCacheFile(
                  DemoLibrary::CacheStorage::CacheFile(cacheDirectory, blockSearchDemo),
                  blockSearchDemo, &completeBlockIndex, nullptr, options.Fingerprint(),
                  true, nullptr, nullptr, &completeBlockDiagnostics) &&
              completeBlockIndex.Events.size() == 16384 &&
              completeBlockDiagnostics.BlocksTotal == 128 &&
              completeBlockDiagnostics.BlocksRead == 128 &&
              completeBlockDiagnostics.EventsDecoded == 16384 &&
              completeBlockDiagnostics.DirectoryCacheMisses == 1 &&
              !completeBlockDiagnostics.Partial,
              "A full version-30 cache read round-trips all blocks and verifies their directories");
        auto sameEnrichedFields = [](const std::vector<DemoTimeline::EnrichedField> &left,
                                     const std::vector<DemoTimeline::EnrichedField> &right) {
            if (left.size() != right.size()) return false;
            for (std::size_t i = 0; i < left.size(); ++i)
                if (left[i].Name != right[i].Name || left[i].Value != right[i].Value ||
                    left[i].Layer != right[i].Layer)
                    return false;
            return true;
        };
        DemoTimeline::Event selectedFullEvent;
        Check(library.LoadEventAt(blockSearchDemo, 15000, 15000,
                  blockIndex.Events[15000].Name, selectedFullEvent) &&
              selectedFullEvent.Tick == blockIndex.Events[15000].Tick &&
              selectedFullEvent.Name == blockIndex.Events[15000].Name &&
              selectedFullEvent.Summary == blockIndex.Events[15000].Summary &&
              selectedFullEvent.Fields == blockIndex.Events[15000].Fields &&
              sameEnrichedFields(selectedFullEvent.EnrichedFields, blockIndex.Events[15000].EnrichedFields),
              "Selecting a search result loads every raw and enriched field from the authoritative cache block");
        const auto blockSearchCache = DemoLibrary::CacheStorage::CacheFile(cacheDirectory, blockSearchDemo);
        const auto blockSearchSidecar = DemoLibrary::CacheStorage::SearchRowsCacheFile(blockSearchCache);
        Check(std::filesystem::is_regular_file(blockSearchSidecar),
              "Saving a version-30 event index also persists its compact search-row sidecar");
        std::vector<std::string> persistedSearchStrings;
        std::vector<DemoTimeline::SearchFieldRef> persistedSearchFields;
        std::vector<DemoTimeline::SearchEventRow> persistedSearchRows;
        DemoLibrary::CacheStorage::CacheHeader persistedSearchHeader;
        const bool persistedSearchRowsLoaded = DemoLibrary::CacheStorage::ReadSearchRows(
            blockSearchCache, blockSearchDemo, persistedSearchStrings, persistedSearchFields,
            persistedSearchRows, &persistedSearchHeader, options.Fingerprint());
        Check(persistedSearchRowsLoaded,
              "Version-30 compact search rows load from the sidecar or rebuild from the authoritative event cache");
        Check(persistedSearchRows.size() == blockIndex.Events.size(),
              "The persisted compact search row count matches the indexed event count");
        Check(persistedSearchRows[15000].EventIndex == 15000 &&
              persistedSearchRows[15000].Tick == 15000,
              "The persisted compact row retains the correct event index and tick");
        Check(persistedSearchStrings[persistedSearchRows[15000].NameId] == "block_probe" &&
              persistedSearchStrings[persistedSearchRows[15000].SummaryId].find("Rare phrase") != std::string::npos,
              "The persisted compact row retains its event name and summary strings");
        const auto persistedSearchView = DemoTimeline::MakeSearchEventView(
            persistedSearchRows[15000], persistedSearchStrings, persistedSearchFields);
        Check(DemoTimeline::TextMatcher("rare phrase").Matches(persistedSearchView),
              "Text matching works against the persisted compact search row");
        Check(DemoTimeline::GetField(persistedSearchView, "attacker_name") != nullptr &&
              DemoTimeline::GetField(persistedSearchView, "attached_entity_name") != nullptr &&
              DemoTimeline::GetField(persistedSearchView, "shooter_class") != nullptr &&
              DemoTimeline::GetField(persistedSearchView, "shooter_life_state") != nullptr &&
              DemoTimeline::GetField(persistedSearchView, "attached_entity_airborne") != nullptr &&
              DemoTimeline::GetField(persistedSearchView, "payload") != nullptr,
              "The persisted compact search row retains all indexed raw and enriched fields");
        Check(persistedSearchHeader.PlayerStates.size() == blockIndex.PlayerStates.size(),
              "The sidecar read retains the Demo Library role-state metadata");

        WriteText(blockSearchSidecar, "invalid search sidecar fixture");
        std::vector<std::string> rebuiltSearchStrings;
        std::vector<DemoTimeline::SearchFieldRef> rebuiltSearchFields;
        std::vector<DemoTimeline::SearchEventRow> rebuiltSearchRows;
        Check(DemoLibrary::CacheStorage::ReadSearchRows(
                  blockSearchCache, blockSearchDemo, rebuiltSearchStrings, rebuiltSearchFields,
                  rebuiltSearchRows, nullptr, options.Fingerprint()) &&
              rebuiltSearchRows.size() == blockIndex.Events.size() &&
              rebuiltSearchStrings[rebuiltSearchRows[15000].NameId] == "block_probe" &&
              std::filesystem::file_size(blockSearchSidecar) > std::string("invalid search sidecar fixture").size(),
              "An invalid search sidecar is rebuilt from the authoritative event blocks and replaced");

        Check(DemoLibrary::CacheStorage::WriteCacheFile(blockSearchCache, blockIndex, nullptr) &&
              !std::filesystem::exists(blockSearchSidecar),
              "Rewriting the authoritative event cache invalidates its compact search sidecar");
        std::vector<std::string> rewrittenSearchStrings;
        std::vector<DemoTimeline::SearchFieldRef> rewrittenSearchFields;
        std::vector<DemoTimeline::SearchEventRow> rewrittenSearchRows;
        Check(DemoLibrary::CacheStorage::ReadSearchRows(
                  blockSearchCache, blockSearchDemo, rewrittenSearchStrings, rewrittenSearchFields,
                  rewrittenSearchRows, nullptr, options.Fingerprint()) &&
              rewrittenSearchRows.size() == blockIndex.Events.size() &&
              std::filesystem::is_regular_file(blockSearchSidecar),
              "A missing sidecar is regenerated from the rewritten authoritative event cache");

        const auto compactSearchView = DemoTimeline::MakeSearchEventView(
            persistedSearchRows[15000], persistedSearchStrings, persistedSearchFields);
        const auto compactRoundTrip = DemoTimeline::MaterializeSearchEvent(compactSearchView);
        Check(compactRoundTrip.Tick == blockIndex.Events[15000].Tick &&
              compactRoundTrip.Name == blockIndex.Events[15000].Name &&
              compactRoundTrip.Summary == blockIndex.Events[15000].Summary &&
              compactRoundTrip.Fields == blockIndex.Events[15000].Fields &&
              sameEnrichedFields(compactRoundTrip.EnrichedFields, blockIndex.Events[15000].EnrichedFields),
              "Compact search-row materialization preserves every raw and enriched event field");

        library.Refresh();

        DemoLibrary::SearchFilters noBlockCategorySearch;
        noBlockCategorySearch.Demo = blockSearchDemo.filename().u8string();
        noBlockCategorySearch.SourceRoot = sourceDirectory;
        for (std::size_t i = 0; i < DemoTimeline::CategoryCount; ++i)
            noBlockCategorySearch.Categories[i] =
                i == static_cast<std::size_t>(DemoTimeline::Category::Round);
        const auto partialIndexCacheBaseline = library.SearchNext(
            noBlockCategorySearch, DemoLibrary::SearchCursor{}, 16);
        Check(partialIndexCacheBaseline.Results.empty() &&
              partialIndexCacheBaseline.Diagnostics.FullIndexLoads == 0,
              "A category absent from every block can be rejected without loading the event index");

        DemoLibrary::SearchFilters blockTextSearch;
        blockTextSearch.Demo = blockSearchDemo.filename().u8string();
        blockTextSearch.SourceRoot = sourceDirectory;
        blockTextSearch.Text = "rare phrase";
        auto blockPage = library.SearchNext(blockTextSearch, DemoLibrary::SearchCursor{}, 1);
        Check(blockPage.Results.size() == 1 && blockPage.Results.front().EventTick() == 15000 &&
              !blockPage.Results.front().EventData &&
              blockPage.Diagnostics.PartialIndexLoads == 0 &&
              blockPage.Diagnostics.FullIndexLoads == 0 &&
              blockPage.Diagnostics.CacheHeaderReads == 0 &&
              blockPage.Diagnostics.EventBlocksRead == 0 &&
              blockPage.Diagnostics.LookupCandidates == 0 &&
              blockPage.Diagnostics.SearchRowsExamined == 15001 &&
              blockPage.Results.front().EventIndex == 15000 &&
              blockPage.Results.front().DisplaySummary() ==
                  DemoTimeline::DisplaySummary(blockIndex.Events[15000]) &&
              !blockPage.Results.front().EventData &&
              blockPage.Diagnostics.EventsDecoded == 0,
              "A direct text scan selects matching compact rows without event-block I/O during the query");
        const auto &materializedSearchEvent = blockPage.Results.front().EventValue();
        Check(blockPage.Results.front().EventData &&
              materializedSearchEvent.Tick == blockIndex.Events[15000].Tick &&
              materializedSearchEvent.Name == blockIndex.Events[15000].Name &&
              materializedSearchEvent.Summary == blockIndex.Events[15000].Summary &&
              materializedSearchEvent.Fields == blockIndex.Events[15000].Fields &&
              sameEnrichedFields(materializedSearchEvent.EnrichedFields, blockIndex.Events[15000].EnrichedFields),
              "A full Event is reconstructed from the compact row only when EventValue is explicitly requested");

        const auto repeatedBlockTextBatch = library.SearchNext(
            blockTextSearch, DemoLibrary::SearchCursor{}, 16);
        Check(repeatedBlockTextBatch.Results.size() == 3 &&
              repeatedBlockTextBatch.Diagnostics.SearchRowsExamined == blockIndex.Events.size() &&
              repeatedBlockTextBatch.Diagnostics.EventBlocksRead == 0 &&
              repeatedBlockTextBatch.Diagnostics.EventsDecoded == 0 &&
              repeatedBlockTextBatch.Results.front().EventTick() ==
                  blockPage.Results.front().EventTick() &&
              !repeatedBlockTextBatch.Results.front().EventData,
              "Search results remain lightweight catalogue references until full details are requested");
        const auto repeatedBlockResultPage = library.SearchNext(
            blockTextSearch, DemoLibrary::SearchCursor{}, 16);
        Check(repeatedBlockResultPage.Results.size() == 3 &&
              repeatedBlockResultPage.Diagnostics.SearchRowsExamined == blockIndex.Events.size() &&
              repeatedBlockResultPage.Diagnostics.FullIndexLoads == 0 &&
              repeatedBlockResultPage.Diagnostics.EventBlocksRead == 0 &&
              repeatedBlockResultPage.Diagnostics.EventsDecoded == 0 &&
              repeatedBlockResultPage.Results.front().EventTick() ==
                  blockPage.Results.front().EventTick() &&
              !repeatedBlockResultPage.Results.front().EventData,
              "Repeated queries scan the compact catalogue without a separate result-page cache");
        const auto catalogBeforeUnchangedRefresh = blockPage.Results.front().CatalogItem;
        library.Refresh();
        const auto reusedRefreshPage = library.SearchNext(
            blockTextSearch, DemoLibrary::SearchCursor{}, 1);
        Check(reusedRefreshPage.Results.size() == 1 &&
              reusedRefreshPage.Results.front().CatalogItem == catalogBeforeUnchangedRefresh &&
              !reusedRefreshPage.Results.front().EventData,
              "Refreshing unchanged source and cache stamps reuses the existing immutable catalogue item");
        Check(blockPage.Next.EventIndex == 15001 && !blockPage.Next.Complete,
              "A selective first page retains the original event ordinal in its continuation cursor");
        blockPage = library.SearchNext(blockTextSearch, blockPage.Next, 1);
        Check(blockPage.Results.size() == 1 && blockPage.Results.front().EventTick() == 15001 &&
              blockPage.Next.EventIndex == 15002,
              "Selective pagination resumes at the next original event without duplicates");
        const auto finalCandidateEntry = blockPage.Next.EntryIndex;
        blockPage = library.SearchNext(blockTextSearch, blockPage.Next, 1);
        Check(blockPage.Results.size() == 1 && blockPage.Results.front().EventTick() == 15002 &&
              blockPage.Next.EntryIndex == finalCandidateEntry &&
              blockPage.Next.EventIndex == 15003,
              "Selective pagination preserves event order and resumes the compact-row scan after the last hit");
        blockPage = library.SearchNext(blockTextSearch, blockPage.Next, 1);
        Check(blockPage.Results.empty() && blockPage.Next.Complete &&
              blockPage.Diagnostics.SearchRowsExamined == blockIndex.Events.size() - 15003,
              "The final selective page completes after scanning the remaining compact rows");

        DemoLibrary::SearchFilters blockCombinedSearch;
        blockCombinedSearch.Demo = blockSearchDemo.filename().u8string();
        blockCombinedSearch.SourceRoot = sourceDirectory;
        blockCombinedSearch.Text = "rare phrase";
        blockCombinedSearch.Attacker = "Scout";
        blockCombinedSearch.Victim = "Soldier";
        const auto blockCombinedBatch = library.SearchNext(
            blockCombinedSearch, DemoLibrary::SearchCursor{}, 16);
        Check(blockCombinedBatch.Results.size() == 3 &&
              blockCombinedBatch.Results.front().EventTick() == 15000 &&
              blockCombinedBatch.Results.back().EventTick() == 15002 &&
              blockCombinedBatch.Diagnostics.EventBlocksRead == 0 &&
              blockCombinedBatch.Diagnostics.EventsDecoded == 0 &&
              blockCombinedBatch.Diagnostics.SearchRowsExamined == blockIndex.Events.size(),
              "Combined text, attacker and victim filters match directly against the compact rows");

        auto absentBlockText = blockTextSearch;
        absentBlockText.Text = "not-present-needle";
        const auto absentBlockBatch = library.SearchNext(
            absentBlockText, DemoLibrary::SearchCursor{}, 16);
        Check(absentBlockBatch.Results.empty() &&
              absentBlockBatch.Diagnostics.PartialIndexLoads == 0 &&
              absentBlockBatch.Diagnostics.EventBlocksRead == 0 &&
              absentBlockBatch.Diagnostics.LookupCandidates == 0 &&
              absentBlockBatch.Diagnostics.SearchRowsExamined == blockIndex.Events.size() &&
              absentBlockBatch.Diagnostics.EventsDecoded == 0,
              "A missing text term is rejected by the direct scan without reading full event blocks");

        DemoLibrary::SearchFilters blockCategorySearch;
        blockCategorySearch.Demo = blockSearchDemo.filename().u8string();
        blockCategorySearch.SourceRoot = sourceDirectory;
        for (std::size_t i = 0; i < DemoTimeline::CategoryCount; ++i)
            blockCategorySearch.Categories[i] =
                i == static_cast<std::size_t>(DemoTimeline::Category::StatusEffects);
        const auto blockCategoryBatch = library.SearchNext(
            blockCategorySearch, DemoLibrary::SearchCursor{}, 1000);
        Check(blockCategoryBatch.Results.size() == 128 &&
              blockCategoryBatch.Results.front().EventTick() == 128 &&
              blockCategoryBatch.Results.back().EventTick() == 255 &&
              blockCategoryBatch.Diagnostics.EventBlocksRead == 0 &&
              blockCategoryBatch.Diagnostics.SearchRowsExamined == blockIndex.Events.size() &&
              blockCategoryBatch.Diagnostics.EventsDecoded == 0,
              "Category filters are evaluated directly against compact rows without event-block I/O");

        auto blockTickSearch = blockTextSearch;
        blockTickSearch.Text.clear();
        blockTickSearch.MinTick = 260;
        blockTickSearch.MaxTick = 280;
        const auto blockTickBatch = library.SearchNext(
            blockTickSearch, DemoLibrary::SearchCursor{}, 1000);
        Check(blockTickBatch.Results.size() == 21 &&
              blockTickBatch.Results.front().EventTick() == 260 &&
              blockTickBatch.Results.back().EventTick() == 280 &&
              blockTickBatch.Diagnostics.EventBlocksRead == 0 &&
              blockTickBatch.Diagnostics.SearchRowsExamined == 21 &&
              blockTickBatch.Diagnostics.EventsDecoded == 0,
              "Inclusive tick bounds narrow the row scan with binary-searched event ordinals");

        const auto blockCacheFile = DemoLibrary::CacheStorage::CacheFile(cacheDirectory, blockSearchDemo);
        const auto blockCacheModifiedBeforeRewrite = std::filesystem::last_write_time(blockCacheFile);
        Check(library.SaveCached(blockIndex, &error),
              ("Rewriting a cached demo succeeds before checking directory-cache invalidation: " + error).c_str());
        std::filesystem::last_write_time(blockCacheFile,
            blockCacheModifiedBeforeRewrite + std::chrono::seconds(5));
        auto blockRecorderSearch = blockTextSearch;
        blockRecorderSearch.Text.clear();
        blockRecorderSearch.RecorderDeathsOnly = true;
        const auto blockRecorderBatch = library.SearchNext(
            blockRecorderSearch, DemoLibrary::SearchCursor{}, 16);
        Check(blockRecorderBatch.Results.size() == 1 &&
              blockRecorderBatch.Results.front().EventTick() == 15001 &&
              blockRecorderBatch.Diagnostics.EventBlocksRead == 0 &&
              blockRecorderBatch.Diagnostics.EventsDecoded == 0 &&
              blockRecorderBatch.Diagnostics.SearchRowsExamined == blockIndex.Events.size(),
              "Rewriting a demo cache refreshes the compact in-memory search catalogue");
        const auto refreshedSearchPage = library.SearchNext(
            blockTextSearch, DemoLibrary::SearchCursor{}, 16);
        Check(refreshedSearchPage.Results.size() == 3 &&
              refreshedSearchPage.Diagnostics.EventBlocksRead == 0 &&
              refreshedSearchPage.Diagnostics.EventsDecoded == 0 &&
              refreshedSearchPage.Diagnostics.SearchRowsExamined == blockIndex.Events.size(),
              "A cache rewrite refreshes the compact catalogue before the next direct scan");

        const auto sourceModifiedBeforePageCheck = std::filesystem::last_write_time(blockSearchDemo);
        std::filesystem::last_write_time(blockSearchDemo,
            sourceModifiedBeforePageCheck + std::chrono::seconds(5));
        library.Refresh();
        const auto changedSourcePage = library.SearchNext(
            blockTextSearch, DemoLibrary::SearchCursor{}, 16);
        DemoLibrary::Entry changedSourceEntry;
        Check(changedSourcePage.Results.empty() &&
              changedSourcePage.Diagnostics.EntriesVisited > 0 &&
              library.FindEntry(blockSearchDemo, changedSourceEntry) &&
              changedSourceEntry.State == DemoLibrary::EntryState::Stale,
              "A changed source is rejected on refresh and the existing stale-index handling runs");

        // A version-26 cache fixture protects compatibility with libraries indexed
        // before block-local dictionaries and persisted search-row tables existed.
        const auto legacyDemo = sourceDirectory / "zz-legacy-v26-search.dem";
        WriteText(legacyDemo, "legacy cache compatibility source");
        const auto legacyCache = DemoLibrary::CacheStorage::CacheFile(cacheDirectory, legacyDemo);
        {
            std::ofstream legacyStream(legacyCache, std::ios::binary | std::ios::trunc);
            Check(bool(legacyStream), "The version-26 compatibility fixture opens for writing");
            legacyStream.write("HLAEIDX1", 8);
            auto writeValue = [&](const auto &value) {
                Check(DemoLibrary::CacheStorage::WriteValue(legacyStream, value),
                      "A version-26 cache header field is written");
            };
            auto writeString = [&](const std::string &value) {
                Check(DemoLibrary::CacheStorage::WriteString(legacyStream, value),
                      "A version-26 cache header string is written");
            };
            const std::uint32_t legacyVersion = 26;
            const std::uint64_t legacySourceSize = std::filesystem::file_size(legacyDemo);
            const auto legacyModified = DemoLibrary::CacheStorage::ModifiedTime(legacyDemo);
            const std::uint64_t legacyFingerprint = options.Fingerprint();
            writeValue(legacyVersion);
            writeValue(legacySourceSize);
            writeValue(legacyModified);
            writeValue(legacyFingerprint);
            writeString(DemoLibrary::CacheStorage::PathText(
                DemoLibrary::CacheStorage::Canonical(legacyDemo)));
            writeString("cp_legacy");
            writeString("legacy-recorder");
            const int legacyTicks = 10;
            const double legacyInterval = 1.0 / 66.0;
            const std::uint32_t legacyEvents = 1;
            writeValue(legacyTicks);
            writeValue(legacyInterval);
            writeValue(legacyEvents);
            for (std::size_t i = 0; i < DemoTimeline::CategoryCount; ++i)
                writeValue(std::uint32_t(i == static_cast<std::size_t>(DemoTimeline::Category::Deaths) ? 1 : 0));
            writeValue(std::uint32_t(1)); // event type count
            writeString("player_death");
            writeValue(static_cast<std::uint8_t>(DemoTimeline::Category::Deaths));
            writeValue(std::uint32_t(1));
            writeValue(std::uint32_t(1));
            writeValue(std::uint8_t(1));
            writeValue(std::uint8_t(0)); // entity state parsed
            for (int i = 0; i < 10; ++i)
                writeValue(std::uint32_t(0)); // entity diagnostics
            writeString(std::string()); // entity state error
            for (int i = 0; i < 5; ++i)
                writeValue(std::uint64_t(0)); // parser/finalization/cache timings
            writeValue(std::uint32_t(0)); // property statistic count
            writeValue(std::uint32_t(0)); // player-state count
            writeValue(std::uint32_t(0)); // player name count
            writeValue(std::uint32_t(0)); // weapon value count
            writeValue(std::uint32_t(0)); // condition value count
            // Version 26 stores one front-coded file-wide dictionary followed
            // by the compact event records (tick, flags, IDs, field counts).
            legacyStream.put(char(3)); // dictionary strings: empty, summary, event name
            legacyStream.put(char(0)); legacyStream.put(char(0));
            legacyStream.put(char(0)); legacyStream.put(char(18));
            legacyStream.write("Legacy cache event", 18);
            legacyStream.put(char(0)); legacyStream.put(char(12));
            legacyStream.write("player_death", 12);
            legacyStream.put(char(10)); // zig-zag tick 5
            legacyStream.put(char(0x86)); // Deaths category + recorder-death flag
            legacyStream.put(char(2)); // event-name dictionary ID
            legacyStream.put(char(1)); // summary dictionary ID
            legacyStream.put(char(0)); // raw field count
            legacyStream.put(char(0)); // enriched field count
            Check(bool(legacyStream), "The version-26 compatibility fixture is fully written");
        }
        DemoTimeline::Index legacyIndex;
        Check(DemoLibrary::CacheStorage::ReadCacheFile(
                  legacyCache, legacyDemo, &legacyIndex, nullptr, options.Fingerprint()) &&
              legacyIndex.Events.size() == 1 && legacyIndex.Events.front().Tick == 5 &&
              legacyIndex.Events.front().Name == "player_death" &&
              legacyIndex.Events.front().Summary == "Legacy cache event" &&
              legacyIndex.Events.front().RecorderDeath && legacyIndex.Map == "cp_legacy",
              "Version-26 caches remain readable after the version-27 block-format change");

        library.Refresh();
        DemoLibrary::SearchFilters legacyUpgradeSearch;
        legacyUpgradeSearch.Demo = legacyDemo.filename().u8string();
        legacyUpgradeSearch.SourceRoot = sourceDirectory;
        legacyUpgradeSearch.Text = "Legacy cache event";
        const auto upgradedLegacyResults = library.SearchNext(
            legacyUpgradeSearch, DemoLibrary::SearchCursor{}, 16);
        DemoLibrary::CacheStorage::CacheHeader upgradedLegacyHeader;
        Check(upgradedLegacyResults.Results.size() == 1 &&
              upgradedLegacyResults.Results.front().EventTick() == 5 &&
              DemoLibrary::CacheStorage::ReadCacheFile(
                  legacyCache, legacyDemo, nullptr, &upgradedLegacyHeader, options.Fingerprint()) &&
              upgradedLegacyHeader.Version == DemoLibrary::CacheStorage::CacheVersion,
              "Refreshing a version-26 library cache upgrades it in place to version 30 without reparsing the demo");

        // A v29 cache places a serialized lookup table and a length-prefixed
        // search-row payload between the block directory and event blocks.
        // Exercise that exact section layout with an empty, valid cache so the
        // v30 reader must consume both legacy sections before upgrading it.
        const auto legacyV29Demo = sourceDirectory / "zz-legacy-v29-search.dem";
        WriteText(legacyV29Demo, "legacy v29 cache compatibility source");
        DemoTimeline::Index legacyV29Index;
        legacyV29Index.File = legacyV29Demo;
        legacyV29Index.OptionsFingerprint = options.Fingerprint();
        Check(library.SaveCached(legacyV29Index, &error),
              "An empty v30 cache can be generated before constructing the v29 compatibility fixture");
        const auto legacyV29Cache = DemoLibrary::CacheStorage::CacheFile(cacheDirectory, legacyV29Demo);
        std::string legacyV29Bytes = ReadText(legacyV29Cache);
        Check(legacyV29Bytes.size() >= 12,
              "The empty v30 cache contains its block-count and directory-hash footer");
        std::string legacyV29Sections("HLAELK01", 8);
        auto appendLegacyValue = [&](const auto &value) {
            legacyV29Sections.append(reinterpret_cast<const char *>(&value), sizeof(value));
        };
        const std::uint32_t legacyLookupVersion = 1;
        const std::uint8_t legacyTextComplete = 0;
        const std::uint32_t legacyTermCount = 0;
        std::uint64_t emptyLookupHash = 14695981039346656037ull;
        emptyLookupHash ^= legacyTextComplete;
        emptyLookupHash *= 1099511628211ull;
        appendLegacyValue(legacyLookupVersion);
        appendLegacyValue(legacyTextComplete);
        appendLegacyValue(legacyTermCount);
        appendLegacyValue(emptyLookupHash);
        const std::uint32_t legacySearchRowsBytes = 1;
        appendLegacyValue(legacySearchRowsBytes);
        legacyV29Sections.push_back(char(0xa5)); // skipped opaque v29 row payload
        legacyV29Bytes.append(legacyV29Sections);
        const std::uint32_t legacyV29Version = 29;
        std::memcpy(legacyV29Bytes.data() + 8, &legacyV29Version, sizeof(legacyV29Version));
        {
            std::ofstream stream(legacyV29Cache, std::ios::binary | std::ios::trunc);
            Check(bool(stream) && bool(stream.write(legacyV29Bytes.data(),
                  static_cast<std::streamsize>(legacyV29Bytes.size()))),
                  "The synthetic v29 cache is written with lookup and search-row sections");
        }
        DemoTimeline::Index decodedLegacyV29;
        Check(DemoLibrary::CacheStorage::ReadCacheFile(
                  legacyV29Cache, legacyV29Demo, &decodedLegacyV29, nullptr, options.Fingerprint()) &&
              decodedLegacyV29.Events.empty(),
              "The v30 reader accepts a v29 cache after consuming its legacy lookup and row sections");
        library.Refresh();
        DemoTimeline::Index upgradedLegacyV29;
        DemoLibrary::CacheStorage::CacheHeader upgradedLegacyV29Header;
        Check(DemoLibrary::CacheStorage::ReadCacheFile(
                  legacyV29Cache, legacyV29Demo, &upgradedLegacyV29, &upgradedLegacyV29Header,
                  options.Fingerprint()) &&
              upgradedLegacyV29.Events.empty() &&
              upgradedLegacyV29Header.Version == DemoLibrary::CacheStorage::CacheVersion,
              "Refreshing a v29 library cache upgrades its legacy sections to version 30");



        const auto eventCatalog = library.EventCatalog(sourceDirectory);
        Check(std::any_of(eventCatalog.begin(), eventCatalog.end(), [](const DemoTimeline::EventTypeInfo &item) {
                  return item.Name == "player_death";
              }),
              "The source-scoped event catalog aggregates event types from indexed caches");

        const auto suggestions = library.AutocompleteCatalog(sourceDirectory);
        auto hasSuggestion = [](const std::vector<std::string> &values, const std::string &expected) {
            return std::find(values.begin(), values.end(), expected) != values.end();
        };
        Check(hasSuggestion(suggestions.Players, "Scout") &&
              hasSuggestion(suggestions.Players, "Soldier") &&
              hasSuggestion(suggestions.Weapons, "Rocket Launcher") &&
              hasSuggestion(suggestions.Conditions, "Afterburn"),
              "The source-scoped autocomplete catalog exposes validated player, weapon and condition values");
        Check(!hasSuggestion(suggestions.Weapons, "Deflect Rocket"),
              "Autocomplete excludes deflection kill-icon text from the weapon catalog");

        const auto diagnostics = library.NetworkDiagnostics();
        Check(diagnostics.IndexedDemos >= 2 && diagnostics.ParsedDemos >= 1 &&
              diagnostics.ServerClasses >= 1 && diagnostics.EntityChanges >= 1,
              "Aggregate network diagnostics read parser statistics from indexed cache headers");

        Check(loaded.Map == original.Map && loaded.Recorder == original.Recorder &&
              loaded.TotalTicks == original.TotalTicks && loaded.OptionsFingerprint == options.Fingerprint(),
              "Cache round trips preserve the demo header and indexing profile fingerprint");
        Check(loaded.Events.size() == 1 && loaded.Events[0].Name == event.Name &&
              loaded.Events[0].Summary == event.Summary && loaded.Events[0].Tick == event.Tick &&
              loaded.Events[0].RecorderDeath,
              "Cache round trips preserve event identity, tick, summary, and recorder-death state");
        Check(loaded.Events[0].Fields == event.Fields &&
              loaded.Events[0].EnrichedFields.size() == 2 &&
              loaded.Events[0].EnrichedFields[0].Value == "Scout" &&
              loaded.Events[0].EnrichedFields[1].Layer == DemoTimeline::FieldLayer::Derived,
              "Cache round trips preserve raw and layered enriched event fields");
        Check(loaded.EventTypes.size() == 1 && loaded.EventTypes[0].Count == 1 &&
              loaded.PlayerStates.size() == 1 && loaded.PlayerStates[0].Airborne == 1,
              "Cache round trips preserve event catalog and compact player-state data");
        Check(loaded.PlayerNames == original.PlayerNames && loaded.WeaponValues == original.WeaponValues &&
              loaded.ConditionValues == original.ConditionValues,
              "Cache round trips preserve autocomplete catalogs");

        auto changedSource = original;
        changedSource.Events[0].Summary = "Changed summary";
        Check(library.SaveCached(changedSource, &error), "A refreshed cache can replace an earlier cache");
        Check(library.LoadCached(demo, loaded) && loaded.Events[0].Summary == "Changed summary",
              "A cache replacement becomes visible after a successful write");

        auto incompatibleOptions = options;
        incompatibleOptions.IncludeRoutineDamage = !incompatibleOptions.IncludeRoutineDamage;
        library.SetIndexOptions(incompatibleOptions);
        WaitForRefresh(library);
        Check(!library.LoadCached(demo, loaded),
              "A cache generated with a different indexing profile is not reused");
        library.SetIndexOptions(options);
        WaitForRefresh(library);
        Check(library.LoadCached(demo, loaded),
              "Restoring the original indexing profile makes its compatible cache available again");

        const auto reopenedOptionsPath = cacheDirectory / "library.index-options";
        Check(std::filesystem::exists(reopenedOptionsPath),
              "The library persists its indexing options separately from per-demo caches");
    }

    {
        DemoLibrary::Library reopened;
        reopened.Initialize(cacheDirectory);
        const auto restored = reopened.GetIndexOptions();
        Check(restored.EnableNetworkReconstruction && restored.IncludeFrequentEvents &&
              !restored.Categories[static_cast<std::size_t>(DemoTimeline::Category::StatusEffects)],
              "Indexing options survive library reinitialization");
        const auto restoredRoots = reopened.Roots();
        Check(restoredRoots.size() == 2 &&
              std::find(restoredRoots.begin(), restoredRoots.end(), std::filesystem::weakly_canonical(sourceDirectory)) != restoredRoots.end() &&
              std::find(restoredRoots.begin(), restoredRoots.end(), std::filesystem::weakly_canonical(nestedSourceDirectory)) != restoredRoots.end(),
              "Configured source folders survive library reinitialization");
        reopened.Refresh();
        const auto restoredEntries = reopened.Entries();
        auto restoredDemo = std::find_if(restoredEntries.begin(), restoredEntries.end(),
            [&](const DemoLibrary::Entry &entry) { return entry.File == std::filesystem::weakly_canonical(demo); });
        Check(restoredDemo != restoredEntries.end() && !restoredDemo->IndexEnabled,
              "Per-demo index selection survives library reinitialization and folder refresh");
        auto restoredNested = std::find_if(restoredEntries.begin(), restoredEntries.end(),
            [&](const DemoLibrary::Entry &entry) { return entry.File == std::filesystem::weakly_canonical(nestedDemo); });
        Check(restoredNested != restoredEntries.end() &&
              restoredNested->SourceRoot == std::filesystem::weakly_canonical(nestedSourceDirectory),
              "The deepest source-root identity survives library restart and refresh");
    }

    const auto cacheFile = DemoLibrary::CacheStorage::CacheFile(cacheDirectory, demo);
    Check(std::filesystem::exists(cacheFile), "The cache writer produces the expected .didx file");
    WriteText(cacheFile, "truncated cache");
    DemoLibrary::Library corruptCache;
    corruptCache.Initialize(cacheDirectory);
    DemoTimeline::Index ignored;
    Check(!corruptCache.LoadCached(demo, ignored),
          "A truncated cache is rejected instead of being treated as a valid index");
}
} // namespace

int main()
{
    try
    {
        TemporaryDirectory temporary;
        TestBookmarks(temporary.Path);
        TestCollections(temporary.Path);
        TestCollectionSourceRootRelink(temporary.Path);
        TestLibraryFolderRelink(temporary.Path);
        TestDemoLibraryCache(temporary.Path);
        std::cout << "Demo storage tests passed (" << g_Checks << " checks).\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << "Demo storage test failed after " << g_Checks << " checks: " << error.what() << "\n";
        return 1;
    }
}
