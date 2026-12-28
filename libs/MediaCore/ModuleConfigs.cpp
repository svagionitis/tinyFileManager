/// @file ModuleConfigs.cpp
/// @brief Implementation of modular JSON configuration files (`files.json`, `movies.json`, `tvShows.json`, `music.json`).
#include "ModuleConfigs.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <locale>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "BackupRotator.h"
#include "CatalogExporter.h"
#include "ConfigJson.h"
#include "FileTypes.h"
#include "JsonLite.h"

namespace tfm::media {

namespace {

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

constexpr std::size_t kMaxArrayItems{4096U};
constexpr std::size_t kConfigMaxDepth{16U};
constexpr std::size_t kMaxFieldProviders{64U};
constexpr std::size_t kMaxProvidersPerField{16U};
constexpr double kDefaultMatchScore{0.75};

std::string_view overwriteToSlug(ScrapeOverwritePolicy p) noexcept {
    switch (p) {
        case ScrapeOverwritePolicy::OverwriteSelected:
            return "overwrite_selected";
        case ScrapeOverwritePolicy::ForceOverwrite:
            return "force_overwrite";
        case ScrapeOverwritePolicy::KeepExisting:
        default:
            return "keep_existing";
    }
}

ScrapeOverwritePolicy slugToOverwrite(std::string_view slug) noexcept {
    if (tfm::file::equalsIgnoreCase(slug, "overwrite_selected")) {
        return ScrapeOverwritePolicy::OverwriteSelected;
    }
    if (tfm::file::equalsIgnoreCase(slug, "force_overwrite")) {
        return ScrapeOverwritePolicy::ForceOverwrite;
    }
    return ScrapeOverwritePolicy::KeepExisting;
}

bool readDoubleField(const tfm::file::JsonValue& obj,
                     std::string_view key,
                     double& dst) noexcept {
    const tfm::file::JsonValue* const n{obj.find(key)};
    if (n == nullptr) {
        return true;
    }
    if (!n->isNumber() || !std::isfinite(n->numberVal)) {
        return false;
    }
    dst = n->numberVal;
    return true;
}

std::string formatScore(double score) {
    std::ostringstream oss{};
    oss.imbue(std::locale::classic());
    oss << ScrapeSettings::clampMatchScore(score);
    return oss.str();
}

void appendFieldProviders(
    std::string& out,
    const std::map<std::string, std::vector<std::string>, std::less<>>& fp) {
    out.append(",\n    \"fieldProviders\": {");
    if (!fp.empty()) {
        std::size_t idx{0U};
        for (const auto& [fieldKey, providers] : fp) {
            out.append("\n      \"");
            out.append(CatalogExporter::escapeJson(fieldKey));
            out.append("\": ");
            ConfigJsonWriter::appendStringArray(out, providers);
            if (++idx < fp.size()) {
                out.push_back(',');
            }
        }
        out.append("\n    }");
    } else {
        out.push_back('}');
    }
}

bool parseFieldProviders(
    const tfm::file::JsonValue& obj,
    std::map<std::string, std::vector<std::string>, std::less<>>& out) {
    const tfm::file::JsonValue* const n{obj.find("fieldProviders")};
    if (n == nullptr) {
        return true;
    }
    if (!n->isObject() || (n->objectVal.size() > kMaxFieldProviders)) {
        return false;
    }
    out.clear();
    for (const auto& [fieldKey, val] : n->objectVal) {
        if (fieldKey.empty() || !val.isArray() ||
            (val.arrayVal.size() > kMaxProvidersPerField)) {
            return false;
        }
        std::vector<std::string> providers{};
        providers.reserve(val.arrayVal.size());
        for (const tfm::file::JsonValue& item : val.arrayVal) {
            if (!item.isString()) {
                return false;
            }
            if (!item.stringVal.empty()) {
                providers.push_back(item.stringVal);
            }
        }
        if (!providers.empty()) {
            out[fieldKey] = std::move(providers);
        }
    }
    return true;
}

void appendScrapeObject(std::string& out, const ScrapeSettings& s) {
    out.append(",\n  \"scrape\": {\n");
    out.append("    \"preferredScraper\": \"");
    out.append(CatalogExporter::escapeJson(s.preferredScraper));
    out.append("\",\n    \"fallbackScrapers\": ");
    ConfigJsonWriter::appendStringArray(out, s.fallbackScrapers);
    out.append(",\n    \"artworkScrapers\": ");
    ConfigJsonWriter::appendStringArray(out, s.artworkScrapers);
    out.append(",\n    \"subtitleScrapers\": ");
    ConfigJsonWriter::appendStringArray(out, s.subtitleScrapers);
    out.append(",\n    \"trailerScrapers\": ");
    ConfigJsonWriter::appendStringArray(out, s.trailerScrapers);
    out.append(",\n    \"language\": \"");
    out.append(CatalogExporter::escapeJson(s.language));
    out.append("\",\n    \"certificationCountry\": \"");
    out.append(CatalogExporter::escapeJson(s.certificationCountry));
    out.append("\",\n    \"releaseDateCountry\": \"");
    out.append(CatalogExporter::escapeJson(s.releaseDateCountry));
    out.append("\",\n    \"minMatchScore\": ");
    out.append(formatScore(s.minMatchScore));
    out.append(",\n    \"enableFallback\": ");
    out.append(s.enableFallback ? "true" : "false");
    out.append(",\n    \"overwritePolicy\": \"");
    out.append(overwriteToSlug(s.overwritePolicy));
    out.append("\",\n    \"fetchAllRatings\": ");
    out.append(s.fetchAllRatings ? "true" : "false");
    out.append(",\n    \"ratingSources\": ");
    ConfigJsonWriter::appendStringArray(out, s.ratingSources);
    out.append(",\n    \"capitalizeTitles\": ");
    out.append(s.capitalizeTitles ? "true" : "false");
    out.append(",\n    \"enabledFields\": ");
    ConfigJsonWriter::appendStringArray(out, s.enabledFields);
    out.append(",\n    \"artworkLanguages\": ");
    ConfigJsonWriter::appendStringArray(out, s.artworkLanguages);
    out.append(",\n    \"preferTextlessFanart\": ");
    out.append(s.preferTextlessFanart ? "true" : "false");
    out.append(",\n    \"subtitleLanguages\": ");
    ConfigJsonWriter::appendStringArray(out, s.subtitleLanguages);
    out.append(",\n    \"autoDownloadSubtitles\": ");
    out.append(s.autoDownloadSubtitles ? "true" : "false");
    appendFieldProviders(out, s.fieldProviders);
    out.append("\n  }");
}

bool parseScrapeObject(const tfm::file::JsonValue& obj, ScrapeSettings& out) {
    if (!obj.isObject()) {
        return false;
    }
    std::string policyStr{};
    double score{out.minMatchScore};
    if (!obj.readStr("preferredScraper", out.preferredScraper) ||
        !obj.readStrArr("fallbackScrapers", out.fallbackScrapers, kMaxArrayItems) ||
        !obj.readStrArr("artworkScrapers", out.artworkScrapers, kMaxArrayItems) ||
        !obj.readStrArr("subtitleScrapers", out.subtitleScrapers, kMaxArrayItems) ||
        !obj.readStrArr("trailerScrapers", out.trailerScrapers, kMaxArrayItems) ||
        !obj.readStr("language", out.language) ||
        !obj.readStr("certificationCountry", out.certificationCountry) ||
        !obj.readStr("releaseDateCountry", out.releaseDateCountry) ||
        !readDoubleField(obj, "minMatchScore", score) ||
        !obj.readBool("enableFallback", out.enableFallback) ||
        !obj.readStr("overwritePolicy", policyStr) ||
        !obj.readBool("fetchAllRatings", out.fetchAllRatings) ||
        !obj.readStrArr("ratingSources", out.ratingSources, kMaxArrayItems) ||
        !obj.readBool("capitalizeTitles", out.capitalizeTitles) ||
        !obj.readStrArr("enabledFields", out.enabledFields, kMaxArrayItems) ||
        !obj.readStrArr("artworkLanguages", out.artworkLanguages, kMaxArrayItems) ||
        !obj.readBool("preferTextlessFanart", out.preferTextlessFanart) ||
        !obj.readStrArr("subtitleLanguages", out.subtitleLanguages, kMaxArrayItems) ||
        !obj.readBool("autoDownloadSubtitles", out.autoDownloadSubtitles) ||
        !parseFieldProviders(obj, out.fieldProviders)) {
        return false;
    }
    out.minMatchScore = ScrapeSettings::clampMatchScore(score);
    if (!policyStr.empty()) {
        out.overwritePolicy = slugToOverwrite(policyStr);
    }
    return true;
}

bool readScrapeField(const tfm::file::JsonValue& root, ScrapeSettings& out) {
    const tfm::file::JsonValue* const n{root.find("scrape")};
    if (n == nullptr) {
        return true;
    }
    return parseScrapeObject(*n, out);
}

bool readSourcesField(const tfm::file::JsonValue& obj,
                      DataSourceKind defaultKind,
                      std::vector<ManagedDataSource>& out) {
    const tfm::file::JsonValue* const n{obj.find("dataSources")};
    if (n == nullptr) {
        return true;
    }
    if (!n->isArray() || (n->arrayVal.size() > kMaxArrayItems)) {
        return false;
    }
    out.clear();
    for (const tfm::file::JsonValue& item : n->arrayVal) {
        if (!item.isObject()) {
            return false;
        }
        ManagedDataSource ms{};
        ms.source.kind = defaultKind;
        std::uint64_t idVal{0U};
        std::uint64_t cnt{0U};
        std::string kindStr{};
        if (!item.readU64("id", idVal) ||
            !item.readStr("name", ms.source.name) ||
            !item.readStr("rootPath", ms.source.rootPath) ||
            !item.readStr("kind", kindStr) ||
            !item.readBool("enabled", ms.enabled) ||
            !item.readU64("lastItemCount", cnt)) {
            return false;
        }
        ms.source.id = MediaId{idVal};
        ms.lastItemCount = static_cast<std::size_t>(cnt);
        if (!ms.source.rootPath.empty()) {
            ms.source.kind = defaultKind;
            out.push_back(std::move(ms));
        }
    }
    return true;
}

bool parseScanObject(const tfm::file::JsonValue& obj, tfm::file::ScanSettings& scan) {
    if (!obj.isObject()) {
        return false;
    }
    std::string modeStr{};
    std::string cmpStr{};
    std::string exactStr{};
    std::string symStr{};
    std::uint32_t fixedOps{scan.fixedParallelOps};
    std::uint32_t ssdOps{scan.ssdParallelOps};
    std::uint32_t hddOps{scan.hddParallelOps};
    std::uint32_t netOps{scan.networkParallelOps};
    std::uint32_t unkOps{scan.unknownParallelOps};
    std::int64_t mtimeTol{scan.mtimeToleranceMs};
    std::uint64_t maxDepth{static_cast<std::uint64_t>(scan.maxDepth)};

    if (!obj.readStr("concurrencyMode", modeStr) ||
        !obj.readU32("fixedParallelOps", fixedOps) ||
        !obj.readU32("ssdParallelOps", ssdOps) ||
        !obj.readU32("hddParallelOps", hddOps) ||
        !obj.readU32("networkParallelOps", netOps) ||
        !obj.readU32("unknownParallelOps", unkOps) ||
        !obj.readStr("compareVariant", cmpStr) ||
        !obj.readStr("exactCompareStrategy", exactStr) ||
        !obj.readI64("mtimeToleranceMs", mtimeTol) ||
        !obj.readStr("symlinkPolicy", symStr) ||
        !obj.readU64("maxDepth", maxDepth) ||
        !obj.readBool("includeHidden", scan.includeHidden) ||
        !obj.readStrArr("ignoreGlobs", scan.ignoreGlobs, kMaxArrayItems) ||
        !obj.readStrArr("ignoreMarkerFiles", scan.ignoreMarkerFiles, kMaxArrayItems) ||
        !obj.readStrArr("excludeFolderNames", scan.excludeFolderNames, kMaxArrayItems)) {
        return false;
    }

    if (!modeStr.empty()) {
        scan.concurrencyMode = slugToMode(modeStr);
    }
    scan.fixedParallelOps = tfm::file::ScanSettings::clampParallelOps(fixedOps);
    scan.ssdParallelOps = tfm::file::ScanSettings::clampParallelOps(ssdOps);
    scan.hddParallelOps = tfm::file::ScanSettings::clampParallelOps(hddOps);
    scan.networkParallelOps = tfm::file::ScanSettings::clampParallelOps(netOps);
    scan.unknownParallelOps = tfm::file::ScanSettings::clampParallelOps(unkOps);
    if (!cmpStr.empty()) {
        scan.compareVariant = slugToCompare(cmpStr);
    }
    if (!exactStr.empty()) {
        scan.exactCompareStrategy = slugToExact(exactStr);
    }
    scan.mtimeToleranceMs = tfm::file::ScanSettings::clampMtimeTolerance(mtimeTol);
    if (!symStr.empty()) {
        scan.symlinkPolicy = slugToSymlink(symStr);
    }
    scan.maxDepth = tfm::file::ScanSettings::clampMaxDepth(static_cast<std::size_t>(maxDepth));

    if (const auto* ov{obj.find("deviceOverrides")}; ov != nullptr) {
        if (!ov->isObject() || (ov->objectVal.size() > kMaxArrayItems)) {
            return false;
        }
        scan.deviceOverrides.clear();
        for (const auto& [k, v] : ov->objectVal) {
            std::uint32_t ops{0U};
            if (!v.readUint32(ops)) {
                return false;
            }
            if (!k.empty()) {
                scan.deviceOverrides[k] = tfm::file::ScanSettings::clampParallelOps(ops);
            }
        }
    }
    return true;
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
    const std::string fullPath{tfm::file::joinRelPath(configDir, fileName)};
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
    const std::string fullPath{tfm::file::joinRelPath(configDir, fileName)};
    if (!backupDir.empty() && fs.exists(fullPath)) {
        static_cast<void>(BackupRotator::rotate(fs, fullPath, backupDir));
    }
    return ConfigT::save(fs, fullPath, cfg);
}

} // namespace

// --- ScrapeSettings ---

double ScrapeSettings::clampMatchScore(double score) noexcept {
    if (!std::isfinite(score)) {
        return kDefaultMatchScore;
    }
    if (score < 0.0) {
        return 0.0;
    }
    if (score > 1.0) {
        return 1.0;
    }
    return score;
}

ScrapeSettings ScrapeSettings::defaultMovies() {
    ScrapeSettings s{};
    s.preferredScraper = "tmdb";
    s.fallbackScrapers = {"omdb", "imdb", "wikidata"};
    s.artworkScrapers = {"tmdb", "fanart"};
    s.subtitleScrapers = {"opensubtitles"};
    s.subtitleLanguages = {"en"};
    return s;
}

ScrapeSettings ScrapeSettings::defaultTvShows() {
    ScrapeSettings s{};
    s.preferredScraper = "tvdb";
    s.fallbackScrapers = {"tmdb", "nextepisode"};
    s.artworkScrapers = {"tvdb", "fanart", "tmdb"};
    s.subtitleScrapers = {"opensubtitles"};
    s.subtitleLanguages = {"en"};
    return s;
}

ScrapeSettings ScrapeSettings::defaultMusic() {
    ScrapeSettings s{};
    s.preferredScraper = "musicbrainz";
    s.fallbackScrapers = {"theaudiodb", "discogs", "lastfm"};
    s.artworkScrapers = {"theaudiodb", "fanart"};
    s.subtitleScrapers = {};
    s.subtitleLanguages = {};
    return s;
}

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
    if (jsonText.empty() || (jsonText.size() > kMaxConfigBytes)) {
        return false;
    }
    tfm::file::JsonValue root{};
    if ((tfm::file::JsonLite::parse(jsonText, root, kConfigMaxDepth) != tfm::file::JsonError::Ok) ||
        !root.isObject()) {
        return false;
    }
    if (!root.readU32("version", outCfg.version) ||
        !root.readBool("autoIndexMedia", outCfg.autoIndexMedia) ||
        !root.readStr("renamerTemplate", outCfg.renamerTemplate) ||
        !readSourcesField(root, DataSourceKind::GenericFiles, outCfg.dataSources)) {
        return false;
    }
    if (const auto* scan{root.find("scan")}; scan != nullptr) {
        if (!parseScanObject(*scan, outCfg.scan)) {
            return false;
        }
    }
    return true;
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
    appendScrapeObject(out, cfg.scrape);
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
    if (jsonText.empty() || (jsonText.size() > kMaxConfigBytes)) {
        return false;
    }
    tfm::file::JsonValue root{};
    if ((tfm::file::JsonLite::parse(jsonText, root, kConfigMaxDepth) != tfm::file::JsonError::Ok) ||
        !root.isObject()) {
        return false;
    }
    return root.readU32("version", outCfg.version) &&
           readSourcesField(root, DataSourceKind::Movies, outCfg.dataSources) &&
           readScrapeField(root, outCfg.scrape) &&
           root.readStr("nfoFormat", outCfg.nfoFormat) &&
           root.readStr("nfoFilename", outCfg.nfoFilename) &&
           root.readStrArr("nfoFilenames", outCfg.nfoFilenames, kMaxArrayItems) &&
           root.readStr("discNfoPlacement", outCfg.discNfoPlacement) &&
           root.readStr("setArtworkFolder", outCfg.setArtworkFolder) &&
           root.readStr("setArtworkLayout", outCfg.setArtworkLayout) &&
           root.readStr("setArtworkIdSuffix", outCfg.setArtworkIdSuffix) &&
           root.readBool("skipGenericNfoMultiMovie", outCfg.skipGenericNfoMultiMovie) &&
           root.readBool("parseNfoOnScan", outCfg.parseNfoOnScan) &&
           root.readStr("renamerFolderPattern", outCfg.renamerFolderPattern) &&
           root.readStr("renamerFilePattern", outCfg.renamerFilePattern) &&
           root.readStr("posterTemplate", outCfg.posterTemplate) &&
           root.readStr("fanartTemplate", outCfg.fanartTemplate) &&
           root.readBool("cacheActorThumbs", outCfg.cacheActorThumbs) &&
           root.readStr("trailerTemplate", outCfg.trailerTemplate) &&
           root.readU64("minVideoSizeBytes", outCfg.minVideoSizeBytes) &&
           root.readBool("enableStacking", outCfg.enableStacking) &&
           root.readBool("detectDiscFolders", outCfg.detectDiscFolders) &&
           root.readBool("ignoreSamples", outCfg.ignoreSamples) &&
           root.readBool("probeMediaOnScan", outCfg.probeMediaOnScan) &&
           root.readStrArr("extrasFolderNames", outCfg.extrasFolderNames, kMaxArrayItems) &&
           root.readStrArr("trailerFolderNames", outCfg.trailerFolderNames, kMaxArrayItems) &&
           root.readStrArr("subtitleFolderNames", outCfg.subtitleFolderNames, kMaxArrayItems) &&
           root.readStrArr("artworkFolderNames", outCfg.artworkFolderNames, kMaxArrayItems) &&
           root.readStrArr("cleanTitleTokens", outCfg.cleanTitleTokens, kMaxArrayItems);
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
    appendScrapeObject(out, cfg.scrape);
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
    if (jsonText.empty() || (jsonText.size() > kMaxConfigBytes)) {
        return false;
    }
    tfm::file::JsonValue root{};
    if ((tfm::file::JsonLite::parse(jsonText, root, kConfigMaxDepth) != tfm::file::JsonError::Ok) ||
        !root.isObject()) {
        return false;
    }
    return root.readU32("version", outCfg.version) &&
           readSourcesField(root, DataSourceKind::TvShows, outCfg.dataSources) &&
           readScrapeField(root, outCfg.scrape) &&
           root.readStr("nfoFormat", outCfg.nfoFormat) &&
           root.readStr("showNfoFilename", outCfg.showNfoFilename) &&
           root.readStr("episodeNfoFilename", outCfg.episodeNfoFilename) &&
           root.readBool("parseNfoOnScan", outCfg.parseNfoOnScan) &&
           root.readStr("renamerShowFolderPattern", outCfg.renamerShowFolderPattern) &&
           root.readStr("renamerSeasonFolderPattern", outCfg.renamerSeasonFolderPattern) &&
           root.readStr("renamerEpisodeFilePattern", outCfg.renamerEpisodeFilePattern) &&
           root.readStr("specialsFolderName", outCfg.specialsFolderName) &&
           root.readStr("posterTemplate", outCfg.posterTemplate) &&
           root.readStr("fanartTemplate", outCfg.fanartTemplate) &&
           root.readBool("cacheActorThumbs", outCfg.cacheActorThumbs) &&
           root.readU64("minVideoSizeBytes", outCfg.minVideoSizeBytes) &&
           root.readBool("ignoreSamples", outCfg.ignoreSamples) &&
           root.readBool("probeMediaOnScan", outCfg.probeMediaOnScan) &&
           root.readStrArr("subtitleFolderNames", outCfg.subtitleFolderNames, kMaxArrayItems) &&
           root.readStrArr("artworkFolderNames", outCfg.artworkFolderNames, kMaxArrayItems) &&
           root.readStrArr("cleanTitleTokens", outCfg.cleanTitleTokens, kMaxArrayItems);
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
    appendScrapeObject(out, cfg.scrape);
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
    if (jsonText.empty() || (jsonText.size() > kMaxConfigBytes)) {
        return false;
    }
    tfm::file::JsonValue root{};
    if ((tfm::file::JsonLite::parse(jsonText, root, kConfigMaxDepth) != tfm::file::JsonError::Ok) ||
        !root.isObject()) {
        return false;
    }
    std::string layoutStr{};
    if (!root.readU32("version", outCfg.version) ||
        !readSourcesField(root, DataSourceKind::Music, outCfg.dataSources) ||
        !readScrapeField(root, outCfg.scrape) ||
        !root.readBool("parseNfoOnScan", outCfg.parseNfoOnScan) ||
        !root.readStr("renamerArtistFolderPattern", outCfg.renamerArtistFolderPattern) ||
        !root.readStr("renamerAlbumFolderPattern", outCfg.renamerAlbumFolderPattern) ||
        !root.readStr("renamerTrackFilePattern", outCfg.renamerTrackFilePattern) ||
        !root.readStr("coverTemplate", outCfg.coverTemplate) ||
        !root.readStr("musicLayout", layoutStr) ||
        !root.readU64("minAudioSizeBytes", outCfg.minAudioSizeBytes) ||
        !root.readBool("attachMusicSidecars", outCfg.attachMusicSidecars) ||
        !root.readBool("probeMediaOnScan", outCfg.probeMediaOnScan) ||
        !root.readStrArr("artworkFolderNames", outCfg.artworkFolderNames, kMaxArrayItems) ||
        !root.readStrArr("cleanTitleTokens", outCfg.cleanTitleTokens, kMaxArrayItems)) {
        return false;
    }
    if (!layoutStr.empty()) {
        outCfg.musicLayout = slugToLayout(layoutStr);
    }
    return true;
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
