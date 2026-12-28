/// @file ModuleConfigs.h
/// @brief tinyMediaManager-style per-module JSON configuration files (`files.json`, `movies.json`, `tvShows.json`, `music.json`).
#pragma once

#include <cstddef>
#include <cstdint>

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "AppConfig.h"
#include "DataSourceRegistry.h"
#include "FileTypes.h"
#include "IFileSystem.h"
#include "MediaScanSettings.h"
#include "MovieSetArtwork.h"
#include "NfoNamingPolicy.h"
#include "ScanSettings.h"

namespace tfm::media {

/// @enum ScrapeOverwritePolicy
/// @brief Controls how scraped metadata merges into existing entity fields.
enum class ScrapeOverwritePolicy : std::uint8_t {
    KeepExisting = 0U,   ///< Only fill empty fields (safe default).
    OverwriteSelected,   ///< Overwrite fields enabled in enabledFields.
    ForceOverwrite       ///< Replace all scraped fields unconditionally.
};

/// @struct ScrapeSettings
/// @brief Common scraping policy shared by MoviesConfig, TvShowsConfig, and MusicConfig.
struct ScrapeSettings final {
    std::string preferredScraper{};
    std::vector<std::string> fallbackScrapers{};
    std::vector<std::string> artworkScrapers{};
    std::vector<std::string> subtitleScrapers{};
    std::vector<std::string> trailerScrapers{};

    std::string language{"en"};
    std::string certificationCountry{"US"};
    std::string releaseDateCountry{};
    double minMatchScore{0.75};
    bool enableFallback{true};
    ScrapeOverwritePolicy overwritePolicy{ScrapeOverwritePolicy::KeepExisting};

    bool fetchAllRatings{true};
    std::vector<std::string> ratingSources{};
    bool capitalizeTitles{false};
    std::vector<std::string> enabledFields{};

    std::vector<std::string> artworkLanguages{"en"};
    bool preferTextlessFanart{true};
    std::vector<std::string> subtitleLanguages{"en"};
    bool autoDownloadSubtitles{false};

    /// @brief Optional per-field ordered provider overrides keyed by ScrapeFieldMask key.
    std::map<std::string, std::vector<std::string>, std::less<>> fieldProviders{};

    /// @brief Clamp match score into [0.0, 1.0] (non-finite values map to 0.75).
    [[nodiscard]] static double clampMatchScore(double score) noexcept;

    /// @brief Default ScrapeSettings for MoviesConfig.
    [[nodiscard]] static ScrapeSettings defaultMovies();

    /// @brief Default ScrapeSettings for TvShowsConfig.
    [[nodiscard]] static ScrapeSettings defaultTvShows();

    /// @brief Default ScrapeSettings for MusicConfig.
    [[nodiscard]] static ScrapeSettings defaultMusic();
};

/// @struct FilesConfig
/// @brief Persistent JSON configuration for the Files tab (`files.json`).
struct FilesConfig final {
    static constexpr std::uint32_t kCurrentVersion{1U};
    static constexpr std::size_t kMaxConfigBytes{1024U * 1024U};

    std::uint32_t version{kCurrentVersion};
    std::vector<ManagedDataSource> dataSources{};
    bool autoIndexMedia{true};
    std::string renamerTemplate{"${name}"};
    tfm::file::ScanSettings scan{};

    /// @brief Serialize FilesConfig to formatted UTF-8 JSON.
    [[nodiscard]] static std::string toJson(const FilesConfig& cfg);

    /// @brief Parse FilesConfig from UTF-8 JSON with bounds & depth checks.
    [[nodiscard]] static bool fromJson(std::string_view jsonText, FilesConfig& outCfg);

    /// @brief Load FilesConfig from filePath (missing file -> default Ok).
    [[nodiscard]] static tfm::file::FileError load(const tfm::file::IFileSystem& fs,
                                                   std::string_view filePath,
                                                   FilesConfig& outCfg);

    /// @brief Atomically persist FilesConfig as JSON.
    [[nodiscard]] static tfm::file::FileError save(tfm::file::IFileSystem& fs,
                                                   std::string_view filePath,
                                                   const FilesConfig& cfg);
};

/// @struct MoviesConfig
/// @brief Persistent JSON configuration for the Movies tab (`movies.json`).
struct MoviesConfig final {
    static constexpr std::uint32_t kCurrentVersion{1U};
    static constexpr std::size_t kMaxConfigBytes{1024U * 1024U};

