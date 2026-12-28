/// @file TestModuleConfigs.cpp
/// @brief Edge-case, corrupt-JSON resilience, bounds, and fault-injection tests for ModuleConfigs.
#include <cmath>
#include <cstdint>
#include <limits>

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
using tfm::media::ScrapeOverwritePolicy;
using tfm::media::ScrapeSettings;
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

    b.movies.scrape.preferredScraper = "imdb";
    b.movies.renamerFolderPattern = "${title} [${year}]";
    b.movies.scrape.autoDownloadSubtitles = true;
    b.movies.scrape.subtitleLanguages = {"en", "el"};
    b.movies.minVideoSizeBytes = 1048576U;
    b.movies.enableStacking = false;
    b.movies.dataSources = {makeSrc(2U, "Movies \"4K\"", "D:/Movies", DataSourceKind::Movies, true, 42U)};

    b.tvShows.scrape.preferredScraper = "tmdb";
    b.tvShows.specialsFolderName = "Season 00";
    b.tvShows.renamerSeasonFolderPattern = "S${season02}";
    b.tvShows.dataSources = {makeSrc(3U, "TV", "D:/TV", DataSourceKind::TvShows, false, 99U)};

    b.music.scrape.preferredScraper = "discogs";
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

    EXPECT_EQ(loaded.movies.scrape.preferredScraper, "imdb");
    EXPECT_EQ(loaded.movies.renamerFolderPattern, "${title} [${year}]");
    EXPECT_TRUE(loaded.movies.scrape.autoDownloadSubtitles);
    EXPECT_EQ(loaded.movies.minVideoSizeBytes, 1048576U);
    EXPECT_FALSE(loaded.movies.enableStacking);
    ASSERT_EQ(loaded.movies.dataSources.size(), 1U);
    EXPECT_EQ(loaded.movies.dataSources[0].source.name, "Movies \"4K\"");

    EXPECT_EQ(loaded.tvShows.scrape.preferredScraper, "tmdb");
    EXPECT_EQ(loaded.tvShows.specialsFolderName, "Season 00");
    EXPECT_EQ(loaded.tvShows.renamerSeasonFolderPattern, "S${season02}");
    ASSERT_EQ(loaded.tvShows.dataSources.size(), 1U);
    EXPECT_FALSE(loaded.tvShows.dataSources[0].enabled);

    EXPECT_EQ(loaded.music.scrape.preferredScraper, "discogs");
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
    initial.movies.scrape.preferredScraper = "omdb";
    initial.tvShows.scrape.preferredScraper = "tmdb";
    initial.music.scrape.preferredScraper = "lastfm";
    ASSERT_EQ(ModuleConfigStore::saveAll(fs, "/cfg", "/cfg/data/backup", initial), FileError::Ok);

    // Corrupt movies.json and exceed max depth in music.json; leave tvShows.json valid.
    const std::string badMovies{"{\"version\": 1, \"scrape\": {\"preferredScraper\": \"unterminated"};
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
    EXPECT_EQ(loaded.movies.scrape.preferredScraper, "tmdb");
    EXPECT_EQ(loaded.music.scrape.preferredScraper, "musicbrainz");
    EXPECT_EQ(loaded.tvShows.scrape.preferredScraper, "tmdb");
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

