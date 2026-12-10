/// @file MediaScanSettings.cpp
/// @brief Implementation of MediaScanSettings title cleaning and atomic config persistence.
#include "MediaScanSettings.h"

#include <cstddef>
#include <cstdint>

#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include "AsciiUtils.h"
#include "FileTypes.h"
#include "IFileSystem.h"

namespace tfm::media {

namespace {

constexpr std::size_t kMaxConfigLines{1024U};

std::string_view trimAscii(std::string_view sv) noexcept {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r')) {
        sv.remove_prefix(1U);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r')) {
        sv.remove_suffix(1U);
    }
    return sv;
}

bool isSafeToken(std::string_view sv) noexcept {
    if (sv.empty()) {
        return false;
    }
    for (char ch : sv) {
        const unsigned char uch{static_cast<unsigned char>(ch)};
        if (uch < 0x20U || ch == '\r' || ch == '\n') {
            return false;
        }
    }
    return true;
}

bool parseUint64(std::string_view sv, std::uint64_t& out) noexcept {
    if (sv.empty()) {
        return false;
    }
    std::uint64_t acc{0U};
    const std::uint64_t maxVal{std::numeric_limits<std::uint64_t>::max()};
    for (char ch : sv) {
        if (ch < '0' || ch > '9') {
            return false;
        }
        const std::uint64_t digit{static_cast<std::uint64_t>(ch - '0')};
        if (acc > (maxVal - digit) / 10U) {
            return false;
        }
        acc = (acc * 10U) + digit;
    }
    out = acc;
    return true;
}

bool parseBool(std::string_view sv, bool& out) noexcept {
    if (tfm::file::equalsIgnoreCase(sv, "true") || sv == "1") {
        out = true;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(sv, "false") || sv == "0") {
        out = false;
        return true;
    }
    return false;
}

void appendList(std::string& out, std::string_view key, const std::vector<std::string>& vals) {
    for (const std::string& v : vals) {
        if (isSafeToken(v)) {
            out.append(key);
            out.push_back('=');
            out.append(v);
            out.push_back('\n');
        }
    }
}

} // namespace

bool MediaScanSettings::matchesFolderList(std::string_view name,
                                          const std::vector<std::string>& list) noexcept {
    for (const std::string& item : list) {
        if (tfm::file::equalsIgnoreCase(name, item)) {
            return true;
        }
    }
    return false;
}

std::string MediaScanSettings::cleanTitle(std::string_view raw) const {
    std::string out{};
    out.reserve(raw.size());

    std::size_t pos{0U};
    while (pos < raw.size()) {
        while (pos < raw.size() &&
               (raw[pos] == '.' || raw[pos] == '_' || raw[pos] == ' ')) {
            ++pos;
        }
        if (pos >= raw.size()) {
            break;
        }
        std::size_t end{pos};
        while (end < raw.size() &&
               raw[end] != '.' && raw[end] != '_' && raw[end] != ' ') {
            ++end;
        }
        const std::string_view token{raw.substr(pos, end - pos)};
        if (matchesFolderList(token, cleanTitleTokens)) {
            break;
        }
        if (!out.empty()) {
            out.push_back(' ');
        }
        out.append(token);
        pos = end;
    }

    if (out.empty()) {
        return std::string{trimAscii(raw)};
    }
    return out;
}