    std::uint32_t version{kCurrentVersion};
    std::vector<ManagedDataSource> dataSources{};
    ScrapeSettings scrape{ScrapeSettings::defaultMovies()};

    std::string nfoFormat{"kodi"};
    std::string nfoFilename{"<stem>.nfo"};
    std::vector<std::string> nfoFilenames{"<stem>.nfo"};
    std::string discNfoPlacement{"disc-subfolder"};
    bool skipGenericNfoMultiMovie{true};
    bool parseNfoOnScan{true};

    std::string renamerFolderPattern{"${title} (${year})"};
    std::string renamerFilePattern{"${title} (${year})"};

    std::string posterTemplate{"poster.jpg"};
    std::string fanartTemplate{"fanart.jpg"};
    std::string trailerTemplate{"${stem}-trailer.strm"};
    std::string setArtworkFolder{"movieset-artwork"};
    std::string setArtworkLayout{"kodi-subfolder"};
    std::string setArtworkIdSuffix{"none"};
    bool cacheActorThumbs{false};

    std::uint64_t minVideoSizeBytes{0U};
    bool enableStacking{true};
    bool detectDiscFolders{true};
    bool ignoreSamples{true};
    bool probeMediaOnScan{true};
    std::vector<std::string> extrasFolderNames{
        "extras", "extra", "featurettes", "behind the scenes",
        "deleted scenes", "interviews", "bonus"};
    std::vector<std::string> trailerFolderNames{"trailers", "trailer"};
    std::vector<std::string> subtitleFolderNames{"subs", "subtitles", "sub"};
    std::vector<std::string> artworkFolderNames{
        "extrafanart", "extrathumbs", "artwork", "scans", "covers"};
    std::vector<std::string> cleanTitleTokens{
        "2160p", "1080p", "720p", "4k", "bluray", "web-dl",
        "webrip", "x264", "x265", "hevc", "hdr", "remux"};

    /// @brief Build a MediaScanSettings view for MediaLibraryIndexer::indexMovies().
    [[nodiscard]] MediaScanSettings toMediaScanSettings() const;

    /// @brief Build an NfoNamingPolicy from configured NFO filenames and disc placement.
    [[nodiscard]] NfoNamingPolicy toNfoNamingPolicy() const;

    /// @brief Build a SetArtworkPolicy from configured collection artwork fields.
    [[nodiscard]] SetArtworkPolicy toSetArtworkPolicy() const;

    /// @brief Copy relevant grouping/scanner fields from MediaScanSettings.
    void applyMediaScanSettings(const MediaScanSettings& s);

    /// @brief Serialize MoviesConfig to formatted UTF-8 JSON.
    [[nodiscard]] static std::string toJson(const MoviesConfig& cfg);

    /// @brief Parse MoviesConfig from UTF-8 JSON with bounds & depth checks.
    [[nodiscard]] static bool fromJson(std::string_view jsonText, MoviesConfig& outCfg);

    /// @brief Load MoviesConfig from filePath (missing file -> default Ok).
    [[nodiscard]] static tfm::file::FileError load(const tfm::file::IFileSystem& fs,
                                                   std::string_view filePath,
                                                   MoviesConfig& outCfg);

    /// @brief Atomically persist MoviesConfig as JSON.
    [[nodiscard]] static tfm::file::FileError save(tfm::file::IFileSystem& fs,
                                                   std::string_view filePath,
                                                   const MoviesConfig& cfg);
};

/// @struct TvShowsConfig
/// @brief Persistent JSON configuration for the TV Shows tab (`tvShows.json`).
struct TvShowsConfig final {
    static constexpr std::uint32_t kCurrentVersion{1U};
    static constexpr std::size_t kMaxConfigBytes{1024U * 1024U};

    std::uint32_t version{kCurrentVersion};
    std::vector<ManagedDataSource> dataSources{};
    ScrapeSettings scrape{ScrapeSettings::defaultTvShows()};

    std::string nfoFormat{"kodi"};
    std::string showNfoFilename{"tvshow.nfo"};
    std::string episodeNfoFilename{"<stem>.nfo"};
    bool parseNfoOnScan{true};

