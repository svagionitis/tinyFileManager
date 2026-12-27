/// @file BuiltinMediaProbeContainers.cpp
/// @brief FLAC, MP3, AVI, FLV, ASF/WMV, MPEG-TS, and ISO/UDF parsers.
#include "BuiltinMediaProbe.h"
#include "BuiltinMediaProbeHelpers.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "FileTypes.h"
#include "IFileSystem.h"
#include "IMediaProbe.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"

namespace tfm::media {

ProbeError parseFlacHeader(const std::uint8_t* data, std::size_t len, TechInfo& outInfo) {
    // 4-byte "fLaC" + 4-byte block header + 34-byte STREAMINFO minimum.
    if (len < 42U) {
        return ProbeError::MalformedContainer;
    }

    const std::uint8_t blockType{static_cast<std::uint8_t>(data[4] & 0x7FU)};
    const std::uint32_t blockLen{
        (static_cast<std::uint32_t>(data[5]) << 16U) |
        (static_cast<std::uint32_t>(data[6]) << 8U) |
        static_cast<std::uint32_t>(data[7])};
    if (blockType != 0U || blockLen < 34U || (len - 8U) < blockLen) {
        return ProbeError::MalformedContainer;
    }

    const std::uint8_t* const si{data + 8U};
    const std::uint32_t sampleRate{
        (static_cast<std::uint32_t>(si[10]) << 12U) |
        (static_cast<std::uint32_t>(si[11]) << 4U) |
        (static_cast<std::uint32_t>(si[12]) >> 4U)};
    const std::uint8_t channels{static_cast<std::uint8_t>(((si[12] >> 1U) & 0x07U) + 1U)};
    const std::uint64_t totalSamples{
        (static_cast<std::uint64_t>(si[13] & 0x0FU) << 32U) |
        static_cast<std::uint64_t>(readBe32(si + 14U))};

    if (sampleRate == 0U) {
        return ProbeError::MalformedContainer;
    }

    outInfo.container = "flac";
    outInfo.audioCodec = "flac";
    outInfo.sampleRateHz = sampleRate;
    outInfo.audioChannels = channels;
    outInfo.durationMs = (totalSamples * 1000ULL) / static_cast<std::uint64_t>(sampleRate);

    AudioStreamInfo a{};
    a.codec = "flac";
    a.sampleRateHz = sampleRate;
    a.channels = channels;
    a.isDefault = true;
    outInfo.audioStreams.push_back(std::move(a));
    return ProbeError::Ok;
}

ProbeError parseMp3Header(const std::uint8_t* data, std::size_t len, TechInfo& outInfo) {
    std::size_t frameOff{0U};
    if (len >= 3U && data[0] == 'I' && data[1] == 'D' && data[2] == '3') {
        if (len < 10U) {
            return ProbeError::MalformedContainer;
        }
        // Validate synchsafe 7-bit size bytes (MSB must be 0).
        if ((data[6] & 0x80U) != 0U || (data[7] & 0x80U) != 0U ||
            (data[8] & 0x80U) != 0U || (data[9] & 0x80U) != 0U) {
            return ProbeError::MalformedContainer;
        }
        const std::uint32_t tagSize{
            (static_cast<std::uint32_t>(data[6]) << 21U) |
            (static_cast<std::uint32_t>(data[7]) << 14U) |
            (static_cast<std::uint32_t>(data[8]) << 7U) |
            static_cast<std::uint32_t>(data[9])};
        if (tagSize > (len - 10U)) {
            return ProbeError::MalformedContainer;
        }
        frameOff = 10U + static_cast<std::size_t>(tagSize);
    }

    outInfo.container = "mp3";
    outInfo.audioCodec = "mp3";

    if ((len - frameOff) < 4U) {
        return ProbeError::Ok;
    }

    const std::uint8_t* const hdr{data + frameOff};
    if (hdr[0] != 0xFFU || (hdr[1] & 0xE0U) != 0xE0U) {
        return ProbeError::Ok;
    }

    const std::uint8_t versionBits{static_cast<std::uint8_t>((hdr[1] >> 3U) & 0x03U)};
    const std::uint8_t layerBits{static_cast<std::uint8_t>((hdr[1] >> 1U) & 0x03U)};
    const std::size_t brIdx{static_cast<std::size_t>((hdr[2] >> 4U) & 0x0FU)};
    const std::size_t srIdx{static_cast<std::size_t>((hdr[2] >> 2U) & 0x03U)};

    // Reject reserved/invalid MPEG frame header fields when no ID3 tag was present.
    if ((frameOff == 0U) &&
        ((versionBits == 1U) || (layerBits == 0U) || (brIdx == 15U) || (srIdx == 3U))) {
        outInfo = TechInfo{};
        return ProbeError::MalformedContainer;
    }

    if (versionBits == 3U && layerBits == 1U) {
        static constexpr std::array<std::uint32_t, 16U> kBitrates{
            0U, 32U, 40U, 48U, 56U, 64U, 80U, 96U,
            112U, 128U, 160U, 192U, 224U, 256U, 320U, 0U
        };
        static constexpr std::array<std::uint32_t, 4U> kSampleRates{
            44100U, 48000U, 32000U, 0U
        };
        const std::uint8_t chanMode{static_cast<std::uint8_t>((hdr[3] >> 6U) & 0x03U)};
        outInfo.bitrateKbps = kBitrates[brIdx];
        outInfo.sampleRateHz = kSampleRates[srIdx];
        outInfo.audioChannels = (chanMode == 3U) ? 1U : 2U;

        AudioStreamInfo a{};
        a.codec = "mp3";
        a.bitrateKbps = outInfo.bitrateKbps;
        a.sampleRateHz = outInfo.sampleRateHz;
        a.channels = outInfo.audioChannels;
        a.isDefault = true;
        outInfo.audioStreams.push_back(std::move(a));
    }
    return ProbeError::Ok;
}

ProbeError parseAviHeader(const std::uint8_t* data, std::size_t len, TechInfo& outInfo) {
    if (len < 12U || !fourCcEq(data, "RIFF") || !fourCcEq(data + 8U, "AVI ")) {
        return ProbeError::MalformedContainer;
    }
    outInfo.container = "avi";

    std::size_t pos{12U};
    std::string lastStreamType{};
    while (pos + 8U <= len) {
        const std::uint8_t* const hdr{data + pos};
        const std::uint32_t chunkSize{readLe32(hdr + 4U)};
        if (fourCcEq(hdr, "LIST")) {
            if (pos + 12U > len) {
                break;
            }
            pos += 12U;
            continue;
        }
        const std::size_t payloadStart{pos + 8U};
        if (chunkSize > (len - payloadStart)) {
            break;
        }
        if (fourCcEq(hdr, "avih") && chunkSize >= 40U) {
            const std::uint8_t* const avih{data + payloadStart};
            const std::uint32_t usPerFrame{readLe32(avih)};
            const std::uint32_t maxBps{readLe32(avih + 4U)};
            const std::uint32_t totalFrames{readLe32(avih + 16U)};
            outInfo.width = readLe32(avih + 32U);
            outInfo.height = readLe32(avih + 36U);
            if (usPerFrame > 0U) {
                outInfo.frameRateFps = 1000000.0 / static_cast<double>(usPerFrame);
                if (totalFrames > 0U) {
                    outInfo.durationMs =
                        (static_cast<std::uint64_t>(totalFrames) * static_cast<std::uint64_t>(usPerFrame)) / 1000ULL;
                }
            }
            if (maxBps > 0U) {
                outInfo.overallBitrateKbps = static_cast<std::uint32_t>(
                    (static_cast<std::uint64_t>(maxBps) * 8ULL) / 1000ULL);
            }
        } else if (fourCcEq(hdr, "strh") && chunkSize >= 8U) {
            const std::uint8_t* const strh{data + payloadStart};
            lastStreamType = sanitizeFourCc(strh);
            const std::string handler{sanitizeFourCc(strh + 4U)};
            if (lastStreamType == "vids" && outInfo.videoCodec.empty() && !handler.empty()) {
                outInfo.videoCodec = handler;
            }
        } else if (fourCcEq(hdr, "strf")) {
            const std::uint8_t* const strf{data + payloadStart};
            if (lastStreamType == "vids" && chunkSize >= 20U) {
                const std::string comp{sanitizeFourCc(strf + 16U)};
                if (!comp.empty()) {
                    outInfo.videoCodec = comp;
                }
            } else if (lastStreamType == "auds" && chunkSize >= 14U &&
                       outInfo.audioStreams.size() < BuiltinMediaProbe::kMaxStreamsPerKind) {
                std::uint16_t fmtTag{readLe16(strf)};
                if (fmtTag == 0xFFFEU && chunkSize >= 26U) {
                    // WAVE_FORMAT_EXTENSIBLE stores the real format tag at SubFormat[0..1].
                    fmtTag = readLe16(strf + 24U);
                }
                const std::uint16_t channels{readLe16(strf + 2U)};
                const std::uint32_t sampleRate{readLe32(strf + 4U)};
                const std::uint32_t avgBps{readLe32(strf + 8U)};
                AudioStreamInfo a{};
                if (fmtTag == 0x0055U) {
                    a.codec = "mp3";
                } else if (fmtTag == 0x2000U) {
                    a.codec = "ac3";
                } else if (fmtTag == 0x0001U) {
                    a.codec = "pcm";
                } else if (fmtTag == 0x00FFU) {
                    a.codec = "aac";
                } else {
                    a.codec = "audio";
                }
                a.channels = (channels <= 16U) ? static_cast<std::uint8_t>(channels) : 0U;
                a.sampleRateHz = sampleRate;
                a.bitrateKbps = static_cast<std::uint32_t>(
                    (static_cast<std::uint64_t>(avgBps) * 8ULL) / 1000ULL);
                a.isDefault = outInfo.audioStreams.empty();
                syncPrimaryAudio(outInfo, a);
                outInfo.audioStreams.push_back(std::move(a));
            }
        }

        const std::size_t padded{static_cast<std::size_t>(chunkSize) + (chunkSize & 1U)};
        if (padded > (len - payloadStart)) {
            break;
        }
        pos = payloadStart + padded;
    }
    return ProbeError::Ok;
}

ProbeError parseFlvHeader(const std::uint8_t* data, std::size_t len, TechInfo& outInfo) {
    if (len < 13U || data[0] != 'F' || data[1] != 'L' || data[2] != 'V' || data[3] != 0x01U) {
        return ProbeError::MalformedContainer;
    }
    const std::uint32_t dataOffset{readBe32(data + 5U)};
    if (dataOffset < 9U || static_cast<std::size_t>(dataOffset) > len) {
        return ProbeError::MalformedContainer;
    }
    outInfo.container = "flv";

    std::size_t pos{static_cast<std::size_t>(dataOffset) + 4U};
    if (pos + 11U <= len && data[pos] == 18U) {
        const std::uint32_t tagSize{
            (static_cast<std::uint32_t>(data[pos + 1U]) << 16U) |
            (static_cast<std::uint32_t>(data[pos + 2U]) << 8U) |
            static_cast<std::uint32_t>(data[pos + 3U])};
        const std::size_t bodyStart{pos + 11U};
        const std::size_t bodyEnd{
            (tagSize <= (len - bodyStart)) ? (bodyStart + static_cast<std::size_t>(tagSize)) : len};
        std::size_t p{bodyStart};
        if (p + 3U <= bodyEnd && data[p] == 0x02U) {
            const std::uint16_t nameLen{
                static_cast<std::uint16_t>((static_cast<std::uint16_t>(data[p + 1U]) << 8U) | data[p + 2U])};
            p += 3U;
            if (nameLen <= (bodyEnd - p)) {
                p += nameLen;
            }
        }
        if (p < bodyEnd && (data[p] == 0x08U || data[p] == 0x03U)) {
            const bool isEcma{data[p] == 0x08U};
            ++p;
            if (isEcma && (p + 4U <= bodyEnd)) {
                p += 4U;
            }
            double videoKbps{0.0};
            double audioKbps{0.0};
            while (p + 3U <= bodyEnd) {
                const std::uint16_t kLen{
                    static_cast<std::uint16_t>((static_cast<std::uint16_t>(data[p]) << 8U) | data[p + 1U])};
                p += 2U;
                if (kLen == 0U && p < bodyEnd && data[p] == 0x09U) {
                    break;
                }
                if (kLen > (bodyEnd - p)) {
                    break;
                }
                const std::string_view key{reinterpret_cast<const char*>(data + p), kLen};
                p += kLen;
                if (p >= bodyEnd) {
                    break;
                }
                const std::uint8_t vType{data[p++]};
                if (vType == 0x00U && (p + 8U <= bodyEnd)) {
                    double num{0.0};
                    if (readEbmlFloat(data + p, 8U, num)) {
                        if (key == "duration") {
                            outInfo.durationMs = static_cast<std::uint64_t>(num * 1000.0);
                        } else if (key == "width") {
                            outInfo.width = static_cast<std::uint32_t>(num);
                        } else if (key == "height") {
                            outInfo.height = static_cast<std::uint32_t>(num);
                        } else if (key == "framerate") {
                            outInfo.frameRateFps = num;
                        } else if (key == "videodatarate") {
                            videoKbps = num;
                        } else if (key == "audiodatarate") {
                            audioKbps = num;
                            outInfo.bitrateKbps = static_cast<std::uint32_t>(num);
                        } else if (key == "audiosamplerate") {
                            outInfo.sampleRateHz = static_cast<std::uint32_t>(num);
                        } else if (key == "videocodecid") {
                            if (static_cast<int>(num) == 7) {
                                outInfo.videoCodec = "avc1";
                            } else if (static_cast<int>(num) == 12) {
                                outInfo.videoCodec = "hvc1";
                            }
                        } else if (key == "audiocodecid") {
                            if (static_cast<int>(num) == 10) {
                                outInfo.audioCodec = "aac";
                            } else if (static_cast<int>(num) == 2) {
                                outInfo.audioCodec = "mp3";
                            }
                        }
                    }
                    p += 8U;
                } else if (vType == 0x01U && (p + 1U <= bodyEnd)) {
                    const bool bVal{data[p++] != 0U};
                    if (key == "stereo") {
                        outInfo.audioChannels = bVal ? 2U : 1U;
                    }
                } else if (vType == 0x02U && (p + 2U <= bodyEnd)) {
                    const std::uint16_t sLen{
                        static_cast<std::uint16_t>((static_cast<std::uint16_t>(data[p]) << 8U) | data[p + 1U])};
                    p += 2U;
                    if (sLen > (bodyEnd - p)) {
                        break;
                    }
                    p += sLen;
                } else {
                    break;
                }
            }
            const double sumKbps{videoKbps + audioKbps};
            if (sumKbps > 0.0) {
                outInfo.overallBitrateKbps = static_cast<std::uint32_t>(sumKbps);
            }
        }
    }
    return ProbeError::Ok;
}

bool guidEq(const std::uint8_t* p, const std::array<std::uint8_t, 16U>& g) noexcept {
    return std::memcmp(p, g.data(), 16U) == 0;
}

ProbeError parseAsfHeader(const std::uint8_t* data, std::size_t len, TechInfo& outInfo) {
    static constexpr std::array<std::uint8_t, 16U> kFilePropsGuid{
        0xA1U, 0xDCU, 0xABU, 0x8CU, 0x47U, 0xA9U, 0xCFU, 0x11U,
        0x8EU, 0xE4U, 0x00U, 0xC0U, 0x0CU, 0x20U, 0x53U, 0x65U};
    static constexpr std::array<std::uint8_t, 16U> kStreamPropsGuid{
        0x91U, 0x07U, 0xDCU, 0xB7U, 0xB7U, 0xA9U, 0xCFU, 0x11U,
        0x8EU, 0xE6U, 0x00U, 0xC0U, 0x0CU, 0x20U, 0x53U, 0x65U};
    static constexpr std::array<std::uint8_t, 16U> kVideoMediaGuid{
        0xC0U, 0xEFU, 0x19U, 0xBCU, 0x4DU, 0x5BU, 0xCFU, 0x11U,
        0xA8U, 0xFDU, 0x00U, 0x80U, 0x5FU, 0x5CU, 0x44U, 0x2BU};
    static constexpr std::array<std::uint8_t, 16U> kAudioMediaGuid{
        0x40U, 0x9EU, 0x69U, 0xF8U, 0x4DU, 0x5BU, 0xCFU, 0x11U,
        0xA8U, 0xFDU, 0x00U, 0x80U, 0x5FU, 0x5CU, 0x44U, 0x2BU};

    if (len < 30U) {
        return ProbeError::MalformedContainer;
    }
    outInfo.container = "wmv";
    const std::uint64_t hdrSize{readLe64(data + 16U)};
    const std::size_t hdrEnd{(hdrSize <= len) ? static_cast<std::size_t>(hdrSize) : len};
    std::size_t pos{30U};
    while (pos + 24U <= hdrEnd) {
        const std::uint8_t* const obj{data + pos};
        const std::uint64_t objSize{readLe64(obj + 16U)};
        if (objSize < 24U || objSize > static_cast<std::uint64_t>(hdrEnd - pos)) {
            break;
        }
        if (guidEq(obj, kFilePropsGuid) && objSize >= 104U) {
            const std::uint64_t playDur100ns{readLe64(obj + 64U)};
            const std::uint64_t prerollMs{readLe64(obj + 80U)};
            const std::uint32_t maxBitrate{readLe32(obj + 100U)};
            const std::uint64_t totalMs{playDur100ns / 10000ULL};
            outInfo.durationMs = (totalMs > prerollMs) ? (totalMs - prerollMs) : totalMs;
            outInfo.overallBitrateKbps = maxBitrate / 1000U;
        } else if (guidEq(obj, kStreamPropsGuid) && objSize >= 78U) {
            const std::uint8_t* const typeData{obj + 78U};
            const std::size_t typeLen{static_cast<std::size_t>(objSize - 78U)};
            if (guidEq(obj + 24U, kVideoMediaGuid) && typeLen >= 31U) {
                outInfo.width = readLe32(typeData);
                outInfo.height = readLe32(typeData + 4U);
                const std::string comp{sanitizeFourCc(typeData + 27U)};
                outInfo.videoCodec = comp.empty() ? std::string{"wmv"} : comp;
            } else if (guidEq(obj + 24U, kAudioMediaGuid) && typeLen >= 14U &&
                       outInfo.audioStreams.size() < BuiltinMediaProbe::kMaxStreamsPerKind) {
                AudioStreamInfo a{};
                a.codec = "wma";
                const std::uint16_t ch{readLe16(typeData + 2U)};
                a.channels = (ch <= 16U) ? static_cast<std::uint8_t>(ch) : 0U;
                a.sampleRateHz = readLe32(typeData + 4U);
                a.bitrateKbps = static_cast<std::uint32_t>(
                    (static_cast<std::uint64_t>(readLe32(typeData + 8U)) * 8ULL) / 1000ULL);
                a.isDefault = outInfo.audioStreams.empty();
                syncPrimaryAudio(outInfo, a);
                outInfo.audioStreams.push_back(std::move(a));
            }
        }
        pos += static_cast<std::size_t>(objSize);
    }
    return ProbeError::Ok;
}

bool hasTsSync(const std::uint8_t* data, std::size_t len, std::size_t offset, std::size_t stride) noexcept {
    if (len < offset + (stride * 2U) + 1U) {
        return false;
    }
    return (data[offset] == 0x47U) && (data[offset + stride] == 0x47U) &&
           (data[offset + (stride * 2U)] == 0x47U);
}

ProbeError parseMpegTsHeader(const std::uint8_t* data, std::size_t len,
                             std::size_t syncOffset, std::size_t stride, TechInfo& outInfo) {
    outInfo.container = (stride == 192U) ? "m2ts" : "ts";
    std::uint16_t pmtPid{0xFFFFU};

    for (int pass{0}; pass < 2; ++pass) {
        for (std::size_t off{syncOffset}; off + 188U <= len; off += stride) {
            const std::uint8_t* const pkt{data + off};
            if (pkt[0] != 0x47U) {
                continue;
            }
            const bool pusi{(pkt[1] & 0x40U) != 0U};
            const std::uint16_t pid{
                static_cast<std::uint16_t>(((static_cast<std::uint16_t>(pkt[1] & 0x1FU)) << 8U) | pkt[2])};
            const std::uint8_t afc{static_cast<std::uint8_t>((pkt[3] >> 4U) & 0x03U)};
            if ((afc & 0x01U) == 0U || !pusi) {
                continue;
            }
            std::size_t p{4U};
            if ((afc & 0x02U) != 0U) {
                const std::uint8_t afLen{pkt[4U]};
                p = 5U + static_cast<std::size_t>(afLen);
            }
            if (p >= 188U) {
                continue;
            }
            const std::uint8_t ptrField{pkt[p++]};
            p += static_cast<std::size_t>(ptrField);
            if (p + 8U >= 188U) {
                continue;
            }
            const std::uint8_t tableId{pkt[p]};
            const std::uint16_t secLen{
                static_cast<std::uint16_t>(((static_cast<std::uint16_t>(pkt[p + 1U] & 0x0FU)) << 8U) | pkt[p + 2U])};
            const std::size_t secEnd{std::min<std::size_t>(188U, p + 3U + static_cast<std::size_t>(secLen))};

            if (pass == 0 && pid == 0U && tableId == 0x00U && (p + 12U <= secEnd)) {
                for (std::size_t e{p + 8U}; e + 8U <= secEnd; e += 4U) {
                    const std::uint16_t progNum{
                        static_cast<std::uint16_t>((static_cast<std::uint16_t>(pkt[e]) << 8U) | pkt[e + 1U])};
                    if (progNum != 0U) {
                        pmtPid = static_cast<std::uint16_t>(
                            ((static_cast<std::uint16_t>(pkt[e + 2U] & 0x1FU)) << 8U) | pkt[e + 3U]);
                        break;
                    }
                }
                if (pmtPid != 0xFFFFU) {
                    break;
                }
            } else if (pass == 1 && pid == pmtPid && tableId == 0x02U && (p + 12U <= secEnd)) {
                const std::uint16_t progInfoLen{
                    static_cast<std::uint16_t>(((static_cast<std::uint16_t>(pkt[p + 10U] & 0x0FU)) << 8U) | pkt[p + 11U])};
                std::size_t es{p + 12U + static_cast<std::size_t>(progInfoLen)};
                while (es + 9U <= secEnd) {
                    const std::uint8_t stype{pkt[es]};
                    const std::uint16_t esInfoLen{
                        static_cast<std::uint16_t>(((static_cast<std::uint16_t>(pkt[es + 3U] & 0x0FU)) << 8U) | pkt[es + 4U])};
                    if (stype == 0x1BU && outInfo.videoCodec.empty()) {
                        outInfo.videoCodec = "avc1";
                    } else if (stype == 0x24U && outInfo.videoCodec.empty()) {
                        outInfo.videoCodec = "hvc1";
                    } else if (stype == 0x02U && outInfo.videoCodec.empty()) {
                        outInfo.videoCodec = "mpeg2";
                    } else if (stype == 0x20U) {
                        outInfo.stereo3D = Stereo3DFormat::Mvc;
                        if (outInfo.videoCodec.empty()) {
                            outInfo.videoCodec = "avc1";
                        }
                    } else if ((stype == 0x81U || stype == 0x82U || stype == 0x83U ||
                                stype == 0x84U || stype == 0x0FU) &&
                               outInfo.audioStreams.size() < BuiltinMediaProbe::kMaxStreamsPerKind) {
                        AudioStreamInfo a{};
                        if (stype == 0x81U) {
                            a.codec = "ac-3";
                        } else if (stype == 0x82U) {
                            a.codec = "dts";
                        } else if (stype == 0x83U) {
                            a.codec = "truehd";
                        } else if (stype == 0x84U) {
                            a.codec = "ec-3";
                        } else {
                            a.codec = "aac";
                        }
                        a.isDefault = outInfo.audioStreams.empty();
                        syncPrimaryAudio(outInfo, a);
                        outInfo.audioStreams.push_back(std::move(a));
                    }
                    es += 5U + static_cast<std::size_t>(esInfoLen);
                }
                break;
            }
        }
        if (pmtPid == 0xFFFFU) {
            break;
        }
    }
    return ProbeError::Ok;
}

bool isIso9660OrUdf(const std::uint8_t* data, std::size_t len) noexcept {
    constexpr std::size_t kIsoMagicOff{0x8001U};
    if (len < kIsoMagicOff + 5U) {
        return false;
    }
    const std::string_view sig{reinterpret_cast<const char*>(data + kIsoMagicOff), 5U};
    return (sig == "CD001") || (sig == "BEA01") || (sig == "NSR02") || (sig == "NSR03");
}

} // namespace tfm::media
