/// @file TestLibraryWorkspace.cpp
/// @brief Edge-case, fault-injection, persistence, and concurrency tests for LibraryWorkspace.
#include <cstddef>
#include <cstdint>

#include <atomic>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "FileTypes.h"
#include "LibraryWorkspace.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "MockFileSystem.h"
#include "RenameJournal.h"
#include "TaskTracker.h"
#include "TempFileCleaner.h"

namespace {

using tfm::file::FileError;
using tfm::file::TaskInfo;
using tfm::file::TaskState;
using tfm::media::DataSourceKind;
using tfm::media::LibraryWorkspace;
using tfm::media::Movie;
using tfm::media::Song;
using tfm::media::TvShow;
using tfm::media::WorkspaceDrainResult;
using tfm::test::MockFileSystem;

void writeFile(MockFileSystem& fs,
               std::string_view dir,
               std::string_view fullPath,
               std::string_view content) {
    ASSERT_EQ(fs.createDirs(dir), FileError::Ok);
    std::vector<std::uint8_t> bytes{};
    bytes.reserve(content.size());
    for (char ch : content) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    ASSERT_EQ(fs.writeAtomic(fullPath, bytes), FileError::Ok);
}

TEST(TestLibraryWorkspace, SourceCrudAndValidationEdgeCases) {
    MockFileSystem fs{};
    LibraryWorkspace ws{fs, ""};

    EXPECT_FALSE(ws.addSource("", DataSourceKind::GenericFiles));
    EXPECT_FALSE(ws.addSource("   \t  ", DataSourceKind::GenericFiles));
    const std::string nulPath{"/bad\0dir", 8U};
    EXPECT_FALSE(ws.addSource(nulPath, DataSourceKind::Movies));

    EXPECT_TRUE(ws.addSource("  /movies  ", DataSourceKind::Movies));
    EXPECT_FALSE(ws.addSource("/movies", DataSourceKind::Movies));
    ASSERT_EQ(ws.sources().size(), 1U);
    EXPECT_EQ(ws.sources()[0U].source.rootPath, "/movies");

    EXPECT_FALSE(ws.toggleSource(99U));
    EXPECT_FALSE(ws.removeSource(99U));
    EXPECT_TRUE(ws.toggleSource(0U));
    EXPECT_FALSE(ws.sources()[0U].enabled);
    EXPECT_EQ(ws.scanAllSources(), 0U);
    EXPECT_FALSE(ws.scanExactDups());

    EXPECT_TRUE(ws.removeSource(0U));
    EXPECT_TRUE(ws.sources().empty());
}

TEST(TestLibraryWorkspace, EventNotifierAndTaskObserverFireWithoutDeadlock) {
    MockFileSystem fs{};
    writeFile(fs, "/lib/movies/Dune (2021)", "/lib/movies/Dune (2021)/Dune (2021).mkv",
              "DUNE_VIDEO_BYTES");

    LibraryWorkspace ws{fs, ""};
    ASSERT_TRUE(ws.addSource("/lib/movies", DataSourceKind::Movies));

    std::atomic<std::uint32_t> eventCount{0U};
    std::atomic<std::uint32_t> taskObsCount{0U};

    // Calling setEventNotifier / tasksSnapshot from inside the notifier must not deadlock.
    ws.setEventNotifier([&ws, &eventCount]() {
        eventCount.fetch_add(1U, std::memory_order_relaxed);
        static_cast<void>(ws.tasksSnapshot());
    });
    ws.setTaskObserver(
        [&taskObsCount]() { taskObsCount.fetch_add(1U, std::memory_order_relaxed); });

    ASSERT_EQ(ws.scanAllSources(), 1U);
    ws.waitIdle();

    EXPECT_GE(eventCount.load(std::memory_order_relaxed), 1U);
    EXPECT_GE(taskObsCount.load(std::memory_order_relaxed), 1U);

    const WorkspaceDrainResult drained{ws.drainCompleted()};
    EXPECT_TRUE(drained.catalogChanged);
    EXPECT_EQ(ws.movies().size(), 1U);
}

TEST(TestLibraryWorkspace, ReplaceMoviesShowsSongsPersistsUserEditsAcrossReload) {
    MockFileSystem fs{};
    writeFile(fs, "/m/Arrival (2016)", "/m/Arrival (2016)/Arrival (2016).mkv", "MOVIE_BYTES");
    writeFile(fs, "/t/Dark/Season 01", "/t/Dark/Season 01/Dark S01E01.mkv", "EPISODE_BYTES");
    writeFile(fs, "/s/Artist/Album", "/s/Artist/Album/01 - Track.flac", "AUDIO_BYTES");

    {
        LibraryWorkspace ws1{fs, "/cfg"};
        static_cast<void>(ws1.loadCatalog());
        ASSERT_TRUE(ws1.addSource("/m", DataSourceKind::Movies));
        ASSERT_TRUE(ws1.addSource("/t", DataSourceKind::TvShows));
        ASSERT_TRUE(ws1.addSource("/s", DataSourceKind::Music));
        ASSERT_EQ(ws1.scanAllSources(), 3U);
        ws1.waitIdle();
        static_cast<void>(ws1.drainCompleted());

        ASSERT_EQ(ws1.movies().size(), 1U);
        ASSERT_EQ(ws1.shows().size(), 1U);
        ASSERT_EQ(ws1.songs().size(), 1U);

        std::vector<Movie> movies{ws1.movies()};
        movies[0U].watched = true;
        movies[0U].playCount = 3U;
        ws1.replaceMovies(movies);

        std::vector<TvShow> shows{ws1.shows()};
        shows[0U].tags.push_back("sci-fi");
        ws1.replaceShows(shows);

        std::vector<Song> songs{ws1.songs()};
        songs[0U].playCount = 7U;
        ws1.replaceSongs(songs);
    }

    {
        LibraryWorkspace ws2{fs, "/cfg"};
        const WorkspaceDrainResult loaded{ws2.loadCatalog()};
        EXPECT_TRUE(loaded.catalogChanged);
        ASSERT_EQ(ws2.movies().size(), 1U);
        EXPECT_TRUE(ws2.movies()[0U].watched);
        EXPECT_EQ(ws2.movies()[0U].playCount, 3U);
        ASSERT_EQ(ws2.shows().size(), 1U);
        ASSERT_EQ(ws2.shows()[0U].tags.size(), 1U);
        EXPECT_EQ(ws2.shows()[0U].tags[0U], "sci-fi");
        ASSERT_EQ(ws2.songs().size(), 1U);
        EXPECT_EQ(ws2.songs()[0U].playCount, 7U);
    }
}

TEST(TestLibraryWorkspace, SetDataDirSwitchesRootsAndRecoversCorruptConfig) {
    MockFileSystem fs{};
    writeFile(fs, "/cfg_bad", "/cfg_bad/files.json", "{ NOT VALID JSON !!!");

    LibraryWorkspace ws{fs, ""};
    EXPECT_TRUE(ws.configPath().empty());
    EXPECT_TRUE(ws.catalogDbPath().empty());

    const WorkspaceDrainResult badRes{ws.setDataDir("  /cfg_bad  ")};
    EXPECT_EQ(ws.configPath(), "/cfg_bad/config.json");
    EXPECT_EQ(ws.catalogDbPath(), "/cfg_bad/catalog.sqlite");
    EXPECT_EQ(ws.dataDir(), "/cfg_bad");
    EXPECT_FALSE(badRes.recoveredConfigs.empty());

    const WorkspaceDrainResult cleanRes{ws.setDataDir("")};
    EXPECT_TRUE(cleanRes.sourcesChanged);
    EXPECT_TRUE(ws.configPath().empty());
    EXPECT_TRUE(ws.sources().empty());
}

TEST(TestLibraryWorkspace, StorageDrillBoundariesAndUnreadableRootFault) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/denied"), FileError::Ok);
    fs.setDirError("/denied", FileError::PermissionDenied);