    std::string renamerShowFolderPattern{"${showTitle} (${year})"};
    std::string renamerSeasonFolderPattern{"Season ${season02}"};
    std::string renamerEpisodeFilePattern{"${showTitle} - S${season02}E${episode02} - ${episodeTitle}"};
    std::string specialsFolderName{"Specials"};

    std::string posterTemplate{"poster.jpg"};
    std::string fanartTemplate{"fanart.jpg"};
    bool cacheActorThumbs{false};

    std::uint64_t minVideoSizeBytes{0U};
    bool ignoreSamples{true};
    bool probeMediaOnScan{true};
    std::vector<std::string> subtitleFolderNames{"subs", "subtitles", "sub"};
    std::vector<std::string> artworkFolderNames{
        "extrafanart", "extrathumbs", "artwork", "scans", "covers"};
    std::vector<std::string> cleanTitleTokens{
        "2160p", "1080p", "720p", "4k", "bluray", "web-dl",
        "webrip", "x264", "x265", "hevc", "hdr", "remux"};

    /// @brief Build a MediaScanSettings view for MediaLibraryIndexer::indexTvShows().
    [[nodiscard]] MediaScanSettings toMediaScanSettings() const;

    /// @brief Copy relevant grouping/scanner fields from MediaScanSettings.
    void applyMediaScanSettings(const MediaScanSettings& s);

    /// @brief Serialize TvShowsConfig to formatted UTF-8 JSON.
    [[nodiscard]] static std::string toJson(const TvShowsConfig& cfg);

    /// @brief Parse TvShowsConfig from UTF-8 JSON with bounds & depth checks.
    [[nodiscard]] static bool fromJson(std::string_view jsonText, TvShowsConfig& outCfg);

    /// @brief Load TvShowsConfig from filePath (missing file -> default Ok).
    [[nodiscard]] static tfm::file::FileError load(const tfm::file::IFileSystem& fs,
                                                   std::string_view filePath,
                                                   TvShowsConfig& outCfg);

    /// @brief Atomically persist TvShowsConfig as JSON.
    [[nodiscard]] static tfm::file::FileError save(tfm::file::IFileSystem& fs,
                                                   std::string_view filePath,
                                                   const TvShowsConfig& cfg);
};

/// @struct MusicConfig
/// @brief Persistent JSON configuration for the Music tab (`music.json`).
struct MusicConfig final {
    static constexpr std::uint32_t kCurrentVersion{1U};
    static constexpr std::size_t kMaxConfigBytes{1024U * 1024U};

    std::uint32_t version{kCurrentVersion};
    std::vector<ManagedDataSource> dataSources{};
    ScrapeSettings scrape{ScrapeSettings::defaultMusic()};

    bool parseNfoOnScan{true};

    std::string renamerArtistFolderPattern{"${artist}"};
    std::string renamerAlbumFolderPattern{"${album} (${year})"};
    std::string renamerTrackFilePattern{"${track02} - ${title}"};

    std::string coverTemplate{"cover.jpg"};

    MusicLayoutMode musicLayout{MusicLayoutMode::Auto};
    std::uint64_t minAudioSizeBytes{0U};
    bool attachMusicSidecars{true};
    bool probeMediaOnScan{true};
    std::vector<std::string> artworkFolderNames{
        "extrafanart", "extrathumbs", "artwork", "scans", "covers"};
    std::vector<std::string> cleanTitleTokens{
        "2160p", "1080p", "720p", "4k", "bluray", "web-dl",
        "webrip", "x264", "x265", "hevc", "hdr", "remux"};

    /// @brief Build a MediaScanSettings view for MediaLibraryIndexer::indexMusic().
    [[nodiscard]] MediaScanSettings toMediaScanSettings() const;

    /// @brief Copy relevant grouping/scanner fields from MediaScanSettings.
    void applyMediaScanSettings(const MediaScanSettings& s);

    /// @brief Serialize MusicConfig to formatted UTF-8 JSON.
    [[nodiscard]] static std::string toJson(const MusicConfig& cfg);

    /// @brief Parse MusicConfig from UTF-8 JSON with bounds & depth checks.
    [[nodiscard]] static bool fromJson(std::string_view jsonText, MusicConfig& outCfg);

    /// @brief Load MusicConfig from filePath (missing file -> default Ok).
    [[nodiscard]] static tfm::file::FileError load(const tfm::file::IFileSystem& fs,
                                                   std::string_view filePath,
                                                   MusicConfig& outCfg);

