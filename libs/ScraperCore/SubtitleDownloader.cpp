/// @file SubtitleDownloader.cpp
/// @brief Implementation of VLsub-inspired SubtitleDownloader.
#include "SubtitleDownloader.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <array>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "SevenZDecode.h"
#include "SubtitleArchive.h"
#include "FileTypes.h"
#include "IFileSystem.h"
#include "IScraper.h"
#include "MediaScanSettings.h"
#include "MediaValueObjects.h"
#include "OpenSubtitlesHash.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"
#include "SubtitleEncoding.h"
#include "ZipInflate.h"

namespace tfm::scraper {

namespace {

[[nodiscard]] std::string sanitizeToken(std::string_view raw,
                                        std::string_view fallback,
                                        std::size_t maxLen) {
    std::string out{};
    out.reserve(std::min(raw.size(), maxLen));
    for (const char ch : raw) {
        if (out.size() >= maxLen) {
            break;
        }
        const char low{tfm::file::toLowerAscii(ch)};
        if ((low >= 'a' && low <= 'z') || (low >= '0' && low <= '9')) {
            out.push_back(low);
        }
    }
    return out.empty() ? std::string{fallback} : out;
}

[[nodiscard]] bool isSep(char ch) noexcept {
    return ch == '.' || ch == '_' || ch == ' ' || ch == '-' || ch == '(' || ch == ')' ||
           ch == '[' || ch == ']';
}

[[nodiscard]] bool parseDigits(std::string_view s,
                               std::size_t pos,
                               std::size_t maxDigits,
                               std::uint16_t& outVal,
                               std::size_t& outConsumed) noexcept {
    std::uint32_t acc{0U};
    std::size_t count{0U};
    while ((pos + count) < s.size() && count < maxDigits &&
           tfm::file::isAsciiDigit(s[pos + count])) {
        acc = (acc * 10U) + static_cast<std::uint32_t>(s[pos + count] - '0');
        ++count;
    }
    if (count == 0U || acc > 65535U) {
        return false;
    }
    outVal = static_cast<std::uint16_t>(acc);
    outConsumed = count;
    return true;
}

[[nodiscard]] bool tryExtractSeasonEpisode(std::string_view stem,
                                           std::uint16_t& outSeason,
                                           std::uint16_t& outEpisode,
                                           std::size_t& outCutPos) noexcept {
    for (std::size_t i{0U}; i < stem.size(); ++i) {
        const bool boundary{(i == 0U) || isSep(stem[i - 1U])};
        if (!boundary) {
            continue;
        }
        // Pattern 1: S01E02 / s1e02
        if (tfm::file::toLowerAscii(stem[i]) == 's') {
            std::uint16_t sNum{0U};
            std::size_t sLen{0U};
            if (parseDigits(stem, i + 1U, 3U, sNum, sLen)) {
                const std::size_t ePos{i + 1U + sLen};
                if (ePos < stem.size() && tfm::file::toLowerAscii(stem[ePos]) == 'e') {
                    std::uint16_t eNum{0U};
                    std::size_t eLen{0U};
                    if (parseDigits(stem, ePos + 1U, 3U, eNum, eLen)) {
                        const std::size_t after{ePos + 1U + eLen};
                        if (after == stem.size() || isSep(stem[after])) {
                            outSeason = sNum;
                            outEpisode = eNum;
                            outCutPos = i;
                            return true;
                        }
                    }
                }
            }
        }
        // Pattern 2: 1x02 / 01x12
        if (tfm::file::isAsciiDigit(stem[i])) {
            std::uint16_t sNum{0U};
            std::size_t sLen{0U};
            if (parseDigits(stem, i, 2U, sNum, sLen)) {
                const std::size_t xPos{i + sLen};
                if (xPos < stem.size() && tfm::file::toLowerAscii(stem[xPos]) == 'x') {
                    std::uint16_t eNum{0U};
                    std::size_t eLen{0U};
                    if (parseDigits(stem, xPos + 1U, 3U, eNum, eLen)) {
                        const std::size_t after{xPos + 1U + eLen};
                        if (after == stem.size() || isSep(stem[after])) {
                            outSeason = sNum;
                            outEpisode = eNum;
                            outCutPos = i;
                            return true;
                        }
                    }
                }
            }
        }
    }
    return false;
}

[[nodiscard]] bool tryExtractYear(std::string_view stem,
                                  tfm::media::ReleaseYear& outYear,
                                  std::size_t& outCutPos) noexcept {
    if (stem.size() < 4U) {
        return false;
    }
    for (std::size_t i{0U}; i + 4U <= stem.size(); ++i) {
        const bool leftOk{(i == 0U) || isSep(stem[i - 1U])};
        const bool rightOk{((i + 4U) == stem.size()) || isSep(stem[i + 4U])};
        if (!leftOk || !rightOk) {
            continue;
        }
        std::uint16_t yr{0U};
        std::size_t consumed{0U};
        if (parseDigits(stem, i, 4U, yr, consumed) && consumed == 4U) {
            const auto validated{tfm::media::ReleaseYear::create(yr)};
            if (validated.has_value()) {
                outYear = *validated;
                outCutPos = (i > 0U && stem[i - 1U] == '(') ? (i - 1U) : i;
                return true;
            }
        }
    }
    return false;
}

[[nodiscard]] std::string_view stripDirAndExt(std::string_view path) noexcept {
    const std::size_t slash{path.find_last_of("/\\")};
    if (slash != std::string_view::npos) {
        path = path.substr(slash + 1U);
    }
    const std::size_t dot{path.find_last_of('.')};
    if (dot != std::string_view::npos && dot > 0U) {
        path = path.substr(0U, dot);
    }
    return path;
}

[[nodiscard]] std::string_view matchCodecToken(std::string_view name) noexcept {
    static constexpr std::array<std::string_view, 10U> kCodecs{{
        "x264", "h264", "avc", "x265", "h265", "hevc", "av1", "xvid", "divx", "vp9"}};
    std::size_t pos{0U};
    while (pos < name.size()) {
        while (pos < name.size() && isSep(name[pos])) {
            ++pos;
        }
        const std::size_t start{pos};
        while (pos < name.size() && !isSep(name[pos])) {
            ++pos;
        }
        const std::string_view tok{name.substr(start, pos - start)};
        for (const std::string_view codec : kCodecs) {
            if (tfm::file::equalsIgnoreCase(tok, codec)) {
                return codec;
            }
        }
    }
    return {};
}

[[nodiscard]] std::string_view matchSourceToken(std::string_view name) noexcept {
    static constexpr std::array<std::string_view, 10U> kSources{{
        "bluray", "bdrip", "brrip", "remux", "webdl", "webrip", "hdtv", "dvdrip", "hdrip", "web"}};
    std::size_t pos{0U};
    while (pos < name.size()) {
        while (pos < name.size() && isSep(name[pos])) {
            ++pos;
        }
        const std::size_t start{pos};
        while (pos < name.size() && !isSep(name[pos])) {
            ++pos;
        }
        const std::string_view tok{name.substr(start, pos - start)};
        if (tfm::file::equalsIgnoreCase(tok, "web") && pos < name.size() && name[pos] == '-') {
            std::size_t next{pos + 1U};
            while (next < name.size() && !isSep(name[next])) {
                ++next;
            }
            const std::string_view tail{name.substr(pos + 1U, next - (pos + 1U))};
            if (tfm::file::equalsIgnoreCase(tail, "dl")) {
                return "webdl";
            }
            if (tfm::file::equalsIgnoreCase(tail, "rip")) {
                return "webrip";
            }
        }
        for (const std::string_view src : kSources) {
            if (tfm::file::equalsIgnoreCase(tok, src)) {
                return src;
            }
        }
    }
    return {};
}

[[nodiscard]] bool isNonGroupTag(std::string_view tok) noexcept {
    static constexpr std::array<std::string_view, 11U> kIgnored{{
        "720p", "1080p", "2160p", "4k", "10bit", "hdr", "dl", "rip", "srt", "ass", "vtt"}};
    for (const std::string_view ig : kIgnored) {
        if (tfm::file::equalsIgnoreCase(tok, ig)) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] std::string_view stripMediaExt(std::string_view name) noexcept {
    const std::size_t slash{name.find_last_of("/\\")};
    if (slash != std::string_view::npos) {
        name = name.substr(slash + 1U);
    }
    const std::size_t dot{name.find_last_of('.')};
    if (dot == std::string_view::npos || dot == 0U) {
        return name;
    }
    static constexpr std::array<std::string_view, 12U> kExts{{
        "mkv", "mp4", "avi", "mov", "wmv", "m4v", "ts", "srt", "vtt", "ass", "ssa", "sub"}};
    const std::string_view ext{name.substr(dot + 1U)};
    for (const std::string_view known : kExts) {
        if (tfm::file::equalsIgnoreCase(ext, known)) {
            return name.substr(0U, dot);
        }
    }
    return name;
}

[[nodiscard]] std::string_view extractReleaseGroup(std::string_view name) noexcept {
    const std::string_view stem{stripMediaExt(name)};
    const std::size_t dash{stem.find_last_of('-')};
    if (dash == std::string_view::npos || (dash + 1U) >= stem.size()) {
        return {};
    }
    std::string_view tail{stem.substr(dash + 1U)};
    std::size_t len{0U};
    while (len < tail.size() && !isSep(tail[len])) {
        ++len;
    }
    tail = tail.substr(0U, len);
    if (tail.size() < 2U || tail.size() > 20U || isNonGroupTag(tail)) {
        return {};
    }
    if (!matchCodecToken(tail).empty() || !matchSourceToken(tail).empty()) {
        return {};
    }
    return tail;
}

[[nodiscard]] std::string_view subLabelOf(const SubtitleResult& sub) noexcept {
    return !sub.releaseName.empty() ? std::string_view{sub.releaseName}
                                    : std::string_view{sub.fileName};
}

} // namespace

SubtitleQuery SubtitleDownloader::parseQueryFromPath(std::string_view videoPath,
                                                     const std::vector<LanguageCode>& languages) {
    SubtitleQuery query{};
    query.languages = languages.empty() ? std::vector<LanguageCode>{LanguageCode::english()} : languages;

    const std::string_view stem{stripDirAndExt(videoPath)};
    std::string_view titlePart{stem};

    std::uint16_t season{0U};
    std::uint16_t episode{0U};
    std::size_t cutPos{stem.size()};
    if (tryExtractSeasonEpisode(stem, season, episode, cutPos)) {
        query.seasonNumber = season;
        query.episodeNumber = episode;
        titlePart = stem.substr(0U, cutPos);
    } else {
        tfm::media::ReleaseYear yr{*tfm::media::ReleaseYear::create(2000U)};
        if (tryExtractYear(stem, yr, cutPos)) {
            query.year = yr;
            titlePart = stem.substr(0U, cutPos);
        }
    }

    const tfm::media::MediaScanSettings cleanCfg{};
    query.title = cleanCfg.cleanTitle(titlePart);
    return query;
}

SubtitleMatchScore SubtitleDownloader::scoreCandidate(
    const SubtitleResult& sub,
    const SubtitleMatchContext& ctx) noexcept {
    SubtitleMatchScore score{};
    const std::string_view videoName{stripMediaExt(ctx.videoFileName)};
    const std::string_view subName{subLabelOf(sub)};

    if (!videoName.empty() && !subName.empty()) {
        const std::string_view vidGroup{extractReleaseGroup(videoName)};
        const std::string_view subGroup{extractReleaseGroup(subName)};
        if (!vidGroup.empty() && tfm::file::equalsIgnoreCase(vidGroup, subGroup)) {
            score.releaseGroupMatch = true;
            score.total += 40;
        }

        const std::string_view vidSource{matchSourceToken(videoName)};
        const std::string_view subSource{matchSourceToken(subName)};
        if (!vidSource.empty() && vidSource == subSource) {
            score.sourceMatch = true;
            score.total += 20;
        }

        const std::string_view vidCodec{matchCodecToken(videoName)};
        const std::string_view subCodec{matchCodecToken(subName)};
        if (!vidCodec.empty() && vidCodec == subCodec) {
            score.codecMatch = true;
            score.total += 15;
        }
    }

    if (ctx.videoFps > 0.0F && sub.fps > 0.0F) {
        if (std::fabs(sub.fps - ctx.videoFps) <= SubtitleMatchContext::kFpsTolerance) {
            score.fpsAligned = true;
            score.total += 25;
        } else {
            score.fpsMismatch = true;
            score.total -= 30;
        }
    }

    return score;
}

void SubtitleDownloader::rankCandidates(std::vector<SubtitleResult>& subs) {
    rankCandidates(subs, SubtitleMatchContext{});
}

void SubtitleDownloader::rankCandidates(std::vector<SubtitleResult>& subs,
                                        const SubtitleMatchContext& ctx) {
    const bool hasCtx{!ctx.videoFileName.empty() || ctx.videoFps > 0.0F};
    std::sort(subs.begin(), subs.end(),
              [&ctx, hasCtx](const SubtitleResult& a, const SubtitleResult& b) {
                  if (a.hashMatched != b.hashMatched) {
                      return a.hashMatched;
                  }
                  if (a.aiTranslated != b.aiTranslated) {
                      return !a.aiTranslated;
                  }
                  if (a.trustedUploader != b.trustedUploader) {
                      return a.trustedUploader;
                  }
                  if (hasCtx) {
                      const std::int32_t sa{scoreCandidate(a, ctx).total};
                      const std::int32_t sb{scoreCandidate(b, ctx).total};
                      if (sa != sb) {
                          return sa > sb;
                      }
                  }
                  if (a.downloadCount != b.downloadCount) {
                      return a.downloadCount > b.downloadCount;
                  }
                  if (a.rating != b.rating) {
                      return a.rating > b.rating;
                  }
                  return a.releaseName < b.releaseName;
              });
}

std::string SubtitleDownloader::buildSidecarPath(std::string_view videoPath,
                                                 const SubtitleResult& sub,
                                                 HiSuffixPolicy hiPolicy) {
    if (videoPath.empty() || videoPath.find('\0') != std::string_view::npos) {
        return {};
    }
    const std::size_t slash{videoPath.find_last_of("/\\")};
    const std::size_t dot{videoPath.find_last_of('.')};
    const bool hasExt{(dot != std::string_view::npos) &&
                      (slash == std::string_view::npos || dot > (slash + 1U))};
    const std::string_view base{hasExt ? videoPath.substr(0U, dot) : videoPath};
    if (base.empty()) {
        return {};
    }

    const std::string lang{sanitizeToken(sub.language.view(), "en", 8U)};
    const std::string ext{sanitizeToken(sub.format, "srt", 8U)};

    std::string out{base};
    out.push_back('.');
    out.append(lang);
    if (sub.hearingImpaired && hiPolicy == HiSuffixPolicy::AppendHi) {
        out.append(".hi");
    }
    out.push_back('.');
    out.append(ext);
    return out;
}

tfm::file::FileError SubtitleDownloader::saveSidecar(tfm::file::IFileSystem& fs,
                                                     std::string_view videoPath,
                                                     const SubtitleResult& sub,
                                                     std::string_view payload,
                                                     SubtitleCollisionPolicy collision,
                                                     HiSuffixPolicy hiPolicy,
                                                     std::string& outSavedPath) {
    outSavedPath.clear();
    if (payload.empty() || payload.size() > kMaxPayloadBytes ||
        payload.find('\0') != std::string_view::npos) {
        return tfm::file::FileError::InvalidPath;
    }

    const std::string basePath{buildSidecarPath(videoPath, sub, hiPolicy)};
    if (basePath.empty()) {
        return tfm::file::FileError::InvalidPath;
    }

    std::string targetPath{basePath};
    if (fs.exists(targetPath)) {
        if (collision == SubtitleCollisionPolicy::SkipExisting) {
            return tfm::file::FileError::AlreadyExists;
        }
        if (collision == SubtitleCollisionPolicy::AppendIndex) {
            const std::size_t dot{basePath.find_last_of('.')};
            const std::string prefix{
                (dot != std::string::npos) ? basePath.substr(0U, dot) : basePath};
            const std::string suffix{
                (dot != std::string::npos) ? basePath.substr(dot) : std::string{".srt"}};
            bool foundSlot{false};
            for (std::uint32_t idx{1U}; idx <= 99U; ++idx) {
                const std::string candidate{prefix + "." + std::to_string(idx) + suffix};
                if (!fs.exists(candidate)) {
                    targetPath = candidate;
                    foundSlot = true;
                    break;
                }
            }
            if (!foundSlot) {
                return tfm::file::FileError::AlreadyExists;
            }
        }
    }

    std::vector<std::uint8_t> bytes{};
    bytes.reserve(payload.size());
    for (const char ch : payload) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    const tfm::file::FileError writeErr{fs.writeAtomic(targetPath, bytes)};
    if (writeErr != tfm::file::FileError::Ok) {
        return writeErr;
    }
    outSavedPath = std::move(targetPath);
    return tfm::file::FileError::Ok;
}

tfm::file::FileError SubtitleDownloader::saveSidecar(tfm::file::IFileSystem& fs,
                                                     std::string_view videoPath,
                                                     const SubtitleResult& sub,
                                                     std::string_view payload,
                                                     SubtitleCollisionPolicy collision,
                                                     HiSuffixPolicy hiPolicy,
                                                     EncodingPolicy encodingPolicy,
                                                     SubtitleEncoding hint,
                                                     std::string& outSavedPath) {
    if (encodingPolicy == EncodingPolicy::RequireUtf8) {
        return saveSidecar(fs, videoPath, sub, payload, collision, hiPolicy, outSavedPath);
    }

    const SubtitleEncoding fallback{defaultFallbackForLang(sub.language)};
    const EncodingConvertResult conv{normalizeSubtitleUtf8(payload, hint, fallback)};
    if (!conv.ok) {
        outSavedPath.clear();
        return tfm::file::FileError::InvalidPath;
    }
    return saveSidecar(fs, videoPath, sub, conv.text, collision, hiPolicy, outSavedPath);
}

ScraperError SubtitleDownloader::searchForVideo(const tfm::file::IFileSystem& fs,
                                                ISubtitleScraper& scraper,
                                                std::string_view videoPath,
                                                SubtitleQuery query,
                                                std::vector<SubtitleResult>& outRanked) {
    outRanked.clear();
    if (query.searchMode != SubtitleSearchMode::NameOnly && query.movieHash.empty() &&
        !videoPath.empty()) {
        std::uint64_t hashVal{0U};
        std::uint64_t fileSize{0U};
        if (OpenSubtitlesHash::compute(fs, videoPath, hashVal, fileSize) ==
            tfm::file::FileError::Ok) {
            query.movieHash = OpenSubtitlesHash::toHex(hashVal);
            query.movieByteSize = fileSize;
        }
    }

    const ScraperError err{scraper.searchByQuery(query, outRanked)};
    if (err != ScraperError::Ok) {
        return err;
    }
    rankCandidates(outRanked);
    return ScraperError::Ok;
}

bool SubtitleDownloader::downloadBest(tfm::file::IFileSystem& fs,
                                      ISubtitleScraper& scraper,
                                      std::string_view videoPath,
                                      const SubtitleQuery& query,
                                      SubtitleCollisionPolicy collision,
                                      HiSuffixPolicy hiPolicy,
                                      SubtitleDownloadOutcome& outOutcome) {
    outOutcome = SubtitleDownloadOutcome{};

    std::vector<SubtitleResult> ranked{};
    outOutcome.scraperError = searchForVideo(fs, scraper, videoPath, query, ranked);
    if (outOutcome.scraperError != ScraperError::Ok || ranked.empty()) {
        if (outOutcome.scraperError == ScraperError::Ok) {
            outOutcome.scraperError = ScraperError::NotFound;
        }
        return false;
    }

    outOutcome.selected = ranked[0U];
    std::string payload{};
    outOutcome.scraperError =
        scraper.downloadSubtitle(outOutcome.selected, payload, &outOutcome.quota);
    if (outOutcome.scraperError != ScraperError::Ok) {
        return false;
    }

    outOutcome.fileError = saveSidecar(
        fs, videoPath, outOutcome.selected, payload, collision, hiPolicy, outOutcome.savedPath);
    return outOutcome.fileError == tfm::file::FileError::Ok;
}

bool SubtitleDownloader::parseSearchMode(std::string_view text,
                                         SubtitleSearchMode& outMode) noexcept {
    if (tfm::file::equalsIgnoreCase(text, "auto") ||
        tfm::file::equalsIgnoreCase(text, "hash-then-name")) {
        outMode = SubtitleSearchMode::HashThenName;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "hash")) {
        outMode = SubtitleSearchMode::HashOnly;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "name")) {
        outMode = SubtitleSearchMode::NameOnly;
        return true;
    }
    return false;
}

