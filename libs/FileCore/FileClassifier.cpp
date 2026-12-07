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
    static constexpr std::array<std::string_view, 11> kVideoExts{
        "mkv", "mp4", "m4v", "avi", "mov", "wmv", "ts", "m2ts", "webm", "mpg", "mpeg"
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

    const std::string_view ext{extensionOf(fileName)};
    if (ext.empty()) {
        return MediaFileKind::Other;
    }

    if (equalsIgnoreCase(ext, "nfo")) {
        return MediaFileKind::Nfo;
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

} // namespace tfm::file
