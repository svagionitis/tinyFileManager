/// @file SrtCodec.cpp
/// @brief Implementation of zero-regex SrtCodec and mono RIFF/WAVE encoder.
#include "SrtCodec.h"

#include <cstddef>
#include <cstdint>

#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"

namespace tfm::media {

namespace {

[[nodiscard]] bool parseTwoDigits(std::string_view s, std::size_t off, std::uint32_t& out) noexcept {
    if ((off + 2U) > s.size() || !tfm::file::isAsciiDigit(s[off]) ||
        !tfm::file::isAsciiDigit(s[off + 1U])) {
        return false;
    }
    out = (static_cast<std::uint32_t>(s[off] - '0') * 10U) +
          static_cast<std::uint32_t>(s[off + 1U] - '0');
    return true;
}

[[nodiscard]] bool parseThreeDigits(std::string_view s,
                                    std::size_t off,
                                    std::uint32_t& out) noexcept {
    if ((off + 3U) > s.size() || !tfm::file::isAsciiDigit(s[off]) ||
        !tfm::file::isAsciiDigit(s[off + 1U]) || !tfm::file::isAsciiDigit(s[off + 2U])) {
        return false;
    }
    out = (static_cast<std::uint32_t>(s[off] - '0') * 100U) +
          (static_cast<std::uint32_t>(s[off + 1U] - '0') * 10U) +
          static_cast<std::uint32_t>(s[off + 2U] - '0');
    return true;
}

[[nodiscard]] std::string_view trimLine(std::string_view sv) noexcept {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r')) {
        sv.remove_prefix(1U);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r')) {
        sv.remove_suffix(1U);
    }
    return sv;
}

[[nodiscard]] std::string sanitizeCueText(std::string_view raw) {
    std::string out{};
    out.reserve(raw.size());
    for (const char ch : raw) {
        const unsigned char u{static_cast<unsigned char>(ch)};
        if (ch == '\n' || u >= 0x20U) {
            out.push_back(ch);
        }
    }
    const std::string_view trimmed{trimLine(out)};
    return std::string{trimmed};
}

void writeLe16(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((v >> 8U) & 0xFFU));
}

