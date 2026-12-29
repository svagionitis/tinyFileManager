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
#include "ExactDuplicateFinder.h"
#include "IMediaDecoder.h"
#include "ISubtitleGenerator.h"
#include "MediaDuplicateFinder.h"
#include "MediaFilter.h"
#include "NfoCodec.h"
#include "StillFrameGrabber.h"
#include "SubtitleDownloader.h"
#include "SyncTypes.h"
#include "TreemapLayout.h"

namespace tfm::cli {

namespace {

enum class FlagMatch : std::uint8_t {
    NoMatch = 0U,
    Matched,
    Error
};

struct CmdSpec final {
    std::string_view name;
    CliCommandKind kind;
};

struct BoolFlagSpec final {
    std::string_view flag;
    bool CliRequest::* field;
    bool value;
};

struct StringFlagSpec final {
    std::string_view flag;
    std::string CliRequest::* field;
};

[[nodiscard]] CliParseResult usageErr(std::string msg) {
    CliParseResult res{};
    res.code = CliExitCode::UsageError;
    res.errorMessage = std::move(msg);
    return res;
}

struct ParseCtx final {
    CliParseResult& res;
    const std::vector<std::string>& args;
    std::size_t& idx;

    [[nodiscard]] const std::string* needVal(std::string_view flag) {
        if ((idx + 1U) >= args.size()) {
            res = usageErr("Missing value for " + std::string{flag});
            return nullptr;
        }
        ++idx;
        return &args[idx];
    }