tfm::file::FileError MediaScanSettings::load(const tfm::file::IFileSystem& fs,
                                             std::string_view path,
                                             MediaScanSettings& outSettings) {
    outSettings = MediaScanSettings{};
    std::vector<std::uint8_t> bytes{};
    const tfm::file::FileError err{fs.readBytes(path, bytes)};
    if (err != tfm::file::FileError::Ok) {
        return err;
    }

    std::string text{};
    text.reserve(bytes.size());
    for (std::uint8_t b : bytes) {
        text.push_back(static_cast<char>(b));
    }

    bool sawExtras{false};
    bool sawTrailers{false};
    bool sawSubs{false};
    bool sawArt{false};
    bool sawClean{false};

    std::size_t pos{0U};
    std::size_t lines{0U};
    while (pos < text.size() && lines < kMaxConfigLines) {
        const std::size_t nl{text.find('\n', pos)};
        const std::size_t end{(nl == std::string::npos) ? text.size() : nl};
        const std::string_view line{trimAscii(std::string_view{text.data() + pos, end - pos})};
        ++lines;

        if (!line.empty() && line.front() != '#') {
            const std::size_t eq{line.find('=')};
            if (eq != std::string_view::npos && eq > 0U) {
                const std::string_view key{trimAscii(line.substr(0U, eq))};
                const std::string_view val{trimAscii(line.substr(eq + 1U))};
                bool flag{false};
                std::uint64_t u64{0U};

                if (key == "enable_stacking" && parseBool(val, flag)) {
                    outSettings.enableStacking = flag;
                } else if (key == "detect_disc_folders" && parseBool(val, flag)) {
                    outSettings.detectDiscFolders = flag;
                } else if (key == "ignore_samples" && parseBool(val, flag)) {
                    outSettings.ignoreSamples = flag;
                } else if (key == "parse_nfo_on_scan" && parseBool(val, flag)) {
                    outSettings.parseNfoOnScan = flag;
                } else if (key == "attach_music_sidecars" && parseBool(val, flag)) {
                    outSettings.attachMusicSidecars = flag;
                } else if (key == "probe_media_on_scan" && parseBool(val, flag)) {
                    outSettings.probeMediaOnScan = flag;
                } else if (key == "min_video_bytes" && parseUint64(val, u64)) {
                    outSettings.minVideoSizeBytes = u64;
                } else if (key == "min_audio_bytes" && parseUint64(val, u64)) {
                    outSettings.minAudioSizeBytes = u64;
                } else if (key == "music_layout") {
                    if (tfm::file::equalsIgnoreCase(val, "artist_album_track")) {
                        outSettings.musicLayout = MusicLayoutMode::ArtistAlbumTrack;
                    } else if (tfm::file::equalsIgnoreCase(val, "album_track")) {
                        outSettings.musicLayout = MusicLayoutMode::AlbumTrack;
                    } else if (tfm::file::equalsIgnoreCase(val, "flat")) {
                        outSettings.musicLayout = MusicLayoutMode::FlatTracks;
                    } else {
                        outSettings.musicLayout = MusicLayoutMode::Auto;
                    }
                } else if (key == "extras_folder" && isSafeToken(val)) {
                    if (!sawExtras) {
                        outSettings.extrasFolderNames.clear();
                        sawExtras = true;
                    }
                    outSettings.extrasFolderNames.emplace_back(val);
                } else if (key == "trailer_folder" && isSafeToken(val)) {
                    if (!sawTrailers) {
                        outSettings.trailerFolderNames.clear();
                        sawTrailers = true;
                    }
                    outSettings.trailerFolderNames.emplace_back(val);
                } else if (key == "subtitle_folder" && isSafeToken(val)) {
                    if (!sawSubs) {
                        outSettings.subtitleFolderNames.clear();
                        sawSubs = true;
                    }
                    outSettings.subtitleFolderNames.emplace_back(val);
                } else if (key == "artwork_folder" && isSafeToken(val)) {
                    if (!sawArt) {
                        outSettings.artworkFolderNames.clear();
                        sawArt = true;
                    }
                    outSettings.artworkFolderNames.emplace_back(val);
                } else if (key == "clean_token" && isSafeToken(val)) {
                    if (!sawClean) {
                        outSettings.cleanTitleTokens.clear();
                        sawClean = true;
                    }
                    outSettings.cleanTitleTokens.emplace_back(val);
                }
            }
        }

        if (nl == std::string::npos) {
            break;
        }
        pos = nl + 1U;
    }
    return tfm::file::FileError::Ok;
}

tfm::file::FileError MediaScanSettings::save(tfm::file::IFileSystem& fs,
                                             std::string_view path,
                                             const MediaScanSettings& s) {
    std::string out{};
    out.reserve(512U);
    out.append("# tinyFileManager MediaScanSettings\n");
    out.append(std::string{"enable_stacking="} + (s.enableStacking ? "true\n" : "false\n"));
    out.append(std::string{"detect_disc_folders="} + (s.detectDiscFolders ? "true\n" : "false\n"));
    out.append(std::string{"ignore_samples="} + (s.ignoreSamples ? "true\n" : "false\n"));
    out.append(std::string{"parse_nfo_on_scan="} + (s.parseNfoOnScan ? "true\n" : "false\n"));
    out.append(std::string{"attach_music_sidecars="} + (s.attachMusicSidecars ? "true\n" : "false\n"));
    out.append(std::string{"probe_media_on_scan="} + (s.probeMediaOnScan ? "true\n" : "false\n"));
    out.append("min_video_bytes=" + std::to_string(s.minVideoSizeBytes) + "\n");
    out.append("min_audio_bytes=" + std::to_string(s.minAudioSizeBytes) + "\n");

    out.append("music_layout=");
    if (s.musicLayout == MusicLayoutMode::ArtistAlbumTrack) {
        out.append("artist_album_track\n");
    } else if (s.musicLayout == MusicLayoutMode::AlbumTrack) {
        out.append("album_track\n");
    } else if (s.musicLayout == MusicLayoutMode::FlatTracks) {
        out.append("flat\n");
    } else {
        out.append("auto\n");
    }

    appendList(out, "extras_folder", s.extrasFolderNames);
    appendList(out, "trailer_folder", s.trailerFolderNames);
    appendList(out, "subtitle_folder", s.subtitleFolderNames);
    appendList(out, "artwork_folder", s.artworkFolderNames);
    appendList(out, "clean_token", s.cleanTitleTokens);

    std::vector<std::uint8_t> bytes{};
    bytes.reserve(out.size());
    for (char ch : out) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return fs.writeAtomic(path, bytes);
}

} // namespace tfm::media
