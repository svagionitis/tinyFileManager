/// @file CliParser.cpp
/// @brief Implementation of strict zero-regex CliParser.
#include "CliParser.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include "ArtworkDownloader.h"
#include "AsciiUtils.h"
#include "AspectRatioDetector.h"
#include "MediaFilter.h"
#include "ExactDuplicateFinder.h"
#include "IMediaDecoder.h"
#include "ISubtitleGenerator.h"
#include "MediaDuplicateFinder.h"
#include "NfoCodec.h"
#include "StillFrameGrabber.h"
#include "SubtitleDownloader.h"
#include "SyncTypes.h"
#include "TreemapLayout.h"

namespace tfm::cli {

namespace {

[[nodiscard]] CliParseResult usageErr(std::string msg) {
    CliParseResult res{};
    res.code = CliExitCode::UsageError;
    res.errorMessage = std::move(msg);
    return res;
}

[[nodiscard]] bool parseU16(std::string_view text, std::uint16_t& out) noexcept {
    if (text.empty()) {
        return false;
    }
    std::uint32_t acc{0U};
    for (const char ch : text) {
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
}

[[nodiscard]] bool parseSizeT(std::string_view text, std::size_t& out) noexcept {
    if (text.empty()) {
        return false;
    }
    std::size_t acc{0U};
    constexpr std::size_t kMax{std::numeric_limits<std::size_t>::max()};
    for (const char ch : text) {
        if (!tfm::file::isAsciiDigit(ch)) {
            return false;
        }
        const std::size_t digit{static_cast<std::size_t>(ch - '0')};
        if (acc > ((kMax - digit) / 10U)) {
            return false;
        }
        acc = (acc * 10U) + digit;
    }
    out = acc;
    return true;
}

[[nodiscard]] bool parseLibraryKind(std::string_view v, LibraryKind& out) noexcept {
    if (tfm::file::equalsIgnoreCase(v, "files")) {
        out = LibraryKind::Files;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "movies")) {
        out = LibraryKind::Movies;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "tvshows") || tfm::file::equalsIgnoreCase(v, "tv")) {
        out = LibraryKind::TvShows;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "music")) {
        out = LibraryKind::Music;
        return true;
    }
    return false;
}

[[nodiscard]] bool parseNfoKind(std::string_view v, NfoTargetKind& out) noexcept {
    if (tfm::file::equalsIgnoreCase(v, "movie")) {
        out = NfoTargetKind::Movie;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "tvshow")) {
        out = NfoTargetKind::TvShow;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "episode")) {
        out = NfoTargetKind::Episode;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "artist")) {
        out = NfoTargetKind::Artist;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "album")) {
        out = NfoTargetKind::Album;
        return true;
    }
    return false;
}

[[nodiscard]] bool parseTransport(std::string_view v,
                                  tfm::sync::SyncChannelKind& out) noexcept {
    if (tfm::file::equalsIgnoreCase(v, "folder")) {
        out = tfm::sync::SyncChannelKind::LocalFolder;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "mqtt")) {
        out = tfm::sync::SyncChannelKind::Mqtt;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "tcp")) {
        out = tfm::sync::SyncChannelKind::DirectTcp;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "http")) {
        out = tfm::sync::SyncChannelKind::HttpRest;
        return true;
    }
    return false;
}

[[nodiscard]] bool parseVariant(std::string_view v, tfm::sync::SyncVariant& out) noexcept {
    if (tfm::file::equalsIgnoreCase(v, "twoway")) {
        out = tfm::sync::SyncVariant::TwoWay;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "mirror")) {
        out = tfm::sync::SyncVariant::Mirror;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "update")) {
        out = tfm::sync::SyncVariant::Update;
        return true;
    }
    return false;
}

[[nodiscard]] bool parseConflict(std::string_view v,
                                 tfm::sync::ConflictPolicy& out) noexcept {
    if (tfm::file::equalsIgnoreCase(v, "manual")) {
        out = tfm::sync::ConflictPolicy::ManualQueue;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "keepboth")) {
        out = tfm::sync::ConflictPolicy::KeepBoth;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "local")) {
        out = tfm::sync::ConflictPolicy::LocalWins;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "remote")) {
        out = tfm::sync::ConflictPolicy::RemoteWins;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "newest")) {
        out = tfm::sync::ConflictPolicy::NewestMtime;
        return true;
    }
    return false;
}

[[nodiscard]] bool parseCompare(std::string_view v, tfm::file::CompareVariant& out) noexcept {
    if (tfm::file::equalsIgnoreCase(v, "time-size")) {
        out = tfm::file::CompareVariant::FileTimeAndSize;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "size")) {
        out = tfm::file::CompareVariant::FileSize;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "content")) {
        out = tfm::file::CompareVariant::FileContent;
        return true;
    }
    return false;
}

[[nodiscard]] bool parseBoundedU32(std::string_view v,
                                   std::uint32_t minVal,
                                   std::uint32_t maxVal,
                                   std::uint32_t& out) noexcept {
    if (v.empty()) {
        return false;
    }
    std::uint64_t acc{0U};
    for (char ch : v) {
        if (ch < '0' || ch > '9') {
            return false;
        }
        acc = (acc * 10U) + static_cast<std::uint64_t>(ch - '0');
        if (acc > static_cast<std::uint64_t>(maxVal)) {
            return false;
        }
    }
    if (acc < static_cast<std::uint64_t>(minVal)) {
        return false;
    }
    out = static_cast<std::uint32_t>(acc);
    return true;
}

} // namespace