void writeLe32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((v >> 8U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((v >> 16U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((v >> 24U) & 0xFFU));
}

} // namespace

void SrtCodec::formatTimestamp(std::uint64_t ms, char (&outBuf)[kTimestampLen]) noexcept {
    const std::uint64_t millis{ms % 1000ULL};
    const std::uint64_t totalSec{ms / 1000ULL};
    const std::uint64_t secs{totalSec % 60ULL};
    const std::uint64_t totalMin{totalSec / 60ULL};
    const std::uint64_t mins{totalMin % 60ULL};
    std::uint64_t hours{totalMin / 60ULL};
    if (hours > 99ULL) {
        hours = 99ULL;
    }

    outBuf[0U] = static_cast<char>('0' + (hours / 10ULL));
    outBuf[1U] = static_cast<char>('0' + (hours % 10ULL));
    outBuf[2U] = ':';
    outBuf[3U] = static_cast<char>('0' + (mins / 10ULL));
    outBuf[4U] = static_cast<char>('0' + (mins % 10ULL));
    outBuf[5U] = ':';
    outBuf[6U] = static_cast<char>('0' + (secs / 10ULL));
    outBuf[7U] = static_cast<char>('0' + (secs % 10ULL));
    outBuf[8U] = ',';
    outBuf[9U] = static_cast<char>('0' + (millis / 100ULL));
    outBuf[10U] = static_cast<char>('0' + ((millis / 10ULL) % 10ULL));
    outBuf[11U] = static_cast<char>('0' + (millis % 10ULL));
}

bool SrtCodec::parseTimestamp(std::string_view text, std::uint64_t& outMs) noexcept {
    if (text.size() != kTimestampLen) {
        return false;
    }
    if (text[2U] != ':' || text[5U] != ':' || (text[8U] != ',' && text[8U] != '.')) {
        return false;
    }
    std::uint32_t hh{0U};
    std::uint32_t mm{0U};
    std::uint32_t ss{0U};
    std::uint32_t ms{0U};
    if (!parseTwoDigits(text, 0U, hh) || !parseTwoDigits(text, 3U, mm) ||
        !parseTwoDigits(text, 6U, ss) || !parseThreeDigits(text, 9U, ms)) {
        return false;
    }
    if (mm >= 60U || ss >= 60U) {
        return false;
    }
    outMs = (static_cast<std::uint64_t>(hh) * 3600000ULL) +
            (static_cast<std::uint64_t>(mm) * 60000ULL) +
            (static_cast<std::uint64_t>(ss) * 1000ULL) + static_cast<std::uint64_t>(ms);
    return true;
}

std::string SrtCodec::formatSrt(const std::vector<SubtitleCue>& cues) {
    std::string out{};
    std::uint32_t index{1U};
    char startBuf[kTimestampLen]{};
    char endBuf[kTimestampLen]{};

    for (const SubtitleCue& cue : cues) {
        if (index > static_cast<std::uint32_t>(kMaxCues)) {
            break;
        }
        const std::string clean{sanitizeCueText(cue.text)};
        if (clean.empty()) {
            continue;
        }
        const std::uint64_t endMs{(cue.endMs >= cue.startMs) ? cue.endMs : cue.startMs};
        formatTimestamp(cue.startMs, startBuf);
        formatTimestamp(endMs, endBuf);

        out.append(std::to_string(index));
        out.push_back('\n');
        out.append(startBuf, kTimestampLen);
        out.append(" --> ");
        out.append(endBuf, kTimestampLen);
        out.push_back('\n');
        out.append(clean);
        out.append("\n\n");
        ++index;
    }
    return out;
}

bool SrtCodec::parseSrt(std::string_view srtText, std::vector<SubtitleCue>& outCues) {
    outCues.clear();
    if (srtText.empty() || srtText.find('\0') != std::string_view::npos) {
        return false;
    }
    // Strip optional UTF-8 BOM.
    if (srtText.size() >= 3U && static_cast<unsigned char>(srtText[0U]) == 0xEFU &&
        static_cast<unsigned char>(srtText[1U]) == 0xBBU &&
        static_cast<unsigned char>(srtText[2U]) == 0xBFU) {
        srtText.remove_prefix(3U);
    }

    std::size_t pos{0U};
    while (pos < srtText.size() && outCues.size() < kMaxCues) {
        const std::size_t nl{srtText.find('\n', pos)};
        const std::string_view rawLine{
            (nl == std::string_view::npos) ? srtText.substr(pos) : srtText.substr(pos, nl - pos)};
        pos = (nl == std::string_view::npos) ? srtText.size() : (nl + 1U);

        const std::string_view line{trimLine(rawLine)};
        const std::size_t arrow{line.find("-->")};
        if (arrow == std::string_view::npos) {
            continue;
        }

        const std::string_view left{trimLine(line.substr(0U, arrow))};
        const std::string_view right{trimLine(line.substr(arrow + 3U))};
        std::uint64_t startMs{0U};
        std::uint64_t endMs{0U};
        if (left.size() < kTimestampLen || right.size() < kTimestampLen ||
            !parseTimestamp(left.substr(0U, kTimestampLen), startMs) ||
            !parseTimestamp(right.substr(0U, kTimestampLen), endMs)) {
            continue;
        }

        std::string caption{};
        while (pos < srtText.size()) {
            const std::size_t cNl{srtText.find('\n', pos)};
            const std::string_view cRaw{
                (cNl == std::string_view::npos) ? srtText.substr(pos)
                                                : srtText.substr(pos, cNl - pos)};
            pos = (cNl == std::string_view::npos) ? srtText.size() : (cNl + 1U);
            const std::string_view cLine{trimLine(cRaw)};
            if (cLine.empty()) {
                break;
            }
            if (!caption.empty()) {
                caption.push_back('\n');
            }
            caption.append(cLine);
        }

        const std::string clean{sanitizeCueText(caption)};
        if (!clean.empty()) {
            outCues.push_back(SubtitleCue{startMs, (endMs >= startMs) ? endMs : startMs, clean});
        }
    }
    return !outCues.empty();
}

bool SrtCodec::parseWhisperLines(std::string_view stdoutText,
                                 std::uint64_t offsetMs,
                                 std::vector<SubtitleCue>& outCues) {
    outCues.clear();
    if (stdoutText.empty() || stdoutText.find('\0') != std::string_view::npos) {
        return false;
    }

    std::size_t pos{0U};
    while (pos < stdoutText.size() && outCues.size() < kMaxCues) {
        const std::size_t nl{stdoutText.find('\n', pos)};
        const std::string_view rawLine{
            (nl == std::string_view::npos) ? stdoutText.substr(pos)
                                           : stdoutText.substr(pos, nl - pos)};
        pos = (nl == std::string_view::npos) ? stdoutText.size() : (nl + 1U);

        const std::string_view line{trimLine(rawLine)};
        if (line.size() < 30U || line.front() != '[') {
            continue;
        }
        const std::size_t closeBracket{line.find(']')};
        if (closeBracket == std::string_view::npos) {
            continue;
        }
        const std::string_view span{line.substr(1U, closeBracket - 1U)};
        const std::size_t arrow{span.find("-->")};
        if (arrow == std::string_view::npos) {
            continue;
        }
        const std::string_view left{trimLine(span.substr(0U, arrow))};
        const std::string_view right{trimLine(span.substr(arrow + 3U))};
        std::uint64_t startMs{0U};
        std::uint64_t endMs{0U};
        if (!parseTimestamp(left, startMs) || !parseTimestamp(right, endMs)) {
            continue;
        }
        const std::string clean{sanitizeCueText(line.substr(closeBracket + 1U))};
        if (!clean.empty()) {
            outCues.push_back(
                SubtitleCue{startMs + offsetMs,
                            ((endMs >= startMs) ? endMs : startMs) + offsetMs,
                            clean});
        }
    }
    return !outCues.empty();
}

bool SrtCodec::encodeWavMono(const std::vector<std::int16_t>& samples,
                             std::uint32_t sampleRateHz,
                             std::vector<std::uint8_t>& outWav) {
    outWav.clear();
    if (sampleRateHz == 0U) {
        return false;
    }
    const std::uint64_t dataBytes64{static_cast<std::uint64_t>(samples.size()) * 2ULL};
    if (dataBytes64 > (static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max()) - 44ULL)) {
        return false;
    }
    const std::uint32_t dataBytes{static_cast<std::uint32_t>(dataBytes64)};
    const std::uint32_t riffSize{36U + dataBytes};
    const std::uint32_t byteRate{sampleRateHz * 2U};

    outWav.reserve(44U + static_cast<std::size_t>(dataBytes));
    outWav.insert(outWav.end(), {'R', 'I', 'F', 'F'});
    writeLe32(outWav, riffSize);
    outWav.insert(outWav.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
    writeLe32(outWav, 16U);          // PCM fmt chunk size
    writeLe16(outWav, 1U);           // PCM format tag
    writeLe16(outWav, 1U);           // mono
    writeLe32(outWav, sampleRateHz); // sample rate
    writeLe32(outWav, byteRate);     // byte rate
    writeLe16(outWav, 2U);           // block align
    writeLe16(outWav, 16U);          // bits per sample
    outWav.insert(outWav.end(), {'d', 'a', 't', 'a'});
    writeLe32(outWav, dataBytes);

    for (const std::int16_t s : samples) {
        const std::uint16_t u{static_cast<std::uint16_t>(s)};
        writeLe16(outWav, u);
    }
    return true;
}

} // namespace tfm::media
