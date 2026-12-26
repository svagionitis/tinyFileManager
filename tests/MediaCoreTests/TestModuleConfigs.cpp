/// @file TestModuleConfigs.cpp
/// @brief Edge-case, corrupt-JSON resilience, bounds, and fault-injection tests for ModuleConfigs.
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "AppConfig.h"
#include "DataSourceRegistry.h"
#include "FileTypes.h"
#include "MediaScanSettings.h"
#include "MockFileSystem.h"
#include "ModuleConfigs.h"
#include "RenamerEngine.h"
#include "ScanSettings.h"

namespace {

using tfm::file::CompareVariant;
using tfm::file::ConcurrencyMode;
using tfm::file::ExactCompareStrategy;
using tfm::file::FileError;
using tfm::file::SymlinkPolicy;
using tfm::media::AppConfig;
using tfm::media::DataSourceKind;
using tfm::media::DataSourceRegistry;
using tfm::media::FilesConfig;
using tfm::media::ManagedDataSource;
using tfm::media::MediaId;
using tfm::media::ModuleConfigBundle;
using tfm::media::ModuleConfigStore;
using tfm::media::ModuleLoadReport;
using tfm::media::MoviesConfig;
using tfm::media::MusicConfig;
using tfm::media::MusicLayoutMode;
using tfm::media::TvShowsConfig;
using tfm::test::MockFileSystem;

[[nodiscard]] std::vector<std::uint8_t> toBytes(std::string_view text) {
    std::vector<std::uint8_t> out{};
    out.reserve(text.size());
    for (const char ch : text) {
        out.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return out;
}

ManagedDataSource makeSrc(std::uint64_t id, std::string name, std::string root,
                          DataSourceKind kind, bool enabled, std::size_t count) {
    ManagedDataSource ms{};
    ms.source.id = MediaId{id};
    ms.source.name = std::move(name);
    ms.source.rootPath = std::move(root);
    ms.source.kind = kind;
    ms.enabled = enabled;
    ms.lastItemCount = count;
    return ms;
}

TEST(TestModuleConfigs, RoundTripsAllFiveModuleJsonFilesAndRegistrySync) {
    ModuleConfigBundle b{};
    b.app.language = "el";
    b.app.uiTheme = "dark";
    b.app.ffmpegPath = "C:/tools/ffmpeg.exe";

    b.files.autoIndexMedia = false;
    b.files.renamerTemplate = "${name}_${ext}";
    b.files.scan.concurrencyMode = ConcurrencyMode::Fixed;
    b.files.scan.fixedParallelOps = 12U;
    b.files.scan.deviceOverrides["C:"] = 6U;
    b.files.scan.compareVariant = CompareVariant::FileContent;
    b.files.scan.exactCompareStrategy = ExactCompareStrategy::HashOnly;
    b.files.scan.mtimeToleranceMs = 5000;
    b.files.scan.symlinkPolicy = SymlinkPolicy::FollowDirect;
    b.files.scan.maxDepth = 16U;
    b.files.scan.includeHidden = true;
    b.files.scan.ignoreGlobs = {"*.tmp", "*.bak"};
    b.files.dataSources = {makeSrc(1U, "Docs", "D:/Docs", DataSourceKind::GenericFiles, true, 10U)};

    b.movies.preferredScraper = "imdb";
    b.movies.renamerFolderPattern = "${title} [${year}]";
    b.movies.autoDownloadSubtitles = true;
    b.movies.subtitleLanguages = {"en", "el"};
    b.movies.minVideoSizeBytes = 1048576U;
    b.movies.enableStacking = false;
    b.movies.dataSources = {makeSrc(2U, "Movies \"4K\"", "D:/Movies", DataSourceKind::Movies, true, 42U)};

    b.tvShows.preferredScraper = "tmdb";
    b.tvShows.specialsFolderName = "Season 00";
    b.tvShows.renamerSeasonFolderPattern = "S${season02}";
    b.tvShows.dataSources = {makeSrc(3U, "TV", "D:/TV", DataSourceKind::TvShows, false, 99U)};

    b.music.preferredScraper = "discogs";
    b.music.musicLayout = MusicLayoutMode::ArtistAlbumTrack;
    b.music.minAudioSizeBytes = 65536U;
    b.music.attachMusicSidecars = false;
    b.music.dataSources = {makeSrc(4U, "FLAC", "D:/Music", DataSourceKind::Music, true, 300U)};

    MockFileSystem fs{};
    ASSERT_EQ(ModuleConfigStore::saveAll(fs, "/cfg", "/cfg/data/backup", b), FileError::Ok);
    EXPECT_TRUE(fs.exists("/cfg/config.json"));
    EXPECT_TRUE(fs.exists("/cfg/files.json"));
    EXPECT_TRUE(fs.exists("/cfg/movies.json"));
    EXPECT_TRUE(fs.exists("/cfg/tvShows.json"));
    EXPECT_TRUE(fs.exists("/cfg/music.json"));

    ModuleConfigBundle loaded{};
    ModuleLoadReport report{};
    ModuleConfigStore::loadAll(fs, "/cfg", "/cfg/data/backup", loaded, report);
    EXPECT_TRUE(report.recoveredFiles.empty());

    EXPECT_EQ(loaded.app.language, "el");
    EXPECT_EQ(loaded.app.uiTheme, "dark");
    EXPECT_EQ(loaded.app.ffmpegPath, "C:/tools/ffmpeg.exe");

    EXPECT_FALSE(loaded.files.autoIndexMedia);
    EXPECT_EQ(loaded.files.renamerTemplate, "${name}_${ext}");
    EXPECT_EQ(loaded.files.scan.concurrencyMode, ConcurrencyMode::Fixed);
    EXPECT_EQ(loaded.files.scan.fixedParallelOps, 12U);
    EXPECT_EQ(loaded.files.scan.deviceOverrides["C:"], 6U);
    EXPECT_EQ(loaded.files.scan.compareVariant, CompareVariant::FileContent);
    EXPECT_EQ(loaded.files.scan.exactCompareStrategy, ExactCompareStrategy::HashOnly);
    EXPECT_EQ(loaded.files.scan.mtimeToleranceMs, 5000);
    EXPECT_EQ(loaded.files.scan.symlinkPolicy, SymlinkPolicy::FollowDirect);
    EXPECT_EQ(loaded.files.scan.maxDepth, 16U);
    EXPECT_TRUE(loaded.files.scan.includeHidden);
    ASSERT_EQ(loaded.files.scan.ignoreGlobs.size(), 2U);

    EXPECT_EQ(loaded.movies.preferredScraper, "imdb");
    EXPECT_EQ(loaded.movies.renamerFolderPattern, "${title} [${year}]");
    EXPECT_TRUE(loaded.movies.autoDownloadSubtitles);
    EXPECT_EQ(loaded.movies.minVideoSizeBytes, 1048576U);
    EXPECT_FALSE(loaded.movies.enableStacking);
    ASSERT_EQ(loaded.movies.dataSources.size(), 1U);
    EXPECT_EQ(loaded.movies.dataSources[0].source.name, "Movies \"4K\"");

    EXPECT_EQ(loaded.tvShows.preferredScraper, "tmdb");
    EXPECT_EQ(loaded.tvShows.specialsFolderName, "Season 00");
    EXPECT_EQ(loaded.tvShows.renamerSeasonFolderPattern, "S${season02}");
    ASSERT_EQ(loaded.tvShows.dataSources.size(), 1U);
    EXPECT_FALSE(loaded.tvShows.dataSources[0].enabled);

    EXPECT_EQ(loaded.music.preferredScraper, "discogs");
    EXPECT_EQ(loaded.music.musicLayout, MusicLayoutMode::ArtistAlbumTrack);
    EXPECT_EQ(loaded.music.minAudioSizeBytes, 65536U);
    EXPECT_FALSE(loaded.music.attachMusicSidecars);

    // Registry round-trip preserves all four module partitions.
    DataSourceRegistry reg{};
    ModuleConfigStore::rebuildRegistry(loaded, reg);
    EXPECT_EQ(reg.sources().size(), 4U);

    ModuleConfigBundle synced{};
    ModuleConfigStore::syncFromRegistry(reg, synced);
    EXPECT_EQ(synced.files.dataSources.size(), 1U);
    EXPECT_EQ(synced.movies.dataSources.size(), 1U);
    EXPECT_EQ(synced.tvShows.dataSources.size(), 1U);
    EXPECT_EQ(synced.music.dataSources.size(), 1U);
}

TEST(TestModuleConfigs, RecoversCorruptJsonToDefaultsAndRotatesBackupWithoutBreakingSiblings) {
    MockFileSystem fs{};
    ModuleConfigBundle initial{};
    initial.movies.preferredScraper = "omdb";
    initial.tvShows.preferredScraper = "tmdb";
    initial.music.preferredScraper = "lastfm";
    ASSERT_EQ(ModuleConfigStore::saveAll(fs, "/cfg", "/cfg/data/backup", initial), FileError::Ok);

    // Corrupt movies.json and exceed max depth in music.json; leave tvShows.json valid.
    const std::string badMovies{"{\"version\": 1, \"preferredScraper\": \"unterminated"};
    ASSERT_EQ(fs.writeAtomic("/cfg/movies.json", toBytes(badMovies)), FileError::Ok);

    std::string deepJson{"{\"unknown\":"};
    for (std::size_t i{0U}; i < 24U; ++i) {
        deepJson.append("{\"a\":");
    }
    deepJson.append("1");
    for (std::size_t i{0U}; i < 24U; ++i) {
        deepJson.push_back('}');
    }
    deepJson.push_back('}');
    ASSERT_EQ(fs.writeAtomic("/cfg/music.json", toBytes(deepJson)), FileError::Ok);

    ModuleConfigBundle loaded{};
    ModuleLoadReport report{};
    ModuleConfigStore::loadAll(fs, "/cfg", "/cfg/data/backup", loaded, report);

    ASSERT_EQ(report.recoveredFiles.size(), 2U);
    EXPECT_EQ(report.recoveredFiles[0], "movies.json");
    EXPECT_EQ(report.recoveredFiles[1], "music.json");
    EXPECT_TRUE(fs.exists("/cfg/data/backup/movies.json.bak.1"));
    EXPECT_TRUE(fs.exists("/cfg/data/backup/music.json.bak.1"));

    // Corrupt files fell back to clean defaults; healthy sibling tvShows.json loaded intact.
    EXPECT_EQ(loaded.movies.preferredScraper, "tmdb");
    EXPECT_EQ(loaded.music.preferredScraper, "musicbrainz");
    EXPECT_EQ(loaded.tvShows.preferredScraper, "tmdb");
}

TEST(TestModuleConfigs, ClampsOutOfRangeValuesSkipsUnknownKeysAndRejectsOversized) {
    FilesConfig fc{};
    EXPECT_TRUE(FilesConfig::fromJson(
        "{\"version\":1,\"futureObj\":{\"k\":[true,null,42]},"
        "\"scan\":{\"fixedParallelOps\":9999,\"mtimeToleranceMs\":9999999,\"maxDepth\":5000,"
        "\"deviceOverrides\":{\"D:\":0}}}",
        fc));
    EXPECT_EQ(fc.scan.fixedParallelOps, tfm::file::ScanSettings::kMaxParallelOps);
    EXPECT_EQ(fc.scan.mtimeToleranceMs, tfm::file::ScanSettings::kMaxMtimeToleranceMs);
    EXPECT_EQ(fc.scan.maxDepth, tfm::file::ScanSettings::kMaxDepthLimit);
    EXPECT_EQ(fc.scan.deviceOverrides["D:"], tfm::file::ScanSettings::kMinParallelOps);

    MoviesConfig mc{};
    const std::string huge(MoviesConfig::kMaxConfigBytes + 8U, ' ');
    EXPECT_FALSE(MoviesConfig::fromJson(huge, mc));
    TvShowsConfig tc{};
    EXPECT_FALSE(TvShowsConfig::fromJson("{bad", tc));
    MusicConfig muc{};
    EXPECT_FALSE(MusicConfig::fromJson("", muc));
}

TEST(TestModuleConfigs, DefaultRenamerPatternsRenderCleanlyInRenamerEngine) {
    tfm::file::RenameMetadata meta{};
    meta.title = "Inception";
    meta.showTitle = "Severance";
    meta.episodeTitle = "Good News About Hell";
    meta.artist = "Daft Punk";
    meta.album = "Discovery";
    meta.year = 2010U;
    meta.season = 1U;
    meta.episode = 1U;
    meta.track = 3U;
    meta.disc = 1U;

    std::string rendered{};
    const MoviesConfig movies{};
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate(
                  movies.renamerFolderPattern, meta, "mkv", rendered),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(rendered, "Inception (2010)");
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate(
                  movies.renamerFilePattern, meta, "mkv", rendered),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(rendered, "Inception (2010)");

    const TvShowsConfig tv{};
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate(
                  tv.renamerShowFolderPattern, meta, "mkv", rendered),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(rendered, "Severance (2010)");
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate(
                  tv.renamerSeasonFolderPattern, meta, "mkv", rendered),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(rendered, "Season 01");
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate(
                  tv.renamerEpisodeFilePattern, meta, "mkv", rendered),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(rendered, "Severance - S01E01 - Good News About Hell");

    const MusicConfig music{};
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate(
                  music.renamerArtistFolderPattern, meta, "flac", rendered),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(rendered, "Daft Punk");
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate(
                  music.renamerAlbumFolderPattern, meta, "flac", rendered),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(rendered, "Discovery (2010)");
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate(
                  music.renamerTrackFilePattern, meta, "flac", rendered),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(rendered, "03 - Inception");
}

TEST(ModuleConfigsTest, MoviesConfigSetArtworkPolicyRoundTripAndDefaults) {
    MoviesConfig cfg{};
    cfg.setArtworkFolder = "collections";
    cfg.setArtworkLayout = "FLAT-PREFIXED";
    cfg.setArtworkIdSuffix = "TMDB-CURLY";
    const std::string json{MoviesConfig::toJson(cfg)};

    MoviesConfig loaded{};
    ASSERT_TRUE(MoviesConfig::fromJson(json, loaded));
    EXPECT_EQ(loaded.setArtworkFolder, "collections");
    const tfm::media::SetArtworkPolicy pol{loaded.toSetArtworkPolicy()};
    EXPECT_EQ(pol.artworkFolder, "collections");
    EXPECT_EQ(pol.layout, tfm::media::SetArtworkLayout::FlatPrefixed);
    EXPECT_EQ(pol.idSuffix, tfm::media::SetIdSuffix::TmdbCurly);

    // Absent keys keep defaults; unknown slugs fall back safely.
    MoviesConfig fallback{};
    ASSERT_TRUE(MoviesConfig::fromJson(
        R"({"setArtworkLayout":"bogus","setArtworkIdSuffix":"invalid"})", fallback));
    const tfm::media::SetArtworkPolicy fbPol{fallback.toSetArtworkPolicy()};
    EXPECT_EQ(fbPol.artworkFolder, "movieset-artwork");
    EXPECT_EQ(fbPol.layout, tfm::media::SetArtworkLayout::KodiSubfolder);
    EXPECT_EQ(fbPol.idSuffix, tfm::media::SetIdSuffix::None);

    MoviesConfig bracket{};
    bracket.setArtworkIdSuffix = "tmdb-bracket";
    EXPECT_EQ(bracket.toSetArtworkPolicy().idSuffix, tfm::media::SetIdSuffix::TmdbBracket);
}

} // namespace
