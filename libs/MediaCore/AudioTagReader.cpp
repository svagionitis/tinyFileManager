/// @file AudioTagReader.cpp
/// @brief Implementation of bounded zero-dependency ID3 and Vorbis/Opus tag reader.
#include "AudioTagReader.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "AsciiUtils.h"
#include "FileTypes.h"
#include "IFileSystem.h"

namespace tfm::media {

namespace {

[[nodiscard]] std::uint16_t readBe16(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(
        (static_cast<std::uint16_t>(p[0U]) << 8U) | static_cast<std::uint16_t>(p[1U]));
}

[[nodiscard]] std::uint16_t readLe16(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(p[0U]) | (static_cast<std::uint16_t>(p[1U]) << 8U));
}

[[nodiscard]] std::uint32_t readBe24(const std::uint8_t* p) noexcept {
    return (static_cast<std::uint32_t>(p[0U]) << 16U) |
           (static_cast<std::uint32_t>(p[1U]) << 8U) |
           static_cast<std::uint32_t>(p[2U]);
}

[[nodiscard]] std::uint32_t readBe32(const std::uint8_t* p) noexcept {
    return (static_cast<std::uint32_t>(p[0U]) << 24U) |
           (static_cast<std::uint32_t>(p[1U]) << 16U) |
           (static_cast<std::uint32_t>(p[2U]) << 8U) |
           static_cast<std::uint32_t>(p[3U]);
}

[[nodiscard]] std::uint32_t readLe32(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0U]) |
           (static_cast<std::uint32_t>(p[1U]) << 8U) |
           (static_cast<std::uint32_t>(p[2U]) << 16U) |
           (static_cast<std::uint32_t>(p[3U]) << 24U);
}

[[nodiscard]] bool readSynchsafe(const std::uint8_t* p, std::uint32_t& out) noexcept {
    for (std::size_t i{0U}; i < 4U; ++i) {
        if ((p[i] & 0x80U) != 0U) {
            return false;
        }
    }
    out = (static_cast<std::uint32_t>(p[0U]) << 21U) |
          (static_cast<std::uint32_t>(p[1U]) << 14U) |
          (static_cast<std::uint32_t>(p[2U]) << 7U) |
          static_cast<std::uint32_t>(p[3U]);
    return true;
}

void appendUtf8(std::string& out, std::uint32_t cp) {
    if (out.size() >= AudioTagReader::kMaxValueLen) {
        return;
    }
    if (cp < 0x80U) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800U) {
        if ((out.size() + 2U) <= AudioTagReader::kMaxValueLen) {
            out.push_back(static_cast<char>(0xC0U | (cp >> 6U)));
            out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
        }
    } else if (cp < 0x10000U) {
        if ((out.size() + 3U) <= AudioTagReader::kMaxValueLen) {
            out.push_back(static_cast<char>(0xE0U | (cp >> 12U)));
            out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU)));
            out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
        }
    } else if (cp <= 0x10FFFFU) {
        if ((out.size() + 4U) <= AudioTagReader::kMaxValueLen) {
            out.push_back(static_cast<char>(0xF0U | (cp >> 18U)));
            out.push_back(static_cast<char>(0x80U | ((cp >> 12U) & 0x3FU)));
            out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU)));
            out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
        }
    }
}

[[nodiscard]] std::string decodeLatin1(const std::uint8_t* p, std::size_t len) {
    std::string out{};
    out.reserve(len);
    for (std::size_t i{0U}; i < len; ++i) {
        if (p[i] == 0U) {
            break;
        }
        appendUtf8(out, static_cast<std::uint32_t>(p[i]));
    }
    return out;
}