    /// @brief Atomically persist MusicConfig as JSON.
    [[nodiscard]] static tfm::file::FileError save(tfm::file::IFileSystem& fs,
                                                   std::string_view filePath,
                                                   const MusicConfig& cfg);
};

/// @struct ModuleConfigBundle
/// @brief Aggregated in-memory bundle of all five modular JSON configuration files.
struct ModuleConfigBundle final {
    AppConfig app{};
    FilesConfig files{};
    MoviesConfig movies{};
    TvShowsConfig tvShows{};
    MusicConfig music{};
};

/// @struct ModuleLoadReport
/// @brief Diagnostic report returned by ModuleConfigStore::loadAll().
struct ModuleLoadReport final {
    /// @brief Basenames of corrupt JSON files that were rotated to backup and reset to defaults.
    std::vector<std::string> recoveredFiles{};
};

/// @class ModuleConfigStore
/// @brief Coordinator for loading, corrupt-file recovery, atomic backup-rotated saving, and registry sync.
class ModuleConfigStore final {
public:
    static constexpr std::string_view kAppFile{"config.json"};
    static constexpr std::string_view kFilesFile{"files.json"};
    static constexpr std::string_view kMoviesFile{"movies.json"};
    static constexpr std::string_view kTvShowsFile{"tvShows.json"};
    static constexpr std::string_view kMusicFile{"music.json"};

    /// @brief Load all five JSON configs with independent corrupt-JSON recovery to defaults.
    /// @param[in,out] fs Filesystem seam (non-const to rotate corrupt files into backupDir).
    /// @param[in] configDir Directory holding config.json, files.json, movies.json, tvShows.json, music.json.
    /// @param[in] backupDir Directory for BackupRotator copies (e.g. `<configDir>/data/backup`).
    /// @param[out] outBundle Populated bundle.
    /// @param[out] outReport Lists any corrupt files recovered to defaults.
    static void loadAll(tfm::file::IFileSystem& fs,
                        std::string_view configDir,
                        std::string_view backupDir,
                        ModuleConfigBundle& outBundle,
                        ModuleLoadReport& outReport);

    /// @brief Save all five JSON configs atomically with backup rotation.
    [[nodiscard]] static tfm::file::FileError saveAll(tfm::file::IFileSystem& fs,
                                                      std::string_view configDir,
                                                      std::string_view backupDir,
                                                      const ModuleConfigBundle& bundle);

    /// @brief Save global `config.json` atomically with backup rotation.
    [[nodiscard]] static tfm::file::FileError saveApp(tfm::file::IFileSystem& fs,
                                                      std::string_view configDir,
                                                      std::string_view backupDir,
                                                      const AppConfig& cfg);

    /// @brief Save `files.json` atomically with backup rotation.
    [[nodiscard]] static tfm::file::FileError saveFiles(tfm::file::IFileSystem& fs,
                                                        std::string_view configDir,
                                                        std::string_view backupDir,
                                                        const FilesConfig& cfg);

    /// @brief Save `movies.json` atomically with backup rotation.
    [[nodiscard]] static tfm::file::FileError saveMovies(tfm::file::IFileSystem& fs,
                                                         std::string_view configDir,
                                                         std::string_view backupDir,
                                                         const MoviesConfig& cfg);

    /// @brief Save `tvShows.json` atomically with backup rotation.
    [[nodiscard]] static tfm::file::FileError saveTvShows(tfm::file::IFileSystem& fs,
                                                          std::string_view configDir,
                                                          std::string_view backupDir,
                                                          const TvShowsConfig& cfg);

    /// @brief Save `music.json` atomically with backup rotation.
    [[nodiscard]] static tfm::file::FileError saveMusic(tfm::file::IFileSystem& fs,
                                                        std::string_view configDir,
                                                        std::string_view backupDir,
                                                        const MusicConfig& cfg);

    /// @brief Merge per-module dataSources[] into a unified DataSourceRegistry.
    static void rebuildRegistry(const ModuleConfigBundle& bundle,
                                DataSourceRegistry& outRegistry);

    /// @brief Partition DataSourceRegistry entries back into the four module configs.
    static void syncFromRegistry(const DataSourceRegistry& registry,
                                 ModuleConfigBundle& bundle);
};

} // namespace tfm::media
