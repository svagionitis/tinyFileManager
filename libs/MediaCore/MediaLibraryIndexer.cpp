/// @file MediaLibraryIndexer.cpp
/// @brief Implementation of tinyMediaManager-style Movie, TV Show, and Music entity grouping.
#include "MediaLibraryIndexer.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "AudioTagReader.h"
#include "CancelToken.h"
#include "CompositeMediaProbe.h"
#include "FileClassifier.h"
#include "FileScanner.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "IFileSystem.h"
#include "IMediaProbe.h"
#include "MediaEntities.h"
#include "MediaScanSettings.h"
#include "MediaValueObjects.h"
#include "NfoCodec.h"
#include "NfoNamingPolicy.h"
#include "XmlLite.h"

namespace tfm::media {

namespace {

std::string joinFsPath(std::string_view root, std::string_view rel) {
    if (rel.empty()) {
        return std::string{root};
    }
    std::string out{root};
    if (!out.empty() && out.back() != '/' && out.back() != '\\') {
        out.push_back('/');
    }
    out.append(rel);
    return out;
}

std::vector<std::string_view> splitPath(std::string_view relPath) {
    std::vector<std::string_view> segs{};
    std::size_t pos{0U};
    while (pos < relPath.size()) {
        const std::size_t slash{relPath.find('/', pos)};
        const std::size_t end{(slash == std::string_view::npos) ? relPath.size() : slash};
        if (end > pos) {
            segs.push_back(relPath.substr(pos, end - pos));
        }
        if (slash == std::string_view::npos) {
            break;
        }
        pos = slash + 1U;
    }
    return segs;
}

std::string joinSegs(const std::vector<std::string_view>& segs, std::size_t count) {
    std::string out{};
    for (std::size_t i{0U}; i < count && i < segs.size(); ++i) {
        if (i > 0U) {
            out.push_back('/');
        }
        out.append(segs[i]);
    }
    return out;
}

MediaFile makeMediaFile(const tfm::file::ScannedEntry& e, tfm::file::MediaFileKind kindOverride) {
    MediaFile mf{};
    mf.relativePath = e.path.str();
    mf.size = tfm::file::FileSize{e.stat.sizeBytes};
    mf.mtime = tfm::file::FileTimestamp{e.stat.mtimeMs};
    mf.kind = kindOverride;
    return mf;
}

bool hasProbedTech(const TechInfo& t) noexcept {
    return t.width > 0U || t.height > 0U || !t.videoCodec.empty() || !t.audioCodec.empty() ||
           t.sampleRateHz > 0U || t.bitrateKbps > 0U || t.durationMs > 0U || !t.audioStreams.empty();
}

bool tryReusePriorTech(const PriorMediaFileMap* priorFiles, MediaFile& mf) {
    if (priorFiles == nullptr || mf.relativePath.empty()) {
        return false;
    }
    const auto it{priorFiles->find(mf.relativePath)};
    if (it == priorFiles->end()) {
        return false;
    }
    if (it->second.size == mf.size && it->second.mtime == mf.mtime &&
        hasProbedTech(it->second.tech)) {
        mf.tech = it->second.tech;
        return true;
    }
    return false;
}

void probeCollectedFiles(const tfm::file::IFileSystem& fs,
                         std::string_view rootDir,
                         const MediaScanSettings& settings,
                         const IndexProbeOptions& probeOpts,
                         const std::vector<MediaFile*>& mediaFiles) {
    if (!settings.probeMediaOnScan || mediaFiles.empty()) {
        return;
    }

    std::vector<MediaFile*> toProbe{};
    toProbe.reserve(mediaFiles.size());
    for (MediaFile* mf : mediaFiles) {
        if (mf == nullptr) {
            continue;
        }
        if (mf->kind != tfm::file::MediaFileKind::Video &&
            mf->kind != tfm::file::MediaFileKind::Audio) {
            continue;
        }
        if (hasProbedTech(mf->tech) || tryReusePriorTech(probeOpts.priorFiles, *mf)) {
            continue;
        }
        toProbe.push_back(mf);
    }

    if (toProbe.empty()) {
        return;
    }

    std::optional<CompositeMediaProbe> defaultProbe{};
    const IMediaProbe* activeProbe{probeOpts.probe};
    if (activeProbe == nullptr) {
        defaultProbe.emplace();
        activeProbe = &(*defaultProbe);
    }

    const std::uint64_t total{static_cast<std::uint64_t>(toProbe.size())};
    std::uint64_t completed{0U};
    for (MediaFile* mf : toProbe) {
        if (probeOpts.cancel != nullptr && probeOpts.cancel->isCanceled()) {
            break;
        }
        TechInfo info{};
        if (activeProbe->probe(fs, joinFsPath(rootDir, mf->relativePath), info) == ProbeError::Ok) {
            mf->tech = std::move(info);
        }
        ++completed;
        if (probeOpts.onProgress) {
            probeOpts.onProgress(IndexProgress{completed, total, mf->relativePath});
        }
    }
}

void backfillMovieRuntimes(std::vector<Movie>& movies) {
    for (Movie& movie : movies) {
        if (movie.runtime.has_value()) {
            continue;
        }
        for (const MediaFile& mf : movie.files) {
            if (mf.kind == tfm::file::MediaFileKind::Video && mf.tech.durationMs > 0U) {
                std::uint64_t secs{(mf.tech.durationMs + 500U) / 1000U};
                if (secs == 0U) {
                    secs = 1U;
                }
                if (secs <= RuntimeSeconds::kMaxSeconds) {
                    movie.runtime = RuntimeSeconds::create(static_cast<std::uint32_t>(secs));
                }
                break;
            }
        }
    }
}

void backfillSongDurations(std::vector<Song>& songs) {
    for (Song& song : songs) {
        if (song.durationSec == 0U && song.file.tech.durationMs > 0U) {
            song.durationSec = static_cast<std::uint32_t>(song.file.tech.durationMs / 1000U);
        }
    }
}

bool readTextFile(const tfm::file::IFileSystem& fs,
                  std::string_view fullPath,
                  std::string& outText) {
    std::vector<std::uint8_t> bytes{};
    if (fs.readBytes(fullPath, bytes) != tfm::file::FileError::Ok) {
        return false;
    }
    outText.clear();
    outText.reserve(bytes.size());
    for (std::uint8_t b : bytes) {
        outText.push_back(static_cast<char>(b));
    }
    return true;
}

ArtworkKind classifyArtworkKind(std::string_view fileName) noexcept {
    const std::string_view stem{tfm::file::FileClassifier::stemOf(fileName)};
    if (tfm::file::endsWithIgnoreCase(stem, "clearart")) {
        return ArtworkKind::ClearArt;
    }
    if (tfm::file::endsWithIgnoreCase(stem, "keyart")) {
        return ArtworkKind::KeyArt;
    }
    if (tfm::file::endsWithIgnoreCase(stem, "characterart")) {
        return ArtworkKind::CharacterArt;
    }
    if (tfm::file::endsWithIgnoreCase(stem, "fanart") ||
        tfm::file::equalsIgnoreCase(stem, "backdrop")) {
        return ArtworkKind::Fanart;
    }
    if (tfm::file::endsWithIgnoreCase(stem, "banner")) {
        return ArtworkKind::Banner;
    }
    if (tfm::file::endsWithIgnoreCase(stem, "clearlogo") ||
        tfm::file::equalsIgnoreCase(stem, "logo")) {
        return ArtworkKind::ClearLogo;
    }
    if (tfm::file::endsWithIgnoreCase(stem, "thumb") ||
        tfm::file::endsWithIgnoreCase(stem, "landscape")) {
        return ArtworkKind::Thumb;
    }
    if (tfm::file::endsWithIgnoreCase(stem, "disc") ||
        tfm::file::endsWithIgnoreCase(stem, "cdart")) {
        return ArtworkKind::DiscArt;
    }
    return ArtworkKind::Poster;
}

bool startsWithIgnoreCaseAscii(std::string_view text, std::string_view prefix) noexcept {
    if (text.size() < prefix.size()) {
        return false;
    }
    return tfm::file::equalsIgnoreCase(text.substr(0U, prefix.size()), prefix);
}

ArtworkKind classifyArtworkPath(std::string_view relPath) noexcept {
    const std::size_t lastSlash{relPath.find_last_of("/\\")};
    const std::string_view fileName{
        (lastSlash == std::string_view::npos) ? relPath : relPath.substr(lastSlash + 1U)};
    if (lastSlash != std::string_view::npos) {
        const std::string_view parentPath{relPath.substr(0U, lastSlash)};
        const std::size_t prevSlash{parentPath.find_last_of("/\\")};
        const std::string_view parentName{
            (prevSlash == std::string_view::npos) ? parentPath : parentPath.substr(prevSlash + 1U)};
        if (tfm::file::equalsIgnoreCase(parentName, "extrafanart")) {
            return ArtworkKind::ExtraFanart;
        }
        if (tfm::file::equalsIgnoreCase(parentName, "extrathumbs")) {
            return ArtworkKind::ExtraThumbs;
        }
    }

    const std::string_view stem{tfm::file::FileClassifier::stemOf(fileName)};
    if (startsWithIgnoreCaseAscii(stem, "season")) {
        const std::string_view rest{stem.substr(6U)};
        const bool isSeasonPrefix{
            (!rest.empty() && tfm::file::isAsciiDigit(rest[0U])) ||
            startsWithIgnoreCaseAscii(rest, "-all")};
        if (isSeasonPrefix) {
            if (tfm::file::endsWithIgnoreCase(stem, "poster")) {
                return ArtworkKind::SeasonPoster;
            }
            if (tfm::file::endsWithIgnoreCase(stem, "fanart")) {
                return ArtworkKind::SeasonFanart;
            }
            if (tfm::file::endsWithIgnoreCase(stem, "banner")) {
                return ArtworkKind::SeasonBanner;
            }
            if (tfm::file::endsWithIgnoreCase(stem, "thumb")) {
                return ArtworkKind::SeasonThumb;
            }
        }
    }
    return classifyArtworkKind(fileName);
}

bool isSampleFolderPath(const std::vector<std::string_view>& segs) noexcept {
    if (segs.size() < 2U) {
        return false;
    }
    for (std::size_t i{0U}; i + 1U < segs.size(); ++i) {
        if (tfm::file::equalsIgnoreCase(segs[i], "sample") ||
            tfm::file::equalsIgnoreCase(segs[i], "samples")) {
            return true;
        }
    }
    return false;
}

bool findDiscFolderIndex(const std::vector<std::string_view>& segs, std::size_t& outIdx) noexcept {
    if (segs.size() < 2U) {
        return false;
    }
    for (std::size_t i{0U}; i + 1U < segs.size(); ++i) {
        if (tfm::file::equalsIgnoreCase(segs[i], "BDMV") ||
            tfm::file::equalsIgnoreCase(segs[i], "VIDEO_TS")) {
            outIdx = i;
            return true;
        }
    }
    return false;
}

bool isDiscSubfolder(std::string_view folderName, std::uint16_t& outDisc) noexcept {
    std::size_t pos{0U};
    if (folderName.size() >= 5U && tfm::file::equalsIgnoreCase(folderName.substr(0U, 4U), "disc")) {
        pos = 4U;
    } else if (folderName.size() >= 3U &&
               tfm::file::equalsIgnoreCase(folderName.substr(0U, 2U), "cd")) {
        pos = 2U;
    } else {
        return false;
    }
    while (pos < folderName.size() &&
           (folderName[pos] == ' ' || folderName[pos] == '-' || folderName[pos] == '_')) {
        ++pos;
    }
    if (pos >= folderName.size() || !tfm::file::isAsciiDigit(folderName[pos])) {
        return false;
    }
    std::uint32_t acc{0U};
    while (pos < folderName.size() && tfm::file::isAsciiDigit(folderName[pos])) {
        acc = (acc * 10U) + static_cast<std::uint32_t>(folderName[pos] - '0');
        ++pos;
    }
    if (pos != folderName.size() || acc == 0U || acc > 99U) {
        return false;
    }
    outDisc = static_cast<std::uint16_t>(acc);
    return true;
}

bool stemMatchesSidecar(std::string_view baseStem, std::string_view sidecarName) noexcept {
    const std::string_view sideStem{tfm::file::FileClassifier::stemOf(sidecarName)};
    if (tfm::file::equalsIgnoreCase(sideStem, baseStem)) {
        return true;
    }
    if (sideStem.size() > baseStem.size()) {
        const std::string_view pfx{sideStem.substr(0U, baseStem.size())};
        const char sep{sideStem[baseStem.size()]};
        if (tfm::file::equalsIgnoreCase(pfx, baseStem) &&
            (sep == '.' || sep == '-' || sep == '_' || sep == ' ')) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool containsTokenCi(std::string_view hay, std::string_view needle) noexcept {
    if (needle.empty() || (needle.size() > hay.size())) {
        return false;
    }
    auto isSep = [](char ch) noexcept -> bool {
        return !tfm::file::isAsciiAlpha(ch) && !tfm::file::isAsciiDigit(ch);
    };
    for (std::size_t i{0U}; (i + needle.size()) <= hay.size(); ++i) {
        if ((i > 0U) && !isSep(hay[i - 1U])) {
            continue;
        }
        const std::size_t end{i + needle.size()};
        if ((end < hay.size()) && !isSep(hay[end])) {
            continue;
        }
        bool match{true};
        for (std::size_t j{0U}; j < needle.size(); ++j) {
            if (tfm::file::toLowerAscii(hay[i + j]) != tfm::file::toLowerAscii(needle[j])) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

void detectMovieTokens(std::string_view relPath, Movie& movie) noexcept {
    const std::string_view ext{tfm::file::FileClassifier::extensionOf(relPath)};
    if (tfm::file::equalsIgnoreCase(ext, "disc")) {
        movie.isOffline = true;
        if (movie.mediaSource == MediaSource::Unknown) {
            movie.mediaSource = MediaSource::DiscStub;
        }
    }
    if (movie.mediaSource == MediaSource::Unknown) {
        if ((containsTokenCi(relPath, "uhd") || containsTokenCi(relPath, "2160p")) &&
            (containsTokenCi(relPath, "bluray") || containsTokenCi(relPath, "blu-ray") ||
             containsTokenCi(relPath, "remux"))) {
            movie.mediaSource = MediaSource::UhdBluRay;
        } else if (containsTokenCi(relPath, "bluray") || containsTokenCi(relPath, "blu-ray") ||
                   containsTokenCi(relPath, "bdrip") || containsTokenCi(relPath, "bdremux")) {
            movie.mediaSource = MediaSource::BluRay;
        } else if (containsTokenCi(relPath, "web-dl") || containsTokenCi(relPath, "webdl")) {
            movie.mediaSource = MediaSource::WebDl;
        } else if (containsTokenCi(relPath, "webrip") || containsTokenCi(relPath, "web-rip")) {
            movie.mediaSource = MediaSource::WebRip;
        } else if (containsTokenCi(relPath, "dvdrip") || containsTokenCi(relPath, "dvd")) {
            movie.mediaSource = MediaSource::Dvd;
        } else if (containsTokenCi(relPath, "hdtv")) {
            movie.mediaSource = MediaSource::Hdtv;
        }
    }
    if (movie.edition == MediaEdition::None) {
        if (containsTokenCi(relPath, "director's cut") ||
            containsTokenCi(relPath, "directors.cut") ||
            containsTokenCi(relPath, "directors cut")) {
            movie.edition = MediaEdition::DirectorsCut;
        } else if (containsTokenCi(relPath, "extended")) {
            movie.edition = MediaEdition::Extended;
        } else if (containsTokenCi(relPath, "unrated")) {
            movie.edition = MediaEdition::Unrated;
        } else if (containsTokenCi(relPath, "imax")) {
            movie.edition = MediaEdition::Imax;
        } else if (containsTokenCi(relPath, "remastered")) {
            movie.edition = MediaEdition::Remastered;
        } else if (containsTokenCi(relPath, "special.edition") ||
                   containsTokenCi(relPath, "special edition")) {
            movie.edition = MediaEdition::SpecialEdition;
        } else if (containsTokenCi(relPath, "ultimate.edition") ||
                   containsTokenCi(relPath, "ultimate edition")) {
            movie.edition = MediaEdition::UltimateEdition;
        } else if (containsTokenCi(relPath, "theatrical")) {
            movie.edition = MediaEdition::Theatrical;
        }
    }
    if (!movie.is3D) {
        if (containsTokenCi(relPath, "3d") || containsTokenCi(relPath, "hsbs") ||
            containsTokenCi(relPath, "hou") || containsTokenCi(relPath, "htab") ||
            containsTokenCi(relPath, "mvc")) {
            movie.is3D = true;
        }
    }
}

} // namespace

std::vector<Movie> MediaLibraryIndexer::indexMovies(
    const tfm::file::IFileSystem& fs,
    MediaId sourceId,
    std::string_view rootDir,
    const std::vector<tfm::file::ScannedEntry>& entries,
    const MediaScanSettings& settings,
    const IndexProbeOptions& probeOpts) {
    struct AttachedSidecar final {
        const tfm::file::ScannedEntry* entry{nullptr};
        tfm::file::MediaFileKind kind{tfm::file::MediaFileKind::Other};
    };
    struct VideoPart final {
        const tfm::file::ScannedEntry* entry{nullptr};
        std::uint16_t partNum{0U};
        std::string baseStem{};
    };
    struct DirBucket final {
        bool isDiscFolder{false};
        std::map<std::string, std::vector<VideoPart>, std::less<>> moviesByKey{};
        std::vector<AttachedSidecar> sidecars{};
    };

    std::map<std::string, DirBucket, std::less<>> buckets{};

    for (const tfm::file::ScannedEntry& e : entries) {
        const std::vector<std::string_view> segs{splitPath(e.path.view())};
        if (segs.empty()) {
            continue;
        }
        if (settings.ignoreSamples &&
            (e.kind == tfm::file::MediaFileKind::Sample || isSampleFolderPath(segs))) {
            continue;
        }

        // Collapse BDMV / VIDEO_TS optical disc structures into parent movie folder.
        std::size_t discIdx{0U};
        if (settings.detectDiscFolders && findDiscFolderIndex(segs, discIdx)) {
            const std::string discRoot{(discIdx > 0U) ? joinSegs(segs, discIdx) : std::string{}};
            DirBucket& b{buckets[discRoot]};
            b.isDiscFolder = true;
            const std::string_view discExt{tfm::file::FileClassifier::extensionOf(e.path.fileName())};
            if ((e.kind == tfm::file::MediaFileKind::Video) ||
                tfm::file::equalsIgnoreCase(discExt, "vob")) {
                b.moviesByKey["__disc__"].push_back(VideoPart{&e, 0U, discRoot});
            } else if (e.kind == tfm::file::MediaFileKind::Nfo) {
                // Preserve disc-folder NFOs (VIDEO_TS/VIDEO_TS.nfo, BDMV/index.nfo) for parsing.
                b.sidecars.push_back(AttachedSidecar{&e, tfm::file::MediaFileKind::Nfo});
            } else {
                b.sidecars.push_back(AttachedSidecar{&e, tfm::file::MediaFileKind::DiscStructure});
            }
            continue;
        }

        // Check for tinyMediaManager sidecar subfolders (extras/, trailers/, subs/, extrafanart/).
        if (segs.size() >= 2U) {
            const std::string_view subFolder{segs[segs.size() - 2U]};
            const std::string parentDir{joinSegs(segs, segs.size() - 2U)};
            if (MediaScanSettings::matchesFolderList(subFolder, settings.extrasFolderNames)) {
                buckets[parentDir].sidecars.push_back(
                    AttachedSidecar{&e, tfm::file::MediaFileKind::Extra});
                continue;
            }
            if (MediaScanSettings::matchesFolderList(subFolder, settings.trailerFolderNames)) {
                buckets[parentDir].sidecars.push_back(
                    AttachedSidecar{&e, tfm::file::MediaFileKind::Trailer});
                continue;
            }
            if (MediaScanSettings::matchesFolderList(subFolder, settings.subtitleFolderNames)) {
                buckets[parentDir].sidecars.push_back(
                    AttachedSidecar{&e, tfm::file::MediaFileKind::Subtitle});
                continue;
            }
            if (MediaScanSettings::matchesFolderList(subFolder, settings.artworkFolderNames)) {
                buckets[parentDir].sidecars.push_back(
                    AttachedSidecar{&e, tfm::file::MediaFileKind::Artwork});
                continue;
            }
        }

        const std::string dirKey{joinSegs(segs, segs.size() - 1U)};
        if (e.kind == tfm::file::MediaFileKind::Video) {
            if (e.stat.sizeBytes < settings.minVideoSizeBytes) {
                continue;
            }
            const std::string_view stem{tfm::file::FileClassifier::stemOf(e.path.fileName())};
            tfm::file::StackMarker sm{};
            if (settings.enableStacking &&
                tfm::file::FileClassifier::parseStackMarker(stem, sm)) {
                buckets[dirKey].moviesByKey[tfm::file::toLowerAsciiCopy(sm.baseStem)].push_back(
                    VideoPart{&e, sm.partNumber, std::string{sm.baseStem}});
            } else {
                buckets[dirKey].moviesByKey[tfm::file::toLowerAsciiCopy(stem)].push_back(
                    VideoPart{&e, 0U, std::string{stem}});
            }
        } else {
            buckets[dirKey].sidecars.push_back(AttachedSidecar{&e, e.kind});
        }
    }

    std::vector<Movie> movies{};
    std::uint64_t nextId{1U};

    for (auto& kv : buckets) {
        const std::string& dirKey{kv.first};
        DirBucket& bucket{kv.second};
        if (bucket.moviesByKey.empty()) {
            continue;
        }

        const bool singleMovieDir{(bucket.moviesByKey.size() == 1U) && !dirKey.empty()};
        for (auto& mvKv : bucket.moviesByKey) {
            auto& parts{mvKv.second};
            std::sort(parts.begin(), parts.end(), [](const VideoPart& a, const VideoPart& b) {
                if (a.partNum != b.partNum) {
                    return a.partNum < b.partNum;
                }
                return a.entry->path < b.entry->path;
            });

            Movie movie{};
            movie.id = MediaId{nextId++};
            movie.sourceId = sourceId;

            for (const VideoPart& p : parts) {
                movie.files.push_back(makeMediaFile(*p.entry, tfm::file::MediaFileKind::Video));
            }

            const std::string& baseStem{parts[0U].baseStem};
            std::vector<std::string> candidateNfos{};

            for (const AttachedSidecar& sc : bucket.sidecars) {
                const bool attach{singleMovieDir ||
                                  bucket.isDiscFolder ||
                                  stemMatchesSidecar(baseStem, sc.entry->path.fileName())};
                if (!attach) {
                    continue;
                }
                movie.files.push_back(makeMediaFile(*sc.entry, sc.kind));
                if (sc.kind == tfm::file::MediaFileKind::Artwork) {
                    movie.artwork.push_back(ArtworkRef{
                        sc.entry->path.str(), classifyArtworkPath(sc.entry->path.str())});
                } else if (sc.kind == tfm::file::MediaFileKind::Nfo) {
                    candidateNfos.push_back(sc.entry->path.str());
                }
            }

            const std::string nfoRelPath{NfoNamingPolicy::selectPrimaryNfo(
                candidateNfos, movie, NfoNamingPolicy{})};

            // Optional NFO XML hydration (preserving physical files and artwork).
            if (settings.parseNfoOnScan && !nfoRelPath.empty()) {
                std::string xml{};
                if (readTextFile(fs, joinFsPath(rootDir, nfoRelPath), xml)) {
                    Movie parsed{};
                    if (NfoCodec::parseMovieNfo(xml, parsed) == XmlError::Ok) {
                        parsed.id = movie.id;
                        parsed.sourceId = movie.sourceId;
                        parsed.files = std::move(movie.files);
                        if (parsed.artwork.empty()) {
                            parsed.artwork = std::move(movie.artwork);
                        }
                        movie = std::move(parsed);
                    }
                }
            }

            if (movie.title.empty()) {
                std::string_view rawName{baseStem};
                if (singleMovieDir || bucket.isDiscFolder) {
                    const std::size_t slash{dirKey.rfind('/')};
                    rawName = (slash == std::string::npos) ? std::string_view{dirKey}
                                                           : std::string_view{dirKey}.substr(slash + 1U);
                }
                std::string_view titlePart{};
                std::uint16_t yr{0U};
                if (tfm::file::FileClassifier::parseYearSuffix(rawName, titlePart, yr)) {
                    movie.title = settings.cleanTitle(titlePart);
                    movie.year = ReleaseYear::create(yr);
                } else {
                    movie.title = settings.cleanTitle(rawName);
                }
            }

            if (!movie.files.empty()) {
                detectMovieTokens(movie.files[0U].relativePath, movie);
            }
            movies.push_back(std::move(movie));
        }
    }

    std::sort(movies.begin(), movies.end(), [](const Movie& a, const Movie& b) {
        return a.title < b.title;
    });

    if (settings.probeMediaOnScan) {
        std::vector<MediaFile*> mediaFiles{};
        for (Movie& m : movies) {
            for (MediaFile& mf : m.files) {
                mediaFiles.push_back(&mf);
            }
        }
        probeCollectedFiles(fs, rootDir, settings, probeOpts, mediaFiles);
        backfillMovieRuntimes(movies);
    }
    return movies;
}

std::vector<TvShow> MediaLibraryIndexer::indexTvShows(
    const tfm::file::IFileSystem& fs,
    MediaId sourceId,
    std::string_view rootDir,
    const std::vector<tfm::file::ScannedEntry>& entries,
    const MediaScanSettings& settings,
    const IndexProbeOptions& probeOpts) {
    struct ShowBucket final {
        std::vector<const tfm::file::ScannedEntry*> allEntries{};
    };

    std::map<std::string, ShowBucket, std::less<>> showBuckets{};
    for (const tfm::file::ScannedEntry& e : entries) {
        const std::vector<std::string_view> segs{splitPath(e.path.view())};
        if (segs.empty()) {
            continue;
        }
        if (settings.ignoreSamples &&
            (e.kind == tfm::file::MediaFileKind::Sample || isSampleFolderPath(segs))) {
            continue;
        }
        const std::string showKey{(segs.size() >= 2U) ? std::string{segs[0U]} : std::string{"Unsorted"}};
        showBuckets[showKey].allEntries.push_back(&e);
    }

    std::vector<TvShow> shows{};
    std::uint64_t nextShowId{1U};
    std::uint64_t nextEpId{1U};

    for (const auto& kv : showBuckets) {
        const std::string& showDir{kv.first};
        TvShow show{};
        show.id = MediaId{nextShowId++};
        show.sourceId = sourceId;

        std::string showNfoRel{};
        std::map<std::uint16_t, std::map<std::uint16_t, Episode>> seasonMap{};
        std::vector<const tfm::file::ScannedEntry*> sidecars{};

        // Pass 1: Collect show-level NFO/artwork and episode primary videos.
        for (const tfm::file::ScannedEntry* e : kv.second.allEntries) {
            const std::vector<std::string_view> segs{splitPath(e->path.view())};
            if (segs.size() == 2U && e->kind == tfm::file::MediaFileKind::Nfo &&
                tfm::file::equalsIgnoreCase(e->path.fileName(), "tvshow.nfo")) {
                showNfoRel = e->path.str();
                continue;
            }
            if (segs.size() == 2U && e->kind == tfm::file::MediaFileKind::Artwork) {
                show.artwork.push_back(
                    ArtworkRef{e->path.str(), classifyArtworkPath(e->path.str())});
                continue;
            }

            if (e->kind != tfm::file::MediaFileKind::Video) {
                sidecars.push_back(e);
                continue;
            }
            if (e->stat.sizeBytes < settings.minVideoSizeBytes) {
                continue;
            }
            if (segs.size() >= 3U &&
                MediaScanSettings::matchesFolderList(segs[segs.size() - 2U],
                                                     settings.extrasFolderNames)) {
                sidecars.push_back(e);
                continue;
            }

            tfm::file::EpisodeTag tag{};
            const bool hasTag{tfm::file::FileClassifier::parseEpisodeTag(e->path.fileName(), tag)};
            std::uint16_t seasonNum{hasTag ? tag.season : static_cast<std::uint16_t>(1U)};
            std::uint16_t epNum{hasTag ? tag.episode : static_cast<std::uint16_t>(0U)};

            if (!hasTag && segs.size() >= 3U) {
                std::uint16_t folderSeason{0U};
                if (tfm::file::FileClassifier::isSeasonFolder(segs[1U], folderSeason)) {
                    seasonNum = folderSeason;
                }
            }
            if (epNum == 0U) {
                epNum = static_cast<std::uint16_t>(seasonMap[seasonNum].size() + 1U);
            }

            Episode& ep{seasonMap[seasonNum][epNum]};
            if (!ep.id.isValid()) {
                ep.id = MediaId{nextEpId++};
                ep.showId = show.id;
                ep.seasonNumber = seasonNum;
                ep.episodeNumber = epNum;
                ep.title = settings.cleanTitle(tfm::file::FileClassifier::stemOf(e->path.fileName()));
            }
            ep.files.push_back(makeMediaFile(*e, tfm::file::MediaFileKind::Video));
        }

        // Pass 2: Attach episode sidecars (subtitles, episode NFOs, thumbs) by stem match.
        for (const tfm::file::ScannedEntry* sc : sidecars) {
            for (auto& sKv : seasonMap) {
                for (auto& eKv : sKv.second) {
                    Episode& ep{eKv.second};
                    if (ep.files.empty()) {
                        continue;
                    }
                    const std::string_view epStem{
                        tfm::file::FileClassifier::stemOf(ep.files[0U].relativePath)};
                    if (!stemMatchesSidecar(epStem, sc->path.fileName())) {
                        continue;
                    }
                    ep.files.push_back(makeMediaFile(*sc, sc->kind));
                    if (settings.parseNfoOnScan && sc->kind == tfm::file::MediaFileKind::Nfo) {
                        std::string xml{};
                        if (readTextFile(fs, joinFsPath(rootDir, sc->path.view()), xml)) {
                            Episode parsed{};
                            if (NfoCodec::parseEpisodeNfo(xml, parsed) == XmlError::Ok) {
                                parsed.id = ep.id;
                                parsed.showId = ep.showId;
                                parsed.seasonNumber = ep.seasonNumber;
                                parsed.episodeNumber = ep.episodeNumber;
                                parsed.files = std::move(ep.files);
                                ep = std::move(parsed);
                            }
                        }
                    }
                }
            }
        }

        if (settings.parseNfoOnScan && !showNfoRel.empty()) {
            std::string xml{};
            if (readTextFile(fs, joinFsPath(rootDir, showNfoRel), xml)) {
                TvShow parsed{};
                if (NfoCodec::parseTvShowNfo(xml, parsed) == XmlError::Ok) {
                    parsed.id = show.id;
                    parsed.sourceId = show.sourceId;
                    if (parsed.artwork.empty()) {
                        parsed.artwork = std::move(show.artwork);
                    }
                    show = std::move(parsed);
                }
            }
        }

        if (show.title.empty()) {
            std::string_view titlePart{};
            std::uint16_t yr{0U};
            if (tfm::file::FileClassifier::parseYearSuffix(showDir, titlePart, yr)) {
                show.title = settings.cleanTitle(titlePart);
                show.year = ReleaseYear::create(yr);
            } else {
                show.title = settings.cleanTitle(showDir);
            }
        }

        for (auto& sKv : seasonMap) {
            Season season{};
            season.seasonNumber = sKv.first;
            season.name = (sKv.first == 0U)
                ? std::string{"Specials"}
                : ("Season " + std::to_string(sKv.first));
            for (auto& eKv : sKv.second) {
                season.episodes.push_back(std::move(eKv.second));
            }
            show.seasons.push_back(std::move(season));
        }

        if (!show.seasons.empty()) {
            shows.push_back(std::move(show));
        }
    }

    std::sort(shows.begin(), shows.end(), [](const TvShow& a, const TvShow& b) {
        return a.title < b.title;
    });

    if (settings.probeMediaOnScan) {
        std::vector<MediaFile*> mediaFiles{};
        for (TvShow& sh : shows) {
            for (Season& sea : sh.seasons) {
                for (Episode& ep : sea.episodes) {
                    for (MediaFile& mf : ep.files) {
                        mediaFiles.push_back(&mf);
                    }
                }
            }
        }
        probeCollectedFiles(fs, rootDir, settings, probeOpts, mediaFiles);
    }
    return shows;
}

MusicIndexResult MediaLibraryIndexer::indexMusic(
    const tfm::file::IFileSystem& fs,
    MediaId sourceId,
    std::string_view rootDir,
    const std::vector<tfm::file::ScannedEntry>& entries,
    const MediaScanSettings& settings,
    const IndexProbeOptions& probeOpts) {
    MusicIndexResult result{};
    std::map<std::string, Artist, std::less<>> artistMap{};
    std::map<std::string, Album, std::less<>> albumMap{};
    std::map<std::string, std::string, std::less<>> lyricsByStem{};

    // Collect lyrics files for track attachment.
    if (settings.attachMusicSidecars) {
        for (const tfm::file::ScannedEntry& e : entries) {
            if (e.kind == tfm::file::MediaFileKind::Lyrics) {
                const std::string key{tfm::file::toLowerAsciiCopy(e.path.parentView()) + "/" +
                                      tfm::file::toLowerAsciiCopy(tfm::file::FileClassifier::stemOf(e.path.fileName()))};
                lyricsByStem[key] = e.path.str();
            }
        }
    }

    std::uint64_t nextArtistId{1U};
    std::uint64_t nextAlbumId{1U};
    std::uint64_t nextSongId{1U};

    for (const tfm::file::ScannedEntry& e : entries) {
        if (e.kind != tfm::file::MediaFileKind::Audio) {
            continue;
        }
        if (e.stat.sizeBytes < settings.minAudioSizeBytes) {
            continue;
        }

        const std::vector<std::string_view> segs{splitPath(e.path.view())};
        if (segs.empty()) {
            continue;
        }

        std::size_t dirDepth{segs.size() - 1U};
        std::uint16_t discFromDir{0U};
        if (dirDepth >= 1U && isDiscSubfolder(segs[dirDepth - 1U], discFromDir)) {
            --dirDepth;
        }

        std::string artistName{"Unknown Artist"};
        std::string albumRaw{"Singles"};
        if (settings.musicLayout == MusicLayoutMode::FlatTracks) {
            artistName = "Unknown Artist";
            albumRaw = "Singles";
        } else if (settings.musicLayout == MusicLayoutMode::AlbumTrack) {
            if (dirDepth >= 1U) {
                albumRaw = std::string{segs[dirDepth - 1U]};
            }
        } else {
            if (dirDepth >= 2U) {
                artistName = std::string{segs[dirDepth - 2U]};
                albumRaw = std::string{segs[dirDepth - 1U]};
            } else if (dirDepth == 1U) {
                albumRaw = std::string{segs[0U]};
            }
        }

        std::string albumTitle{albumRaw};
        std::optional<ReleaseYear> albumYear{};
        std::string_view parsedAlbumTitle{};
        std::uint16_t yr{0U};
        if (tfm::file::FileClassifier::parseYearSuffix(albumRaw, parsedAlbumTitle, yr)) {
            albumTitle = settings.cleanTitle(parsedAlbumTitle);
            albumYear = ReleaseYear::create(yr);
        }

        const std::string artistKey{tfm::file::toLowerAsciiCopy(artistName)};
        Artist& artist{artistMap[artistKey]};
        if (!artist.id.isValid()) {
            artist.id = MediaId{nextArtistId++};
            artist.name = artistName;
            if (settings.parseNfoOnScan && dirDepth >= 2U) {
                const std::string artistNfo{joinSegs(segs, dirDepth - 1U) + "/artist.nfo"};
                std::string xml{};
                if (readTextFile(fs, joinFsPath(rootDir, artistNfo), xml)) {
                    Artist parsed{};
                    if (NfoCodec::parseArtistNfo(xml, parsed) == XmlError::Ok) {
                        parsed.id = artist.id;
                        artist = std::move(parsed);
                    }
                }
            }
        }

        const std::string albumKey{artistKey + "::" + tfm::file::toLowerAsciiCopy(albumTitle)};
        Album& album{albumMap[albumKey]};
        if (!album.id.isValid()) {
            album.id = MediaId{nextAlbumId++};
            album.artistId = artist.id;
            album.artistName = artist.name;
            album.title = albumTitle;
            album.year = albumYear;
            if (settings.parseNfoOnScan && dirDepth >= 1U) {
                const std::string albumNfo{joinSegs(segs, dirDepth) + "/album.nfo"};
                std::string xml{};
                if (readTextFile(fs, joinFsPath(rootDir, albumNfo), xml)) {
                    Album parsed{};
                    if (NfoCodec::parseAlbumNfo(xml, parsed) == XmlError::Ok) {
                        parsed.id = album.id;
                        parsed.artistId = album.artistId;
                        album = std::move(parsed);
                    }
                }
            }
        }

        Song song{};
        song.id = MediaId{nextSongId++};
        song.sourceId = sourceId;
        song.artistId = artist.id;
        song.albumId = album.id;
        song.artistName = artist.name;
        song.albumTitle = album.title;
        song.year = album.year;
        song.file = makeMediaFile(e, tfm::file::MediaFileKind::Audio);

        const std::string_view stem{tfm::file::FileClassifier::stemOf(e.path.fileName())};
        std::uint16_t discNum{0U};
        std::uint16_t trackNum{0U};
        std::string_view trackTitle{};
        if (tfm::file::FileClassifier::parseTrackPrefix(stem, discNum, trackNum, trackTitle)) {
            song.trackNumber = TrackNumber::create(trackNum);
            const std::uint16_t effectiveDisc{(discNum > 0U) ? discNum : discFromDir};
            if (effectiveDisc > 0U) {
                song.discNumber = DiscNumber::create(effectiveDisc);
            }
            song.title = settings.cleanTitle(trackTitle);
        } else {
            if (discFromDir > 0U) {
                song.discNumber = DiscNumber::create(discFromDir);
            }
            song.title = settings.cleanTitle(stem);
        }

        if (settings.attachMusicSidecars) {
            const std::string lrcKey{tfm::file::toLowerAsciiCopy(e.path.parentView()) + "/" + tfm::file::toLowerAsciiCopy(stem)};
            const auto lrcIt{lyricsByStem.find(lrcKey)};
            if (lrcIt != lyricsByStem.end()) {
                (void)readTextFile(fs, joinFsPath(rootDir, lrcIt->second), song.lyrics);
            }
        }

        album.songs.push_back(song);
    }

    // Attach album cover artwork from scanned entries.
    if (settings.attachMusicSidecars) {
        for (const tfm::file::ScannedEntry& e : entries) {
            if (e.kind != tfm::file::MediaFileKind::Artwork) {
                continue;
            }
            const std::string_view parent{e.path.parentView()};
            for (auto& kv : albumMap) {
                if (kv.second.songs.empty()) {
                    continue;
                }
                const auto songRelPath{
                    tfm::file::RelativePath::create(kv.second.songs[0U].file.relativePath)};
                if (!songRelPath.has_value()) {
                    continue;
                }
                const std::string_view songDir{songRelPath->parentView()};
                if (songDir == parent ||
                    (parent.size() < songDir.size() && songDir.substr(0U, parent.size()) == parent)) {
                    kv.second.artwork.push_back(
                        ArtworkRef{e.path.str(), classifyArtworkPath(e.path.str())});
                    break;
                }
            }
        }
    }

    for (auto& kv : artistMap) {
        result.artists.push_back(std::move(kv.second));
    }
    for (auto& kv : albumMap) {
        auto& songs{kv.second.songs};
        std::sort(songs.begin(), songs.end(), [](const Song& a, const Song& b) {
            const std::uint16_t da{a.discNumber.has_value() ? a.discNumber->value() : static_cast<std::uint16_t>(0U)};
            const std::uint16_t db{b.discNumber.has_value() ? b.discNumber->value() : static_cast<std::uint16_t>(0U)};
            if (da != db) {
                return da < db;
            }
            const std::uint16_t ta{a.trackNumber.has_value() ? a.trackNumber->value() : static_cast<std::uint16_t>(0U)};
            const std::uint16_t tb{b.trackNumber.has_value() ? b.trackNumber->value() : static_cast<std::uint16_t>(0U)};
            if (ta != tb) {
                return ta < tb;
            }
            return a.title < b.title;
        });
        result.albums.push_back(std::move(kv.second));
    }

    if (settings.probeMediaOnScan) {
        std::vector<MediaFile*> mediaFiles{};
        for (Album& alb : result.albums) {
            for (Song& s : alb.songs) {
                mediaFiles.push_back(&s.file);
            }
        }
        probeCollectedFiles(fs, rootDir, settings, probeOpts, mediaFiles);
        for (Album& alb : result.albums) {
            backfillSongDurations(alb.songs);
            for (Song& s : alb.songs) {
                if (s.file.relativePath.empty()) {
                    continue;
                }
                const std::string fullPath{joinFsPath(rootDir, s.file.relativePath)};
                AudioTags tags{};
                if (!AudioTagReader::readTags(fs, fullPath, tags)) {
                    continue;
                }
                if (s.title.empty() && !tags.title.empty()) {
                    s.title = tags.title;
                }
                if (s.artistName.empty() && !tags.artist.empty()) {
                    s.artistName = tags.artist;
                }
                if (s.albumTitle.empty() && !tags.album.empty()) {
                    s.albumTitle = tags.album;
                }
                if (!s.year.has_value() && (tags.year > 0U)) {
                    s.year = ReleaseYear::create(tags.year);
                }
                if (!s.trackNumber.has_value() && (tags.trackNumber > 0U)) {
                    s.trackNumber = TrackNumber::create(tags.trackNumber);
                }
                if (!s.discNumber.has_value() && (tags.discNumber > 0U)) {
                    s.discNumber = DiscNumber::create(tags.discNumber);
                }
                if (s.genres.empty() && !tags.genre.empty()) {
                    s.genres.push_back(tags.genre);
                }
                if (s.lyrics.empty() && !tags.lyrics.empty()) {
                    s.lyrics = tags.lyrics;
                }
            }
        }
    }

    result.songs.clear();
    for (const Album& alb : result.albums) {
        for (const Song& s : alb.songs) {
            result.songs.push_back(s);
        }
    }
    return result;
}

AutoIndexResult MediaLibraryIndexer::indexAuto(
    const tfm::file::IFileSystem& fs,
    MediaId sourceId,
    std::string_view rootDir,
    const std::vector<tfm::file::ScannedEntry>& entries,
    const MediaScanSettings& settings,
    const IndexProbeOptions& probeOpts) {
    AutoIndexResult out{};
    if (entries.empty()) {
        return out;
    }

    std::vector<tfm::file::ScannedEntry> movieEntries{};
    std::vector<tfm::file::ScannedEntry> tvEntries{};
    std::vector<tfm::file::ScannedEntry> musicEntries{};
    std::set<std::string, std::less<>> movieDirs{};
    std::set<std::string, std::less<>> tvDirs{};
    std::set<std::string, std::less<>> musicDirs{};

    // First pass: partition primary Video (TV episode vs Movie) and Audio files.
    for (const tfm::file::ScannedEntry& e : entries) {
        if (e.stat.isDirectory) {
            continue;
        }
        const std::string parent{e.path.parentView()};
        if (e.kind == tfm::file::MediaFileKind::Video) {
            tfm::file::EpisodeTag tag{};
            if (tfm::file::FileClassifier::parseEpisodeTag(e.path.fileName(), tag)) {
                tvEntries.push_back(e);
                tvDirs.insert(parent);
            } else {
                movieEntries.push_back(e);
                movieDirs.insert(parent);
            }
        } else if (e.kind == tfm::file::MediaFileKind::Audio) {
            musicEntries.push_back(e);
            musicDirs.insert(parent);
        }
    }

    // Second pass: attach sidecars (NFO, subtitles, artwork, trailers) to matching buckets.
    for (const tfm::file::ScannedEntry& e : entries) {
        if (e.stat.isDirectory || e.kind == tfm::file::MediaFileKind::Video ||
            e.kind == tfm::file::MediaFileKind::Audio) {
            continue;
        }
        const std::string parent{e.path.parentView()};
        if (tvDirs.find(parent) != tvDirs.end()) {
            tvEntries.push_back(e);
        }
        if (movieDirs.find(parent) != movieDirs.end()) {
            movieEntries.push_back(e);
        }
        if (musicDirs.find(parent) != musicDirs.end()) {
            musicEntries.push_back(e);
        }
    }

    MediaScanSettings groupSettings{settings};
    groupSettings.probeMediaOnScan = false;

    if (!movieEntries.empty()) {
        out.movies = indexMovies(fs, sourceId, rootDir, movieEntries, groupSettings);
    }
    if (!tvEntries.empty()) {
        out.shows = indexTvShows(fs, sourceId, rootDir, tvEntries, groupSettings);
    }
    if (!musicEntries.empty()) {
        MusicIndexResult mRes{indexMusic(fs, sourceId, rootDir, musicEntries, groupSettings)};
        out.songs = std::move(mRes.songs);
    }

    if (settings.probeMediaOnScan) {
        std::vector<MediaFile*> mediaFiles{};
        for (Movie& m : out.movies) {
            for (MediaFile& mf : m.files) {
                mediaFiles.push_back(&mf);
            }
        }
        for (TvShow& sh : out.shows) {
            for (Season& sea : sh.seasons) {
                for (Episode& ep : sea.episodes) {
                    for (MediaFile& mf : ep.files) {
                        mediaFiles.push_back(&mf);
                    }
                }
            }
        }
        for (Song& s : out.songs) {
            mediaFiles.push_back(&s.file);
        }
        probeCollectedFiles(fs, rootDir, settings, probeOpts, mediaFiles);
        backfillMovieRuntimes(out.movies);
        backfillSongDurations(out.songs);
    }
    return out;
}

} // namespace tfm::media
