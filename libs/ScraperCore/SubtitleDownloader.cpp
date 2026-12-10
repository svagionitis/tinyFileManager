/// @file SubtitleDownloader.cpp
/// @brief Implementation of VLsub-inspired SubtitleDownloader.
#include "SubtitleDownloader.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "FileTypes.h"
#include "IFileSystem.h"
#include "IScraper.h"
#include "MediaScanSettings.h"
#include "MediaValueObjects.h"
#include "OpenSubtitlesHash.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"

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

void SubtitleDownloader::rankCandidates(std::vector<SubtitleResult>& subs) {
    std::sort(subs.begin(), subs.end(), [](const SubtitleResult& a, const SubtitleResult& b) {
        if (a.hashMatched != b.hashMatched) {
            return a.hashMatched;
        }
        if (a.aiTranslated != b.aiTranslated) {
            return !a.aiTranslated;
        }
        if (a.trustedUploader != b.trustedUploader) {
            return a.trustedUploader;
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

} // namespace tfm::scraper