    LibraryWorkspace ws{fs, ""};
    EXPECT_FALSE(ws.drillDownStorage(0U));
    EXPECT_FALSE(ws.drillUpStorage());

    // Permission-denied root skips unreadable dir cleanly without crashing.
    ASSERT_TRUE(ws.addSource("/denied", DataSourceKind::GenericFiles));
    ASSERT_EQ(ws.scanAllSources(), 1U);
    ws.waitIdle();
    static_cast<void>(ws.drainCompleted());
    EXPECT_TRUE(ws.files().empty());

    // Nonexistent root fails scan cleanly and marks the task Failed.
    ASSERT_TRUE(ws.removeSource(0U));
    ASSERT_TRUE(ws.addSource("/does_not_exist_root", DataSourceKind::GenericFiles));
    ASSERT_EQ(ws.scanAllSources(), 1U);
    ws.waitIdle();
    static_cast<void>(ws.drainCompleted());

    const std::vector<TaskInfo> tasks{ws.tasksSnapshot()};
    ASSERT_EQ(tasks.size(), 2U);
    EXPECT_EQ(tasks[1U].state, TaskState::Failed);
    EXPECT_TRUE(ws.files().empty());
}

TEST(TestLibraryWorkspace, CancelMidScanAndDestroyWhileScanningAreSafe) {
    MockFileSystem fs{};
    writeFile(fs, "/slow/a", "/slow/a/file1.bin", "PAYLOAD_A");
    writeFile(fs, "/slow/b", "/slow/b/file2.bin", "PAYLOAD_B");
    fs.setListDirDelayMs(10U);

    {
        LibraryWorkspace ws{fs, ""};
        ASSERT_TRUE(ws.addSource("/slow", DataSourceKind::GenericFiles));
        ASSERT_EQ(ws.scanAllSources(), 1U);
        ws.cancelAllTasks();
        ws.waitIdle();
        const std::vector<TaskInfo> tasks{ws.tasksSnapshot()};
        ASSERT_EQ(tasks.size(), 1U);
        EXPECT_TRUE((tasks[0U].state == TaskState::Cancelled) ||
                    (tasks[0U].state == TaskState::Completed));
    }

    // Destructor must cleanly cancel and join an in-flight scan without UAF or hang.
    {
        LibraryWorkspace ws{fs, ""};
        ASSERT_TRUE(ws.addSource("/slow", DataSourceKind::GenericFiles));
        ASSERT_EQ(ws.scanAllSources(), 1U);
    }
}