bool SubtitleDownloader::parseHiPolicy(std::string_view text,
                                       HearingImpairedPolicy& outPolicy) noexcept {
    if (tfm::file::equalsIgnoreCase(text, "include")) {
        outPolicy = HearingImpairedPolicy::Include;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "exclude")) {
        outPolicy = HearingImpairedPolicy::Exclude;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "only")) {
        outPolicy = HearingImpairedPolicy::Only;
        return true;
    }
    return false;
}

namespace {

std::uint16_t readLe16(const char* p) noexcept {
    const auto b0{static_cast<std::uint16_t>(static_cast<unsigned char>(p[0]))};
    const auto b1{static_cast<std::uint16_t>(static_cast<unsigned char>(p[1]))};
    return static_cast<std::uint16_t>(b0 | static_cast<std::uint16_t>(b1 << 8U));
}

std::uint32_t readLe32(const char* p) noexcept {
    const auto b0{static_cast<std::uint32_t>(static_cast<unsigned char>(p[0]))};
    const auto b1{static_cast<std::uint32_t>(static_cast<unsigned char>(p[1]))};
    const auto b2{static_cast<std::uint32_t>(static_cast<unsigned char>(p[2]))};
    const auto b3{static_cast<std::uint32_t>(static_cast<unsigned char>(p[3]))};
    return b0 | (b1 << 8U) | (b2 << 16U) | (b3 << 24U);
}

bool hasSubExt(std::string_view name) noexcept {
    const std::size_t dot{name.rfind('.')};
    if (dot == std::string_view::npos) {
        return false;
    }
    const std::string_view ext{name.substr(dot + 1U)};
    return tfm::file::equalsIgnoreCase(ext, "srt") ||
           tfm::file::equalsIgnoreCase(ext, "vtt") ||
           tfm::file::equalsIgnoreCase(ext, "ass") ||
           tfm::file::equalsIgnoreCase(ext, "sub");
}

bool isSafeZipName(std::string_view name) noexcept {
    if (name.empty() || name.front() == '/' || name.front() == '\\') {
        return false;
    }
    if (name.find("..") != std::string_view::npos || name.find('\0') != std::string_view::npos) {
        return false;
    }
    return true;
}

} // namespace

