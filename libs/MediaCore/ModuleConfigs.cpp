/// @file ModuleConfigs.cpp
/// @brief Implementation of modular JSON configuration files (`files.json`, `movies.json`, `tvShows.json`, `music.json`).
#include "ModuleConfigs.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "BackupRotator.h"
#include "CatalogExporter.h"
#include "ConfigJson.h"

namespace tfm::media {

namespace {

std::string joinPath(std::string_view dir, std::string_view file) {
    std::string out{dir};
    if (!out.empty() && out.back() != '/' && out.back() != '\\') {
        out.push_back('/');
    }
    out.append(file);
    return out;
}

std::string_view modeToSlug(tfm::file::ConcurrencyMode mode) noexcept {
    return (mode == tfm::file::ConcurrencyMode::Fixed) ? "fixed" : "auto";
}

tfm::file::ConcurrencyMode slugToMode(std::string_view slug) noexcept {
    if (tfm::file::equalsIgnoreCase(slug, "fixed")) {
        return tfm::file::ConcurrencyMode::Fixed;
    }
    return tfm::file::ConcurrencyMode::AutoByDevice;
}

std::string_view compareToSlug(tfm::file::CompareVariant v) noexcept {
    switch (v) {
        case tfm::file::CompareVariant::FileSize:
            return "size";
        case tfm::file::CompareVariant::FileContent:
            return "content";
        case tfm::file::CompareVariant::FileTimeAndSize:
        default:
            return "time_size";
    }
}

tfm::file::CompareVariant slugToCompare(std::string_view slug) noexcept {
    if (tfm::file::equalsIgnoreCase(slug, "size")) {
        return tfm::file::CompareVariant::FileSize;
    }
    if (tfm::file::equalsIgnoreCase(slug, "content")) {
        return tfm::file::CompareVariant::FileContent;
    }
    return tfm::file::CompareVariant::FileTimeAndSize;
}

std::string_view exactToSlug(tfm::file::ExactCompareStrategy s) noexcept {
    return tfm::file::compareStrategyName(s);
}

tfm::file::ExactCompareStrategy slugToExact(std::string_view slug) noexcept {
    tfm::file::ExactCompareStrategy out{tfm::file::ExactCompareStrategy::DirectByteByByte};
    if (tfm::file::parseCompareStrategy(slug, out)) {
        return out;
    }
    return tfm::file::ExactCompareStrategy::DirectByteByByte;
}

std::string_view symlinkToSlug(tfm::file::SymlinkPolicy p) noexcept {
    return (p == tfm::file::SymlinkPolicy::FollowDirect) ? "follow" : "skip";
}

tfm::file::SymlinkPolicy slugToSymlink(std::string_view slug) noexcept {
    if (tfm::file::equalsIgnoreCase(slug, "follow")) {
        return tfm::file::SymlinkPolicy::FollowDirect;
    }
    return tfm::file::SymlinkPolicy::Skip;
}

std::string_view layoutToSlug(MusicLayoutMode m) noexcept {
    switch (m) {
        case MusicLayoutMode::ArtistAlbumTrack:
            return "artist_album_track";
        case MusicLayoutMode::AlbumTrack:
            return "album_track";
        case MusicLayoutMode::FlatTracks:
            return "flat";
        case MusicLayoutMode::Auto:
        default:
            return "auto";
    }
}

MusicLayoutMode slugToLayout(std::string_view slug) noexcept {
    if (tfm::file::equalsIgnoreCase(slug, "artist_album_track")) {
        return MusicLayoutMode::ArtistAlbumTrack;
    }
    if (tfm::file::equalsIgnoreCase(slug, "album_track")) {
        return MusicLayoutMode::AlbumTrack;
    }
    if (tfm::file::equalsIgnoreCase(slug, "flat")) {
        return MusicLayoutMode::FlatTracks;
    }
    return MusicLayoutMode::Auto;
}

bool parseScanObject(ConfigJsonReader& p, tfm::file::ScanSettings& scan) {
    if (!p.consumeChar('{')) {
        return false;
    }
    if (p.consumeChar('}')) {
        return true;
    }
    for (;;) {
        std::string k{};
        if (!p.parseString(k) || !p.consumeChar(':')) {
            return false;
        }
        if (k == "concurrencyMode") {
            std::string s{};
            if (!p.parseString(s)) {
                return false;
            }
            scan.concurrencyMode = slugToMode(s);
        } else if (k == "fixedParallelOps") {
            std::uint32_t v{0U};
            if (!p.parseUint32(v)) {
                return false;
            }
            scan.fixedParallelOps = tfm::file::ScanSettings::clampParallelOps(v);
        } else if (k == "ssdParallelOps") {
            std::uint32_t v{0U};
            if (!p.parseUint32(v)) {
                return false;
            }
            scan.ssdParallelOps = tfm::file::ScanSettings::clampParallelOps(v);
        } else if (k == "hddParallelOps") {
            std::uint32_t v{0U};
            if (!p.parseUint32(v)) {
                return false;
            }
            scan.hddParallelOps = tfm::file::ScanSettings::clampParallelOps(v);
        } else if (k == "networkParallelOps") {
            std::uint32_t v{0U};
            if (!p.parseUint32(v)) {
                return false;
            }
            scan.networkParallelOps = tfm::file::ScanSettings::clampParallelOps(v);
        } else if (k == "unknownParallelOps") {
            std::uint32_t v{0U};
            if (!p.parseUint32(v)) {
                return false;
            }
            scan.unknownParallelOps = tfm::file::ScanSettings::clampParallelOps(v);
        } else if (k == "deviceOverrides") {
            if (!p.parseUintMap(scan.deviceOverrides)) {
                return false;
            }
            for (auto& kv : scan.deviceOverrides) {
                kv.second = tfm::file::ScanSettings::clampParallelOps(kv.second);
            }
        } else if (k == "compareVariant") {
            std::string s{};
            if (!p.parseString(s)) {
                return false;
            }
            scan.compareVariant = slugToCompare(s);
        } else if (k == "exactCompareStrategy") {
            std::string s{};
            if (!p.parseString(s)) {
                return false;
            }
            scan.exactCompareStrategy = slugToExact(s);
        } else if (k == "mtimeToleranceMs") {
            std::int64_t v{0};
            if (!p.parseInt64(v)) {
                return false;
            }
            scan.mtimeToleranceMs = tfm::file::ScanSettings::clampMtimeTolerance(v);
        } else if (k == "symlinkPolicy") {
            std::string s{};
            if (!p.parseString(s)) {
                return false;
            }
            scan.symlinkPolicy = slugToSymlink(s);
        } else if (k == "maxDepth") {
            std::uint64_t v{0U};
            if (!p.parseUint64(v)) {
                return false;
            }
            scan.maxDepth = tfm::file::ScanSettings::clampMaxDepth(static_cast<std::size_t>(v));
        } else if (k == "includeHidden") {
            if (!p.parseBool(scan.includeHidden)) {
                return false;
            }
        } else if (k == "ignoreGlobs") {
            if (!p.parseStringArray(scan.ignoreGlobs)) {
                return false;
            }
        } else if (k == "ignoreMarkerFiles") {
            if (!p.parseStringArray(scan.ignoreMarkerFiles)) {
                return false;
            }
        } else if (k == "excludeFolderNames") {
            if (!p.parseStringArray(scan.excludeFolderNames)) {
                return false;
            }
        } else {
            if (!p.skipValue(2U)) {
                return false;
            }
        }
        if (p.consumeChar('}')) {
            return true;
        }
        if (!p.consumeChar(',')) {
            return false;
        }
    }
}

template <typename ConfigT>
void loadWithRecovery(tfm::file::IFileSystem& fs,
                      std::string_view configDir,
                      std::string_view backupDir,
                      std::string_view fileName,
                      ConfigT& outCfg,
                      ModuleLoadReport& outReport) {
    outCfg = ConfigT{};
    if (configDir.empty()) {
        return;
    }
    const std::string fullPath{joinPath(configDir, fileName)};
    if (!fs.exists(fullPath)) {
        return;
    }
    const tfm::file::FileError err{ConfigT::load(fs, fullPath, outCfg)};
    if (err != tfm::file::FileError::Ok) {
        if (!backupDir.empty()) {
            static_cast<void>(BackupRotator::rotate(fs, fullPath, backupDir));
        }
        outCfg = ConfigT{};
        outReport.recoveredFiles.emplace_back(fileName);
    }
}

template <typename ConfigT>
tfm::file::FileError saveWithBackup(tfm::file::IFileSystem& fs,
                                    std::string_view configDir,
                                    std::string_view backupDir,
                                    std::string_view fileName,
                                    const ConfigT& cfg) {
    if (configDir.empty()) {
        return tfm::file::FileError::InvalidPath;
    }
    const std::string fullPath{joinPath(configDir, fileName)};
    if (!backupDir.empty() && fs.exists(fullPath)) {
        static_cast<void>(BackupRotator::rotate(fs, fullPath, backupDir));
    }
    return ConfigT::save(fs, fullPath, cfg);
}

} // namespace

// --- FilesConfig ---

std::string FilesConfig::toJson(const FilesConfig& cfg) {
    std::string out{};
    out.reserve(1024U);
    out.append("{\n  \"version\": ");
    out.append(std::to_string(cfg.version));
    out.append(",\n  \"autoIndexMedia\": ");
    out.append(cfg.autoIndexMedia ? "true" : "false");
    out.append(",\n  \"renamerTemplate\": \"");
    out.append(CatalogExporter::escapeJson(cfg.renamerTemplate));
    out.append("\",\n  \"dataSources\": ");
    ConfigJsonWriter::appendSources(out, cfg.dataSources, 4U);
    out.append(",\n  \"scan\": {\n");
    out.append("    \"concurrencyMode\": \"");
    out.append(modeToSlug(cfg.scan.concurrencyMode));
    out.append("\",\n    \"fixedParallelOps\": ");
    out.append(std::to_string(cfg.scan.fixedParallelOps));
    out.append(",\n    \"ssdParallelOps\": ");
    out.append(std::to_string(cfg.scan.ssdParallelOps));
    out.append(",\n    \"hddParallelOps\": ");
    out.append(std::to_string(cfg.scan.hddParallelOps));
    out.append(",\n    \"networkParallelOps\": ");
    out.append(std::to_string(cfg.scan.networkParallelOps));
    out.append(",\n    \"unknownParallelOps\": ");
    out.append(std::to_string(cfg.scan.unknownParallelOps));
    out.append(",\n    \"deviceOverrides\": ");
    ConfigJsonWriter::appendUintMap(out, cfg.scan.deviceOverrides, 6U);
    out.append(",\n    \"compareVariant\": \"");
    out.append(compareToSlug(cfg.scan.compareVariant));
    out.append("\",\n    \"exactCompareStrategy\": \"");
    out.append(exactToSlug(cfg.scan.exactCompareStrategy));
    out.append("\",\n    \"mtimeToleranceMs\": ");
    out.append(std::to_string(cfg.scan.mtimeToleranceMs));
    out.append(",\n    \"symlinkPolicy\": \"");
    out.append(symlinkToSlug(cfg.scan.symlinkPolicy));
    out.append("\",\n    \"maxDepth\": ");
    out.append(std::to_string(cfg.scan.maxDepth));
    out.append(",\n    \"includeHidden\": ");
    out.append(cfg.scan.includeHidden ? "true" : "false");
    out.append(",\n    \"ignoreGlobs\": ");
    ConfigJsonWriter::appendStringArray(out, cfg.scan.ignoreGlobs);
    out.append(",\n    \"ignoreMarkerFiles\": ");
    ConfigJsonWriter::appendStringArray(out, cfg.scan.ignoreMarkerFiles);
    out.append(",\n    \"excludeFolderNames\": ");
    ConfigJsonWriter::appendStringArray(out, cfg.scan.excludeFolderNames);
    out.append("\n  }\n}\n");
    return out;
}

bool FilesConfig::fromJson(std::string_view jsonText, FilesConfig& outCfg) {
    outCfg = FilesConfig{};
    if (jsonText.empty() || jsonText.size() > kMaxConfigBytes) {
        return false;
    }
    ConfigJsonReader p{jsonText};
    if (!p.consumeChar('{')) {
        return false;
    }
    if (p.consumeChar('}')) {
        return p.atEnd();
    }
    for (;;) {
        std::string key{};
        if (!p.parseString(key) || !p.consumeChar(':')) {
            return false;
        }
        if (key == "version") {
            if (!p.parseUint32(outCfg.version)) {
                return false;
            }
        } else if (key == "autoIndexMedia") {
            if (!p.parseBool(outCfg.autoIndexMedia)) {
                return false;
            }
        } else if (key == "renamerTemplate") {
            if (!p.parseString(outCfg.renamerTemplate)) {
                return false;
            }
        } else if (key == "dataSources") {
            if (!p.parseSources(DataSourceKind::GenericFiles, outCfg.dataSources)) {
                return false;
            }
            for (ManagedDataSource& ms : outCfg.dataSources) {
                ms.source.kind = DataSourceKind::GenericFiles;
            }
        } else if (key == "scan") {
            if (!parseScanObject(p, outCfg.scan)) {
                return false;
            }
        } else {
            if (!p.skipValue(1U)) {
                return false;
            }
        }
        if (p.consumeChar('}')) {
            break;
        }
        if (!p.consumeChar(',')) {
            return false;
        }
    }
    return p.atEnd();
}

tfm::file::FileError FilesConfig::load(const tfm::file::IFileSystem& fs,
                                       std::string_view filePath,
                                       FilesConfig& outCfg) {
    outCfg = FilesConfig{};
    if (filePath.empty()) {
        return tfm::file::FileError::InvalidPath;
    }
    if (!fs.exists(filePath)) {
        return tfm::file::FileError::Ok;
    }
    std::vector<std::uint8_t> bytes{};
    const tfm::file::FileError err{fs.readBytes(filePath, bytes)};
    if (err != tfm::file::FileError::Ok) {
        return err;
    }
    const std::string_view text{reinterpret_cast<const char*>(bytes.data()), bytes.size()};
    return fromJson(text, outCfg) ? tfm::file::FileError::Ok : tfm::file::FileError::IoError;
}

tfm::file::FileError FilesConfig::save(tfm::file::IFileSystem& fs,
                                       std::string_view filePath,
                                       const FilesConfig& cfg) {
    return ConfigJsonWriter::writeAtomicJson(fs, filePath, toJson(cfg));
}

// --- MoviesConfig ---

MediaScanSettings MoviesConfig::toMediaScanSettings() const {
    MediaScanSettings s{};
    s.extrasFolderNames = extrasFolderNames;
    s.trailerFolderNames = trailerFolderNames;
    s.subtitleFolderNames = subtitleFolderNames;
    s.artworkFolderNames = artworkFolderNames;
    s.cleanTitleTokens = cleanTitleTokens;
    s.minVideoSizeBytes = minVideoSizeBytes;
    s.enableStacking = enableStacking;
    s.detectDiscFolders = detectDiscFolders;
    s.ignoreSamples = ignoreSamples;
    s.parseNfoOnScan = parseNfoOnScan;
    s.probeMediaOnScan = probeMediaOnScan;
    return s;
}

void MoviesConfig::applyMediaScanSettings(const MediaScanSettings& s) {
    extrasFolderNames = s.extrasFolderNames;
    trailerFolderNames = s.trailerFolderNames;
    subtitleFolderNames = s.subtitleFolderNames;
    artworkFolderNames = s.artworkFolderNames;
    cleanTitleTokens = s.cleanTitleTokens;
    minVideoSizeBytes = s.minVideoSizeBytes;
    enableStacking = s.enableStacking;
    detectDiscFolders = s.detectDiscFolders;
    ignoreSamples = s.ignoreSamples;
    parseNfoOnScan = s.parseNfoOnScan;
    probeMediaOnScan = s.probeMediaOnScan;
}

NfoNamingPolicy MoviesConfig::toNfoNamingPolicy() const {
    NfoNamingPolicy pol{};
    pol.movieFilenames.clear();
    for (const std::string& slug : nfoFilenames) {
        MovieNfoFilename kind{MovieNfoFilename::FilenameNfo};
        if (NfoNamingPolicy::parseFilenameSlug(slug, kind)) {
            pol.movieFilenames.push_back(kind);
        }
    }
    if (pol.movieFilenames.empty() && !nfoFilename.empty()) {
        MovieNfoFilename kind{MovieNfoFilename::FilenameNfo};
        if (NfoNamingPolicy::parseFilenameSlug(nfoFilename, kind)) {
            pol.movieFilenames.push_back(kind);
        }
    }
    if (pol.movieFilenames.empty()) {
        pol.movieFilenames.push_back(MovieNfoFilename::FilenameNfo);
    }
    DiscNfoPlacement placement{DiscNfoPlacement::DiscSubfolder};
    if (NfoNamingPolicy::parsePlacement(discNfoPlacement, placement)) {
        pol.discPlacement = placement;
    }
    pol.skipGenericForMultiMovieDir = skipGenericNfoMultiMovie;
    return pol;
}

SetArtworkPolicy MoviesConfig::toSetArtworkPolicy() const {
    SetArtworkPolicy pol{};
    if (!setArtworkFolder.empty()) {
        pol.artworkFolder = setArtworkFolder;
    }
    if (tfm::file::equalsIgnoreCase(setArtworkLayout, "flat-prefixed")) {
        pol.layout = SetArtworkLayout::FlatPrefixed;
    } else {
        pol.layout = SetArtworkLayout::KodiSubfolder;
    }
    if (tfm::file::equalsIgnoreCase(setArtworkIdSuffix, "tmdb-curly")) {
        pol.idSuffix = SetIdSuffix::TmdbCurly;
    } else if (tfm::file::equalsIgnoreCase(setArtworkIdSuffix, "tmdb-bracket")) {
        pol.idSuffix = SetIdSuffix::TmdbBracket;
    } else {
        pol.idSuffix = SetIdSuffix::None;
    }
    return pol;
}

std::string MoviesConfig::toJson(const MoviesConfig& cfg) {
    std::string out{};
    out.reserve(1024U);
    out.append("{\n  \"version\": ");
    out.append(std::to_string(cfg.version));
    out.append(",\n  \"dataSources\": ");
    ConfigJsonWriter::appendSources(out, cfg.dataSources, 4U);
    out.append(",\n  \"preferredScraper\": \"");
    out.append(CatalogExporter::escapeJson(cfg.preferredScraper));
    out.append("\",\n  \"fallbackScrapers\": ");
    ConfigJsonWriter::appendStringArray(out, cfg.fallbackScrapers);
    out.append(",\n  \"artworkScrapers\": ");
    ConfigJsonWriter::appendStringArray(out, cfg.artworkScrapers);
    out.append(",\n  \"subtitleScrapers\": ");
    ConfigJsonWriter::appendStringArray(out, cfg.subtitleScrapers);
    out.append(",\n  \"nfoFormat\": \"");
    out.append(CatalogExporter::escapeJson(cfg.nfoFormat));
    out.append("\",\n  \"nfoFilename\": \"");
    out.append(CatalogExporter::escapeJson(cfg.nfoFilename));
    out.append("\",\n  \"nfoFilenames\": ");
    ConfigJsonWriter::appendStringArray(out, cfg.nfoFilenames);
    out.append(",\n  \"discNfoPlacement\": \"");
    out.append(CatalogExporter::escapeJson(cfg.discNfoPlacement));
    out.append("\",\n  \"skipGenericNfoMultiMovie\": ");
    out.append(cfg.skipGenericNfoMultiMovie ? "true" : "false");
    out.append(",\n  \"parseNfoOnScan\": ");
    out.append(cfg.parseNfoOnScan ? "true" : "false");
    out.append(",\n  \"renamerFolderPattern\": \"");
    out.append(CatalogExporter::escapeJson(cfg.renamerFolderPattern));
    out.append("\",\n  \"renamerFilePattern\": \"");
    out.append(CatalogExporter::escapeJson(cfg.renamerFilePattern));
    out.append("\",\n  \"posterTemplate\": \"");
    out.append(CatalogExporter::escapeJson(cfg.posterTemplate));
    out.append("\",\n  \"fanartTemplate\": \"");
    out.append(CatalogExporter::escapeJson(cfg.fanartTemplate));
    out.append("\",\n  \"trailerTemplate\": \"");
    out.append(CatalogExporter::escapeJson(cfg.trailerTemplate));
    out.append("\",\n  \"setArtworkFolder\": \"");
    out.append(CatalogExporter::escapeJson(cfg.setArtworkFolder));
    out.append("\",\n  \"setArtworkLayout\": \"");
    out.append(CatalogExporter::escapeJson(cfg.setArtworkLayout));
    out.append("\",\n  \"setArtworkIdSuffix\": \"");
    out.append(CatalogExporter::escapeJson(cfg.setArtworkIdSuffix));
    out.append("\",\n  \"cacheActorThumbs\": ");
    out.append(cfg.cacheActorThumbs ? "true" : "false");
    out.append(",\n  \"subtitleLanguages\": ");
    ConfigJsonWriter::appendStringArray(out, cfg.subtitleLanguages);
    out.append(",\n  \"autoDownloadSubtitles\": ");
    out.append(cfg.autoDownloadSubtitles ? "true" : "false");
    out.append(",\n  \"minVideoSizeBytes\": ");
    out.append(std::to_string(cfg.minVideoSizeBytes));
    out.append(",\n  \"enableStacking\": ");
    out.append(cfg.enableStacking ? "true" : "false");
    out.append(",\n  \"detectDiscFolders\": ");
    out.append(cfg.detectDiscFolders ? "true" : "false");
    out.append(",\n  \"ignoreSamples\": ");
    out.append(cfg.ignoreSamples ? "true" : "false");
    out.append(",\n  \"probeMediaOnScan\": ");
    out.append(cfg.probeMediaOnScan ? "true" : "false");
    out.append(",\n  \"extrasFolderNames\": ");
    ConfigJsonWriter::appendStringArray(out, cfg.extrasFolderNames);
    out.append(",\n  \"trailerFolderNames\": ");
    ConfigJsonWriter::appendStringArray(out, cfg.trailerFolderNames);
    out.append(",\n  \"subtitleFolderNames\": ");
    ConfigJsonWriter::appendStringArray(out, cfg.subtitleFolderNames);
    out.append(",\n  \"artworkFolderNames\": ");
    ConfigJsonWriter::appendStringArray(out, cfg.artworkFolderNames);
    out.append(",\n  \"cleanTitleTokens\": ");
    ConfigJsonWriter::appendStringArray(out, cfg.cleanTitleTokens);
    out.append("\n}\n");
    return out;
}

bool MoviesConfig::fromJson(std::string_view jsonText, MoviesConfig& outCfg) {
    outCfg = MoviesConfig{};
    if (jsonText.empty() || jsonText.size() > kMaxConfigBytes) {
        return false;
    }
    ConfigJsonReader p{jsonText};
    if (!p.consumeChar('{')) {
        return false;
    }
    if (p.consumeChar('}')) {
        return p.atEnd();
    }
    for (;;) {
        std::string key{};
        if (!p.parseString(key) || !p.consumeChar(':')) {
            return false;
        }
        if (key == "version") {
            if (!p.parseUint32(outCfg.version)) {
                return false;
            }
        } else if (key == "dataSources") {
            if (!p.parseSources(DataSourceKind::Movies, outCfg.dataSources)) {
                return false;
            }
            for (ManagedDataSource& ms : outCfg.dataSources) {
                ms.source.kind = DataSourceKind::Movies;
            }
        } else if (key == "preferredScraper") {
            if (!p.parseString(outCfg.preferredScraper)) {
                return false;
            }
        } else if (key == "fallbackScrapers") {
            if (!p.parseStringArray(outCfg.fallbackScrapers)) {
                return false;
            }
        } else if (key == "artworkScrapers") {
            if (!p.parseStringArray(outCfg.artworkScrapers)) {
                return false;
            }
        } else if (key == "subtitleScrapers") {
            if (!p.parseStringArray(outCfg.subtitleScrapers)) {
                return false;
            }
        } else if (key == "nfoFormat") {
            if (!p.parseString(outCfg.nfoFormat)) {
                return false;
            }
        } else if (key == "nfoFilename") {
            if (!p.parseString(outCfg.nfoFilename)) {
                return false;
            }
        } else if (key == "nfoFilenames") {
            if (!p.parseStringArray(outCfg.nfoFilenames)) {
                return false;
            }
        } else if (key == "discNfoPlacement") {
            if (!p.parseString(outCfg.discNfoPlacement)) {
                return false;
            }
        } else if (key == "setArtworkFolder") {
            if (!p.parseString(outCfg.setArtworkFolder)) {
                return false;
            }
        } else if (key == "setArtworkLayout") {
            if (!p.parseString(outCfg.setArtworkLayout)) {
                return false;
            }
        } else if (key == "setArtworkIdSuffix") {
            if (!p.parseString(outCfg.setArtworkIdSuffix)) {
                return false;
            }
        } else if (key == "skipGenericNfoMultiMovie") {
            if (!p.parseBool(outCfg.skipGenericNfoMultiMovie)) {
                return false;
            }
        } else if (key == "parseNfoOnScan") {
            if (!p.parseBool(outCfg.parseNfoOnScan)) {
                return false;
            }
        } else if (key == "renamerFolderPattern") {
            if (!p.parseString(outCfg.renamerFolderPattern)) {
                return false;
            }
        } else if (key == "renamerFilePattern") {
            if (!p.parseString(outCfg.renamerFilePattern)) {
                return false;
            }
        } else if (key == "posterTemplate") {
            if (!p.parseString(outCfg.posterTemplate)) {
                return false;
            }
        } else if (key == "fanartTemplate") {
            if (!p.parseString(outCfg.fanartTemplate)) {
                return false;
            }
        } else if (key == "cacheActorThumbs") {
            if (!p.parseBool(outCfg.cacheActorThumbs)) {
                return false;
            }
        } else if (key == "trailerTemplate") {
            if (!p.parseString(outCfg.trailerTemplate)) {
                return false;
            }
        } else if (key == "cacheActorThumbs") {
            if (!p.parseBool(outCfg.cacheActorThumbs)) {
                return false;
            }
        } else if (key == "subtitleLanguages") {
            if (!p.parseStringArray(outCfg.subtitleLanguages)) {
                return false;
            }
        } else if (key == "autoDownloadSubtitles") {
            if (!p.parseBool(outCfg.autoDownloadSubtitles)) {
                return false;
            }
        } else if (key == "minVideoSizeBytes") {
            if (!p.parseUint64(outCfg.minVideoSizeBytes)) {
                return false;
            }
        } else if (key == "enableStacking") {
            if (!p.parseBool(outCfg.enableStacking)) {
                return false;
            }
        } else if (key == "detectDiscFolders") {
            if (!p.parseBool(outCfg.detectDiscFolders)) {
                return false;
            }
        } else if (key == "ignoreSamples") {
            if (!p.parseBool(outCfg.ignoreSamples)) {
                return false;
            }
        } else if (key == "probeMediaOnScan") {
            if (!p.parseBool(outCfg.probeMediaOnScan)) {
                return false;
            }
        } else if (key == "extrasFolderNames") {
            if (!p.parseStringArray(outCfg.extrasFolderNames)) {
                return false;
            }
        } else if (key == "trailerFolderNames") {
            if (!p.parseStringArray(outCfg.trailerFolderNames)) {
                return false;
            }
        } else if (key == "subtitleFolderNames") {
            if (!p.parseStringArray(outCfg.subtitleFolderNames)) {
                return false;
            }
        } else if (key == "artworkFolderNames") {
            if (!p.parseStringArray(outCfg.artworkFolderNames)) {
                return false;
            }
        } else if (key == "cleanTitleTokens") {
            if (!p.parseStringArray(outCfg.cleanTitleTokens)) {
                return false;
            }
        } else {
            if (!p.skipValue(1U)) {
                return false;
            }
        }
        if (p.consumeChar('}')) {
            break;
        }
        if (!p.consumeChar(',')) {
            return false;
        }
    }
    return p.atEnd();
}

tfm::file::FileError MoviesConfig::load(const tfm::file::IFileSystem& fs,
                                        std::string_view filePath,
                                        MoviesConfig& outCfg) {
    outCfg = MoviesConfig{};
    if (filePath.empty()) {
        return tfm::file::FileError::InvalidPath;
    }
    if (!fs.exists(filePath)) {
        return tfm::file::FileError::Ok;
    }
    std::vector<std::uint8_t> bytes{};
    const tfm::file::FileError err{fs.readBytes(filePath, bytes)};
    if (err != tfm::file::FileError::Ok) {
        return err;
    }
    const std::string_view text{reinterpret_cast<const char*>(bytes.data()), bytes.size()};
    return fromJson(text, outCfg) ? tfm::file::FileError::Ok : tfm::file::FileError::IoError;
}

tfm::file::FileError MoviesConfig::save(tfm::file::IFileSystem& fs,
                                        std::string_view filePath,
                                        const MoviesConfig& cfg) {
    return ConfigJsonWriter::writeAtomicJson(fs, filePath, toJson(cfg));
}

// --- TvShowsConfig ---

MediaScanSettings TvShowsConfig::toMediaScanSettings() const {
    MediaScanSettings s{};
    s.subtitleFolderNames = subtitleFolderNames;
    s.artworkFolderNames = artworkFolderNames;
    s.cleanTitleTokens = cleanTitleTokens;
    s.minVideoSizeBytes = minVideoSizeBytes;
    s.ignoreSamples = ignoreSamples;
    s.parseNfoOnScan = parseNfoOnScan;
    s.probeMediaOnScan = probeMediaOnScan;
    return s;
}

void TvShowsConfig::applyMediaScanSettings(const MediaScanSettings& s) {
    subtitleFolderNames = s.subtitleFolderNames;
    artworkFolderNames = s.artworkFolderNames;
    cleanTitleTokens = s.cleanTitleTokens;
    minVideoSizeBytes = s.minVideoSizeBytes;
    ignoreSamples = s.ignoreSamples;
    parseNfoOnScan = s.parseNfoOnScan;
    probeMediaOnScan = s.probeMediaOnScan;
}

std::string TvShowsConfig::toJson(const TvShowsConfig& cfg) {
    std::string out{};
    out.reserve(1024U);
    out.append("{\n  \"version\": ");
    out.append(std::to_string(cfg.version));
    out.append(",\n  \"dataSources\": ");
    ConfigJsonWriter::appendSources(out, cfg.dataSources, 4U);
    out.append(",\n  \"preferredScraper\": \"");
    out.append(CatalogExporter::escapeJson(cfg.preferredScraper));
    out.append("\",\n  \"fallbackScrapers\": ");
    ConfigJsonWriter::appendStringArray(out, cfg.fallbackScrapers);
    out.append(",\n  \"artworkScrapers\": ");
    ConfigJsonWriter::appendStringArray(out, cfg.artworkScrapers);
    out.append(",\n  \"subtitleScrapers\": ");
    ConfigJsonWriter::appendStringArray(out, cfg.subtitleScrapers);
    out.append(",\n  \"nfoFormat\": \"");
    out.append(CatalogExporter::escapeJson(cfg.nfoFormat));
    out.append("\",\n  \"showNfoFilename\": \"");
    out.append(CatalogExporter::escapeJson(cfg.showNfoFilename));
    out.append("\",\n  \"episodeNfoFilename\": \"");
    out.append(CatalogExporter::escapeJson(cfg.episodeNfoFilename));
    out.append("\",\n  \"parseNfoOnScan\": ");
    out.append(cfg.parseNfoOnScan ? "true" : "false");
    out.append(",\n  \"renamerShowFolderPattern\": \"");
    out.append(CatalogExporter::escapeJson(cfg.renamerShowFolderPattern));
    out.append("\",\n  \"renamerSeasonFolderPattern\": \"");
    out.append(CatalogExporter::escapeJson(cfg.renamerSeasonFolderPattern));
    out.append("\",\n  \"renamerEpisodeFilePattern\": \"");
    out.append(CatalogExporter::escapeJson(cfg.renamerEpisodeFilePattern));
    out.append("\",\n  \"specialsFolderName\": \"");
    out.append(CatalogExporter::escapeJson(cfg.specialsFolderName));
    out.append("\",\n  \"posterTemplate\": \"");
    out.append(CatalogExporter::escapeJson(cfg.posterTemplate));
    out.append("\",\n  \"fanartTemplate\": \"");
    out.append(CatalogExporter::escapeJson(cfg.fanartTemplate));
    out.append("\",\n  \"cacheActorThumbs\": ");
    out.append(cfg.cacheActorThumbs ? "true" : "false");
    out.append(",\n  \"subtitleLanguages\": ");
    ConfigJsonWriter::appendStringArray(out, cfg.subtitleLanguages);
    out.append(",\n  \"autoDownloadSubtitles\": ");
    out.append(cfg.autoDownloadSubtitles ? "true" : "false");
    out.append(",\n  \"minVideoSizeBytes\": ");
    out.append(std::to_string(cfg.minVideoSizeBytes));
    out.append(",\n  \"ignoreSamples\": ");
    out.append(cfg.ignoreSamples ? "true" : "false");
    out.append(",\n  \"probeMediaOnScan\": ");
    out.append(cfg.probeMediaOnScan ? "true" : "false");
    out.append(",\n  \"subtitleFolderNames\": ");
    ConfigJsonWriter::appendStringArray(out, cfg.subtitleFolderNames);
    out.append(",\n  \"artworkFolderNames\": ");
    ConfigJsonWriter::appendStringArray(out, cfg.artworkFolderNames);
    out.append(",\n  \"cleanTitleTokens\": ");
    ConfigJsonWriter::appendStringArray(out, cfg.cleanTitleTokens);
    out.append("\n}\n");
    return out;
}

bool TvShowsConfig::fromJson(std::string_view jsonText, TvShowsConfig& outCfg) {
    outCfg = TvShowsConfig{};
    if (jsonText.empty() || jsonText.size() > kMaxConfigBytes) {
        return false;
    }
    ConfigJsonReader p{jsonText};
    if (!p.consumeChar('{')) {
        return false;
    }
    if (p.consumeChar('}')) {
        return p.atEnd();
    }
    for (;;) {
        std::string key{};
        if (!p.parseString(key) || !p.consumeChar(':')) {
            return false;
        }
        if (key == "version") {
            if (!p.parseUint32(outCfg.version)) {
                return false;
            }
        } else if (key == "dataSources") {
            if (!p.parseSources(DataSourceKind::TvShows, outCfg.dataSources)) {
                return false;
            }
            for (ManagedDataSource& ms : outCfg.dataSources) {
                ms.source.kind = DataSourceKind::TvShows;
            }
        } else if (key == "preferredScraper") {
            if (!p.parseString(outCfg.preferredScraper)) {
                return false;
            }
        } else if (key == "fallbackScrapers") {
            if (!p.parseStringArray(outCfg.fallbackScrapers)) {
                return false;
            }
        } else if (key == "artworkScrapers") {
            if (!p.parseStringArray(outCfg.artworkScrapers)) {
                return false;
            }
        } else if (key == "subtitleScrapers") {
            if (!p.parseStringArray(outCfg.subtitleScrapers)) {
                return false;
            }
        } else if (key == "nfoFormat") {
            if (!p.parseString(outCfg.nfoFormat)) {
                return false;
            }
        } else if (key == "showNfoFilename") {
            if (!p.parseString(outCfg.showNfoFilename)) {
                return false;
            }
        } else if (key == "episodeNfoFilename") {
            if (!p.parseString(outCfg.episodeNfoFilename)) {
                return false;
            }
        } else if (key == "parseNfoOnScan") {
            if (!p.parseBool(outCfg.parseNfoOnScan)) {
                return false;
            }
        } else if (key == "renamerShowFolderPattern") {
            if (!p.parseString(outCfg.renamerShowFolderPattern)) {
                return false;
            }
        } else if (key == "renamerSeasonFolderPattern") {
            if (!p.parseString(outCfg.renamerSeasonFolderPattern)) {
                return false;
            }
        } else if (key == "renamerEpisodeFilePattern") {
            if (!p.parseString(outCfg.renamerEpisodeFilePattern)) {
                return false;
            }
        } else if (key == "specialsFolderName") {
            if (!p.parseString(outCfg.specialsFolderName)) {
                return false;
            }
        } else if (key == "posterTemplate") {
            if (!p.parseString(outCfg.posterTemplate)) {
                return false;
            }
        } else if (key == "fanartTemplate") {
            if (!p.parseString(outCfg.fanartTemplate)) {
                return false;
            }
        } else if (key == "cacheActorThumbs") {
            if (!p.parseBool(outCfg.cacheActorThumbs)) {
                return false;
            }
        } else if (key == "subtitleLanguages") {
            if (!p.parseStringArray(outCfg.subtitleLanguages)) {
                return false;
            }
        } else if (key == "autoDownloadSubtitles") {
            if (!p.parseBool(outCfg.autoDownloadSubtitles)) {
                return false;
            }
        } else if (key == "minVideoSizeBytes") {
            if (!p.parseUint64(outCfg.minVideoSizeBytes)) {
                return false;
            }
        } else if (key == "ignoreSamples") {
            if (!p.parseBool(outCfg.ignoreSamples)) {
                return false;
            }
        } else if (key == "probeMediaOnScan") {
            if (!p.parseBool(outCfg.probeMediaOnScan)) {
                return false;
            }
        } else if (key == "subtitleFolderNames") {
            if (!p.parseStringArray(outCfg.subtitleFolderNames)) {
                return false;
            }
        } else if (key == "artworkFolderNames") {
            if (!p.parseStringArray(outCfg.artworkFolderNames)) {
                return false;
            }
        } else if (key == "cleanTitleTokens") {
            if (!p.parseStringArray(outCfg.cleanTitleTokens)) {
                return false;
            }
        } else {
            if (!p.skipValue(1U)) {
                return false;
            }
        }
        if (p.consumeChar('}')) {
            break;
        }
        if (!p.consumeChar(',')) {
            return false;
        }
    }
    return p.atEnd();
}

tfm::file::FileError TvShowsConfig::load(const tfm::file::IFileSystem& fs,
                                         std::string_view filePath,
                                         TvShowsConfig& outCfg) {
    outCfg = TvShowsConfig{};
    if (filePath.empty()) {
        return tfm::file::FileError::InvalidPath;
    }
    if (!fs.exists(filePath)) {
        return tfm::file::FileError::Ok;
    }
    std::vector<std::uint8_t> bytes{};
    const tfm::file::FileError err{fs.readBytes(filePath, bytes)};
    if (err != tfm::file::FileError::Ok) {
        return err;
    }
    const std::string_view text{reinterpret_cast<const char*>(bytes.data()), bytes.size()};
    return fromJson(text, outCfg) ? tfm::file::FileError::Ok : tfm::file::FileError::IoError;
}

tfm::file::FileError TvShowsConfig::save(tfm::file::IFileSystem& fs,
                                         std::string_view filePath,
                                         const TvShowsConfig& cfg) {
    return ConfigJsonWriter::writeAtomicJson(fs, filePath, toJson(cfg));
}

// --- MusicConfig ---

MediaScanSettings MusicConfig::toMediaScanSettings() const {
    MediaScanSettings s{};
    s.artworkFolderNames = artworkFolderNames;
    s.cleanTitleTokens = cleanTitleTokens;
    s.minAudioSizeBytes = minAudioSizeBytes;
    s.musicLayout = musicLayout;
    s.attachMusicSidecars = attachMusicSidecars;
    s.parseNfoOnScan = parseNfoOnScan;
    s.probeMediaOnScan = probeMediaOnScan;
    return s;
}

void MusicConfig::applyMediaScanSettings(const MediaScanSettings& s) {
    artworkFolderNames = s.artworkFolderNames;
    cleanTitleTokens = s.cleanTitleTokens;
    minAudioSizeBytes = s.minAudioSizeBytes;
    musicLayout = s.musicLayout;
    attachMusicSidecars = s.attachMusicSidecars;
    parseNfoOnScan = s.parseNfoOnScan;
    probeMediaOnScan = s.probeMediaOnScan;
}

std::string MusicConfig::toJson(const MusicConfig& cfg) {
    std::string out{};
    out.reserve(1024U);
    out.append("{\n  \"version\": ");
    out.append(std::to_string(cfg.version));
    out.append(",\n  \"dataSources\": ");
    ConfigJsonWriter::appendSources(out, cfg.dataSources, 4U);
    out.append(",\n  \"preferredScraper\": \"");
    out.append(CatalogExporter::escapeJson(cfg.preferredScraper));
    out.append("\",\n  \"fallbackScrapers\": ");
    ConfigJsonWriter::appendStringArray(out, cfg.fallbackScrapers);
    out.append(",\n  \"artworkScrapers\": ");
    ConfigJsonWriter::appendStringArray(out, cfg.artworkScrapers);
    out.append(",\n  \"parseNfoOnScan\": ");
    out.append(cfg.parseNfoOnScan ? "true" : "false");
    out.append(",\n  \"renamerArtistFolderPattern\": \"");
    out.append(CatalogExporter::escapeJson(cfg.renamerArtistFolderPattern));
    out.append("\",\n  \"renamerAlbumFolderPattern\": \"");
    out.append(CatalogExporter::escapeJson(cfg.renamerAlbumFolderPattern));
    out.append("\",\n  \"renamerTrackFilePattern\": \"");
    out.append(CatalogExporter::escapeJson(cfg.renamerTrackFilePattern));
    out.append("\",\n  \"coverTemplate\": \"");
    out.append(CatalogExporter::escapeJson(cfg.coverTemplate));
    out.append("\",\n  \"musicLayout\": \"");
    out.append(layoutToSlug(cfg.musicLayout));
    out.append("\",\n  \"minAudioSizeBytes\": ");
    out.append(std::to_string(cfg.minAudioSizeBytes));
    out.append(",\n  \"attachMusicSidecars\": ");
    out.append(cfg.attachMusicSidecars ? "true" : "false");
    out.append(",\n  \"probeMediaOnScan\": ");
    out.append(cfg.probeMediaOnScan ? "true" : "false");
    out.append(",\n  \"artworkFolderNames\": ");
    ConfigJsonWriter::appendStringArray(out, cfg.artworkFolderNames);
    out.append(",\n  \"cleanTitleTokens\": ");
    ConfigJsonWriter::appendStringArray(out, cfg.cleanTitleTokens);
    out.append("\n}\n");
    return out;
}

bool MusicConfig::fromJson(std::string_view jsonText, MusicConfig& outCfg) {
    outCfg = MusicConfig{};
    if (jsonText.empty() || jsonText.size() > kMaxConfigBytes) {
        return false;
    }
    ConfigJsonReader p{jsonText};
    if (!p.consumeChar('{')) {
        return false;
    }
    if (p.consumeChar('}')) {
        return p.atEnd();
    }
    for (;;) {
        std::string key{};
        if (!p.parseString(key) || !p.consumeChar(':')) {
            return false;
        }
        if (key == "version") {
            if (!p.parseUint32(outCfg.version)) {
                return false;
            }
        } else if (key == "dataSources") {
            if (!p.parseSources(DataSourceKind::Music, outCfg.dataSources)) {
                return false;
            }
            for (ManagedDataSource& ms : outCfg.dataSources) {
                ms.source.kind = DataSourceKind::Music;
            }
        } else if (key == "preferredScraper") {
            if (!p.parseString(outCfg.preferredScraper)) {
                return false;
            }
        } else if (key == "fallbackScrapers") {
            if (!p.parseStringArray(outCfg.fallbackScrapers)) {
                return false;
            }
        } else if (key == "artworkScrapers") {
            if (!p.parseStringArray(outCfg.artworkScrapers)) {
                return false;
            }
        } else if (key == "parseNfoOnScan") {
            if (!p.parseBool(outCfg.parseNfoOnScan)) {
                return false;
            }
        } else if (key == "renamerArtistFolderPattern") {
            if (!p.parseString(outCfg.renamerArtistFolderPattern)) {
                return false;
            }
        } else if (key == "renamerAlbumFolderPattern") {
            if (!p.parseString(outCfg.renamerAlbumFolderPattern)) {
                return false;
            }
        } else if (key == "renamerTrackFilePattern") {
            if (!p.parseString(outCfg.renamerTrackFilePattern)) {
                return false;
            }
        } else if (key == "coverTemplate") {
            if (!p.parseString(outCfg.coverTemplate)) {
                return false;
            }
        } else if (key == "musicLayout") {
            std::string s{};
            if (!p.parseString(s)) {
                return false;
            }
            outCfg.musicLayout = slugToLayout(s);
        } else if (key == "minAudioSizeBytes") {
            if (!p.parseUint64(outCfg.minAudioSizeBytes)) {
                return false;
            }
        } else if (key == "attachMusicSidecars") {
            if (!p.parseBool(outCfg.attachMusicSidecars)) {
                return false;
            }
        } else if (key == "probeMediaOnScan") {
            if (!p.parseBool(outCfg.probeMediaOnScan)) {
                return false;
            }
        } else if (key == "artworkFolderNames") {
            if (!p.parseStringArray(outCfg.artworkFolderNames)) {
                return false;
            }
        } else if (key == "cleanTitleTokens") {
            if (!p.parseStringArray(outCfg.cleanTitleTokens)) {
                return false;
            }
        } else {
            if (!p.skipValue(1U)) {
                return false;
            }
        }
        if (p.consumeChar('}')) {
            break;
        }
        if (!p.consumeChar(',')) {
            return false;
        }
    }
    return p.atEnd();
}

tfm::file::FileError MusicConfig::load(const tfm::file::IFileSystem& fs,
                                       std::string_view filePath,
                                       MusicConfig& outCfg) {
    outCfg = MusicConfig{};
    if (filePath.empty()) {
        return tfm::file::FileError::InvalidPath;
    }
    if (!fs.exists(filePath)) {
        return tfm::file::FileError::Ok;
    }
    std::vector<std::uint8_t> bytes{};
    const tfm::file::FileError err{fs.readBytes(filePath, bytes)};
    if (err != tfm::file::FileError::Ok) {
        return err;
    }
    const std::string_view text{reinterpret_cast<const char*>(bytes.data()), bytes.size()};
    return fromJson(text, outCfg) ? tfm::file::FileError::Ok : tfm::file::FileError::IoError;
}

tfm::file::FileError MusicConfig::save(tfm::file::IFileSystem& fs,
                                       std::string_view filePath,
                                       const MusicConfig& cfg) {
    return ConfigJsonWriter::writeAtomicJson(fs, filePath, toJson(cfg));
}

// --- ModuleConfigStore ---

void ModuleConfigStore::loadAll(tfm::file::IFileSystem& fs,
                                std::string_view configDir,
                                std::string_view backupDir,
                                ModuleConfigBundle& outBundle,
                                ModuleLoadReport& outReport) {
    outReport.recoveredFiles.clear();
    loadWithRecovery(fs, configDir, backupDir, kAppFile, outBundle.app, outReport);
    loadWithRecovery(fs, configDir, backupDir, kFilesFile, outBundle.files, outReport);
    loadWithRecovery(fs, configDir, backupDir, kMoviesFile, outBundle.movies, outReport);
    loadWithRecovery(fs, configDir, backupDir, kTvShowsFile, outBundle.tvShows, outReport);
    loadWithRecovery(fs, configDir, backupDir, kMusicFile, outBundle.music, outReport);
}

tfm::file::FileError ModuleConfigStore::saveAll(tfm::file::IFileSystem& fs,
                                                std::string_view configDir,
                                                std::string_view backupDir,
                                                const ModuleConfigBundle& bundle) {
    tfm::file::FileError err{saveApp(fs, configDir, backupDir, bundle.app)};
    if (err != tfm::file::FileError::Ok) {
        return err;
    }
    err = saveFiles(fs, configDir, backupDir, bundle.files);
    if (err != tfm::file::FileError::Ok) {
        return err;
    }
    err = saveMovies(fs, configDir, backupDir, bundle.movies);
    if (err != tfm::file::FileError::Ok) {
        return err;
    }
    err = saveTvShows(fs, configDir, backupDir, bundle.tvShows);
    if (err != tfm::file::FileError::Ok) {
        return err;
    }
    return saveMusic(fs, configDir, backupDir, bundle.music);
}

tfm::file::FileError ModuleConfigStore::saveApp(tfm::file::IFileSystem& fs,
                                                std::string_view configDir,
                                                std::string_view backupDir,
                                                const AppConfig& cfg) {
    return saveWithBackup(fs, configDir, backupDir, kAppFile, cfg);
}

tfm::file::FileError ModuleConfigStore::saveFiles(tfm::file::IFileSystem& fs,
                                                  std::string_view configDir,
                                                  std::string_view backupDir,
                                                  const FilesConfig& cfg) {
    return saveWithBackup(fs, configDir, backupDir, kFilesFile, cfg);
}

tfm::file::FileError ModuleConfigStore::saveMovies(tfm::file::IFileSystem& fs,
                                                   std::string_view configDir,
                                                   std::string_view backupDir,
                                                   const MoviesConfig& cfg) {
    return saveWithBackup(fs, configDir, backupDir, kMoviesFile, cfg);
}

tfm::file::FileError ModuleConfigStore::saveTvShows(tfm::file::IFileSystem& fs,
                                                    std::string_view configDir,
                                                    std::string_view backupDir,
                                                    const TvShowsConfig& cfg) {
    return saveWithBackup(fs, configDir, backupDir, kTvShowsFile, cfg);
}

tfm::file::FileError ModuleConfigStore::saveMusic(tfm::file::IFileSystem& fs,
                                                  std::string_view configDir,
                                                  std::string_view backupDir,
                                                  const MusicConfig& cfg) {
    return saveWithBackup(fs, configDir, backupDir, kMusicFile, cfg);
}

void ModuleConfigStore::rebuildRegistry(const ModuleConfigBundle& bundle,
                                        DataSourceRegistry& outRegistry) {
    std::vector<ManagedDataSource> merged{};
    merged.reserve(bundle.files.dataSources.size() + bundle.movies.dataSources.size() +
                   bundle.tvShows.dataSources.size() + bundle.music.dataSources.size());
    for (const ManagedDataSource& ms : bundle.files.dataSources) {
        merged.push_back(ms);
    }
    for (const ManagedDataSource& ms : bundle.movies.dataSources) {
        merged.push_back(ms);
    }
    for (const ManagedDataSource& ms : bundle.tvShows.dataSources) {
        merged.push_back(ms);
    }
    for (const ManagedDataSource& ms : bundle.music.dataSources) {
        merged.push_back(ms);
    }
    std::sort(merged.begin(), merged.end(),
              [](const ManagedDataSource& a, const ManagedDataSource& b) noexcept {
                  return a.source.id.value() < b.source.id.value();
              });
    outRegistry.setSources(std::move(merged));
}

void ModuleConfigStore::syncFromRegistry(const DataSourceRegistry& registry,
                                         ModuleConfigBundle& bundle) {
    bundle.files.dataSources.clear();
    bundle.movies.dataSources.clear();
    bundle.tvShows.dataSources.clear();
    bundle.music.dataSources.clear();
    for (const ManagedDataSource& ms : registry.sources()) {
        switch (ms.source.kind) {
            case DataSourceKind::Movies:
                bundle.movies.dataSources.push_back(ms);
                break;
            case DataSourceKind::TvShows:
                bundle.tvShows.dataSources.push_back(ms);
                break;
            case DataSourceKind::Music:
                bundle.music.dataSources.push_back(ms);
                break;
            case DataSourceKind::GenericFiles:
            default:
                bundle.files.dataSources.push_back(ms);
                break;
        }
    }
}

} // namespace tfm::media