[[nodiscard]] std::string decodeUtf16(const std::uint8_t* p, std::size_t len, bool bigEndian) {
    std::size_t pos{0U};
    if (len >= 2U) {
        if ((p[0U] == 0xFFU) && (p[1U] == 0xFEU)) {
            bigEndian = false;
            pos = 2U;
        } else if ((p[0U] == 0xFEU) && (p[1U] == 0xFFU)) {
            bigEndian = true;
            pos = 2U;
        }
    }
    std::string out{};
    out.reserve(len / 2U);
    while ((pos + 1U) < len) {
        const std::uint16_t u{bigEndian ? readBe16(p + pos) : readLe16(p + pos)};
        pos += 2U;
        if (u == 0U) {
            break;
        }
        if ((u >= 0xD800U) && (u <= 0xDBFFU) && ((pos + 1U) < len)) {
            const std::uint16_t low{bigEndian ? readBe16(p + pos) : readLe16(p + pos)};
            if ((low >= 0xDC00U) && (low <= 0xDFFFU)) {
                pos += 2U;
                const std::uint32_t cp{
                    0x10000U + ((static_cast<std::uint32_t>(u - 0xD800U) << 10U) |
                                static_cast<std::uint32_t>(low - 0xDC00U))};
                appendUtf8(out, cp);
                continue;
            }
        }
        appendUtf8(out, static_cast<std::uint32_t>(u));
    }
    return out;
}

[[nodiscard]] std::string decodeId3Text(const std::uint8_t* p, std::size_t len) {
    if (len == 0U) {
        return {};
    }
    const std::uint8_t enc{p[0U]};
    const std::uint8_t* body{p + 1U};
    const std::size_t bodyLen{len - 1U};
    if (enc == 0U) {
        return decodeLatin1(body, bodyLen);
    }
    if (enc == 1U) {
        return decodeUtf16(body, bodyLen, false);
    }
    if (enc == 2U) {
        return decodeUtf16(body, bodyLen, true);
    }
    if (enc == 3U) {
        std::size_t end{0U};
        while ((end < bodyLen) && (body[end] != 0U) && (end < AudioTagReader::kMaxValueLen)) {
            ++end;
        }
        return std::string{reinterpret_cast<const char*>(body), end};
    }
    return {};
}

[[nodiscard]] std::string decodeId3CommOrLyrics(const std::uint8_t* p, std::size_t len) {
    // Layout: [encoding:1][lang:3][short_desc + NUL][text]
    if (len <= 4U) {
        return {};
    }
    const std::uint8_t enc{p[0U]};
    const std::uint8_t* rest{p + 4U};
    const std::size_t restLen{len - 4U};
    std::size_t textStart{0U};
    if ((enc == 1U) || (enc == 2U)) {
        bool found{false};
        for (std::size_t i{0U}; (i + 1U) < restLen; i += 2U) {
            if ((rest[i] == 0U) && (rest[i + 1U] == 0U)) {
                textStart = i + 2U;
                found = true;
                break;
            }
        }
        if (!found) {
            return {};
        }
    } else {
        bool found{false};
        for (std::size_t i{0U}; i < restLen; ++i) {
            if (rest[i] == 0U) {
                textStart = i + 1U;
                found = true;
                break;
            }
        }
        if (!found) {
            return {};
        }
    }
    if (textStart >= restLen) {
        return {};
    }
    std::vector<std::uint8_t> tmp{};
    tmp.reserve((restLen - textStart) + 1U);
    tmp.push_back(enc);
    tmp.insert(tmp.end(), rest + textStart, rest + restLen);
    return decodeId3Text(tmp.data(), tmp.size());
}

void parseYearPrefix(std::string_view text, std::uint16_t& outYear) noexcept {
    if (text.size() < 4U) {
        return;
    }
    std::uint32_t acc{0U};
    for (std::size_t i{0U}; i < 4U; ++i) {
        if (!tfm::file::isAsciiDigit(text[i])) {
            return;
        }
        acc = (acc * 10U) + static_cast<std::uint32_t>(text[i] - '0');
    }
    if ((acc >= 1000U) && (acc <= 9999U)) {
        outYear = static_cast<std::uint16_t>(acc);
    }
}

void parsePairNum(std::string_view text, std::uint16_t& outNum, std::uint16_t& outTotal) noexcept {
    auto parseU16 = [](std::string_view s, std::uint16_t& out) noexcept -> bool {
        if (s.empty() || (s.size() > 5U)) {
            return false;
        }
        std::uint32_t acc{0U};
        for (const char ch : s) {
            if (!tfm::file::isAsciiDigit(ch)) {
                return false;
            }
            acc = (acc * 10U) + static_cast<std::uint32_t>(ch - '0');
            if (acc > 65535U) {
                return false;
            }
        }
        out = static_cast<std::uint16_t>(acc);
        return true;
    };

    const std::size_t slash{text.find('/')};
    if (slash == std::string_view::npos) {
        std::uint16_t n{0U};
        if (parseU16(text, n)) {
            outNum = n;
        }
        return;
    }
    std::uint16_t n{0U};
    std::uint16_t t{0U};
    if (parseU16(text.substr(0U, slash), n)) {
        outNum = n;
    }
    if (parseU16(text.substr(slash + 1U), t)) {
        outTotal = t;
    }
}