    [[nodiscard]] FlagMatch fail(std::string msg) {
        res = usageErr(std::move(msg));
        return FlagMatch::Error;
    }
};

static constexpr CmdSpec kCommands[]{
    {"init", CliCommandKind::Init},
    {"scan", CliCommandKind::Scan},
    {"nfo", CliCommandKind::Nfo},
    {"rename", CliCommandKind::Rename},
    {"scrape", CliCommandKind::Scrape},
    {"sync", CliCommandKind::Sync},
    {"dup", CliCommandKind::Dup},
    {"usage", CliCommandKind::Usage},
    {"subs", CliCommandKind::Subs},
    {"doctor", CliCommandKind::Doctor},
    {"probe", CliCommandKind::Probe},
    {"artwork", CliCommandKind::Artwork},
    {"trailer", CliCommandKind::Trailer},
    {"filter", CliCommandKind::Filter},
    {"batch", CliCommandKind::Batch},
    {"export", CliCommandKind::Export},
    {"watch", CliCommandKind::Watch},
    {"trakt", CliCommandKind::Trakt},
    {"postprocess", CliCommandKind::PostProcess},
    {"kodi", CliCommandKind::Kodi},
    {"server", CliCommandKind::Server},
    {"sets", CliCommandKind::Sets},
    {"serve", CliCommandKind::Serve},
    {"scraper", CliCommandKind::Scraper},
    {"aspect", CliCommandKind::Aspect},
    {"still", CliCommandKind::Still},
    {"sources", CliCommandKind::Sources},
};

static constexpr BoolFlagSpec kBoolFlags[]{
    {"--json", &CliRequest::jsonOutput, true},
    {"--hash", &CliRequest::computeHash, true},
    {"--probe", &CliRequest::probeMedia, true},
    {"--group-media", &CliRequest::groupMedia, true},
    {"--apply", &CliRequest::applyChanges, true},
    {"--write-nfo", &CliRequest::batchWriteNfo, true},
    {"--overwrite", &CliRequest::subsOverwrite, true},
    {"--hi-suffix", &CliRequest::subsHiSuffix, true},
    {"--clean-empty-dirs", &CliRequest::cleanEmptyDirs, true},
    {"--prefer-textless", &CliRequest::artworkPreferTextless, true},
    {"--clean-temp", &CliRequest::doctorCleanTemp, true},
    {"--lock-data", &CliRequest::nfoLockData, true},
    {"--no-resume", &CliRequest::syncEnableResume, false},
    {"--no-lock", &CliRequest::syncEnableLockfiles, false},
    {"--no-space-check", &CliRequest::syncEnableFreeSpace, false},
};

static constexpr StringFlagSpec kStringFlags[]{
    {"--data-dir", &CliRequest::dataDir},
    {"--root", &CliRequest::targetDir},
    {"--local", &CliRequest::targetDir},
    {"--target", &CliRequest::remoteTarget},
    {"--host", &CliRequest::apiHost},
    {"--out", &CliRequest::exportOutPath},
    {"--ffmpeg", &CliRequest::ffmpegPath},
    {"--gst-launch", &CliRequest::gstLaunchPath},
    {"--yt-dlp", &CliRequest::ytDlpPath},
    {"--lang", &CliRequest::subsLang},
    {"--encoding", &CliRequest::subsEncoding},
    {"--model", &CliRequest::asrModelPath},
    {"--whisper-bin", &CliRequest::asrWhisperBin},
    {"--preset", &CliRequest::renamePresetName},
    {"--template", &CliRequest::templateStr},
    {"--title", &CliRequest::title},
    {"--provider", &CliRequest::provider},
    {"--node", &CliRequest::nodeId},
    {"--url", &CliRequest::artworkUrl},
    {"--stem", &CliRequest::artworkStem},
    {"--kodi-url", &CliRequest::kodiUrl},
    {"--kodi-user", &CliRequest::kodiUser},
    {"--kodi-pass", &CliRequest::kodiPass},
    {"--server-url", &CliRequest::serverUrl},
    {"--server-key", &CliRequest::serverApiKey},
    {"--server-section", &CliRequest::serverSectionId},
    {"--client-id", &CliRequest::traktClientId},
    {"--client-secret", &CliRequest::traktClientSecret},
    {"--device-code", &CliRequest::traktDeviceCode},
};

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

[[nodiscard]] FlagMatch parseU64Flag(std::string_view flag,
                                     ParseCtx& ctx,
                                     std::uint64_t& out) {
    const std::string* v{ctx.needVal(flag)};
    if (v == nullptr) {
        return FlagMatch::Error;
    }
    if (v->empty()) {
        return ctx.fail("Invalid " + std::string{flag} + ": empty");
    }
    std::uint64_t acc{0U};
    constexpr std::uint64_t kMaxVal{std::numeric_limits<std::uint64_t>::max()};
    for (const char ch : *v) {
        if (!tfm::file::isAsciiDigit(ch)) {
            return ctx.fail("Invalid " + std::string{flag} + ": " + *v);
        }
        const std::uint64_t digit{static_cast<std::uint64_t>(ch - '0')};
        if (acc > ((kMaxVal - digit) / 10U)) {
            return ctx.fail("Invalid " + std::string{flag} + " (overflow): " + *v);
        }
        acc = (acc * 10U) + digit;
    }
    out = acc;
    return FlagMatch::Matched;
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
    for (const char ch : v) {
        if (!tfm::file::isAsciiDigit(ch)) {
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

[[nodiscard]] FlagMatch parseScanFlag(std::string_view tok, ParseCtx& ctx) {
    CliRequest& req{ctx.res.request};
    if (tok == "--include-hidden") {
        req.scanSettings.includeHidden = true;
        return FlagMatch::Matched;
    }
    if (tok == "--threads") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (tfm::file::equalsIgnoreCase(*v, "auto")) {
            req.scanSettings.concurrencyMode = tfm::file::ConcurrencyMode::AutoByDevice;
            return FlagMatch::Matched;
        }
        std::uint32_t ops{0U};
        if (!parseBoundedU32(*v, tfm::file::ScanSettings::kMinParallelOps,
                             tfm::file::ScanSettings::kMaxParallelOps, ops)) {
            return ctx.fail("Invalid --threads: " + *v);
        }
        req.scanSettings.concurrencyMode = tfm::file::ConcurrencyMode::Fixed;
        req.scanSettings.fixedParallelOps = ops;
        return FlagMatch::Matched;
    }
    if (tok == "--device-threads") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        const std::size_t eq{v->find('=')};
        std::uint32_t ops{0U};
        if (eq == std::string::npos || eq == 0U ||
            !parseBoundedU32(std::string_view{*v}.substr(eq + 1U),
                             tfm::file::ScanSettings::kMinParallelOps,
                             tfm::file::ScanSettings::kMaxParallelOps, ops) ||
            !req.scanSettings.setDeviceOverride(
                std::string_view{*v}.substr(0U, eq), ops)) {
            return ctx.fail("Invalid --device-threads (expected id=1..64): " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--compare") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (!parseCompare(*v, req.scanSettings.compareVariant)) {
            return ctx.fail("Invalid --compare: " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--mtime-tolerance") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        std::uint32_t ms{0U};
        if (!parseBoundedU32(*v, 0U,
                             static_cast<std::uint32_t>(
                                 tfm::file::ScanSettings::kMaxMtimeToleranceMs),
                             ms)) {
            return ctx.fail("Invalid --mtime-tolerance: " + *v);
        }
        req.scanSettings.mtimeToleranceMs = static_cast<std::int64_t>(ms);
        return FlagMatch::Matched;
    }
    if (tok == "--max-depth") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        std::uint32_t depth{0U};
        if (!parseBoundedU32(*v, 0U,
                             static_cast<std::uint32_t>(tfm::file::ScanSettings::kMaxDepthLimit),
                             depth)) {
            return ctx.fail("Invalid --max-depth: " + *v);
        }
        req.scanSettings.maxDepth = static_cast<std::size_t>(depth);
        return FlagMatch::Matched;
    }
    if (tok == "--ignore") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        req.scanSettings.ignoreGlobs.push_back(*v);
        return FlagMatch::Matched;
    }
    if (tok == "--type") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (!parseLibraryKind(*v, req.libraryKind)) {
            return ctx.fail("Invalid --type: " + *v);
        }
        return FlagMatch::Matched;
    }
    return FlagMatch::NoMatch;
}

[[nodiscard]] FlagMatch parseSyncFlag(std::string_view tok, ParseCtx& ctx) {
    CliRequest& req{ctx.res.request};
    if (tok == "--min-size") {
        std::uint64_t acc{0U};
        const FlagMatch m{parseU64Flag(tok, ctx, acc)};
        if (m != FlagMatch::Matched) {
            return m;
        }
        if (req.command == CliCommandKind::Sync) {
            req.syncFilter.minSizeBytes = acc;
        } else {
            req.dupMinBytes = acc;
        }
        return FlagMatch::Matched;
    }
    if (tok == "--max-size") {
        std::uint64_t acc{0U};
        const FlagMatch m{parseU64Flag(tok, ctx, acc)};
        if (m != FlagMatch::Matched) {
            return m;
        }
        req.syncFilter.maxSizeBytes = acc;
        return FlagMatch::Matched;
    }
    if (tok == "--include") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        req.syncFilter.includePatterns.push_back(*v);
        return FlagMatch::Matched;
    }
    if (tok == "--exclude") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        req.syncFilter.excludePatterns.push_back(*v);
        return FlagMatch::Matched;
    }
    if (tok == "--max-age-days") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        std::uint32_t d{0U};
        if (!parseBoundedU32(*v, 1U, 36500U, d)) {
            return ctx.fail("Invalid --max-age-days: " + *v);
        }
        req.syncFilter.timeSpanUnit = tfm::sync::TimeSpanUnit::Days;
        req.syncFilter.timeSpanValue = d;
        return FlagMatch::Matched;
    }
    if (tok == "--max-age-hours") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        std::uint32_t h{0U};
        if (!parseBoundedU32(*v, 1U, 876000U, h)) {
            return ctx.fail("Invalid --max-age-hours: " + *v);
        }
        req.syncFilter.timeSpanUnit = tfm::sync::TimeSpanUnit::Hours;
        req.syncFilter.timeSpanValue = h;
        return FlagMatch::Matched;
    }
    if (tok == "--bandwidth-mbps") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        std::uint32_t mbps{0U};
        if (!parseBoundedU32(*v, 0U, 10000U, mbps)) {
            return ctx.fail("Invalid --bandwidth-mbps (expected 0..10000): " + *v);
        }
        req.syncBandwidthBps = static_cast<std::uint64_t>(mbps) * 1024ULL * 1024ULL;
        return FlagMatch::Matched;
    }
    if (tok == "--chunk-kb") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        std::uint32_t kb{0U};
        if (!parseBoundedU32(*v, 4U, 4096U, kb)) {
            return ctx.fail("Invalid --chunk-kb (expected 4..4096): " + *v);
        }
        req.syncChunkBytes = static_cast<std::size_t>(kb) * 1024U;
        return FlagMatch::Matched;
    }
    if (tok == "--lock-stale-sec") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        std::uint32_t sec{0U};
        if (!parseBoundedU32(*v, 0U, 86400U, sec)) {
            return ctx.fail("Invalid --lock-stale-sec (expected 0..86400): " + *v);
        }
        req.syncLockStaleMs = static_cast<std::int64_t>(sec) * 1000LL;
        return FlagMatch::Matched;
    }
    if (tok == "--space-margin-mb") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        std::uint32_t mb{0U};
        if (!parseBoundedU32(*v, 0U, 1048576U, mb)) {
            return ctx.fail("Invalid --space-margin-mb (expected 0..1048576): " + *v);
        }
        req.syncSpaceMarginBytes = static_cast<std::uint64_t>(mb) * 1024ULL * 1024ULL;
        return FlagMatch::Matched;
    }
    if (tok == "--transport") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (!parseTransport(*v, req.transport)) {
            return ctx.fail("Invalid --transport: " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--variant") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (!parseVariant(*v, req.syncVariant)) {
            return ctx.fail("Invalid --variant: " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--conflict") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (req.command == CliCommandKind::Trakt) {
            if (!tfm::scraper::TraktSyncClient::parseConflict(*v, req.traktOpts.conflictPolicy)) {
                return ctx.fail("Invalid Trakt --conflict (expected merge|remote|local): " + *v);
            }
            return FlagMatch::Matched;
        }
        if (!parseConflict(*v, req.conflictPolicy)) {
            return ctx.fail("Invalid --conflict: " + *v);
        }
        return FlagMatch::Matched;
    }
    return FlagMatch::NoMatch;
}

