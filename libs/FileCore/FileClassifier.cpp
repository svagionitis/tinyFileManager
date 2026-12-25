/// @file FileClassifier.cpp
/// @brief Zero-heap implementation of FileClassifier and ASCII episode tag scanning.
#include "FileClassifier.h"

#include <cstddef>
#include <cstdint>

#include <array>
#include <string_view>

#include "AsciiUtils.h"
#include "FileValueObjects.h"

namespace tfm::file {

namespace {

std::string_view baseName(std::string_view path) noexcept {
    const std::size_t slash{path.find_last_of("/\\")};
    if (slash == std::string_view::npos) {
        return path;
    }
    return path.substr(slash + 1U);
}

template <std::size_t N>
bool matchesAnyExt(std::string_view ext, const std::array<std::string_view, N>& table) noexcept {
    for (std::string_view candidate : table) {
        if (equalsIgnoreCase(ext, candidate)) {
            return true;
        }
    }
    return false;
}

bool isBoundaryChar(char ch) noexcept {
    return !(isAsciiAlpha(ch) || isAsciiDigit(ch));
}

bool parseDigits(std::string_view text,
                 std::size_t& pos,
                 std::size_t maxDigits,
                 std::uint16_t& outVal) noexcept {
    std::uint32_t acc{0U};
    std::size_t count{0U};
    while (pos < text.size() && count < maxDigits && isAsciiDigit(text[pos])) {
        acc = (acc * 10U) + static_cast<std::uint32_t>(text[pos] - '0');
        ++pos;
        ++count;
    }
    if (count == 0U || acc > 9999U) {
        return false;
    }
    outVal = static_cast<std::uint16_t>(acc);
    return true;
}

} // namespace

std::string_view FileClassifier::extensionOf(std::string_view fileName) noexcept {
    const std::string_view name{baseName(fileName)};
    const std::size_t dot{name.rfind('.')};
    if (dot == std::string_view::npos || dot == 0U || (dot + 1U) >= name.size()) {
        return std::string_view{};
    }
    return name.substr(dot + 1U);
}

std::string_view FileClassifier::stemOf(std::string_view fileName) noexcept {
    const std::string_view name{baseName(fileName)};
    const std::size_t dot{name.rfind('.')};
    if (dot == std::string_view::npos || dot == 0U) {
        return name;
    }
    return name.substr(0U, dot);
}

bool FileClassifier::isTrailerStem(std::string_view stem) noexcept {
    return endsWithIgnoreCase(stem, "-trailer") ||
           endsWithIgnoreCase(stem, ".trailer") ||
           endsWithIgnoreCase(stem, "_trailer") ||
           equalsIgnoreCase(stem, "trailer");
}

bool FileClassifier::isSampleStem(std::string_view stem) noexcept {
    return endsWithIgnoreCase(stem, "-sample") ||
           endsWithIgnoreCase(stem, ".sample") ||
           endsWithIgnoreCase(stem, "_sample") ||
           equalsIgnoreCase(stem, "sample");
}

MediaFileKind FileClassifier::classify(std::string_view fileName) noexcept {
    static constexpr std::array<std::string_view, 12> kVideoExts{
        "mkv", "mp4", "m4v", "avi", "mov", "wmv", "ts", "m2ts", "webm", "mpg", "mpeg", "disc"
    };
    static constexpr std::array<std::string_view, 7> kAudioExts{
        "flac", "mp3", "aac", "ogg", "opus", "wav", "m4a"
    };
    static constexpr std::array<std::string_view, 6> kSubExts{
        "srt", "ass", "ssa", "sub", "idx", "vtt"
    };
    static constexpr std::array<std::string_view, 6> kArtExts{
        "jpg", "jpeg", "png", "webp", "bmp", "tbn"
    };
    static constexpr std::array<std::string_view, 5> kDocExts{
        "pdf", "txt", "md", "doc", "docx"
    };
    static constexpr std::array<std::string_view, 5> kArchiveExts{
        "zip", "7z", "tar", "gz", "rar"
    };
    static constexpr std::array<std::string_view, 2> kCueExts{
        "cue", "log"
    };
    static constexpr std::array<std::string_view, 4> kDiscExts{
        "ifo", "bup", "bdmv", "mpls"
    };

    const std::string_view ext{extensionOf(fileName)};
    if (ext.empty()) {
        return MediaFileKind::Other;
    }

    if (equalsIgnoreCase(ext, "nfo")) {
        return MediaFileKind::Nfo;
    }
    if (equalsIgnoreCase(ext, "lrc")) {
        return MediaFileKind::Lyrics;
    }
    if (matchesAnyExt(ext, kCueExts)) {
        return MediaFileKind::CueSheet;
    }
    if (matchesAnyExt(ext, kDiscExts)) {
        return MediaFileKind::DiscStructure;
    }
    if (matchesAnyExt(ext, kVideoExts)) {
        const std::string_view stem{stemOf(fileName)};
        if (isTrailerStem(stem)) {
            return MediaFileKind::Trailer;
        }
        if (isSampleStem(stem)) {
            return MediaFileKind::Sample;
        }
        return MediaFileKind::Video;
    }
    if (matchesAnyExt(ext, kSubExts)) {
        return MediaFileKind::Subtitle;
    }
    if (matchesAnyExt(ext, kArtExts)) {
        return MediaFileKind::Artwork;
    }
    if (matchesAnyExt(ext, kAudioExts)) {
        return MediaFileKind::Audio;
    }
    if (matchesAnyExt(ext, kDocExts)) {
        return MediaFileKind::Document;
    }
    if (matchesAnyExt(ext, kArchiveExts)) {
        return MediaFileKind::Archive;
    }
    return MediaFileKind::Other;
}

std::string_view FileClassifier::extractLangTag(std::string_view fileName) noexcept {
    const std::string_view stem{stemOf(fileName)};
    const std::size_t dot{stem.rfind('.')};
    if (dot == std::string_view::npos || (dot + 1U) >= stem.size()) {
        return std::string_view{};
    }

    const std::string_view candidate{stem.substr(dot + 1U)};
    if (candidate.size() < 2U || candidate.size() > 3U) {
        return std::string_view{};
    }
    for (char ch : candidate) {
        if (!isAsciiAlpha(ch)) {
            return std::string_view{};
        }
    }
    return candidate;
}

bool FileClassifier::parseEpisodeTag(std::string_view fileName, EpisodeTag& outTag) noexcept {
    const std::string_view stem{stemOf(fileName)};
    const std::size_t len{stem.size()};

    // Pass 1: Look for SxxEyy (case-insensitive) at token boundaries.
    for (std::size_t idx{0U}; idx < len; ++idx) {
        if (toUpperAscii(stem[idx]) != 'S') {
            continue;
        }
        if (idx > 0U && !isBoundaryChar(stem[idx - 1U])) {
            continue;
        }

        std::size_t pos{idx + 1U};
        std::uint16_t season{0U};
        if (!parseDigits(stem, pos, 3U, season)) {
            continue;
        }
        if (pos >= len || toUpperAscii(stem[pos]) != 'E') {
            continue;
        }
        ++pos;

        std::uint16_t episode{0U};
        if (!parseDigits(stem, pos, 3U, episode)) {
            continue;
        }
        if (pos < len && !isBoundaryChar(stem[pos])) {
            continue;
        }

        outTag.season = season;
        outTag.episode = episode;
        return true;
    }

    // Pass 2: Look for NxNN (e.g. 1x02) at token boundaries.
    for (std::size_t idx{0U}; idx < len; ++idx) {
        if (!isAsciiDigit(stem[idx])) {
            continue;
        }
        if (idx > 0U && !isBoundaryChar(stem[idx - 1U])) {
            continue;
        }

        std::size_t pos{idx};
        std::uint16_t season{0U};
        if (!parseDigits(stem, pos, 2U, season)) {
            continue;
        }
        if (pos >= len || toLowerAscii(stem[pos]) != 'x') {
            continue;
        }
        ++pos;

        std::uint16_t episode{0U};
        if (!parseDigits(stem, pos, 3U, episode)) {
            continue;
        }
        if (pos < len && !isBoundaryChar(stem[pos])) {
            continue;
        }

        outTag.season = season;
        outTag.episode = episode;
        return true;
    }

    return false;
}

bool FileClassifier::parseStackMarker(std::string_view stem, StackMarker& outMarker) noexcept {
    static constexpr std::array<std::string_view, 5> kTokens{"part", "disc", "disk", "dvd", "cd"};
    if (stem.size() < 4U) {
        return false;
    }

    // Parse trailing digits (1..99).
    std::size_t digitEnd{stem.size()};
    while (digitEnd > 0U && stem[digitEnd - 1U] == ' ') {
        --digitEnd;
    }
    std::size_t digitStart{digitEnd};
    while (digitStart > 0U && isAsciiDigit(stem[digitStart - 1U])) {
        --digitStart;
    }
    if (digitStart == digitEnd || (digitEnd - digitStart) > 2U) {
        return false;
    }

    std::size_t parsePos{digitStart};
    std::uint16_t partNum{0U};
    if (!parseDigits(stem, parsePos, 2U, partNum) || partNum == 0U) {
        return false;
    }

    std::size_t tokEnd{digitStart};
    while (tokEnd > 0U && (stem[tokEnd - 1U] == ' ' || stem[tokEnd - 1U] == '.' ||
                           stem[tokEnd - 1U] == '-' || stem[tokEnd - 1U] == '_')) {
        --tokEnd;
    }

    for (std::string_view tok : kTokens) {
        if (tokEnd <= tok.size()) {
            continue;
        }
        const std::size_t tokStart{tokEnd - tok.size()};
        if (!equalsIgnoreCase(stem.substr(tokStart, tok.size()), tok)) {
            continue;
        }
        if (tokStart == 0U || !isBoundaryChar(stem[tokStart - 1U])) {
            continue;
        }
        std::size_t baseEnd{tokStart};
        while (baseEnd > 0U && (stem[baseEnd - 1U] == ' ' || stem[baseEnd - 1U] == '.' ||
                                stem[baseEnd - 1U] == '-' || stem[baseEnd - 1U] == '_')) {
            --baseEnd;
        }
        if (baseEnd == 0U) {
            return false;
        }
        outMarker.baseStem = stem.substr(0U, baseEnd);
        outMarker.partNumber = partNum;
        return true;
    }
    return false;
}

bool FileClassifier::parseYearSuffix(std::string_view name,
                                     std::string_view& outTitle,
                                     std::uint16_t& outYear) noexcept {
    if (name.size() < 4U) {
        return false;
    }
    // Scan from the right so a title containing a number (e.g. "2001 A Space Odyssey (1968)") picks 1968.
    for (std::size_t idx{name.size() - 4U}; ; --idx) {
        const bool allDigits{isAsciiDigit(name[idx]) && isAsciiDigit(name[idx + 1U]) &&
                             isAsciiDigit(name[idx + 2U]) && isAsciiDigit(name[idx + 3U])};
        const bool leftOk{(idx == 0U) || isBoundaryChar(name[idx - 1U])};
        const bool rightOk{((idx + 4U) == name.size()) || isBoundaryChar(name[idx + 4U])};
        if (allDigits && leftOk && rightOk) {
            std::size_t pos{idx};
            std::uint16_t yr{0U};
            if (parseDigits(name, pos, 4U, yr) && yr >= 1900U && yr <= 2099U) {
                std::size_t titleEnd{idx};
                while (titleEnd > 0U &&
                       (name[titleEnd - 1U] == '(' || name[titleEnd - 1U] == '[' ||
                        name[titleEnd - 1U] == ' ' || name[titleEnd - 1U] == '.' ||
                        name[titleEnd - 1U] == '-' || name[titleEnd - 1U] == '_')) {
                    --titleEnd;
                }
                if (titleEnd > 0U) {
                    outTitle = name.substr(0U, titleEnd);
                    outYear = yr;
                    return true;
                }
            }
        }
        if (idx == 0U) {
            break;
        }
    }
    return false;
}

bool FileClassifier::isSeasonFolder(std::string_view folderName,
                                    std::uint16_t& outSeason) noexcept {
    if (equalsIgnoreCase(folderName, "specials") || equalsIgnoreCase(folderName, "special")) {
        outSeason = 0U;
        return true;
    }

    std::size_t pos{0U};
    if (folderName.size() >= 7U && equalsIgnoreCase(folderName.substr(0U, 6U), "season")) {
        pos = 6U;
    } else if (folderName.size() >= 2U && toUpperAscii(folderName[0U]) == 'S' &&
               isAsciiDigit(folderName[1U])) {
        pos = 1U;
    } else {
        return false;
    }

    while (pos < folderName.size() &&
           (folderName[pos] == ' ' || folderName[pos] == '_' ||
            folderName[pos] == '-' || folderName[pos] == '.')) {
        ++pos;
    }
    std::uint16_t season{0U};
    if (!parseDigits(folderName, pos, 3U, season)) {
        return false;
    }
    if (pos < folderName.size() && !isBoundaryChar(folderName[pos])) {
        return false;
    }
    outSeason = season;
    return true;
}

bool FileClassifier::parseTrackPrefix(std::string_view stem,
                                      std::uint16_t& outDisc,
                                      std::uint16_t& outTrack,
                                      std::string_view& outTitle) noexcept {
    outDisc = 0U;
    std::size_t pos{0U};
    std::uint16_t first{0U};
    if (!parseDigits(stem, pos, 3U, first) || first == 0U || pos >= stem.size()) {
        return false;
    }

    // Check for "D-TT" disc-track prefix (e.g. "1-02 Song Title").
    if ((stem[pos] == '-' || stem[pos] == '.') && (pos + 1U) < stem.size() &&
        isAsciiDigit(stem[pos + 1U])) {
        std::size_t nextPos{pos + 1U};
        std::uint16_t second{0U};
        if (parseDigits(stem, nextPos, 3U, second) && second > 0U &&
            nextPos < stem.size() && isBoundaryChar(stem[nextPos])) {
            outDisc = first;
            outTrack = second;
            pos = nextPos;
        } else {
            outTrack = first;
        }
    } else {
        outTrack = first;
    }

    if (!isBoundaryChar(stem[pos])) {
        return false;
    }
    while (pos < stem.size() &&
           (stem[pos] == ' ' || stem[pos] == '-' || stem[pos] == '.' || stem[pos] == '_')) {
        ++pos;
    }
    if (pos >= stem.size()) {
        return false;
    }
    outTitle = stem.substr(pos);
    return true;
}

bool FileClassifier::parseMultiEp(std::string_view fileName,
                                  std::array<EpisodeTag, kMaxMultiEp>& outTags,
                                  std::size_t& outCount) noexcept {
    outCount = 0U;
    const std::string_view stem{stemOf(fileName)};
    const std::size_t len{stem.size()};

    // Pass 1: SxxEyy with optional repeated Ezz or -Ezz / -zz ranges.
    for (std::size_t idx{0U}; idx < len; ++idx) {
        if ((toUpperAscii(stem[idx]) != 'S') ||
            ((idx > 0U) && !isBoundaryChar(stem[idx - 1U]))) {
            continue;
        }
        std::size_t pos{idx + 1U};
        std::uint16_t season{0U};
        if (!parseDigits(stem, pos, 3U, season) || (pos >= len) ||
            (toUpperAscii(stem[pos]) != 'E')) {
            continue;
        }
        ++pos;
        std::uint16_t firstEp{0U};
        if (!parseDigits(stem, pos, 4U, firstEp) || (firstEp == 0U)) {
            continue;
        }
        outTags[outCount++] = EpisodeTag{season, firstEp};

        while ((pos < len) && (outCount < kMaxMultiEp)) {
            if (toUpperAscii(stem[pos]) == 'E') {
                std::size_t nextPos{pos + 1U};
                std::uint16_t nextEp{0U};
                if (parseDigits(stem, nextPos, 4U, nextEp) && (nextEp > 0U)) {
                    outTags[outCount++] = EpisodeTag{season, nextEp};
                    pos = nextPos;
                    continue;
                }
                break;
            }
            if (stem[pos] == '-') {
                std::size_t nextPos{pos + 1U};
                if ((nextPos < len) && (toUpperAscii(stem[nextPos]) == 'E')) {
                    ++nextPos;
                }
                std::uint16_t endEp{0U};
                if (parseDigits(stem, nextPos, 4U, endEp) && (endEp > firstEp)) {
                    std::uint16_t cur{static_cast<std::uint16_t>(firstEp + 1U)};
                    while ((cur <= endEp) && (outCount < kMaxMultiEp)) {
                        outTags[outCount++] = EpisodeTag{season, cur};
                        ++cur;
                    }
                    firstEp = endEp;
                    pos = nextPos;
                    continue;
                }
                break;
            }
            break;
        }
        return true;
    }

    // Pass 2: NxNN with optional repeated xMM (e.g. 1x01x02).
    for (std::size_t idx{0U}; idx < len; ++idx) {
        if (!isAsciiDigit(stem[idx]) ||
            ((idx > 0U) && !isBoundaryChar(stem[idx - 1U]))) {
            continue;
        }
        std::size_t pos{idx};
        std::uint16_t season{0U};
        if (!parseDigits(stem, pos, 3U, season) || (pos >= len) ||
            (toLowerAscii(stem[pos]) != 'x')) {
            continue;
        }
        ++pos;
        std::uint16_t ep{0U};
        if (!parseDigits(stem, pos, 4U, ep) || (ep == 0U)) {
            continue;
        }
        outTags[outCount++] = EpisodeTag{season, ep};
        while ((pos < len) && (outCount < kMaxMultiEp) && (toLowerAscii(stem[pos]) == 'x')) {
            std::size_t nextPos{pos + 1U};
            std::uint16_t nextEp{0U};
            if (parseDigits(stem, nextPos, 4U, nextEp) && (nextEp > 0U)) {
                outTags[outCount++] = EpisodeTag{season, nextEp};
                pos = nextPos;
                continue;
            }
            break;
        }
        return true;
    }

    EpisodeTag single{};
    if (parseEpisodeTag(fileName, single)) {
        outTags[0U] = single;
        outCount = 1U;
        return true;
    }
    return false;
}

} // namespace tfm::file