void assignTrimmed(std::string& dest, std::string_view raw) {
    while (!raw.empty() && ((raw.back() == ' ') || (raw.back() == '\t') ||
                            (raw.back() == '\r') || (raw.back() == '\n'))) {
        raw.remove_suffix(1U);
    }
    while (!raw.empty() && ((raw.front() == ' ') || (raw.front() == '\t'))) {
        raw.remove_prefix(1U);
    }
    if (!raw.empty() && dest.empty()) {
        dest.assign(raw.data(), (raw.size() > AudioTagReader::kMaxValueLen)
                                    ? AudioTagReader::kMaxValueLen
                                    : raw.size());
    }
}

void applyTagPair(std::string_view key, std::string_view val, AudioTags& outTags) {
    if (tfm::file::equalsIgnoreCase(key, "TITLE") || (key == "TIT2") || (key == "TT2")) {
        assignTrimmed(outTags.title, val);
    } else if (tfm::file::equalsIgnoreCase(key, "ARTIST") || (key == "TPE1") || (key == "TP1")) {
        assignTrimmed(outTags.artist, val);
    } else if (tfm::file::equalsIgnoreCase(key, "ALBUM") || (key == "TALB") || (key == "TAL")) {
        assignTrimmed(outTags.album, val);
    } else if (tfm::file::equalsIgnoreCase(key, "ALBUMARTIST") || (key == "TPE2") || (key == "TP2")) {
        assignTrimmed(outTags.albumArtist, val);
    } else if (tfm::file::equalsIgnoreCase(key, "GENRE") || (key == "TCON") || (key == "TCO")) {
        assignTrimmed(outTags.genre, val);
    } else if (tfm::file::equalsIgnoreCase(key, "DATE") || tfm::file::equalsIgnoreCase(key, "YEAR") ||
               (key == "TDRC") || (key == "TYER") || (key == "TYE")) {
        if (outTags.year == 0U) {
            parseYearPrefix(val, outTags.year);
        }
    } else if (tfm::file::equalsIgnoreCase(key, "TRACKNUMBER") ||
               tfm::file::equalsIgnoreCase(key, "TRACK") || (key == "TRCK") || (key == "TRK")) {
        if (outTags.trackNumber == 0U) {
            parsePairNum(val, outTags.trackNumber, outTags.trackTotal);
        }
    } else if (tfm::file::equalsIgnoreCase(key, "DISCNUMBER") ||
               tfm::file::equalsIgnoreCase(key, "DISC") || (key == "TPOS") || (key == "TPA")) {
        if (outTags.discNumber == 0U) {
            parsePairNum(val, outTags.discNumber, outTags.discTotal);
        }
    } else if (tfm::file::equalsIgnoreCase(key, "COMMENT") ||
               tfm::file::equalsIgnoreCase(key, "DESCRIPTION") || (key == "COMM") || (key == "COM")) {
        assignTrimmed(outTags.comment, val);
    } else if (tfm::file::equalsIgnoreCase(key, "LYRICS") || (key == "USLT") || (key == "ULT")) {
        assignTrimmed(outTags.lyrics, val);
    }
}