bool SubtitleDownloader::extractSubtitlePayload(std::string_view rawBytes,
                                                const ArchiveSelectQuery& query,
                                                std::string& outText,
                                                std::string* outEntryName) {
    outText.clear();
    if (outEntryName != nullptr) {
        outEntryName->clear();
    }
    if (rawBytes.empty() || rawBytes.size() > kMaxPayloadBytes) {
        return false;
    }
    const ArchiveKind kind{sniffArchiveKind(rawBytes)};
    if (kind == ArchiveKind::PlainText) {
        if (rawBytes.find('\0') != std::string_view::npos) {
            return false;
        }
        outText.assign(rawBytes.data(), rawBytes.size());
        return true;
    }
    if (kind == ArchiveKind::Zip) {
        return extractBestZipSub(rawBytes, query, kMaxPayloadBytes, outText, outEntryName);
    }
    if (kind == ArchiveKind::SevenZ) {
        return extractBest7zSub(rawBytes, query, kMaxPayloadBytes, outText, outEntryName);
    }
    // RAR requires an external argv-only extractor (extractWithExtTool).
    return false;
}

bool SubtitleDownloader::extractSubtitlePayload(std::string_view rawBytes, std::string& outText) {
    outText.clear();
    if (rawBytes.empty() || rawBytes.size() > kMaxPayloadBytes) {
        return false;
    }

    // Check for PKZIP local file header magic (PK\x03\x04).
    const bool isZip{(rawBytes.size() >= 30U) && (rawBytes[0] == 'P') && (rawBytes[1] == 'K') &&
                     (rawBytes[2] == 0x03) && (rawBytes[3] == 0x04)};
    if (!isZip) {
        if (rawBytes.find('\0') != std::string_view::npos) {
            return false;
        }
        outText.assign(rawBytes.data(), rawBytes.size());
        return true;
    }

    // Bounded scan of stored (method 0) ZIP local entries.
    std::size_t off{0U};
    std::size_t entries{0U};
    while ((off + 30U <= rawBytes.size()) && (entries < 64U)) {
        if ((rawBytes[off] != 'P') || (rawBytes[off + 1U] != 'K') ||
            (rawBytes[off + 2U] != 0x03) || (rawBytes[off + 3U] != 0x04)) {
            break;
        }
        ++entries;
        const std::uint16_t flags{readLe16(rawBytes.data() + off + 6U)};
        const std::uint16_t method{readLe16(rawBytes.data() + off + 8U)};
        const std::uint32_t compSize{readLe32(rawBytes.data() + off + 18U)};
        const std::uint16_t nameLen{readLe16(rawBytes.data() + off + 26U)};
        const std::uint16_t extraLen{readLe16(rawBytes.data() + off + 28U)};
        const std::size_t hdrEnd{off + 30U + static_cast<std::size_t>(nameLen) +
                                 static_cast<std::size_t>(extraLen)};
        if (hdrEnd > rawBytes.size() || compSize > (rawBytes.size() - hdrEnd)) {
            return false;
        }
        const std::string_view name{rawBytes.substr(off + 30U, nameLen)};
        if (!isSafeZipName(name)) {
            return false;
        }
        const bool isEncrypted{(flags & 0x0001U) != 0U};
        if (isEncrypted) {
            return false;
        }
        if (hasSubExt(name) && (compSize > 0U) && (compSize <= kMaxPayloadBytes)) {
            if (method == 0U) {
                const std::string_view content{rawBytes.substr(hdrEnd, compSize)};
                if (content.find('\0') != std::string_view::npos) {
                    return false;
                }
                outText.assign(content.data(), content.size());
                return true;
            }
            if (method == 8U) {
                std::vector<std::uint8_t> inflated{};
                const InflateError infErr{inflateDeflate(
                    reinterpret_cast<const std::uint8_t*>(rawBytes.data() + hdrEnd),
                    static_cast<std::size_t>(compSize),
                    kMaxPayloadBytes,
                    inflated)};
                if (infErr != InflateError::Ok || inflated.empty()) {
                    return false;
                }
                outText.clear();
                outText.reserve(inflated.size());
                for (const std::uint8_t b : inflated) {
                    if (b == 0U) {
                        outText.clear();
                        return false;
                    }
                    outText.push_back(static_cast<char>(static_cast<unsigned char>(b)));
                }
                return true;
            }
        }
        off = hdrEnd + static_cast<std::size_t>(compSize);
    }
    return false;
}