TEST(ModuleConfigsTest, ScrapeSettingsModuleDefaultsAreDistinctAndComplete) {
    const MoviesConfig movies{};
    EXPECT_EQ(movies.scrape.preferredScraper, "tmdb");
    EXPECT_EQ(movies.scrape.fallbackScrapers,
              (std::vector<std::string>{"omdb", "imdb", "wikidata"}));
    EXPECT_EQ(movies.scrape.artworkScrapers, (std::vector<std::string>{"tmdb", "fanart"}));
    EXPECT_EQ(movies.scrape.subtitleScrapers, (std::vector<std::string>{"opensubtitles"}));
    EXPECT_EQ(movies.scrape.subtitleLanguages, (std::vector<std::string>{"en"}));
    EXPECT_EQ(movies.scrape.language, "en");
    EXPECT_EQ(movies.scrape.certificationCountry, "US");
    EXPECT_DOUBLE_EQ(movies.scrape.minMatchScore, 0.75);
    EXPECT_TRUE(movies.scrape.enableFallback);
    EXPECT_EQ(movies.scrape.overwritePolicy, ScrapeOverwritePolicy::KeepExisting);
    EXPECT_TRUE(movies.scrape.fetchAllRatings);
    EXPECT_FALSE(movies.scrape.capitalizeTitles);
    EXPECT_TRUE(movies.scrape.preferTextlessFanart);
    EXPECT_FALSE(movies.scrape.autoDownloadSubtitles);

    const TvShowsConfig tv{};
    EXPECT_EQ(tv.scrape.preferredScraper, "tvdb");
    EXPECT_EQ(tv.scrape.fallbackScrapers, (std::vector<std::string>{"tmdb", "nextepisode"}));
    EXPECT_EQ(tv.scrape.artworkScrapers, (std::vector<std::string>{"tvdb", "fanart", "tmdb"}));
    EXPECT_EQ(tv.scrape.subtitleScrapers, (std::vector<std::string>{"opensubtitles"}));
    EXPECT_EQ(tv.scrape.subtitleLanguages, (std::vector<std::string>{"en"}));

    const MusicConfig music{};
    EXPECT_EQ(music.scrape.preferredScraper, "musicbrainz");
    EXPECT_EQ(music.scrape.fallbackScrapers,
              (std::vector<std::string>{"theaudiodb", "discogs", "lastfm"}));
    EXPECT_EQ(music.scrape.artworkScrapers, (std::vector<std::string>{"theaudiodb", "fanart"}));
    EXPECT_TRUE(music.scrape.subtitleScrapers.empty());
    EXPECT_TRUE(music.scrape.subtitleLanguages.empty());
}

TEST(ModuleConfigsTest, ScrapeSettingsRoundTripsAllFieldsAndOmitsLegacyFlatKeys) {
    MoviesConfig cfg{};
    cfg.scrape.preferredScraper = "imdb";
    cfg.scrape.fallbackScrapers = {"tmdb", "omdb"};
    cfg.scrape.artworkScrapers = {"fanart"};
    cfg.scrape.subtitleScrapers = {"subdl"};
    cfg.scrape.trailerScrapers = {"hdtrailers"};
    cfg.scrape.language = "de";
    cfg.scrape.certificationCountry = "DE";
    cfg.scrape.releaseDateCountry = "GR";
    cfg.scrape.minMatchScore = 0.88;
    cfg.scrape.enableFallback = false;
    cfg.scrape.overwritePolicy = ScrapeOverwritePolicy::OverwriteSelected;
    cfg.scrape.fetchAllRatings = false;
    cfg.scrape.ratingSources = {"imdb", "rotten_tomatoes"};
    cfg.scrape.capitalizeTitles = true;
    cfg.scrape.enabledFields = {"title", "plot", "ratings"};
    cfg.scrape.artworkLanguages = {"de", "en"};
    cfg.scrape.preferTextlessFanart = false;
    cfg.scrape.subtitleLanguages = {"de", "el"};
    cfg.scrape.autoDownloadSubtitles = true;

    const std::string json{MoviesConfig::toJson(cfg)};
    EXPECT_NE(json.find("\"scrape\""), std::string::npos);
    EXPECT_EQ(json.find("\n  \"preferredScraper\""), std::string::npos);
    EXPECT_EQ(json.find("\n  \"fallbackScrapers\""), std::string::npos);
    EXPECT_EQ(json.find("\n  \"artworkScrapers\""), std::string::npos);
    EXPECT_EQ(json.find("\n  \"subtitleScrapers\""), std::string::npos);
    EXPECT_EQ(json.find("\n  \"subtitleLanguages\""), std::string::npos);
    EXPECT_EQ(json.find("\n  \"autoDownloadSubtitles\""), std::string::npos);

    MoviesConfig loaded{};
    ASSERT_TRUE(MoviesConfig::fromJson(json, loaded));
    EXPECT_EQ(loaded.scrape.preferredScraper, "imdb");
    EXPECT_EQ(loaded.scrape.fallbackScrapers, (std::vector<std::string>{"tmdb", "omdb"}));
    EXPECT_EQ(loaded.scrape.artworkScrapers, (std::vector<std::string>{"fanart"}));
    EXPECT_EQ(loaded.scrape.subtitleScrapers, (std::vector<std::string>{"subdl"}));
    EXPECT_EQ(loaded.scrape.trailerScrapers, (std::vector<std::string>{"hdtrailers"}));
    EXPECT_EQ(loaded.scrape.language, "de");
    EXPECT_EQ(loaded.scrape.certificationCountry, "DE");
    EXPECT_EQ(loaded.scrape.releaseDateCountry, "GR");
    EXPECT_DOUBLE_EQ(loaded.scrape.minMatchScore, 0.88);
    EXPECT_FALSE(loaded.scrape.enableFallback);
    EXPECT_EQ(loaded.scrape.overwritePolicy, ScrapeOverwritePolicy::OverwriteSelected);
    EXPECT_FALSE(loaded.scrape.fetchAllRatings);
    EXPECT_EQ(loaded.scrape.ratingSources,
              (std::vector<std::string>{"imdb", "rotten_tomatoes"}));
    EXPECT_TRUE(loaded.scrape.capitalizeTitles);
    EXPECT_EQ(loaded.scrape.enabledFields,
              (std::vector<std::string>{"title", "plot", "ratings"}));
    EXPECT_EQ(loaded.scrape.artworkLanguages, (std::vector<std::string>{"de", "en"}));
    EXPECT_FALSE(loaded.scrape.preferTextlessFanart);
    EXPECT_EQ(loaded.scrape.subtitleLanguages, (std::vector<std::string>{"de", "el"}));
    EXPECT_TRUE(loaded.scrape.autoDownloadSubtitles);
}