[[nodiscard]] FlagMatch parseDupUsageFlag(std::string_view tok, ParseCtx& ctx) {
    CliRequest& req{ctx.res.request};
    if (tok == "--include-empty") {
        req.dupEmptyPolicy = tfm::file::EmptyFilePolicy::GroupEmpty;
        req.dupMinBytes = 0U;
        return FlagMatch::Matched;
    }
    if (tok == "--include-hardlinks") {
        req.dupHardlinkPolicy = tfm::file::HardlinkPolicy::IncludeSameInode;
        return FlagMatch::Matched;
    }
    if (tok == "--verify") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (!tfm::file::parseCompareStrategy(*v, req.dupVerify)) {
            return ctx.fail("Invalid --verify (expected byte|hash-verify|hash): " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--threshold") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        try {
            std::size_t pos{0U};
            const float val{std::stof(*v, &pos)};
            if (pos != v->size() || !std::isfinite(val) || val < 0.10F || val > 1.0F) {
                return ctx.fail("Invalid --threshold (expected 0.10..1.0): " + *v);
            }
            req.dupThreshold = val;
        } catch (...) {
            return ctx.fail("Invalid --threshold (expected 0.10..1.0): " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--decoder") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (!tfm::media::parseDecoderBackend(*v, req.dupDecoder)) {
            return ctx.fail("Invalid --decoder: " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--layout") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (!tfm::file::TreemapLayout::parseAlgo(*v, req.usageAlgo)) {
            return ctx.fail("Invalid --layout: " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--depth") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        std::uint32_t d{0U};
        if (!parseBoundedU32(*v, tfm::file::LayoutOptions::kMinDepth,
                             tfm::file::LayoutOptions::kMaxDepth, d)) {
            return ctx.fail("Invalid --depth (expected 1..16): " + *v);
        }
        req.usageDepth = static_cast<std::uint16_t>(d);
        return FlagMatch::Matched;
    }
    if (tok == "--top") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        std::uint32_t t{0U};
        if (!parseBoundedU32(*v, 1U, 500U, t)) {
            return ctx.fail("Invalid --top (expected 1..500): " + *v);
        }
        req.usageTop = t;
        return FlagMatch::Matched;
    }
    return FlagMatch::NoMatch;
}

[[nodiscard]] FlagMatch parseSubsFlag(std::string_view tok, ParseCtx& ctx) {
    CliRequest& req{ctx.res.request};
    if (tok == "--api-key") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (req.command == CliCommandKind::Subs) {
            req.subsApiKey = *v;
        } else {
            req.apiKey = *v;
        }
        return FlagMatch::Matched;
    }
    if (tok == "--translate") {
        req.asrTaskMode = tfm::media::AsrTaskMode::TranslateToEnglish;
        return FlagMatch::Matched;
    }
    if (tok == "--mode") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (req.command == CliCommandKind::Aspect) {
            if (tfm::file::equalsIgnoreCase(*v, "fast")) {
                req.aspectMode = tfm::media::AspectDetectMode::Fast;
            } else if (tfm::file::equalsIgnoreCase(*v, "balanced")) {
                req.aspectMode = tfm::media::AspectDetectMode::Balanced;
            } else if (tfm::file::equalsIgnoreCase(*v, "thorough")) {
                req.aspectMode = tfm::media::AspectDetectMode::Thorough;
            } else {
                return ctx.fail("Invalid --mode for aspect (expected fast|balanced|thorough): " + *v);
            }
            return FlagMatch::Matched;
        }
        if (req.command == CliCommandKind::Trailer) {
            if (tfm::file::equalsIgnoreCase(*v, "strm")) {
                req.trailerMode = tfm::scraper::TrailerSaveMode::StrmLink;
            } else if (tfm::file::equalsIgnoreCase(*v, "direct")) {
                req.trailerMode = tfm::scraper::TrailerSaveMode::DirectDownload;
            } else if (tfm::file::equalsIgnoreCase(*v, "yt-dlp") ||
                       tfm::file::equalsIgnoreCase(*v, "ytdlp")) {
                req.trailerMode = tfm::scraper::TrailerSaveMode::ExternalYtDlp;
            } else {
                return ctx.fail("Invalid --mode for trailer (expected strm|direct|yt-dlp): " + *v);
            }
            return FlagMatch::Matched;
        }
        if (!tfm::scraper::SubtitleDownloader::parseSearchMode(*v, req.subsMode)) {
            return ctx.fail("Invalid --mode (expected auto|hash|name): " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--hi") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (!tfm::scraper::SubtitleDownloader::parseHiPolicy(*v, req.subsHiPolicy)) {
            return ctx.fail("Invalid --hi (expected include|exclude|only): " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--season") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (!parseU16(*v, req.subsSeason)) {
            return ctx.fail("Invalid --season: " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--episode") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (!parseU16(*v, req.subsEpisode)) {
            return ctx.fail("Invalid --episode: " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--backend") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (req.command == CliCommandKind::Aspect) {
            if (!tfm::media::AspectRatioDetector::parseAspectBackend(*v, req.aspectBackend)) {
                return ctx.fail("Invalid --backend for aspect: " + *v);
            }
            return FlagMatch::Matched;
        }
        if (req.command == CliCommandKind::Still) {
            if (!tfm::media::StillFrameGrabber::parseStillBackend(*v, req.stillBackend)) {
                return ctx.fail("Invalid --backend for still: " + *v);
            }
            return FlagMatch::Matched;
        }
        if (!tfm::media::parseAsrBackend(*v, req.asrBackend)) {
            return ctx.fail("Invalid --backend (expected auto|whisper|whisper-cli|none): " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--chunk-sec") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (!parseBoundedU32(*v, 0U, 60U, req.asrChunkSec)) {
            return ctx.fail("Invalid --chunk-sec (expected 0..60): " + *v);
        }
        return FlagMatch::Matched;
    }
    return FlagMatch::NoMatch;
}

[[nodiscard]] FlagMatch parseFilterFlag(std::string_view tok, ParseCtx& ctx) {
    CliRequest& req{ctx.res.request};
    if (tok == "--duplicates") {
        req.filterCriteria.isDuplicate = tfm::media::TriFilter::OnlyYes;
        return FlagMatch::Matched;
    }
    if (tok == "--missing") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (tfm::file::equalsIgnoreCase(*v, "nfo")) {
            req.filterCriteria.hasNfo = tfm::media::TriFilter::OnlyNo;
        } else if (tfm::file::equalsIgnoreCase(*v, "art") ||
                   tfm::file::equalsIgnoreCase(*v, "artwork")) {
            req.filterCriteria.hasArtwork = tfm::media::TriFilter::OnlyNo;
        } else if (tfm::file::equalsIgnoreCase(*v, "sub") ||
                   tfm::file::equalsIgnoreCase(*v, "subs") ||
                   tfm::file::equalsIgnoreCase(*v, "subtitles")) {
            req.filterCriteria.hasSubtitles = tfm::media::TriFilter::OnlyNo;
        } else if (tfm::file::equalsIgnoreCase(*v, "trailer")) {
            req.filterCriteria.hasTrailer = tfm::media::TriFilter::OnlyNo;
        } else if (tfm::file::equalsIgnoreCase(*v, "set") ||
                   tfm::file::equalsIgnoreCase(*v, "movieset")) {
            req.filterCriteria.hasMovieSet = tfm::media::TriFilter::OnlyNo;
        } else {
            return ctx.fail("Invalid --missing (expected nfo|artwork|subs|trailer|set): " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--watched") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (tfm::file::equalsIgnoreCase(*v, "yes") || tfm::file::equalsIgnoreCase(*v, "true")) {
            req.filterCriteria.watched = tfm::media::TriFilter::OnlyYes;
        } else if (tfm::file::equalsIgnoreCase(*v, "no") || tfm::file::equalsIgnoreCase(*v, "false")) {
            req.filterCriteria.watched = tfm::media::TriFilter::OnlyNo;
        } else {
            return ctx.fail("Invalid --watched (expected yes|no): " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--year-min") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        std::uint32_t y{0U};
        if (!parseBoundedU32(*v, 1888U, 2150U, y)) {
            return ctx.fail("Invalid --year-min (expected 1888..2150): " + *v);
        }
        req.filterCriteria.minYear = static_cast<std::uint16_t>(y);
        return FlagMatch::Matched;
    }
    if (tok == "--year-max") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        std::uint32_t y{0U};
        if (!parseBoundedU32(*v, 1888U, 2150U, y)) {
            return ctx.fail("Invalid --year-max (expected 1888..2150): " + *v);
        }
        req.filterCriteria.maxYear = static_cast<std::uint16_t>(y);
        return FlagMatch::Matched;
    }
    if (tok == "--res") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (!tfm::media::MediaFilter::parseResFilter(*v, req.filterCriteria.resolution)) {
            return ctx.fail("Invalid --res: " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--hdr") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (!tfm::media::MediaFilter::parseHdrFilter(*v, req.filterCriteria.hdr)) {
            return ctx.fail("Invalid --hdr: " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--codec" || tok == "--genre" || tok == "--tag" ||
        tok == "--cert" || tok == "--studio" || tok == "--set") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (tok == "--codec") {
            req.filterCriteria.videoCodec = *v;
        } else if (tok == "--genre") {
            req.filterCriteria.genre = *v;
        } else if (tok == "--tag") {
            req.filterCriteria.tag = *v;
        } else if (tok == "--cert") {
            req.filterCriteria.certification = *v;
        } else if (tok == "--studio") {
            req.filterCriteria.studio = *v;
        } else {
            req.filterCriteria.movieSet = *v;
        }
        return FlagMatch::Matched;
    }
    if (tok == "--source") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        const tfm::media::MediaSource ms{tfm::media::parseMediaSource(*v)};
        if (ms == tfm::media::MediaSource::Unknown) {
            return ctx.fail("Invalid --source: " + *v);
        }
        req.filterCriteria.mediaSource = ms;
        return FlagMatch::Matched;
    }
    if (tok == "--datasource") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        std::uint32_t dsId{0U};
        if (!parseBoundedU32(*v, 1U, 1000000000U, dsId)) {
            return ctx.fail("Invalid --datasource (expected >= 1): " + *v);
        }
        req.filterCriteria.dataSourceId = static_cast<std::uint64_t>(dsId);
        return FlagMatch::Matched;
    }
    if (tok == "--query") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        tfm::media::MediaFilter::parseQueryExpr(*v, req.filterCriteria);
        return FlagMatch::Matched;
    }
    return FlagMatch::NoMatch;
}

[[nodiscard]] FlagMatch parseBatchNfoFlag(std::string_view tok, ParseCtx& ctx) {
    CliRequest& req{ctx.res.request};
    if (tok == "--dry-run") {
        req.applyChanges = false;
        req.traktOpts.dryRun = true;
        return FlagMatch::Matched;
    }
    if (tok == "--mark-watched") {
        req.batchPatch.watchedEdit = tfm::media::WatchedEdit::MarkWatched;
        return FlagMatch::Matched;
    }
    if (tok == "--mark-unwatched") {
        req.batchPatch.watchedEdit = tfm::media::WatchedEdit::MarkUnwatched;
        return FlagMatch::Matched;
    }
    if (tok == "--fill-empty") {
        req.scrapeOverwriteMode = tfm::scraper::OverwriteMode::FillEmptyOnly;
        return FlagMatch::Matched;
    }
    if (tok == "--add-genre" || tok == "--remove-genre") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        req.batchPatch.genresMode = (tok == "--add-genre") ? tfm::media::ListEditMode::Add
                                                           : tfm::media::ListEditMode::Remove;
        req.batchPatch.genres.push_back(*v);
        return FlagMatch::Matched;
    }
    if (tok == "--add-tag" || tok == "--remove-tag") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        req.batchPatch.tagsMode = (tok == "--add-tag") ? tfm::media::ListEditMode::Add
                                                       : tfm::media::ListEditMode::Remove;
        req.batchPatch.tags.push_back(*v);
        return FlagMatch::Matched;
    }
    if (tok == "--rating") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        float parsedVal{0.0F};
        try {
            std::size_t consumed{0U};
            parsedVal = std::stof(*v, &consumed);
            if (consumed != v->size()) {
                return ctx.fail("Invalid --rating (expected 0.0..10.0): " + *v);
            }
        } catch (...) {
            return ctx.fail("Invalid --rating (expected 0.0..10.0): " + *v);
        }
        const auto score{tfm::media::RatingScore::create(parsedVal)};
        if (!score.has_value()) {
            return ctx.fail("Invalid --rating out of range [0.0, 10.0]: " + *v);
        }
        req.batchPatch.ratingEdit = tfm::media::RatingEdit::Set;
        req.batchPatch.ratingScore = *score;
        return FlagMatch::Matched;
    }
    if (tok == "--format") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (req.command == CliCommandKind::Still) {
            if (tfm::file::equalsIgnoreCase(*v, "jpg") || tfm::file::equalsIgnoreCase(*v, "jpeg")) {
                req.stillFormat = tfm::media::StillImageFormat::Jpeg;
            } else if (tfm::file::equalsIgnoreCase(*v, "png")) {
                req.stillFormat = tfm::media::StillImageFormat::Png;
            } else {
                return ctx.fail("Invalid --format for still (expected jpg|png): " + *v);
            }
            return FlagMatch::Matched;
        }
        if (!tfm::media::CatalogExporter::parseFormat(*v, req.exportFormat)) {
            return ctx.fail("Invalid --format (expected csv|html|md|json|custom): " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--kind") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (req.command == CliCommandKind::Dup) {
            if (tfm::file::equalsIgnoreCase(*v, "all")) {
                req.dupMediaFilter = tfm::media::MediaDupFilter::All;
            } else if (tfm::file::equalsIgnoreCase(*v, "video")) {
                req.dupMediaFilter = tfm::media::MediaDupFilter::VideoOnly;
            } else if (tfm::file::equalsIgnoreCase(*v, "audio")) {
                req.dupMediaFilter = tfm::media::MediaDupFilter::AudioOnly;
            } else {
                return ctx.fail("Invalid --kind (expected all|video|audio): " + *v);
            }
            return FlagMatch::Matched;
        }
        if ((req.command == CliCommandKind::Export) || (req.command == CliCommandKind::Sources)) {
            if (!parseLibraryKind(*v, req.libraryKind)) {
                return ctx.fail("Invalid --kind (expected files|movies|tv|music): " + *v);
            }
            return FlagMatch::Matched;
        }
        if (!parseNfoKind(*v, req.nfoKind)) {
            return ctx.fail("Invalid --kind: " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--dialect") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (!tfm::media::NfoCodec::parseDialect(*v, req.nfoDialect)) {
            return ctx.fail("Invalid --dialect (expected kodi|kodi-legacy|jellyfin|emby|plex|mediaportal): " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--nfo-names") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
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
                    return ctx.fail("Invalid --nfo-names entry: " + std::string{part});
                }
                parsedNames.push_back(fnKind);
            }
            if (comma == std::string::npos) {
                break;
            }
            pos = comma + 1U;
        }
        if (parsedNames.empty()) {
            return ctx.fail("--nfo-names requires at least one valid filename policy");
        }
        req.nfoNamingPolicy.movieFilenames = std::move(parsedNames);
        return FlagMatch::Matched;
    }
    if (tok == "--disc-nfo") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (!tfm::media::NfoNamingPolicy::parsePlacement(*v, req.nfoNamingPolicy.discPlacement)) {
            return ctx.fail("Invalid --disc-nfo (expected disc-subfolder|movie-root): " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--year") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (!parseU16(*v, req.year)) {
            return ctx.fail("Invalid --year: " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--art-kind") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (!tfm::scraper::ArtworkDownloader::parseArtworkKind(*v, req.artworkKind)) {
            return ctx.fail("Invalid --art-kind: " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--recover") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        req.doctorRecover = true;
        if (tfm::file::equalsIgnoreCase(*v, "rollback")) {
            req.doctorRecoverMode = tfm::file::JournalRecoveryMode::Rollback;
        } else if (tfm::file::equalsIgnoreCase(*v, "resume")) {
            req.doctorRecoverMode = tfm::file::JournalRecoveryMode::Resume;
        } else {
            return ctx.fail("Invalid --recover (expected rollback|resume): " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--fields") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        tfm::scraper::ScrapeFieldMask mask{tfm::scraper::ScrapeFieldMask::none()};
        std::size_t pos{0U};
        while (pos <= v->size()) {
            const std::size_t comma{v->find(',', pos)};
            const std::string_view part{
                (comma == std::string::npos) ? std::string_view{*v}.substr(pos)
                                             : std::string_view{*v}.substr(pos, comma - pos)};
            if (!part.empty() && !mask.setByKey(part, true)) {
                return ctx.fail("Unknown --fields key: " + std::string{part});
            }
            if (comma == std::string::npos) {
                break;
            }
            pos = comma + 1U;
        }
        if (!mask.anySelected()) {
            return ctx.fail("--fields requires at least one valid field key");
        }
        req.scrapeMask = mask;
        return FlagMatch::Matched;
    }
    return FlagMatch::NoMatch;
}

[[nodiscard]] FlagMatch parseMediaExtFlag(std::string_view tok, ParseCtx& ctx) {
    CliRequest& req{ctx.res.request};
    if (tok == "--no-collection") {
        req.traktOpts.syncCollection = false;
        return FlagMatch::Matched;
    }
    if (tok == "--no-watched") {
        req.traktOpts.syncWatched = false;
        return FlagMatch::Matched;
    }
    if (tok == "--no-ratings") {
        req.traktOpts.syncRatings = false;
        return FlagMatch::Matched;
    }
    if (tok == "--port") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        std::uint32_t port{0U};
        if (!parseBoundedU32(*v, 1U, 65535U, port)) {
            return ctx.fail("Invalid --port value (expected 1..65535): " + *v);
        }
        req.apiPort = static_cast<std::uint16_t>(port);
        return FlagMatch::Matched;
    }
    if (tok == "--luma-limit") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        std::uint32_t lim{0U};
        if (!parseBoundedU32(*v, 0U, 255U, lim)) {
            return ctx.fail("Invalid --luma-limit (expected 0..255): " + *v);
        }
        req.aspectLumaLimit = static_cast<std::uint8_t>(lim);
        return FlagMatch::Matched;
    }
    if (tok == "--at-ms") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        std::uint32_t ms{0U};
        if (!parseBoundedU32(*v, 0U, 86400000U, ms)) {
            return ctx.fail("Invalid --at-ms: " + *v);
        }
        req.stillAtMs = static_cast<std::uint64_t>(ms);
        req.stillHasAtMs = true;
        return FlagMatch::Matched;
    }
    if (tok == "--count") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        std::uint32_t cnt{0U};
        if (!parseBoundedU32(*v, 1U, 20U, cnt)) {
            return ctx.fail("Invalid --count (expected 1..20): " + *v);
        }
        req.stillCount = static_cast<std::size_t>(cnt);
        return FlagMatch::Matched;
    }
    if (tok == "--max-width") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (!parseBoundedU32(*v, 0U, 15360U, req.stillMaxWidth)) {
            return ctx.fail("Invalid --max-width: " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--max-height") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (!parseBoundedU32(*v, 0U, 8640U, req.stillMaxHeight)) {
            return ctx.fail("Invalid --max-height: " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--quality") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        std::uint32_t q{0U};
        if (!parseBoundedU32(*v, 1U, 100U, q)) {
            return ctx.fail("Invalid --quality (expected 1..100): " + *v);
        }
        req.stillQuality = static_cast<std::uint8_t>(q);
        return FlagMatch::Matched;
    }
    if (tok == "--debounce-ms") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (!parseBoundedU32(*v, 100U, 60000U, req.watchDebounceMs)) {
            return ctx.fail("Invalid --debounce-ms (expected 100..60000): " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--max-events") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (!parseBoundedU32(*v, 1U, 100000U, req.watchMaxEvents)) {
            return ctx.fail("Invalid --max-events: " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--timeout-ms") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (!parseBoundedU32(*v, 50U, 86400000U, req.watchTimeoutMs)) {
            return ctx.fail("Invalid --timeout-ms: " + *v);
        }
        return FlagMatch::Matched;
    }
    if (tok == "--direction") {
        const std::string* v{ctx.needVal(tok)};
        if (v == nullptr) {
            return FlagMatch::Error;
        }
        if (!tfm::scraper::TraktSyncClient::parseDirection(*v, req.traktOpts.direction)) {
            return ctx.fail("Invalid --direction (expected both|pull|push): " + *v);
        }
        return FlagMatch::Matched;
    }
    return FlagMatch::NoMatch;
}

[[nodiscard]] FlagMatch parseFlag(std::string_view tok, ParseCtx& ctx) {
    CliRequest& req{ctx.res.request};
    for (const BoolFlagSpec& spec : kBoolFlags) {
        if (tok == spec.flag) {
            req.*(spec.field) = spec.value;
            return FlagMatch::Matched;
        }
    }
    for (const StringFlagSpec& spec : kStringFlags) {
        if (tok == spec.flag) {
            const std::string* v{ctx.needVal(tok)};
            if (v == nullptr) {
                return FlagMatch::Error;
            }
            req.*(spec.field) = *v;
            return FlagMatch::Matched;
        }
    }
    using HelperFn = FlagMatch (*)(std::string_view, ParseCtx&);
    static constexpr HelperFn kHelpers[]{
        parseScanFlag,
        parseSyncFlag,
        parseDupUsageFlag,
        parseSubsFlag,
        parseFilterFlag,
        parseBatchNfoFlag,
        parseMediaExtFlag,
    };
    for (const HelperFn fn : kHelpers) {
        const FlagMatch m{fn(tok, ctx)};
        if (m != FlagMatch::NoMatch) {
            return m;
        }
    }
    return FlagMatch::NoMatch;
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

    bool cmdFound{false};
    for (const CmdSpec& spec : kCommands) {
        if (cmd == spec.name) {
            res.request.command = spec.kind;
            cmdFound = true;
            break;
        }
    }
    if (!cmdFound) {
        return usageErr("Unknown command: " + std::string{cmd});
    }

    std::vector<std::string> positionals{};
    for (std::size_t i{1U}; i < args.size(); ++i) {
        const std::string_view tok{args[i]};
        ParseCtx ctx{res, args, i};
        const FlagMatch m{parseFlag(tok, ctx)};
        if (m == FlagMatch::Error) {
            return res;
        }
        if (m == FlagMatch::Matched) {
            continue;
        }
        if (!tok.empty() && (tok[0U] == '-')) {
            return usageErr("Unknown flag: " + std::string{tok});
        }
        positionals.push_back(std::string{tok});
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
        case CliCommandKind::Scraper:
            if (positionals.empty()) {
                return usageErr("Expected `scraper <list|show|set|reset|doctor> [...]`");
            }
            res.request.scraperAction = positionals[0U];
            if (res.request.scraperAction == "list" || res.request.scraperAction == "pins") {
                break;
            }
            if (res.request.scraperAction == "retry") {
                if (positionals.size() < 2U ||
                    (positionals[1U] != "list" && positionals[1U] != "prune" &&
                     positionals[1U] != "run")) {
                    return usageErr("`scraper retry` requires `list`, `prune`, or `run`");
                }
                res.request.scraperKey = positionals[1U];
                break;
            }
            if (res.request.scraperAction == "cache") {
                if (positionals.size() < 2U ||
                    (positionals[1U] != "status" && positionals[1U] != "prune" &&
                     positionals[1U] != "clear")) {
                    return usageErr("`scraper cache` requires `status`, `prune`, or `clear`");
                }
                res.request.scraperKey = positionals[1U];
                break;
            }
            if (res.request.scraperAction == "prov") {
                if (positionals.size() < 4U ||
                    (positionals[1U] != "show" && positionals[1U] != "lock" &&
                     positionals[1U] != "unlock" && positionals[1U] != "clear")) {
                    return usageErr("`scraper prov` requires `show|lock|unlock|clear <kind> <id> [field]`");
                }
                res.request.scraperKey = positionals[1U];
                res.request.scraperMediaKind = positionals[2U];
                res.request.scraperExternalId = positionals[3U];
                if (res.request.scraperKey == "lock" || res.request.scraperKey == "unlock") {
                    if (positionals.size() < 5U) {
                        return usageErr("`scraper prov lock|unlock` requires `<field>`");
                    }
                    res.request.scraperValue = positionals[4U];
                }
                break;
            }
            if (res.request.scraperAction == "doctor") {
                if (positionals.size() >= 2U) {
                    res.request.scraperProviderId = positionals[1U];
                }
                break;
            }
            if (res.request.scraperAction == "pin" || res.request.scraperAction == "reject") {
                if (positionals.size() < 5U || positionals[1U].empty() ||
                    positionals[2U].empty() || positionals[3U].empty() ||
                    positionals[4U].empty()) {
                    return usageErr("`scraper " + res.request.scraperAction +
                                    "` requires <kind> <title> <provider> <extId>");
                }
                res.request.scraperMediaKind = positionals[1U];
                res.request.scraperTitle = positionals[2U];
                res.request.scraperProviderId = positionals[3U];
                res.request.scraperExternalId = positionals[4U];
                break;
            }
            if (res.request.scraperAction == "unpin") {
                if (positionals.size() < 3U || positionals[1U].empty() ||
                    positionals[2U].empty()) {
                    return usageErr("`scraper unpin` requires <kind> <title>");
                }
                res.request.scraperMediaKind = positionals[1U];
                res.request.scraperTitle = positionals[2U];
                break;
            }
            if (res.request.scraperAction == "show" || res.request.scraperAction == "reset") {
                if (positionals.size() < 2U || positionals[1U].empty()) {
                    return usageErr("`scraper " + res.request.scraperAction +
                                    "` requires <providerId>");
                }
                res.request.scraperProviderId = positionals[1U];
            } else if (res.request.scraperAction == "set") {
                if (positionals.size() < 4U || positionals[1U].empty() ||
                    positionals[2U].empty()) {
                    return usageErr("`scraper set` requires <providerId> <key> <value>");
                }
                res.request.scraperProviderId = positionals[1U];
                res.request.scraperKey = positionals[2U];
                res.request.scraperValue = positionals[3U];
            } else {
                return usageErr("Invalid scraper action (expected list|show|set|reset|doctor|pin|unpin|reject|pins|retry|cache|prov): " +
                                res.request.scraperAction);
            }
            break;
        case CliCommandKind::Help:
        case CliCommandKind::Version:
            break;
    }

    return res;
}

} // namespace tfm::cli