TEST(TestLibraryWorkspace, FailedScanNotifiesAndReportsStatusAndTildeExpansion) {
    // Tilde expansion edge cases.
    EXPECT_EQ(LibraryWorkspace::expandHomePath("~", "/mnt/alice"), "/mnt/alice");
    EXPECT_EQ(LibraryWorkspace::expandHomePath("~/Videos", "/mnt/alice"), "/mnt/alice/Videos");
    EXPECT_EQ(LibraryWorkspace::expandHomePath("~/Videos", "/mnt/alice/"), "/mnt/alice/Videos");
    EXPECT_EQ(LibraryWorkspace::expandHomePath("~bob/Videos", "/mnt/alice"), "~bob/Videos");
    EXPECT_EQ(LibraryWorkspace::expandHomePath("/abs/path", "/mnt/alice"), "/abs/path");
    EXPECT_EQ(LibraryWorkspace::expandHomePath("~/Videos", ""), "~/Videos");

    // Failed scan must invoke eventNotifier and return a clear failure status in drainCompleted().
    MockFileSystem fs{};
    LibraryWorkspace ws{fs, ""};
    std::atomic<std::uint32_t> notifyCount{0U};
    ws.setEventNotifier(
        [&notifyCount]() { notifyCount.fetch_add(1U, std::memory_order_relaxed); });

    ASSERT_TRUE(ws.addSource("/missing_source_root", DataSourceKind::GenericFiles));
    ASSERT_EQ(ws.scanAllSources(), 1U);
    ws.waitIdle();

    EXPECT_GE(notifyCount.load(std::memory_order_relaxed), 1U);
    const WorkspaceDrainResult drained{ws.drainCompleted()};
    EXPECT_NE(drained.statusText.find("Scan failed"), std::string::npos);
    EXPECT_NE(drained.statusText.find("/missing_source_root"), std::string::npos);
    EXPECT_NE(drained.statusText.find("NotFound"), std::string::npos);
}