TEST(ModuleConfigsTest, ScrapeSettingsClampsMatchScoreAndHandlesPolicySlugs) {
    EXPECT_DOUBLE_EQ(ScrapeSettings::clampMatchScore(-0.5), 0.0);
    EXPECT_DOUBLE_EQ(ScrapeSettings::clampMatchScore(0.0), 0.0);
    EXPECT_DOUBLE_EQ(ScrapeSettings::clampMatchScore(0.5), 0.5);
    EXPECT_DOUBLE_EQ(ScrapeSettings::clampMatchScore(1.0), 1.0);
    EXPECT_DOUBLE_EQ(ScrapeSettings::clampMatchScore(1.5), 1.0);
    EXPECT_DOUBLE_EQ(ScrapeSettings::clampMatchScore(std::numeric_limits<double>::quiet_NaN()),
                     0.75);
    EXPECT_DOUBLE_EQ(ScrapeSettings::clampMatchScore(std::numeric_limits<double>::infinity()),
                     0.75);

    MoviesConfig low{};
    ASSERT_TRUE(MoviesConfig::fromJson(
        R"({"scrape":{"minMatchScore":-2.5,"overwritePolicy":"FORCE_OVERWRITE"}})", low));
    EXPECT_DOUBLE_EQ(low.scrape.minMatchScore, 0.0);
    EXPECT_EQ(low.scrape.overwritePolicy, ScrapeOverwritePolicy::ForceOverwrite);

    TvShowsConfig high{};
    ASSERT_TRUE(TvShowsConfig::fromJson(
        R"({"scrape":{"minMatchScore":9.0,"overwritePolicy":"Overwrite_Selected"}})", high));
    EXPECT_DOUBLE_EQ(high.scrape.minMatchScore, 1.0);
    EXPECT_EQ(high.scrape.overwritePolicy, ScrapeOverwritePolicy::OverwriteSelected);

    MusicConfig unknown{};
    ASSERT_TRUE(MusicConfig::fromJson(
        R"({"scrape":{"overwritePolicy":"unknown_mode"}})", unknown));
    EXPECT_EQ(unknown.scrape.overwritePolicy, ScrapeOverwritePolicy::KeepExisting);
    EXPECT_EQ(unknown.scrape.preferredScraper, "musicbrainz");
}