[[nodiscard]] bool parseId3v2(const std::uint8_t* data, std::size_t len, AudioTags& outTags) {
    if ((len < 10U) || (data[0U] != 'I') || (data[1U] != 'D') || (data[2U] != '3')) {
        return false;
    }
    const std::uint8_t verMajor{data[3U]};
    if ((verMajor < 2U) || (verMajor > 4U)) {
        return false;
    }
    std::uint32_t tagSize{0U};
    if (!readSynchsafe(data + 6U, tagSize)) {
        return false;
    }

    const std::size_t limit{
        (len < (10U + static_cast<std::size_t>(tagSize)))
            ? len
            : (10U + static_cast<std::size_t>(tagSize))};
    std::size_t pos{10U};

    // Skip ID3v2.3/v2.4 extended header if bit 6 is set.
    if ((verMajor >= 3U) && ((data[5U] & 0x40U) != 0U) && ((pos + 4U) <= limit)) {
        std::uint32_t extSize{0U};
        if (verMajor == 4U) {
            if (!readSynchsafe(data + pos, extSize)) {
                return false;
            }
        } else {
            extSize = readBe32(data + pos) + 4U;
        }
        if (extSize > (limit - pos)) {
            return true;
        }
        pos += static_cast<std::size_t>(extSize);
    }

    const std::size_t hdrLen{(verMajor == 2U) ? 6U : 10U};
    std::size_t frames{0U};
    while ((frames < AudioTagReader::kMaxFrames) && ((pos + hdrLen) <= limit)) {
        if (data[pos] == 0U) {
            break;
        }
        std::string_view frameId{};
        std::uint32_t frameSize{0U};
        if (verMajor == 2U) {
            frameId = std::string_view{reinterpret_cast<const char*>(data + pos), 3U};
            frameSize = readBe24(data + pos + 3U);
        } else if (verMajor == 3U) {
            frameId = std::string_view{reinterpret_cast<const char*>(data + pos), 4U};
            frameSize = readBe32(data + pos + 4U);
        } else {
            frameId = std::string_view{reinterpret_cast<const char*>(data + pos), 4U};
            if (!readSynchsafe(data + pos + 4U, frameSize)) {
                break;
            }
        }
        pos += hdrLen;
        if (frameSize > (limit - pos)) {
            break;
        }

        const std::uint8_t* payload{data + pos};
        const std::size_t payloadLen{static_cast<std::size_t>(frameSize)};
        if ((frameId == "COMM") || (frameId == "COM") || (frameId == "USLT") || (frameId == "ULT")) {
            applyTagPair(frameId, decodeId3CommOrLyrics(payload, payloadLen), outTags);
        } else if (!frameId.empty() && (frameId[0U] == 'T')) {
            applyTagPair(frameId, decodeId3Text(payload, payloadLen), outTags);
        }

        pos += payloadLen;
        ++frames;
    }
    return true;
}

[[nodiscard]] bool parseVorbisBlock(const std::uint8_t* data, std::size_t len, AudioTags& outTags) {
    if (len < 8U) {
        return false;
    }
    const std::uint32_t vendorLen{readLe32(data)};
    std::size_t pos{4U};
    if (vendorLen > (len - pos)) {
        return false;
    }
    pos += static_cast<std::size_t>(vendorLen);
    if ((len - pos) < 4U) {
        return false;
    }
    const std::uint32_t rawCount{readLe32(data + pos)};
    pos += 4U;
    const std::size_t count{
        (static_cast<std::size_t>(rawCount) > AudioTagReader::kMaxComments)
            ? AudioTagReader::kMaxComments
            : static_cast<std::size_t>(rawCount)};

    for (std::size_t i{0U}; i < count; ++i) {
        if ((len - pos) < 4U) {
            break;
        }
        const std::uint32_t entryLen{readLe32(data + pos)};
        pos += 4U;
        if (entryLen > (len - pos)) {
            break;
        }
        const std::string_view entry{
            reinterpret_cast<const char*>(data + pos), static_cast<std::size_t>(entryLen)};
        pos += static_cast<std::size_t>(entryLen);
        const std::size_t eq{entry.find('=')};
        if ((eq == std::string_view::npos) || (eq == 0U)) {
            continue;
        }
        applyTagPair(entry.substr(0U, eq), entry.substr(eq + 1U), outTags);
    }
    return true;
}

[[nodiscard]] bool parseFlacVorbis(const std::uint8_t* data, std::size_t len, AudioTags& outTags) {
    if ((len < 8U) || (data[0U] != 'f') || (data[1U] != 'L') ||
        (data[2U] != 'a') || (data[3U] != 'C')) {
        return false;
    }
    std::size_t pos{4U};
    std::size_t blocks{0U};
    while ((blocks < 64U) && ((pos + 4U) <= len)) {
        const bool isLast{(data[pos] & 0x80U) != 0U};
        const std::uint8_t blockType{static_cast<std::uint8_t>(data[pos] & 0x7FU)};
        const std::uint32_t blockLen{readBe24(data + pos + 1U)};
        pos += 4U;
        if (blockLen > (len - pos)) {
            break;
        }
        if (blockType == 4U) {
            return parseVorbisBlock(data + pos, static_cast<std::size_t>(blockLen), outTags);
        }
        pos += static_cast<std::size_t>(blockLen);
        ++blocks;
        if (isLast) {
            break;
        }
    }
    return false;
}