std::string CliParser::usageText() {
    return
        "tinyFileManager CLI (tfm-cli)\n"
        "Usage:\n"
        "  tfm-cli init <dir> [--type files|movies|tvshows|music] [--json]\n"
        "  tfm-cli scan <dir...> [--threads auto|1..64] [--device-threads id=N] "
        "[--compare time-size|size|content] [--mtime-tolerance ms] [--max-depth N] "
        "[--include-hidden] [--ignore glob] [--hash] [--probe] [--json]\n"
        "  tfm-cli nfo <validate|read|convert> <file> [--kind movie|tvshow|episode|artist|album]\n"
        "              [--dialect kodi|kodi-legacy|jellyfin|emby|plex|mediaportal] [--lock-data] [--out <file>] [--json]\n"
        "  tfm-cli rename <dir> --template <tpl> [--title <t>] [--year <y>] [--dry-run|--apply] [--json]\n"
        "  tfm-cli scrape --title <t> [--year <y>] [--provider <id>] [--json]\n"
        "  tfm-cli sync once --local <dir> --transport <folder|mqtt|tcp|http> --target <dst>\n"
        "               [--variant twoway|mirror|update] [--conflict manual|keepboth|local|remote|newest] [--json]\n"
        "  tfm-cli dup files <dir...> [--verify byte|hash] [--min-size N] [--include-empty] [--include-hardlinks] [--json]\n"
        "  tfm-cli dup media <dir...> [--kind all|video|audio] [--threshold 0.1..1.0]\n"
        "               [--decoder auto|ffmpeg|gstreamer|ffmpeg-cli|gstreamer-cli|none] [--ffmpeg <p>] [--gst-launch <p>] [--json]\n"
        "  tfm-cli usage <dir...> [--layout squarified|slice|strip|pivot|icicle|sunburst] [--depth 1..16] [--top N] [--json]\n"
        "  tfm-cli subs <hash|search|download|generate> <video> [--lang en] [--mode auto|hash|name]\n"
        "               [--model <ggml.bin>] [--translate] [--backend auto|whisper|whisper-cli] [--chunk-sec N] [--json]\n"
        "  tfm-cli doctor [--json]\n"
        "  tfm-cli probe <file> [--json]\n"
        "  tfm-cli artwork <search|save|actors> <dir> [--art-kind poster|fanart|banner|clearlogo|thumb|discart|clearart|keyart|characterart|extrafanart|extrathumbs|seasonposter|seasonfanart|seasonbanner|seasonthumb] [--url <url>] [--stem <name>] [--template <tpl>] [--overwrite] [--json]\n"
        "  tfm-cli trailer <search|save> <dir> [--url <url>] [--mode strm|direct|yt-dlp] [--yt-dlp <p>] [--stem <name>] [--template <tpl>] [--overwrite] [--json]\n"
        "  tfm-cli filter <dir> [--missing nfo|artwork|subs] [--watched yes|no] [--year-min Y] [--year-max Y]\n"
        "               [--res 4k|1440p|1080p|720p|sd] [--codec <c>] [--hdr <h>] [--duplicates] [--query <dsl>] [--probe] [--json]\n"
        "  tfm-cli batch <dir> [--add-genre G] [--remove-genre G] [--add-tag T] [--remove-tag T]\n"
        "               [--mark-watched|--mark-unwatched] [--rating R] [--write-nfo] [--dialect <slug>] [--lock-data] [--apply] [--json]\n"
        "  tfm-cli export <dir> [--kind movies|tvshows|music|files] [--format csv|html|md|json|custom] [--template <tpl>] [--out <file>]\n"
        "  tfm-cli aspect <video> [--backend auto|ffmpeg|gstreamer|ffmpeg-cli|gstreamer-cli]\n"
        "                 [--mode fast|balanced|thorough] [--luma-limit 0..255] [--ffmpeg <p>] [--gst-launch <p>] [--json]\n"
        "  tfm-cli watch <dir...> [--debounce-ms 100..60000] [--max-events N] [--timeout-ms N] [--json]\n"
        "  tfm-cli still <video> --out <file-or-dir> [--at-ms N | --count 1..20] [--stem <name>]\n"
        "                [--format jpg|png] [--max-width N] [--max-height N] [--quality 1..100]\n"
        "                [--backend auto|ffmpeg|gstreamer|ffmpeg-cli|gstreamer-cli] [--overwrite] [--ffmpeg <p>] [--gst-launch <p>] [--json]\n"
        "  tfm-cli sources <list|add <dir>|remove <idx>|toggle <idx>|scan> [--kind files|movies|tv|music] [--data-dir <dir>] [--json]\n"
        "  tfm-cli trakt <status|auth|logout|sync <dir>> [--client-id <id>] [--client-secret <sec>] [--device-code <c>]\n"
        "                [--direction both|pull|push] [--conflict merge|remote|local] [--no-collection] [--no-watched] [--no-ratings] [--dry-run] [--data-dir <dir>] [--json]\n"
        "  tfm-cli postprocess <list|run <name> <dir>> [--dry-run] [--data-dir <dir>] [--json]\n"
        "  tfm-cli kodi <ping|scan-video|scan-audio|clean-video|clean-audio> --kodi-url <url> [--kodi-user <u>] [--kodi-pass <p>] [dir] [--json]\n"
        "  tfm-cli server <jellyfin|emby|plex> --server-url <url> [--server-key <key>] [--server-section <id>] [--json]\n"
        "  tfm-cli --version | --help\n";
}