TEST(TestLibraryWorkspace, StartupSweepsStaleTempFilesAndRecoversPendingJournal) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/ws_rec/data"), FileError::Ok);
    ASSERT_EQ(fs.createDirs("/ws_rec_lib"), FileError::Ok);

    // Seed stale temp orphans in both configDir and dataDir (mtime = 1000 ms, > 1h old vs now).
    fs.setClockMs(1000);
    writeFile(fs, "/ws_rec", "/ws_rec/.tfm-tmp-999991-1", "stale_cfg_tmp");
    writeFile(fs, "/ws_rec/data", "/ws_rec/data/.tfm-tmp-999992-2", "stale_data_tmp");
    writeFile(fs, "/ws_rec/data", "/ws_rec/data/.tmmignore", "keep_me");

    // Seed an interrupted batch rename: file 1 already moved, file 2 not yet moved.
    writeFile(fs, "/ws_rec_lib", "/ws_rec_lib/new1.mkv", "m1");
    writeFile(fs, "/ws_rec_lib", "/ws_rec_lib/old2.mkv", "m2");
    tfm::file::RenameJournal pending{};
    pending.moves.push_back(tfm::file::RenameJournalEntry{"/ws_rec_lib/old1.mkv", "/ws_rec_lib/new1.mkv"});
    pending.moves.push_back(tfm::file::RenameJournalEntry{"/ws_rec_lib/old2.mkv", "/ws_rec_lib/new2.mkv"});
    const std::string jPath{tfm::file::RenameJournalStore::defaultPath("/ws_rec/data")};
    ASSERT_EQ(tfm::file::RenameJournalStore::save(fs, jPath, pending), FileError::Ok);

    // Persistence-disabled workspace returns empty journal and zero-op sweep.
    LibraryWorkspace emptyWs{fs, ""};
    EXPECT_TRUE(emptyWs.pendingRenameJournalPath().empty());
    EXPECT_EQ(emptyWs.sweepOrphanTempFiles().removedFiles, 0U);
    const tfm::file::RecoveryReport noJournal{
        emptyWs.recoverRenameJournal(tfm::file::JournalRecoveryMode::Rollback)};
    EXPECT_FALSE(noJournal.foundJournal);
    EXPECT_FALSE(noJournal.ok);

    // Startup loadCatalog() sweeps both stale temp files and detects the pending journal.
    LibraryWorkspace ws{fs, "/ws_rec"};
    const WorkspaceDrainResult loaded{ws.loadCatalog()};
    EXPECT_EQ(loaded.sweptTempFiles, 2U);
    EXPECT_EQ(loaded.sweptTempBytes, 27U);
    EXPECT_FALSE(fs.exists("/ws_rec/.tfm-tmp-999991-1"));
    EXPECT_FALSE(fs.exists("/ws_rec/data/.tfm-tmp-999992-2"));
    EXPECT_TRUE(fs.exists("/ws_rec/data/.tmmignore"));
    EXPECT_EQ(loaded.pendingRenameJournal, jPath);
    EXPECT_EQ(ws.pendingRenameJournalPath(), jPath);
    EXPECT_NE(loaded.statusText.find("Pending rename journal"), std::string::npos);

    // Rollback via LibraryWorkspace restores old1.mkv and removes the journal.
    const tfm::file::RecoveryReport rolled{
        ws.recoverRenameJournal(tfm::file::JournalRecoveryMode::Rollback)};
    EXPECT_TRUE(rolled.ok);
    EXPECT_TRUE(rolled.foundJournal);
    EXPECT_EQ(rolled.reverted, 1U);
    EXPECT_EQ(rolled.conflicts, 0U);
    EXPECT_TRUE(ws.pendingRenameJournalPath().empty());
    EXPECT_TRUE(fs.exists("/ws_rec_lib/old1.mkv"));
    EXPECT_FALSE(fs.exists("/ws_rec_lib/new1.mkv"));

    // Conflict preservation: if both from and to exist during Resume, journal stays on disk.
    writeFile(fs, "/ws_rec_lib", "/ws_rec_lib/new2.mkv", "collision");
    ASSERT_EQ(tfm::file::RenameJournalStore::save(fs, jPath, pending), FileError::Ok);
    const tfm::file::RecoveryReport conflicted{
        ws.recoverRenameJournal(tfm::file::JournalRecoveryMode::Resume)};
    EXPECT_FALSE(conflicted.ok);
    EXPECT_EQ(conflicted.conflicts, 1U);
    EXPECT_EQ(ws.pendingRenameJournalPath(), jPath);
}

} // namespace