ScraperError SubtitleDownloader::aggregateSearch(const tfm::file::IFileSystem& fs,
                                                 const std::vector<ISubtitleScraper*>& providers,
                                                 std::string_view videoPath,
                                                 SubtitleQuery query,
                                                 std::vector<SubtitleResult>& outRanked) {
    outRanked.clear();
    if (query.searchMode != SubtitleSearchMode::NameOnly && query.movieHash.empty() &&
        !videoPath.empty()) {
        std::uint64_t hashVal{0U};
        std::uint64_t fileSize{0U};
        if (OpenSubtitlesHash::compute(fs, videoPath, hashVal, fileSize) ==
            tfm::file::FileError::Ok) {
            query.movieHash = OpenSubtitlesHash::toHex(hashVal);
            query.movieByteSize = fileSize;
        }
    }

    std::set<std::string> seenKeys{};
    ScraperError lastErr{ScraperError::NotFound};
    bool anyOk{false};

    for (ISubtitleScraper* prov : providers) {
        if (prov == nullptr) {
            continue;
        }
        std::vector<SubtitleResult> batch{};
        const ScraperError err{prov->searchByQuery(query, batch)};
        if (err != ScraperError::Ok) {
            lastErr = err;
            continue;
        }
        anyOk = true;
        for (SubtitleResult& sub : batch) {
            const std::string provSlug{
                sub.providerId.has_value() ? sub.providerId->str() : prov->id().str()};
            const std::string key{provSlug + "|" + sub.downloadUrl + "|" +
                                  std::to_string(sub.fileId)};
            if (seenKeys.insert(key).second) {
                if (!sub.providerId.has_value()) {
                    sub.providerId = prov->id();
                }
                outRanked.push_back(std::move(sub));
            }
        }
    }

    if (!anyOk) {
        return lastErr;
    }
    rankCandidates(outRanked);
    return ScraperError::Ok;
}

} // namespace tfm::scraper