TEST(ModuleConfigsTest, RejectsMalformedScrapeObjectAndRecoversViaStore) {
    MoviesConfig mc{};
    EXPECT_FALSE(MoviesConfig::fromJson(R"({"scrape":"not-an-object"})", mc));
    EXPECT_FALSE(MoviesConfig::fromJson(R"({"scrape":[1,2,3]})", mc));
    EXPECT_FALSE(MoviesConfig::fromJson(R"({"scrape":{"minMatchScore":"0.5"}})", mc));
    EXPECT_FALSE(MoviesConfig::fromJson(R"({"scrape":{"enableFallback":"yes"}})", mc));
    EXPECT_FALSE(MoviesConfig::fromJson(R"({"scrape":{"fallbackScrapers":[42]}})", mc));
    EXPECT_FALSE(MoviesConfig::fromJson(R"({"scrape":{"trailerScrapers":"hdtrailers"}})", mc));

    // Legacy flat keys are ignored (no backward-compatibility shims).
    MoviesConfig ignoredLegacy{};
    ASSERT_TRUE(MoviesConfig::fromJson(R"({"version":1,"preferredScraper":"legacy"})",
                                       ignoredLegacy));
    EXPECT_EQ(ignoredLegacy.scrape.preferredScraper, "tmdb");

    // Corrupt scrape field triggers backup rotation and default recovery.
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/cfg"), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/cfg/movies.json", toBytes(R"({"scrape":123})")), FileError::Ok);
    ModuleConfigBundle loaded{};
    ModuleLoadReport report{};
    ModuleConfigStore::loadAll(fs, "/cfg", "/cfg/data/backup", loaded, report);
    ASSERT_EQ(report.recoveredFiles.size(), 1U);
    EXPECT_EQ(report.recoveredFiles[0], "movies.json");
    EXPECT_TRUE(fs.exists("/cfg/data/backup/movies.json.bak.1"));
    EXPECT_EQ(loaded.movies.scrape.preferredScraper, "tmdb");
}

TEST(ModuleConfigsTest, FieldProvidersRoundTripAndValidationBounds) {
    MoviesConfig cfg{};
    EXPECT_TRUE(cfg.scrape.fieldProviders.empty());
    cfg.scrape.fieldProviders["plot"] = {"tmdb", "imdb"};
    cfg.scrape.fieldProviders["ratings"] = {"imdb", "omdb"};

    const std::string json{MoviesConfig::toJson(cfg)};
    EXPECT_NE(json.find("\"fieldProviders\""), std::string::npos);

    MoviesConfig loaded{};
    ASSERT_TRUE(MoviesConfig::fromJson(json, loaded));
    ASSERT_EQ(loaded.scrape.fieldProviders.size(), 2U);
    EXPECT_EQ(loaded.scrape.fieldProviders["plot"],
              (std::vector<std::string>{"tmdb", "imdb"}));
    EXPECT_EQ(loaded.scrape.fieldProviders["ratings"],
              (std::vector<std::string>{"imdb", "omdb"}));

    // Malformed fieldProviders rejected cleanly.
    MoviesConfig bad{};
    EXPECT_FALSE(MoviesConfig::fromJson(R"({"scrape":{"fieldProviders":[]}})", bad));
    EXPECT_FALSE(MoviesConfig::fromJson(R"({"scrape":{"fieldProviders":{"plot":"tmdb"}}})", bad));
    EXPECT_FALSE(MoviesConfig::fromJson(R"({"scrape":{"fieldProviders":{"plot":[123]}}})", bad));
    EXPECT_FALSE(MoviesConfig::fromJson(R"({"scrape":{"fieldProviders":{"":["tmdb"]}}})", bad));

    // Oversized provider list (> 16) rejected.
    std::string tooMany{R"({"scrape":{"fieldProviders":{"plot":[)"};
    for (int i{0}; i < 17; ++i) {
        if (i > 0) {
            tooMany.push_back(',');
        }
        tooMany.append("\"p" + std::to_string(i) + "\"");
    }
    tooMany.append("]}}}");
    EXPECT_FALSE(MoviesConfig::fromJson(tooMany, bad));
}

} // namespace