[[nodiscard]] bool parseOggVorbis(const std::uint8_t* data, std::size_t len, AudioTags& outTags) {
    if ((len < 28U) || (data[0U] != 'O') || (data[1U] != 'g') ||
        (data[2U] != 'g') || (data[3U] != 'S')) {
        return false;
    }
    // Locate the first Vorbis comment packet (\x03vorbis) or OpusTags header inside the read window.
    const std::string_view view{reinterpret_cast<const char*>(data), len};
    constexpr std::string_view kVorbisMagic{"\x03vorbis", 7U};
    constexpr std::string_view kOpusMagic{"OpusTags", 8U};

    const std::size_t vHit{view.find(kVorbisMagic)};
    if (vHit != std::string_view::npos) {
        const std::size_t start{vHit + kVorbisMagic.size()};
        return parseVorbisBlock(data + start, len - start, outTags);
    }
    const std::size_t oHit{view.find(kOpusMagic)};
    if (oHit != std::string_view::npos) {
        const std::size_t start{oHit + kOpusMagic.size()};
        return parseVorbisBlock(data + start, len - start, outTags);
    }
    return false;
}

} // namespace

bool AudioTags::empty() const noexcept {
    return title.empty() && artist.empty() && album.empty() && albumArtist.empty() &&
           genre.empty() && comment.empty() && lyrics.empty() &&
           (year == 0U) && (trackNumber == 0U) && (discNumber == 0U);
}

bool AudioTagReader::parseId3v1(const std::uint8_t* data, std::size_t len, AudioTags& outTags) {
    if ((data == nullptr) || (len < 128U) ||
        (data[0U] != 'T') || (data[1U] != 'A') || (data[2U] != 'G')) {
        return false;
    }
    assignTrimmed(outTags.title, decodeLatin1(data + 3U, 30U));
    assignTrimmed(outTags.artist, decodeLatin1(data + 33U, 30U));
    assignTrimmed(outTags.album, decodeLatin1(data + 63U, 30U));
    parseYearPrefix(decodeLatin1(data + 93U, 4U), outTags.year);
    if ((data[125U] == 0U) && (data[126U] != 0U)) {
        // ID3v1.1 stores track number at byte 126 when byte 125 is NUL.
        assignTrimmed(outTags.comment, decodeLatin1(data + 97U, 28U));
        outTags.trackNumber = static_cast<std::uint16_t>(data[126U]);
    } else {
        assignTrimmed(outTags.comment, decodeLatin1(data + 97U, 30U));
    }
    return !outTags.empty();
}

bool AudioTagReader::parseBytes(const std::uint8_t* data, std::size_t len, AudioTags& outTags) {
    outTags = {};
    if ((data == nullptr) || (len == 0U)) {
        return false;
    }
    if (parseId3v2(data, len, outTags)) {
        return !outTags.empty();
    }
    if (parseFlacVorbis(data, len, outTags)) {
        return !outTags.empty();
    }
    if (parseOggVorbis(data, len, outTags)) {
        return !outTags.empty();
    }
    if (len >= 128U) {
        return parseId3v1(data + (len - 128U), 128U, outTags);
    }
    return false;
}

bool AudioTagReader::readTags(const tfm::file::IFileSystem& fs,
                              std::string_view path,
                              AudioTags& outTags) {
    outTags = {};
    if (path.empty()) {
        return false;
    }
    std::vector<std::uint8_t> head{};
    if (fs.readRange(path, 0U, kMaxHeaderBytes, head) != tfm::file::FileError::Ok) {
        return false;
    }
    if (parseBytes(head.data(), head.size(), outTags)) {
        return true;
    }

    // Fallback to ID3v1/v1.1 128-byte tail block when larger than header read window.
    tfm::file::FileStat st{};
    if ((fs.stat(path, st) == tfm::file::FileError::Ok) && (st.sizeBytes >= 128U)) {
        std::vector<std::uint8_t> tail{};
        if (fs.readRange(path, st.sizeBytes - 128U, 128U, tail) == tfm::file::FileError::Ok) {
            return parseId3v1(tail.data(), tail.size(), outTags);
        }
    }
    return false;
}

} // namespace tfm::media