CliParseResult CliParser::parse(const std::vector<std::string>& args) {
    CliParseResult res{};
    if (args.empty()) {
        res.request.command = CliCommandKind::Help;
        return res;
    }

    const std::string_view cmd{args[0U]};
    if ((cmd == "--help") || (cmd == "-h") || (cmd == "help")) {
        res.request.command = CliCommandKind::Help;
        return res;
    }
    if ((cmd == "--version") || (cmd == "-v") || (cmd == "version")) {
        res.request.command = CliCommandKind::Version;
        return res;
    }

    if (cmd == "init") {
        res.request.command = CliCommandKind::Init;
    } else if (cmd == "scan") {
        res.request.command = CliCommandKind::Scan;
    } else if (cmd == "nfo") {
        res.request.command = CliCommandKind::Nfo;
    } else if (cmd == "rename") {
        res.request.command = CliCommandKind::Rename;
    } else if (cmd == "scrape") {
        res.request.command = CliCommandKind::Scrape;
    } else if (cmd == "sync") {
        res.request.command = CliCommandKind::Sync;
    } else if (cmd == "dup") {
        res.request.command = CliCommandKind::Dup;
    } else if (cmd == "usage") {
        res.request.command = CliCommandKind::Usage;
    } else if (cmd == "subs") {
        res.request.command = CliCommandKind::Subs;
    } else if (cmd == "doctor") {
        res.request.command = CliCommandKind::Doctor;
    } else if (cmd == "probe") {
        res.request.command = CliCommandKind::Probe;
    } else if (cmd == "artwork") {
        res.request.command = CliCommandKind::Artwork;
    } else if (cmd == "trailer") {
        res.request.command = CliCommandKind::Trailer;
    } else if (cmd == "filter") {
        res.request.command = CliCommandKind::Filter;
    } else if (cmd == "batch") {
        res.request.command = CliCommandKind::Batch;
    } else if (cmd == "export") {
        res.request.command = CliCommandKind::Export;
    } else if (cmd == "watch") {
        res.request.command = CliCommandKind::Watch;
    } else if (cmd == "trakt") {
        res.request.command = CliCommandKind::Trakt;
    } else if (cmd == "postprocess") {
        res.request.command = CliCommandKind::PostProcess;
    } else if (cmd == "kodi") {
        res.request.command = CliCommandKind::Kodi;
    } else if (cmd == "server") {
        res.request.command = CliCommandKind::Server;
    } else if (cmd == "sets") {
        res.request.command = CliCommandKind::Sets;
    } else if (cmd == "serve") {
        res.request.command = CliCommandKind::Serve;
    } else if (cmd == "aspect") {
        res.request.command = CliCommandKind::Aspect;
    } else if (cmd == "still") {
        res.request.command = CliCommandKind::Still;
    } else if (cmd == "sources") {
        res.request.command = CliCommandKind::Sources;
    } else {
        return usageErr("Unknown command: " + std::string{cmd});
    }

    std::vector<std::string> positionals{};
    for (std::size_t i{1U}; i < args.size(); ++i) {
        const std::string_view tok{args[i]};
        auto needVal = [&](std::string_view flag) -> const std::string* {
            if (i + 1U >= args.size()) {
                res = usageErr("Missing value for " + std::string{flag});
                return nullptr;
            }
            ++i;
            return &args[i];
        };

        if (tok == "--json") {
            res.request.jsonOutput = true;
        } else if (tok == "--hash") {
            res.request.computeHash = true;
        } else if (tok == "--probe") {
            res.request.probeMedia = true;
        } else if (tok == "--group-media") {
            res.request.groupMedia = true;
        } else if (tok == "--dry-run") {
            res.request.applyChanges = false;
            res.request.traktOpts.dryRun = true;
        } else if (tok == "--apply") {
            res.request.applyChanges = true;
        } else if (tok == "--include-hidden") {
            res.request.scanSettings.includeHidden = true;
        } else if (tok == "--include-empty") {
            res.request.dupEmptyPolicy = tfm::file::EmptyFilePolicy::GroupEmpty;
            res.request.dupMinBytes = 0U;
        } else if (tok == "--include-hardlinks") {
            res.request.dupHardlinkPolicy = tfm::file::HardlinkPolicy::IncludeSameInode;
        } else if (tok == "--verify") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!tfm::file::parseCompareStrategy(*v, res.request.dupVerify)) {
                return usageErr("Invalid --verify (expected byte|hash-verify|hash): " + *v);
            }
        } else if (tok == "--min-size") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (v->empty()) {
                return usageErr("Invalid --min-size: empty");
            }
            std::uint64_t acc{0U};
            const std::uint64_t maxVal{std::numeric_limits<std::uint64_t>::max()};
            for (const char ch : *v) {
                if (!tfm::file::isAsciiDigit(ch)) {
                    return usageErr("Invalid --min-size: " + *v);
                }
                const std::uint64_t digit{static_cast<std::uint64_t>(ch - '0')};
                if (acc > (maxVal - digit) / 10U) {
                    return usageErr("Invalid --min-size (overflow): " + *v);
                }
                acc = (acc * 10U) + digit;
            }
            if (res.request.command == CliCommandKind::Sync) {
                res.request.syncFilter.minSizeBytes = acc;
            } else {
                res.request.dupMinBytes = acc;
            }
        } else if (tok == "--max-size") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (v->empty()) {
                return usageErr("Invalid --max-size: empty");
            }
            std::uint64_t acc{0U};
            const std::uint64_t maxVal{std::numeric_limits<std::uint64_t>::max()};
            for (const char ch : *v) {
                if (!tfm::file::isAsciiDigit(ch)) {
                    return usageErr("Invalid --max-size: " + *v);
                }
                const std::uint64_t digit{static_cast<std::uint64_t>(ch - '0')};
                if (acc > (maxVal - digit) / 10U) {
                    return usageErr("Invalid --max-size (overflow): " + *v);
                }
                acc = (acc * 10U) + digit;
            }
            res.request.syncFilter.maxSizeBytes = acc;
        } else if (tok == "--include") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.syncFilter.includePatterns.push_back(*v);
        } else if (tok == "--exclude") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.syncFilter.excludePatterns.push_back(*v);
        } else if (tok == "--max-age-days") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            std::uint32_t d{0U};
            if (!parseBoundedU32(*v, 1U, 36500U, d)) {
                return usageErr("Invalid --max-age-days: " + *v);
            }
            res.request.syncFilter.timeSpanUnit = tfm::sync::TimeSpanUnit::Days;
            res.request.syncFilter.timeSpanValue = d;
        } else if (tok == "--max-age-hours") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            std::uint32_t h{0U};
            if (!parseBoundedU32(*v, 1U, 876000U, h)) {
                return usageErr("Invalid --max-age-hours: " + *v);
            }
            res.request.syncFilter.timeSpanUnit = tfm::sync::TimeSpanUnit::Hours;
            res.request.syncFilter.timeSpanValue = h;
        } else if (tok == "--bandwidth-mbps") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            std::uint32_t mbps{0U};
            if (!parseBoundedU32(*v, 0U, 10000U, mbps)) {
                return usageErr("Invalid --bandwidth-mbps (expected 0..10000): " + *v);
            }
            res.request.syncBandwidthBps = static_cast<std::uint64_t>(mbps) * 1024ULL * 1024ULL;
        } else if (tok == "--chunk-kb") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            std::uint32_t kb{0U};
            if (!parseBoundedU32(*v, 4U, 4096U, kb)) {
                return usageErr("Invalid --chunk-kb (expected 4..4096): " + *v);
            }
            res.request.syncChunkBytes = static_cast<std::size_t>(kb) * 1024U;
        } else if (tok == "--no-resume") {
            res.request.syncEnableResume = false;
        } else if (tok == "--no-lock") {
            res.request.syncEnableLockfiles = false;
        } else if (tok == "--lock-stale-sec") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            std::uint32_t sec{0U};
            if (!parseBoundedU32(*v, 0U, 86400U, sec)) {
                return usageErr("Invalid --lock-stale-sec (expected 0..86400): " + *v);
            }
            res.request.syncLockStaleMs = static_cast<std::int64_t>(sec) * 1000LL;
        } else if (tok == "--no-space-check") {
            res.request.syncEnableFreeSpace = false;
        } else if (tok == "--space-margin-mb") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            std::uint32_t mb{0U};
            if (!parseBoundedU32(*v, 0U, 1048576U, mb)) {
                return usageErr("Invalid --space-margin-mb (expected 0..1048576): " + *v);
            }
            res.request.syncSpaceMarginBytes = static_cast<std::uint64_t>(mb) * 1024ULL * 1024ULL;
        } else if (tok == "--add-genre") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.batchPatch.genresMode = tfm::media::ListEditMode::Add;
            res.request.batchPatch.genres.push_back(*v);
        } else if (tok == "--remove-genre") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.batchPatch.genresMode = tfm::media::ListEditMode::Remove;
            res.request.batchPatch.genres.push_back(*v);
        } else if (tok == "--add-tag") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.batchPatch.tagsMode = tfm::media::ListEditMode::Add;
            res.request.batchPatch.tags.push_back(*v);
        } else if (tok == "--remove-tag") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.batchPatch.tagsMode = tfm::media::ListEditMode::Remove;
            res.request.batchPatch.tags.push_back(*v);
        } else if (tok == "--mark-watched") {
            res.request.batchPatch.watchedEdit = tfm::media::WatchedEdit::MarkWatched;
        } else if (tok == "--mark-unwatched") {
            res.request.batchPatch.watchedEdit = tfm::media::WatchedEdit::MarkUnwatched;
        } else if (tok == "--rating") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            float parsedVal{0.0F};
            try {
                std::size_t consumed{0U};
                parsedVal = std::stof(*v, &consumed);
                if (consumed != v->size()) {
                    return usageErr("Invalid --rating (expected 0.0..10.0): " + *v);
                }
            } catch (...) {
                return usageErr("Invalid --rating (expected 0.0..10.0): " + *v);
            }
            const auto score{tfm::media::RatingScore::create(parsedVal)};
            if (!score.has_value()) {
                return usageErr("Invalid --rating out of range [0.0, 10.0]: " + *v);
            }
            res.request.batchPatch.ratingEdit = tfm::media::RatingEdit::Set;
            res.request.batchPatch.ratingScore = *score;
        } else if (tok == "--write-nfo") {
            res.request.batchWriteNfo = true;
        } else if (tok == "--format") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (res.request.command == CliCommandKind::Still) {
                if (tfm::file::equalsIgnoreCase(*v, "jpg") || tfm::file::equalsIgnoreCase(*v, "jpeg")) {
                    res.request.stillFormat = tfm::media::StillImageFormat::Jpeg;
                } else if (tfm::file::equalsIgnoreCase(*v, "png")) {
                    res.request.stillFormat = tfm::media::StillImageFormat::Png;
                } else {
                    return usageErr("Invalid --format for still (expected jpg|png): " + *v);
                }
            } else if (!tfm::media::CatalogExporter::parseFormat(*v, res.request.exportFormat)) {
                return usageErr("Invalid --format (expected csv|html|md|json|custom): " + *v);
            }
        } else if (tok == "--out") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.exportOutPath = *v;
        } else if (tok == "--kind") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (res.request.command == CliCommandKind::Dup) {
                if (tfm::file::equalsIgnoreCase(*v, "all")) {
                    res.request.dupMediaFilter = tfm::media::MediaDupFilter::All;
                } else if (tfm::file::equalsIgnoreCase(*v, "video")) {
                    res.request.dupMediaFilter = tfm::media::MediaDupFilter::VideoOnly;
                } else if (tfm::file::equalsIgnoreCase(*v, "audio")) {
                    res.request.dupMediaFilter = tfm::media::MediaDupFilter::AudioOnly;
                } else {
                    return usageErr("Invalid --kind (expected all|video|audio): " + *v);
                }
            } else if ((res.request.command == CliCommandKind::Export) ||
                       (res.request.command == CliCommandKind::Sources)) {
                if (!parseLibraryKind(*v, res.request.libraryKind)) {
                    return usageErr("Invalid --kind (expected files|movies|tv|music): " + *v);
                }
            } else if (!parseNfoKind(*v, res.request.nfoKind)) {
                return usageErr("Invalid --kind: " + *v);
            }
        } else if (tok == "--data-dir" || tok == "--root" || tok == "--host" ||
                   tok == "--port" || tok == "--api-key") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (tok == "--root") {
                res.request.targetDir = *v;
            } else if (tok == "--host") {
                res.request.apiHost = *v;
            } else if (tok == "--api-key") {
                res.request.apiKey = *v;
            } else if (tok == "--port") {
                std::uint32_t parsedPort{0U};
                bool portOk{!v->empty()};
                for (const char ch : *v) {
                    if (ch < '0' || ch > '9') {
                        portOk = false;
                        break;
                    }
                    const auto d{static_cast<std::uint32_t>(ch - '0')};
                    if (parsedPort > (65535U - d) / 10U) {
                        portOk = false;
                        break;
                    }
                    parsedPort = parsedPort * 10U + d;
                }
                if (!portOk || parsedPort == 0U || parsedPort > 65535U) {
                    return usageErr("Invalid --port value (expected 1..65535): " + *v);
                }
                res.request.apiPort = static_cast<std::uint16_t>(parsedPort);
            } else {
                res.request.dataDir = *v;
            }
        } else if (tok == "--threshold") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            try {
                std::size_t pos{0U};
                const float val{std::stof(*v, &pos)};
                if (pos != v->size() || !std::isfinite(val) || val < 0.10F || val > 1.0F) {
                    return usageErr("Invalid --threshold (expected 0.10..1.0): " + *v);
                }
                res.request.dupThreshold = val;
            } catch (...) {
                return usageErr("Invalid --threshold (expected 0.10..1.0): " + *v);
            }
        } else if (tok == "--decoder") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!tfm::media::parseDecoderBackend(*v, res.request.dupDecoder)) {
                return usageErr("Invalid --decoder: " + *v);
            }
        } else if (tok == "--ffmpeg") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.ffmpegPath = *v;
        } else if (tok == "--gst-launch") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.gstLaunchPath = *v;
        } else if (tok == "--layout") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!tfm::file::TreemapLayout::parseAlgo(*v, res.request.usageAlgo)) {
                return usageErr("Invalid --layout: " + *v);
            }
        } else if (tok == "--depth") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            std::uint32_t d{0U};
            if (!parseBoundedU32(*v, tfm::file::LayoutOptions::kMinDepth,
                                 tfm::file::LayoutOptions::kMaxDepth, d)) {
                return usageErr("Invalid --depth (expected 1..16): " + *v);
            }
            res.request.usageDepth = static_cast<std::uint16_t>(d);
        } else if (tok == "--top") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            std::uint32_t t{0U};
            if (!parseBoundedU32(*v, 1U, 500U, t)) {
                return usageErr("Invalid --top (expected 1..500): " + *v);
            }
            res.request.usageTop = t;
        } else if (tok == "--lang") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.subsLang = *v;
        } else if (tok == "--mode") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (res.request.command == CliCommandKind::Aspect) {
                if (tfm::file::equalsIgnoreCase(*v, "fast")) {
                    res.request.aspectMode = tfm::media::AspectDetectMode::Fast;
                } else if (tfm::file::equalsIgnoreCase(*v, "balanced")) {
                    res.request.aspectMode = tfm::media::AspectDetectMode::Balanced;
                } else if (tfm::file::equalsIgnoreCase(*v, "thorough")) {
                    res.request.aspectMode = tfm::media::AspectDetectMode::Thorough;
                } else {
                    return usageErr("Invalid --mode for aspect (expected fast|balanced|thorough): " + *v);
                }
            } else if (res.request.command == CliCommandKind::Trailer) {
                if (tfm::file::equalsIgnoreCase(*v, "strm")) {
                    res.request.trailerMode = tfm::scraper::TrailerSaveMode::StrmLink;
                } else if (tfm::file::equalsIgnoreCase(*v, "direct")) {
                    res.request.trailerMode = tfm::scraper::TrailerSaveMode::DirectDownload;
                } else if (tfm::file::equalsIgnoreCase(*v, "yt-dlp") ||
                           tfm::file::equalsIgnoreCase(*v, "ytdlp")) {
                    res.request.trailerMode = tfm::scraper::TrailerSaveMode::ExternalYtDlp;
                } else {
                    return usageErr("Invalid --mode for trailer (expected strm|direct|yt-dlp): " + *v);
                }
            } else if (!tfm::scraper::SubtitleDownloader::parseSearchMode(*v, res.request.subsMode)) {
                return usageErr("Invalid --mode (expected auto|hash|name): " + *v);
            }
        } else if (tok == "--hi") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!tfm::scraper::SubtitleDownloader::parseHiPolicy(*v, res.request.subsHiPolicy)) {
                return usageErr("Invalid --hi (expected include|exclude|only): " + *v);
            }
        } else if (tok == "--season") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!parseU16(*v, res.request.subsSeason)) {
                return usageErr("Invalid --season: " + *v);
            }
        } else if (tok == "--episode") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!parseU16(*v, res.request.subsEpisode)) {
                return usageErr("Invalid --episode: " + *v);
            }
        } else if (tok == "--api-key") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.subsApiKey = *v;
        } else if (tok == "--overwrite") {
            res.request.subsOverwrite = true;
        } else if (tok == "--hi-suffix") {
            res.request.subsHiSuffix = true;
        } else if (tok == "--translate") {
            res.request.asrTaskMode = tfm::media::AsrTaskMode::TranslateToEnglish;
        } else if (tok == "--model") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.asrModelPath = *v;
        } else if (tok == "--whisper-bin") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.asrWhisperBin = *v;
        } else if (tok == "--backend") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (res.request.command == CliCommandKind::Aspect) {
                if (!tfm::media::AspectRatioDetector::parseAspectBackend(*v, res.request.aspectBackend)) {
                    return usageErr("Invalid --backend for aspect: " + *v);
                }
            } else if (res.request.command == CliCommandKind::Still) {
                if (!tfm::media::StillFrameGrabber::parseStillBackend(*v, res.request.stillBackend)) {
                    return usageErr("Invalid --backend for still: " + *v);
                }
            } else if (!tfm::media::parseAsrBackend(*v, res.request.asrBackend)) {
                return usageErr("Invalid --backend (expected auto|whisper|whisper-cli|none): " +
                                *v);
            }
        } else if (tok == "--chunk-sec") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!parseBoundedU32(*v, 0U, 60U, res.request.asrChunkSec)) {
                return usageErr("Invalid --chunk-sec (expected 0..60): " + *v);
            }
        } else if (tok == "--threads") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (tfm::file::equalsIgnoreCase(*v, "auto")) {
                res.request.scanSettings.concurrencyMode = tfm::file::ConcurrencyMode::AutoByDevice;
            } else {
                std::uint32_t ops{0U};
                if (!parseBoundedU32(*v, tfm::file::ScanSettings::kMinParallelOps,
                                     tfm::file::ScanSettings::kMaxParallelOps, ops)) {
                    return usageErr("Invalid --threads: " + *v);
                }
                res.request.scanSettings.concurrencyMode = tfm::file::ConcurrencyMode::Fixed;
                res.request.scanSettings.fixedParallelOps = ops;
            }
        } else if (tok == "--device-threads") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            const std::size_t eq{v->find('=')};
            std::uint32_t ops{0U};
            if (eq == std::string::npos || eq == 0U ||
                !parseBoundedU32(std::string_view{*v}.substr(eq + 1U),
                                 tfm::file::ScanSettings::kMinParallelOps,
                                 tfm::file::ScanSettings::kMaxParallelOps, ops) ||
                !res.request.scanSettings.setDeviceOverride(
                    std::string_view{*v}.substr(0U, eq), ops)) {
                return usageErr("Invalid --device-threads (expected id=1..64): " + *v);
            }
        } else if (tok == "--compare") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!parseCompare(*v, res.request.scanSettings.compareVariant)) {
                return usageErr("Invalid --compare: " + *v);
            }
        } else if (tok == "--mtime-tolerance") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            std::uint32_t ms{0U};
            if (!parseBoundedU32(*v, 0U,
                                 static_cast<std::uint32_t>(
                                     tfm::file::ScanSettings::kMaxMtimeToleranceMs),
                                 ms)) {
                return usageErr("Invalid --mtime-tolerance: " + *v);
            }
            res.request.scanSettings.mtimeToleranceMs = static_cast<std::int64_t>(ms);
        } else if (tok == "--max-depth") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            std::uint32_t depth{0U};
            if (!parseBoundedU32(*v, 0U,
                                 static_cast<std::uint32_t>(tfm::file::ScanSettings::kMaxDepthLimit),
                                 depth)) {
                return usageErr("Invalid --max-depth: " + *v);
            }
            res.request.scanSettings.maxDepth = static_cast<std::size_t>(depth);
        } else if (tok == "--ignore") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.scanSettings.ignoreGlobs.push_back(*v);
        } else if (tok == "--type") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!parseLibraryKind(*v, res.request.libraryKind)) {
                return usageErr("Invalid --type: " + *v);
            }
        } else if (tok == "--preset") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.renamePresetName = *v;
        } else if (tok == "--clean-empty-dirs") {
            res.request.cleanEmptyDirs = true;
        } else if (tok == "--template") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.templateStr = *v;
        } else if (tok == "--title") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.title = *v;
        } else if (tok == "--year") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!parseU16(*v, res.request.year)) {
                return usageErr("Invalid --year: " + *v);
            }
        } else if (tok == "--provider") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.provider = *v;
        } else if (tok == "--local") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.targetDir = *v;
        } else if (tok == "--target") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.remoteTarget = *v;
        } else if (tok == "--transport") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!parseTransport(*v, res.request.transport)) {
                return usageErr("Invalid --transport: " + *v);
            }
        } else if (tok == "--variant") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!parseVariant(*v, res.request.syncVariant)) {
                return usageErr("Invalid --variant: " + *v);
            }
        } else if (tok == "--conflict") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (res.request.command == CliCommandKind::Trakt) {
                if (!tfm::scraper::TraktSyncClient::parseConflict(*v, res.request.traktOpts.conflictPolicy)) {
                    return usageErr("Invalid Trakt --conflict (expected merge|remote|local): " + *v);
                }
            } else if (!parseConflict(*v, res.request.conflictPolicy)) {
                return usageErr("Invalid --conflict: " + *v);
            }
        } else if (tok == "--node") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.nodeId = *v;
        } else if (tok == "--art-kind") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!tfm::scraper::ArtworkDownloader::parseArtworkKind(*v, res.request.artworkKind)) {
                return usageErr("Invalid --art-kind: " + *v);
            }
        } else if (tok == "--url") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.artworkUrl = *v;
        } else if (tok == "--stem") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.artworkStem = *v;
        } else if (tok == "--missing") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (tfm::file::equalsIgnoreCase(*v, "nfo")) {
                res.request.filterCriteria.hasNfo = tfm::media::TriFilter::OnlyNo;
            } else if (tfm::file::equalsIgnoreCase(*v, "art") ||
                       tfm::file::equalsIgnoreCase(*v, "artwork")) {
                res.request.filterCriteria.hasArtwork = tfm::media::TriFilter::OnlyNo;
            } else if (tfm::file::equalsIgnoreCase(*v, "sub") ||
                       tfm::file::equalsIgnoreCase(*v, "subs") ||
                       tfm::file::equalsIgnoreCase(*v, "subtitles")) {
                res.request.filterCriteria.hasSubtitles = tfm::media::TriFilter::OnlyNo;
            } else if (tfm::file::equalsIgnoreCase(*v, "trailer")) {
                res.request.filterCriteria.hasTrailer = tfm::media::TriFilter::OnlyNo;
            } else if (tfm::file::equalsIgnoreCase(*v, "set") ||
                       tfm::file::equalsIgnoreCase(*v, "movieset")) {
                res.request.filterCriteria.hasMovieSet = tfm::media::TriFilter::OnlyNo;
            } else {
                return usageErr("Invalid --missing (expected nfo|artwork|subs|trailer|set): " + *v);
            }
        } else if (tok == "--watched") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (tfm::file::equalsIgnoreCase(*v, "yes") || tfm::file::equalsIgnoreCase(*v, "true")) {
                res.request.filterCriteria.watched = tfm::media::TriFilter::OnlyYes;
            } else if (tfm::file::equalsIgnoreCase(*v, "no") || tfm::file::equalsIgnoreCase(*v, "false")) {
                res.request.filterCriteria.watched = tfm::media::TriFilter::OnlyNo;
            } else {
                return usageErr("Invalid --watched (expected yes|no): " + *v);
            }
        } else if (tok == "--year-min") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            std::uint32_t y{0U};
            if (!parseBoundedU32(*v, 1888U, 2150U, y)) {
                return usageErr("Invalid --year-min (expected 1888..2150): " + *v);
            }
            res.request.filterCriteria.minYear = static_cast<std::uint16_t>(y);
        } else if (tok == "--year-max") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            std::uint32_t y{0U};
            if (!parseBoundedU32(*v, 1888U, 2150U, y)) {
                return usageErr("Invalid --year-max (expected 1888..2150): " + *v);
            }
            res.request.filterCriteria.maxYear = static_cast<std::uint16_t>(y);
        } else if (tok == "--res") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!tfm::media::MediaFilter::parseResFilter(*v, res.request.filterCriteria.resolution)) {
                return usageErr("Invalid --res: " + *v);
            }
        } else if (tok == "--hdr") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!tfm::media::MediaFilter::parseHdrFilter(*v, res.request.filterCriteria.hdr)) {
                return usageErr("Invalid --hdr: " + *v);
            }
        } else if (tok == "--codec") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.filterCriteria.videoCodec = *v;
        } else if (tok == "--genre") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.filterCriteria.genre = *v;
        } else if (tok == "--tag") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.filterCriteria.tag = *v;
        } else if (tok == "--cert") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.filterCriteria.certification = *v;
        } else if (tok == "--studio") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.filterCriteria.studio = *v;
        } else if (tok == "--source") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            const tfm::media::MediaSource ms{tfm::media::parseMediaSource(*v)};
            if (ms == tfm::media::MediaSource::Unknown) {
                return usageErr("Invalid --source: " + *v);
            }
            res.request.filterCriteria.mediaSource = ms;
        } else if (tok == "--datasource") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            std::uint32_t dsId{0U};
            if (!parseBoundedU32(*v, 1U, 1000000000U, dsId)) {
                return usageErr("Invalid --datasource (expected >= 1): " + *v);
            }
            res.request.filterCriteria.dataSourceId = static_cast<std::uint64_t>(dsId);
        } else if (tok == "--set") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.filterCriteria.movieSet = *v;
        } else if (tok == "--recover") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.doctorRecover = true;
            if (tfm::file::equalsIgnoreCase(*v, "rollback")) {
                res.request.doctorRecoverMode = tfm::file::JournalRecoveryMode::Rollback;
            } else if (tfm::file::equalsIgnoreCase(*v, "resume")) {
                res.request.doctorRecoverMode = tfm::file::JournalRecoveryMode::Resume;
            } else {
                return usageErr("Invalid --recover (expected rollback|resume): " + *v);
            }
        } else if (tok == "--clean-temp") {
            res.request.doctorCleanTemp = true;
        } else if (tok == "--duplicates") {
            res.request.filterCriteria.isDuplicate = tfm::media::TriFilter::OnlyYes;
        } else if (tok == "--query") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            tfm::media::MediaFilter::parseQueryExpr(*v, res.request.filterCriteria);
        } else if (tok == "--luma-limit") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            std::uint32_t lim{0U};
            if (!parseBoundedU32(*v, 0U, 255U, lim)) {
                return usageErr("Invalid --luma-limit (expected 0..255): " + *v);
            }
            res.request.aspectLumaLimit = static_cast<std::uint8_t>(lim);
        } else if (tok == "--at-ms") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            std::uint32_t ms{0U};
            if (!parseBoundedU32(*v, 0U, 86400000U, ms)) {
                return usageErr("Invalid --at-ms: " + *v);
            }
            res.request.stillAtMs = static_cast<std::uint64_t>(ms);
            res.request.stillHasAtMs = true;
        } else if (tok == "--count") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            std::uint32_t cnt{0U};
            if (!parseBoundedU32(*v, 1U, 20U, cnt)) {
                return usageErr("Invalid --count (expected 1..20): " + *v);
            }
            res.request.stillCount = static_cast<std::size_t>(cnt);
        } else if (tok == "--max-width") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!parseBoundedU32(*v, 0U, 15360U, res.request.stillMaxWidth)) {
                return usageErr("Invalid --max-width: " + *v);
            }
        } else if (tok == "--max-height") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!parseBoundedU32(*v, 0U, 8640U, res.request.stillMaxHeight)) {
                return usageErr("Invalid --max-height: " + *v);
            }
        } else if (tok == "--dialect") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!tfm::media::NfoCodec::parseDialect(*v, res.request.nfoDialect)) {
                return usageErr("Invalid --dialect (expected kodi|kodi-legacy|jellyfin|emby|plex|mediaportal): " + *v);
            }
        } else if (tok == "--nfo-names") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            std::vector<tfm::media::MovieNfoFilename> parsedNames{};
            std::size_t pos{0U};
            while (pos <= v->size()) {
                const std::size_t comma{v->find(',', pos)};
                const std::string_view part{
                    (comma == std::string::npos) ? std::string_view{*v}.substr(pos)
                                                 : std::string_view{*v}.substr(pos, comma - pos)};
                if (!part.empty()) {
                    tfm::media::MovieNfoFilename fnKind{tfm::media::MovieNfoFilename::FilenameNfo};
                    if (!tfm::media::NfoNamingPolicy::parseFilenameSlug(part, fnKind)) {
                        return usageErr("Invalid --nfo-names entry: " + std::string{part});
                    }
                    parsedNames.push_back(fnKind);
                }
                if (comma == std::string::npos) {
                    break;
                }
                pos = comma + 1U;
            }
            if (parsedNames.empty()) {
                return usageErr("--nfo-names requires at least one valid filename policy");
            }
            res.request.nfoNamingPolicy.movieFilenames = std::move(parsedNames);
        } else if (tok == "--disc-nfo") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!tfm::media::NfoNamingPolicy::parsePlacement(*v, res.request.nfoNamingPolicy.discPlacement)) {
                return usageErr("Invalid --disc-nfo (expected disc-subfolder|movie-root): " + *v);
            }
        } else if (tok == "--debounce-ms") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!parseBoundedU32(*v, 100U, 60000U, res.request.watchDebounceMs)) {
                return usageErr("Invalid --debounce-ms (expected 100..60000): " + *v);
            }
        } else if (tok == "--max-events") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!parseBoundedU32(*v, 1U, 100000U, res.request.watchMaxEvents)) {
                return usageErr("Invalid --max-events: " + *v);
            }
        } else if (tok == "--timeout-ms") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!parseBoundedU32(*v, 50U, 86400000U, res.request.watchTimeoutMs)) {
                return usageErr("Invalid --timeout-ms: " + *v);
            }
        } else if (tok == "--fields") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            tfm::scraper::ScrapeFieldMask mask{tfm::scraper::ScrapeFieldMask::none()};
            std::size_t pos{0U};
            while (pos <= v->size()) {
                const std::size_t comma{v->find(',', pos)};
                const std::string_view part{
                    (comma == std::string::npos) ? std::string_view{*v}.substr(pos)
                                                 : std::string_view{*v}.substr(pos, comma - pos)};
                if (!part.empty() && !mask.setByKey(part, true)) {
                    return usageErr("Unknown --fields key: " + std::string{part});
                }
                if (comma == std::string::npos) {
                    break;
                }
                pos = comma + 1U;
            }
            if (!mask.anySelected()) {
                return usageErr("--fields requires at least one valid field key");
            }
            res.request.scrapeMask = mask;
        } else if (tok == "--fill-empty") {
            res.request.scrapeOverwriteMode = tfm::scraper::OverwriteMode::FillEmptyOnly;
        } else if (tok == "--yt-dlp") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.ytDlpPath = *v;
        } else if (tok == "--lock-data") {
            res.request.nfoLockData = true;
        } else if (tok.rfind("--kodi-", 0U) == 0U) {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (tok == "--kodi-url") {
                res.request.kodiUrl = *v;
            } else if (tok == "--kodi-user") {
                res.request.kodiUser = *v;
            } else if (tok == "--kodi-pass") {
                res.request.kodiPass = *v;
            } else {
                return usageErr("Unknown flag: " + std::string{tok});
            }
        } else if (tok.rfind("--server-", 0U) == 0U) {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (tok == "--server-url") {
                res.request.serverUrl = *v;
            } else if (tok == "--server-key") {
                res.request.serverApiKey = *v;
            } else if (tok == "--server-section") {
                res.request.serverSectionId = *v;
            } else {
                return usageErr("Unknown flag: " + std::string{tok});
            }
        } else if (tok == "--client-id") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.traktClientId = *v;
        } else if (tok == "--client-secret") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.traktClientSecret = *v;
        } else if (tok == "--device-code") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.traktDeviceCode = *v;
        } else if (tok == "--direction") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!tfm::scraper::TraktSyncClient::parseDirection(*v, res.request.traktOpts.direction)) {
                return usageErr("Invalid --direction (expected both|pull|push): " + *v);
            }
        } else if (tok == "--no-collection") {
            res.request.traktOpts.syncCollection = false;
        } else if (tok == "--no-watched") {
            res.request.traktOpts.syncWatched = false;
        } else if (tok == "--no-ratings") {
            res.request.traktOpts.syncRatings = false;
        } else if (tok == "--quality") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            std::uint32_t q{0U};
            if (!parseBoundedU32(*v, 1U, 100U, q)) {
                return usageErr("Invalid --quality (expected 1..100): " + *v);
            }
            res.request.stillQuality = static_cast<std::uint8_t>(q);
        } else if (!tok.empty() && (tok[0U] == '-')) {
            return usageErr("Unknown flag: " + std::string{tok});
        } else {
            positionals.push_back(std::string{tok});
        }
    }

    switch (res.request.command) {
        case CliCommandKind::Init:
            if (positionals.size() != 1U) {
                return usageErr("Expected <dir> argument");
            }
            res.request.targetDir = positionals[0U];
            break;
        case CliCommandKind::Scan:
            if (positionals.empty()) {
                return usageErr("Expected at least one <dir> argument");
            }
            res.request.targetDir = positionals[0U];
            res.request.scanDirs = positionals;
            break;
        case CliCommandKind::Nfo:
            if (positionals.size() != 2U) {
                return usageErr("Expected `nfo <validate|read|convert> <file>`");
            }
            if (positionals[0U] == "validate") {
                res.request.nfoAction = NfoAction::Validate;
            } else if (positionals[0U] == "read") {
                res.request.nfoAction = NfoAction::Read;
            } else if (positionals[0U] == "convert") {
                res.request.nfoAction = NfoAction::Convert;
            } else {
                return usageErr("Invalid nfo action: " + positionals[0U]);
            }
            res.request.filePath = positionals[1U];
            break;
        case CliCommandKind::Rename:
            if (positionals.size() != 1U) {
                return usageErr("Expected <dir> argument for rename");
            }
            if (res.request.templateStr.empty() && res.request.renamePresetName.empty()) {
                return usageErr("Missing required --template or --preset flag");
            }
            res.request.targetDir = positionals[0U];
            break;
        case CliCommandKind::Scrape:
            if (res.request.title.empty()) {
                return usageErr("Missing required --title flag");
            }
            break;
        case CliCommandKind::Sync:
            if (positionals.empty() || (positionals[0U] != "once")) {
                return usageErr("Expected `sync once` subcommand");
            }
            if (res.request.targetDir.empty() || res.request.remoteTarget.empty()) {
                return usageErr("Missing required --local and --target flags");
            }
            break;
        case CliCommandKind::Dup:
            if (positionals.size() < 2U) {
                return usageErr("Expected `dup <files|media> <dir...>`");
            }
            if (tfm::file::equalsIgnoreCase(positionals[0U], "files")) {
                res.request.dupMode = DupMode::ExactFiles;
            } else if (tfm::file::equalsIgnoreCase(positionals[0U], "media")) {
                res.request.dupMode = DupMode::PerceptualMedia;
            } else {
                return usageErr("Invalid dup mode (expected files|media): " + positionals[0U]);
            }
            res.request.scanDirs.assign(positionals.begin() + 1, positionals.end());
            res.request.targetDir = res.request.scanDirs[0U];
            break;
        case CliCommandKind::Usage:
            if (positionals.empty()) {
                return usageErr("Expected `usage <dir...>`");
            }
            res.request.scanDirs = positionals;
            res.request.targetDir = positionals[0U];
            break;
        case CliCommandKind::Subs:
            if (positionals.size() != 2U) {
                return usageErr("Expected `subs <hash|search|download> <video>`");
            }
            if (tfm::file::equalsIgnoreCase(positionals[0U], "hash")) {
                res.request.subsAction = SubsAction::Hash;
            } else if (tfm::file::equalsIgnoreCase(positionals[0U], "search")) {
                res.request.subsAction = SubsAction::Search;
            } else if (tfm::file::equalsIgnoreCase(positionals[0U], "download")) {
                res.request.subsAction = SubsAction::Download;
            } else if (tfm::file::equalsIgnoreCase(positionals[0U], "generate")) {
                res.request.subsAction = SubsAction::Generate;
                if (res.request.asrModelPath.empty()) {
                    return usageErr("Missing required --model <ggml.bin> for `subs generate`");
                }
            } else {
                return usageErr("Invalid subs action (expected hash|search|download|generate): " +
                                positionals[0U]);
            }
            res.request.filePath = positionals[1U];
            break;
        case CliCommandKind::Doctor:
            if (!positionals.empty()) {
                return usageErr("`doctor` takes no positional arguments");
            }
            break;
        case CliCommandKind::Probe:
            if (positionals.size() != 1U) {
                return usageErr("Expected `probe <file>`");
            }
            res.request.filePath = positionals[0U];
            break;
        case CliCommandKind::Artwork:
        case CliCommandKind::Trailer:
            if (positionals.size() != 2U) {
                return usageErr("Expected `<search|save> <dir>`");
            }
            if (tfm::file::equalsIgnoreCase(positionals[0U], "search")) {
                res.request.artworkAction = ArtworkAction::Search;
            } else if (tfm::file::equalsIgnoreCase(positionals[0U], "save") ||
                       tfm::file::equalsIgnoreCase(positionals[0U], "download")) {
                res.request.artworkAction = ArtworkAction::Save;
                if (res.request.artworkUrl.empty()) {
                    return usageErr("Missing required --url <url>");
                }
            } else if ((res.request.command == CliCommandKind::Artwork) &&
                       tfm::file::equalsIgnoreCase(positionals[0U], "actors")) {
                res.request.artworkAction = ArtworkAction::Actors;
            } else {
                return usageErr("Invalid action (expected search|save|actors): " + positionals[0U]);
            }
            res.request.targetDir = positionals[1U];
            break;
        case CliCommandKind::Filter:
            if (positionals.size() != 1U) {
                return usageErr("Expected `filter <dir>`");
            }
            res.request.targetDir = positionals[0U];
            break;
        case CliCommandKind::Batch:
            if (positionals.size() != 1U) {
                return usageErr("Expected `batch <dir>`");
            }
            res.request.targetDir = positionals[0U];
            break;
        case CliCommandKind::Export:
            if (positionals.size() != 1U) {
                return usageErr("Expected `export <dir>`");
            }
            res.request.targetDir = positionals[0U];
            break;
        case CliCommandKind::Aspect:
            if (positionals.size() != 1U) {
                return usageErr("Expected `aspect <video>`");
            }
            res.request.filePath = positionals[0U];
            break;
        case CliCommandKind::Still:
            if (positionals.size() != 1U) {
                return usageErr("Expected `still <video> --out <path>`");
            }
            if (res.request.exportOutPath.empty()) {
                return usageErr("Missing required --out <path-or-dir> for `still`");
            }
            if (!tfm::media::StillFrameGrabber::isSafeOutputPath(res.request.exportOutPath)) {
                return usageErr("Unsafe --out path (traversal or NUL rejected)");
            }
            res.request.filePath = positionals[0U];
            break;
        case CliCommandKind::Sources:
            if (positionals.empty()) {
                return usageErr("Expected `sources <list|add|remove|toggle|scan>`");
            }
            if (tfm::file::equalsIgnoreCase(positionals[0U], "list")) {
                if (positionals.size() != 1U) {
                    return usageErr("Expected `sources list`");
                }
                res.request.sourcesAction = SourcesAction::List;
            } else if (tfm::file::equalsIgnoreCase(positionals[0U], "scan")) {
                if (positionals.size() != 1U) {
                    return usageErr("Expected `sources scan`");
                }
                res.request.sourcesAction = SourcesAction::Scan;
            } else if (tfm::file::equalsIgnoreCase(positionals[0U], "add")) {
                if (positionals.size() != 2U) {
                    return usageErr("Expected `sources add <dir>`");
                }
                res.request.sourcesAction = SourcesAction::Add;
                res.request.targetDir = positionals[1U];
            } else if (tfm::file::equalsIgnoreCase(positionals[0U], "remove")) {
                if ((positionals.size() != 2U) ||
                    !parseSizeT(positionals[1U], res.request.sourceIndex)) {
                    return usageErr("Expected `sources remove <index>`");
                }
                res.request.sourcesAction = SourcesAction::Remove;
            } else if (tfm::file::equalsIgnoreCase(positionals[0U], "toggle")) {
                if ((positionals.size() != 2U) ||
                    !parseSizeT(positionals[1U], res.request.sourceIndex)) {
                    return usageErr("Expected `sources toggle <index>`");
                }
                res.request.sourcesAction = SourcesAction::Toggle;
            } else {
                return usageErr("Invalid sources action (expected list|add|remove|toggle|scan): " +
                                positionals[0U]);
            }
            break;
        case CliCommandKind::Watch:
            if (positionals.empty()) {
                return usageErr("Expected `watch <dir...>`");
            }
            res.request.targetDir = positionals[0U];
            res.request.scanDirs = positionals;
            break;
        case CliCommandKind::Trakt:
            if (positionals.empty()) {
                return usageErr("Expected `trakt <status|auth|logout|sync>`");
            }
            if (tfm::file::equalsIgnoreCase(positionals[0U], "status")) {
                res.request.traktAction = TraktAction::Status;
            } else if (tfm::file::equalsIgnoreCase(positionals[0U], "auth")) {
                res.request.traktAction = TraktAction::Auth;
            } else if (tfm::file::equalsIgnoreCase(positionals[0U], "logout")) {
                res.request.traktAction = TraktAction::Logout;
            } else if (tfm::file::equalsIgnoreCase(positionals[0U], "sync")) {
                if (positionals.size() < 2U) {
                    return usageErr("Expected `trakt sync <dir>`");
                }
                res.request.traktAction = TraktAction::Sync;
                res.request.targetDir = positionals[1U];
            } else {
                return usageErr("Invalid trakt action (expected status|auth|logout|sync): " +
                                positionals[0U]);
            }
            break;
        case CliCommandKind::PostProcess:
            if (positionals.empty()) {
                return usageErr("Expected `postprocess <list|run <name> <dir>>`");
            }
            if (tfm::file::equalsIgnoreCase(positionals[0U], "list")) {
                res.request.postProcessAction = PostProcessCliAction::List;
            } else if (tfm::file::equalsIgnoreCase(positionals[0U], "run")) {
                if (positionals.size() < 3U) {
                    return usageErr("Expected `postprocess run <name> <dir>`");
                }
                res.request.postProcessAction = PostProcessCliAction::Run;
                res.request.postProcessName = positionals[1U];
                res.request.targetDir = positionals[2U];
            } else {
                return usageErr("Invalid postprocess action (expected list|run): " +
                                positionals[0U]);
            }
            break;
        case CliCommandKind::Kodi:
            if (positionals.empty()) {
                return usageErr("Expected `kodi <ping|scan-video|scan-audio|clean-video|clean-audio>`");
            }
            if (res.request.kodiUrl.empty()) {
                return usageErr("`kodi` requires --kodi-url <url>");
            }
            if (tfm::file::equalsIgnoreCase(positionals[0U], "ping")) {
                res.request.kodiAction = KodiCliAction::Ping;
            } else if (tfm::file::equalsIgnoreCase(positionals[0U], "scan-video")) {
                res.request.kodiAction = KodiCliAction::ScanVideo;
                if (positionals.size() >= 2U) {
                    res.request.kodiDir = positionals[1U];
                }
            } else if (tfm::file::equalsIgnoreCase(positionals[0U], "scan-audio")) {
                res.request.kodiAction = KodiCliAction::ScanAudio;
                if (positionals.size() >= 2U) {
                    res.request.kodiDir = positionals[1U];
                }
            } else if (tfm::file::equalsIgnoreCase(positionals[0U], "clean-video")) {
                res.request.kodiAction = KodiCliAction::CleanVideo;
            } else if (tfm::file::equalsIgnoreCase(positionals[0U], "clean-audio")) {
                res.request.kodiAction = KodiCliAction::CleanAudio;
            } else {
                return usageErr("Invalid kodi action: " + positionals[0U]);
            }
            break;
        case CliCommandKind::Server:
            if (positionals.empty()) {
                return usageErr("Expected `server <jellyfin|emby|plex>`");
            }
            if (!tfm::scraper::MediaServerRefresh::parseKind(positionals[0U], res.request.serverKind)) {
                return usageErr("Invalid server kind (expected jellyfin|emby|plex): " +
                                positionals[0U]);
            }
            if (res.request.serverUrl.empty()) {
                return usageErr("`server` requires --server-url <url>");
            }
            break;
        case CliCommandKind::Sets:
            if (positionals.empty()) {
                return usageErr("Expected `sets <list|show> [name]`");
            }
            res.request.setAction = positionals[0U];
            if (res.request.setAction == "list") {
                if (res.request.targetDir.empty()) {
                    res.request.targetDir = ".";
                }
            } else if (res.request.setAction == "show") {
                if (positionals.size() < 2U || positionals[1U].empty()) {
                    return usageErr("`sets show` requires a set <name>");
                }
                res.request.setName = positionals[1U];
                if (res.request.targetDir.empty()) {
                    res.request.targetDir = ".";
                }
            } else {
                return usageErr("Invalid sets action (expected list|show): " +
                                res.request.setAction);
            }
            break;
        case CliCommandKind::Serve:
            if (res.request.apiHost.empty()) {
                res.request.apiHost = "127.0.0.1";
            }
            if (res.request.apiPort == 0U) {
                return usageErr("Invalid --port value (expected 1..65535)");
            }
            break;
        case CliCommandKind::Help:
        case CliCommandKind::Version:
            break;
    }

    return res;
}

} // namespace tfm::cli
