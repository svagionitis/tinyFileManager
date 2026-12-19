/// @file MediaInfoFormatter.cpp
/// @brief Implementation of locale-independent technical media info formatter.
#include "MediaInfoFormatter.h"

#include <cstddef>
#include <cstdint>

#include <cmath>
#include <string>
#include <string_view>
#include <vector>

#include "DisplayFormat.h"
#include "MediaBadgeFormatter.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"

namespace tfm::media {

namespace {

bool isTechEmpty(const TechInfo& t) noexcept {
    return t.durationMs == 0U && t.container.empty() && t.videoCodec.empty() &&
           t.audioCodec.empty() && t.width == 0U && t.height == 0U &&
           t.sampleRateHz == 0U && t.bitrateKbps == 0U && t.audioChannels == 0U &&
           t.videoBitDepth == 0U && t.hdrFormat == HdrFormat::Sdr &&
           t.frameRateFps <= 0.0 && t.overallBitrateKbps == 0U &&
           t.aspectRatio <= 0.0 && t.stereo3D == Stereo3DFormat::None &&
           t.discFormat == DiscFormat::None && t.audioStreams.empty() &&
           t.subtitleStreams.empty();
}

std::string padTwo(std::uint64_t val) {
    if (val < 10U) {
        return "0" + std::to_string(val);
    }
    return std::to_string(val);
}

std::string formatDurationMs(std::uint64_t ms) {
    const std::uint64_t totalSec{ms / 1000U};
    const std::uint64_t hrs{totalSec / 3600U};
    const std::uint64_t mins{(totalSec % 3600U) / 60U};
    const std::uint64_t secs{totalSec % 60U};
    if (hrs > 0U) {
        return std::to_string(hrs) + ":" + padTwo(mins) + ":" + padTwo(secs);
    }
    return padTwo(mins) + ":" + padTwo(secs);
}

std::string formatFixed(double value, std::uint32_t decimals) {
    if (!std::isfinite(value) || value < 0.0) {
        return "0";
    }
    double scale{1.0};
    for (std::uint32_t i{0U}; i < decimals; ++i) {
        scale *= 10.0;
    }
    const std::uint64_t scaled{static_cast<std::uint64_t>(std::llround(value * scale))};
    const std::uint64_t scaleInt{static_cast<std::uint64_t>(scale)};
    const std::uint64_t whole{scaled / scaleInt};
    const std::uint64_t frac{scaled % scaleInt};
    if (decimals == 0U) {
        return std::to_string(whole);
    }
    std::string fracStr{std::to_string(frac)};
    while (fracStr.size() < decimals) {
        fracStr.insert(fracStr.begin(), '0');
    }
    // Trim trailing zeros while preserving at least 1 decimal if non-integer.
    while (fracStr.size() > 1U && fracStr.back() == '0') {
        fracStr.pop_back();
    }
    if (fracStr == "0") {
        return std::to_string(whole);
    }
    return std::to_string(whole) + "." + fracStr;
}

std::string formatSampleRate(std::uint32_t hz) {
    if (hz == 0U) {
        return {};
    }
    const double khz{static_cast<double>(hz) / 1000.0};
    return formatFixed(khz, 1U) + " kHz";
}

std::string formatBitrate(std::uint32_t kbps) {
    if (kbps == 0U) {
        return {};
    }
    if (kbps >= 10000U) {
        const double mbps{static_cast<double>(kbps) / 1000.0};
        return formatFixed(mbps, 2U) + " Mbps";
    }
    return std::to_string(kbps) + " kbps";
}

std::string joinStrings(const std::vector<std::string>& items, std::string_view sep) {
    std::string out{};
    for (std::size_t i{0U}; i < items.size(); ++i) {
        if (i > 0U) {
            out.append(sep);
        }
        out.append(items[i]);
    }
    return out;
}

std::string joinLines(const std::vector<std::string>& lines) {
    std::string out{};
    for (std::size_t i{0U}; i < lines.size(); ++i) {
        if (i > 0U) {
            out.push_back('\n');
        }
        out.append(lines[i]);
    }
    return out;
}

const MediaFile* findPrimaryVideo(const std::vector<MediaFile>& files) noexcept {
    for (const MediaFile& mf : files) {
        if (mf.kind == tfm::file::MediaFileKind::Video) {
            return &mf;
        }
    }
    return files.empty() ? nullptr : &files.front();
}

} // namespace

std::vector<std::string> MediaInfoFormatter::formatTechInfo(const TechInfo& tech) {
    std::vector<std::string> lines{};
    if (isTechEmpty(tech)) {
        lines.emplace_back("Media Info: (Not probed)");
        return lines;
    }

    // Container / overall summary.
    std::string containerLine{};
    if (!tech.container.empty()) {
        containerLine.append(tech.container);
    }
    if (tech.durationMs > 0U) {
        if (!containerLine.empty()) {
            containerLine.append(" | ");
        }
        containerLine.append(formatDurationMs(tech.durationMs));
    }
    if (tech.overallBitrateKbps > 0U) {
        if (!containerLine.empty()) {
            containerLine.append(" | ");
        }
        containerLine.append(formatBitrate(tech.overallBitrateKbps));
    }
    if (!containerLine.empty()) {
        lines.push_back("Container: " + containerLine);
    }

    if (tech.discFormat != DiscFormat::None) {
        std::string discLine{MediaBadgeFormatter::discLabel(tech.discFormat)};
        if (!tech.discMainStream.empty()) {
            discLine.append(" (" + tech.discMainStream + ")");
        }
        lines.push_back("Disc: " + discLine);
    }

    // Video stream summary.
    if (tech.width > 0U || tech.height > 0U || !tech.videoCodec.empty()) {
        std::string vLine{};
        const std::string_view vLabel{MediaBadgeFormatter::videoCodecLabel(tech.videoCodec)};
        if (!vLabel.empty()) {
            vLine.append(vLabel);
        } else if (!tech.videoCodec.empty()) {
            vLine.append(tech.videoCodec);
        }
        if (tech.width > 0U && tech.height > 0U) {
            if (!vLine.empty()) {
                vLine.append(" | ");
            }
            vLine.append(std::to_string(tech.width) + "x" + std::to_string(tech.height));
            const std::string_view resLabel{MediaBadgeFormatter::resolutionLabel(tech.width, tech.height)};
            if (!resLabel.empty()) {
                vLine.append(" (" + std::string{resLabel} + ")");
            }
        }
        if (tech.aspectRatio > 0.0) {
            if (!vLine.empty()) {
                vLine.append(" | ");
            }
            vLine.append(formatFixed(tech.aspectRatio, 2U) + ":1");
        }
        if (tech.frameRateFps > 0.0) {
            if (!vLine.empty()) {
                vLine.append(" | ");
            }
            vLine.append(formatFixed(tech.frameRateFps, 3U) + " fps");
        }
        if (tech.videoBitDepth > 0U) {
            if (!vLine.empty()) {
                vLine.append(" | ");
            }
            vLine.append(std::to_string(static_cast<unsigned>(tech.videoBitDepth)) + "-bit");
        }
        const std::string_view hdr{MediaBadgeFormatter::hdrLabel(tech.hdrFormat)};
        if (!hdr.empty()) {
            vLine.append(" | ");
            vLine.append(hdr);
        }
        const std::string_view s3d{MediaBadgeFormatter::stereo3DLabel(tech.stereo3D)};
        if (!s3d.empty()) {
            vLine.append(" | ");
            vLine.append(s3d);
        }
        lines.push_back("Video: " + vLine);
    }

    // Embedded audio tracks (or flat primary audio fields for single-stream songs).
    if (!tech.audioStreams.empty()) {
        for (std::size_t i{0U}; i < tech.audioStreams.size(); ++i) {
            const AudioStreamInfo& a{tech.audioStreams[i]};
            std::string aLine{};
            const std::string_view aLabel{MediaBadgeFormatter::audioCodecLabel(a.codec, a.hasAtmos)};
            if (!aLabel.empty()) {
                aLine.append(aLabel);
            } else if (!a.codec.empty()) {
                aLine.append(a.codec);
            }
            const std::string_view ch{MediaBadgeFormatter::channelLayoutLabel(a.channels)};
            if (!ch.empty()) {
                if (!aLine.empty()) {
                    aLine.append(" ");
                }
                aLine.append(ch);
            }
            if (a.sampleRateHz > 0U) {
                if (!aLine.empty()) {
                    aLine.append(" | ");
                }
                aLine.append(formatSampleRate(a.sampleRateHz));
            }
            if (a.bitrateKbps > 0U) {
                if (!aLine.empty()) {
                    aLine.append(" | ");
                }
                aLine.append(formatBitrate(a.bitrateKbps));
            }
            if (!a.language.empty()) {
                const std::string_view lang{MediaBadgeFormatter::shortLangLabel(a.language)};
                if (!aLine.empty()) {
                    aLine.append(" | ");
                }
                aLine.append(lang.empty() ? std::string_view{a.language} : lang);
            }
            if (!a.title.empty()) {
                aLine.append(" \"" + a.title + "\"");
            }
            if (a.isDefault) {
                aLine.append(" [Default]");
            }
            if (a.isForced) {
                aLine.append(" [Forced]");
            }
            lines.push_back("Audio #" + std::to_string(i + 1U) + ": " + aLine);
        }
    } else if (!tech.audioCodec.empty() || tech.audioChannels > 0U ||
               tech.sampleRateHz > 0U || tech.bitrateKbps > 0U) {
        std::string aLine{};
        const std::string_view aLabel{MediaBadgeFormatter::audioCodecLabel(tech.audioCodec, false)};
        if (!aLabel.empty()) {
            aLine.append(aLabel);
        } else if (!tech.audioCodec.empty()) {
            aLine.append(tech.audioCodec);
        }
        const std::string_view ch{MediaBadgeFormatter::channelLayoutLabel(tech.audioChannels)};
        if (!ch.empty()) {
            if (!aLine.empty()) {
                aLine.append(" ");
            }
            aLine.append(ch);
        }
        if (tech.sampleRateHz > 0U) {
            if (!aLine.empty()) {
                aLine.append(" | ");
            }
            aLine.append(formatSampleRate(tech.sampleRateHz));
        }
        if (tech.bitrateKbps > 0U) {
            if (!aLine.empty()) {
                aLine.append(" | ");
            }
            aLine.append(formatBitrate(tech.bitrateKbps));
        }
        lines.push_back("Audio: " + aLine);
    }

    // Embedded subtitle tracks.
    for (std::size_t i{0U}; i < tech.subtitleStreams.size(); ++i) {
        const SubtitleStreamInfo& s{tech.subtitleStreams[i]};
        std::string sLine{};
        if (!s.language.empty()) {
            const std::string_view lang{MediaBadgeFormatter::shortLangLabel(s.language)};
            sLine.append(lang.empty() ? std::string_view{s.language} : lang);
        }
        if (!s.codec.empty()) {
            if (!sLine.empty()) {
                sLine.append(" | ");
            }
            sLine.append(s.codec);
        }
        if (!s.title.empty()) {
            sLine.append(" \"" + s.title + "\"");
        }
        if (s.isDefault) {
            sLine.append(" [Default]");
        }
        if (s.isForced) {
            sLine.append(" [Forced]");
        }
        if (s.isHearingImpaired) {
            sLine.append(" [SDH]");
        }
        lines.push_back("Subtitle #" + std::to_string(i + 1U) + ": " + sLine);
    }

    return lines;
}

std::string MediaInfoFormatter::formatMovieDetails(const Movie& movie) {
    std::vector<std::string> lines{};
    std::string heading{movie.title};
    if (movie.year.has_value()) {
        heading.append(" (" + std::to_string(movie.year->value()) + ")");
    }
    lines.push_back("Movie: " + heading);
    if (movie.runtime.has_value()) {
        lines.push_back("Runtime: " + std::to_string(movie.runtime->value()) + " min");
    }
    lines.push_back(std::string{"Watched: "} + (movie.watched ? "Yes" : "No"));
    if (!movie.genres.empty()) {
        lines.push_back("Genres: " + joinStrings(movie.genres, ", "));
    }
    if (!movie.tags.empty()) {
        lines.push_back("Tags: " + joinStrings(movie.tags, ", "));
    }
    if (!movie.certification.empty()) {
        lines.push_back("Certification: " + movie.certification);
    }
    if (!movie.studios.empty()) {
        lines.push_back("Studios: " + joinStrings(movie.studios, ", "));
    }
    if (!movie.premiered.empty()) {
        lines.push_back("Premiered: " + movie.premiered);
    }
    if (movie.edition != MediaEdition::None) {
        const std::string ed{(movie.edition == MediaEdition::Custom && !movie.customEdition.empty())
                                 ? movie.customEdition
                                 : std::string{mediaEditionSlug(movie.edition)}};
        lines.push_back("Edition: " + ed);
    }
    if (movie.mediaSource != MediaSource::Unknown) {
        lines.push_back("Source: " + std::string{mediaSourceSlug(movie.mediaSource)});
    }
    if ((movie.top250 > 0U) && (movie.top250 <= 250U)) {
        lines.push_back("Top 250: #" + std::to_string(movie.top250));
    }
    if (movie.is3D) {
        lines.push_back("3D: Yes");
    }
    if (movie.isOffline) {
        lines.push_back("Offline Disc Stub: Yes");
    }
    if (movie.lockData) {
        lines.push_back("Locked: Yes");
    }
    if (!movie.note.empty()) {
        lines.push_back("Note: " + movie.note);
    }
    if (!movie.plot.empty()) {
        lines.push_back("Plot: " + movie.plot);
    }

    lines.emplace_back("");
    lines.emplace_back("--- Media Probe Info ---");
    const MediaFile* primary{findPrimaryVideo(movie.files)};
    if (primary == nullptr) {
        lines.emplace_back("File: (None)");
        lines.emplace_back("Media Info: (Not probed)");
        return joinLines(lines);
    }

    if (!primary->relativePath.empty()) {
        lines.push_back("File: " + primary->relativePath);
    }
    if (primary->size.value() > 0U) {
        lines.push_back("Size: " + tfm::file::formatFileSize(primary->size.value()));
    }
    const std::vector<std::string> techLines{formatTechInfo(primary->tech)};
    for (const std::string& tl : techLines) {
        lines.push_back(tl);
    }
    return joinLines(lines);
}

std::string MediaInfoFormatter::formatSongDetails(const Song& song) {
    std::vector<std::string> lines{};
    lines.push_back("Song: " + song.title);
    if (!song.artistName.empty()) {
        lines.push_back("Artist: " + song.artistName);
    }
    if (!song.albumTitle.empty()) {
        std::string albumLine{song.albumTitle};
        if (song.year.has_value()) {
            albumLine.append(" (" + std::to_string(song.year->value()) + ")");
        }
        lines.push_back("Album: " + albumLine);
    }
    if (song.trackNumber.has_value()) {
        std::string trk{std::to_string(song.trackNumber->value())};
        if (song.discNumber.has_value()) {
            trk.append(" (Disc " + std::to_string(song.discNumber->value()) + ")");
        }
        lines.push_back("Track: " + trk);
    }
    if (song.durationSec > 0U) {
        lines.push_back("Duration: " + formatDurationMs(static_cast<std::uint64_t>(song.durationSec) * 1000U));
    }
    if (!song.genres.empty()) {
        lines.push_back("Genres: " + joinStrings(song.genres, ", "));
    }
    if (!song.tags.empty()) {
        lines.push_back("Tags: " + joinStrings(song.tags, ", "));
    }

    lines.emplace_back("");
    lines.emplace_back("--- Media Probe Info ---");
    if (!song.file.relativePath.empty()) {
        lines.push_back("File: " + song.file.relativePath);
    }
    if (song.file.size.value() > 0U) {
        lines.push_back("Size: " + tfm::file::formatFileSize(song.file.size.value()));
    }
    const std::vector<std::string> techLines{formatTechInfo(song.file.tech)};
    for (const std::string& tl : techLines) {
        lines.push_back(tl);
    }
    return joinLines(lines);
}

std::string MediaInfoFormatter::formatShowDetails(const TvShow& show) {
    std::vector<std::string> lines{};
    std::string heading{show.title};
    if (show.year.has_value()) {
        heading.append(" (" + std::to_string(show.year->value()) + ")");
    }
    lines.push_back("TV Show: " + heading);
    std::size_t episodeCount{0U};
    const MediaFile* firstVideo{nullptr};
    for (const Season& s : show.seasons) {
        episodeCount += s.episodes.size();
        if (firstVideo == nullptr) {
            for (const Episode& ep : s.episodes) {
                firstVideo = findPrimaryVideo(ep.files);
                if (firstVideo != nullptr) {
                    break;
                }
            }
        }
    }
    lines.push_back("Seasons: " + std::to_string(show.seasons.size()) +
                    " | Episodes: " + std::to_string(episodeCount));
    if (!show.genres.empty()) {
        lines.push_back("Genres: " + joinStrings(show.genres, ", "));
    }
    if (!show.plot.empty()) {
        lines.push_back("Plot: " + show.plot);
    }
    if (firstVideo != nullptr) {
        lines.emplace_back("");
        lines.emplace_back("--- Sample Episode Probe Info ---");
        const std::vector<std::string> techLines{formatTechInfo(firstVideo->tech)};
        for (const std::string& tl : techLines) {
            lines.push_back(tl);
        }
    }
    return joinLines(lines);
}

} // namespace tfm::media
