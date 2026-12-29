/// @file CliAppScrape.cpp
/// @brief Scrape CliApp commands: artwork, trailer, trakt, postprocess.
#include "CliApp.h"
#include "CliAppHelpers.h"

#include "KodiRpcClient.h"
#include "MediaServerRefresh.h"

#include <cstddef>
#include <cstdint>

#include <chrono>
#include <csignal>
#include <memory>
#include <mutex>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "ActorThumbCache.h"
#include "ArtworkDownloader.h"
#include "AsciiUtils.h"
#include "BatchMediaRunner.h"
#include "BatchRetryRunner.h"
#include "BoundedApiJobQueue.h"
#include "BuiltinMediaProbe.h"
#include "CatalogExporter.h"
#include "FieldProvenance.h"
#include "ICatalogStore.h"
#include "NullHttpClient.h"
#include "SqliteCatalogStore.h"
#include "SqliteResponseCacheStore.h"
#include "MediaBadgeFormatter.h"
#include "MediaFilter.h"
#include "CancelToken.h"
#include "CliOutput.h"
#include "CliParser.h"
#include "ContentHasher.h"
#include "DisplayFormat.h"
#include "DiskUsageTree.h"
#include "ExactDuplicateFinder.h"
#include "HttpApiRouter.h"
#include "HttpApiServer.h"
#include "TreemapLayout.h"
#include "FileScanner.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "ICatalogStore.h"
#include "IMediaDecoder.h"
#include "ISubtitleGenerator.h"
#include "LibraryWorkspace.h"
#include "LocalFolderSyncChannel.h"
#include "MatchPinStore.h"
#include "PlatformPaths.h"
#include "SqliteCatalogStore.h"
#include "SrtCodec.h"
#include "MediaDuplicateFinder.h"
#include "MediaEntities.h"
#include "MediaFingerprinter.h"
#include "MovieSetGrouper.h"
#include "MediaLibraryIndexer.h"
#include "MediaScanSettings.h"
#include "MediaValueObjects.h"
#include "NfoCodec.h"
#include "OpenSubtitlesHash.h"
#include "OsFileWatcher.h"
#include "ProcessPipe.h"
#include "RenameJournal.h"
#include "RenamerEngine.h"
#include "RenamerPresets.h"
#include "ScraperConfigSchema.h"
#include "ScraperConfigStore.h"
#include "ScraperDoctor.h"
#include "ScraperRegistry.h"
#include "ScraperValueObjects.h"
#include "TempFileCleaner.h"
#include "AspectRatioDetector.h"
#include "BatchRetryQueue.h"
#include "CompositeMediaProbe.h"
#include "StillFrameGrabber.h"
#include "SubtitleDownloader.h"
#include "SyncEngine.h"
#include "SyncTypes.h"
#include "SyncValueObjects.h"
#include "WatchDebouncer.h"


namespace tfm::cli {
CliExitCode CliApp::runArtwork(const CliRequest& req) {
    if (req.artworkAction == ArtworkAction::Actors) {
        if (httpClient_ == nullptr) {
            err_ << "Error: No HTTP client configured for actor headshot caching\n";
            return CliExitCode::RuntimeError;
        }
        tfm::file::ScanOptions scanOpts{};
        tfm::file::CancelToken cancel{};
        std::vector<tfm::file::ScannedEntry> entries{};
        if (tfm::file::FileScanner::scan(fs_, req.targetDir, scanOpts, cancel, entries) !=
            tfm::file::FileError::Ok) {
            err_ << "Scan failed for artwork actors root: " << req.targetDir << "\n";
            return CliExitCode::RuntimeError;
        }
        tfm::media::MediaScanSettings mCfg{};
        mCfg.parseNfoOnScan = true;
        mCfg.probeMediaOnScan = false;
        std::vector<tfm::media::Movie> movies{
            tfm::media::MediaLibraryIndexer::indexMovies(
                fs_, tfm::media::MediaId{1U}, req.targetDir, entries, mCfg)};
        tfm::scraper::ActorCacheOptions opts{};
        opts.overwriteExisting = req.subsOverwrite;
        std::size_t totalDownloaded{0U};
        std::size_t totalSkipped{0U};
        std::size_t totalFailed{0U};
        for (tfm::media::Movie& m : movies) {
            const tfm::scraper::ActorCacheReport rep{
                tfm::scraper::ActorThumbCache::cacheMovieActors(
                    *httpClient_, fs_, req.targetDir, m, opts, cancel)};
            totalDownloaded += rep.downloaded;
            totalSkipped += rep.skippedExisting;
            totalFailed += rep.failed;
        }
        if (req.jsonOutput) {
            out_ << "{\"movies\":" << movies.size()
                 << ",\"downloaded\":" << totalDownloaded
                 << ",\"skipped\":" << totalSkipped
                 << ",\"failed\":" << totalFailed << "}\n";
        } else {
            out_ << "Actor headshots: downloaded=" << totalDownloaded
                 << " skipped=" << totalSkipped
                 << " failed=" << totalFailed << "\n";
        }
        return CliExitCode::Ok;
    }

    tfm::scraper::ArtworkNamingConfig cfg{};
    const std::string tmpl{req.templateStr.empty()
                               ? tfm::scraper::ArtworkDownloader::selectTemplate(
                                     cfg, req.artworkKind, tfm::scraper::ScraperMediaKind::Movie)
                               : req.templateStr};
    std::string rendered{};
    if (tfm::scraper::ArtworkDownloader::renderName(
            tmpl, req.artworkStem, req.artworkKind, req.subsLang, "jpg", 0U, rendered) !=
        tfm::scraper::ArtworkError::Ok) {
        err_ << "Invalid artwork naming template\n";
        return CliExitCode::RuntimeError;
    }

    if (req.artworkAction == ArtworkAction::Save &&
        !tfm::scraper::ArtworkDownloader::isSafeHttpUrl(req.artworkUrl)) {
        err_ << "Unsafe or invalid artwork URL\n";
        return CliExitCode::RuntimeError;
    }

    const std::string_view kindSlug{
        tfm::scraper::ArtworkDownloader::artworkKindSlug(req.artworkKind)};
    if (req.jsonOutput) {
        out_ << "{\"status\":\"ready\",\"kind\":\"" << kindSlug
             << "\",\"targetDir\":\"" << CliOutput::escapeJson(req.targetDir)
             << "\",\"filename\":\"" << CliOutput::escapeJson(rendered) << "\"}\n";
    } else {
        out_ << "Artwork (" << kindSlug << ") -> " << tfm::file::joinRelPath(req.targetDir, rendered) << "\n";
    }
    return CliExitCode::Ok;
}

CliExitCode CliApp::runTrailer(const CliRequest& req) {
    tfm::scraper::ArtworkNamingConfig cfg{};
    if (!req.templateStr.empty()) {
        cfg.trailerTemplate = req.templateStr;
    }
    if (req.artworkAction == ArtworkAction::Search) {
        std::string preview{};
        if (tfm::scraper::ArtworkDownloader::renderName(
                cfg.trailerTemplate, req.artworkStem, tfm::media::ArtworkKind::Thumb,
                req.subsLang, "strm", 0U, preview) != tfm::scraper::ArtworkError::Ok) {
            err_ << "Invalid trailer naming template\n";
            return CliExitCode::RuntimeError;
        }
        if (req.jsonOutput) {
            out_ << "{\"status\":\"ready\",\"targetDir\":\"" << CliOutput::escapeJson(req.targetDir)
                 << "\",\"filename\":\"" << CliOutput::escapeJson(preview) << "\"}\n";
        } else {
            out_ << "Trailer target -> " << tfm::file::joinRelPath(req.targetDir, preview) << "\n";
        }
        return CliExitCode::Ok;
    }

    tfm::scraper::TrailerResult tr{};
    tr.url = req.artworkUrl;
    tr.language = req.subsLang;
    std::string savedPath{};
    const tfm::scraper::ArtworkCollisionPolicy pol{
        req.subsOverwrite ? tfm::scraper::ArtworkCollisionPolicy::Overwrite
                          : tfm::scraper::ArtworkCollisionPolicy::SkipExisting};
    tfm::scraper::ArtworkError err{tfm::scraper::ArtworkError::Ok};
    if (req.trailerMode == tfm::scraper::TrailerSaveMode::ExternalYtDlp) {
        tfm::scraper::YtDlpOptions ytOpts{};
        ytOpts.binaryPath = req.ytDlpPath;
        if (req.stillMaxHeight >= 240U) {
            ytOpts.maxHeight = req.stillMaxHeight;
        }
        tfm::file::CancelToken cancel{};
        err = tfm::scraper::ArtworkDownloader::downloadTrailerYtDlp(
            fs_, req.targetDir, req.artworkStem, tr, cfg, pol, ytOpts, cancel, savedPath);
    } else {
        err = tfm::scraper::ArtworkDownloader::saveTrailerStrm(
            fs_, req.targetDir, req.artworkStem, tr, cfg, pol, savedPath);
    }
    if (err != tfm::scraper::ArtworkError::Ok) {
        err_ << "Failed to save trailer\n";
        return CliExitCode::RuntimeError;
    }
    if (req.jsonOutput) {
        out_ << "{\"status\":\"saved\",\"savedPath\":\"" << CliOutput::escapeJson(savedPath) << "\"}\n";
    } else {
        out_ << "Saved trailer -> " << savedPath << "\n";
    }
    return CliExitCode::Ok;
}

CliExitCode CliApp::runTrakt(const CliRequest& req) {
    const std::string dataDir{
        req.dataDir.empty() ? tfm::file::PlatformPaths::configDir() : req.dataDir};
    const std::string authPath{dataDir.empty() ? std::string{"trakt_auth.json"}
                                               : (dataDir + "/trakt_auth.json")};

    if (req.traktAction == TraktAction::Status) {
        tfm::scraper::TraktCredentials creds{};
        tfm::scraper::TraktTokenSet tokens{};
        (void)tfm::scraper::TraktAuthStore::load(fs_, authPath, creds, tokens);
        if (req.jsonOutput) {
            out_ << "{\"authorized\":" << (tokens.isValid() ? "true" : "false")
                 << ",\"token\":\"" << CliOutput::escapeJson(tfm::scraper::TraktTokenSet::redactToken(tokens.accessToken))
                 << "\",\"authPath\":\"" << CliOutput::escapeJson(authPath) << "\"}\n";
        } else {
            out_ << "Trakt status: " << (tokens.isValid() ? "authorized" : "not authorized")
                 << " (" << tfm::scraper::TraktTokenSet::redactToken(tokens.accessToken) << ")\n";
        }
        return CliExitCode::Ok;
    }

    if (req.traktAction == TraktAction::Logout) {
        tfm::scraper::TraktCredentials creds{};
        tfm::scraper::TraktTokenSet tokens{};
        (void)tfm::scraper::TraktAuthStore::load(fs_, authPath, creds, tokens);
        if (httpClient_ != nullptr && tokens.isValid()) {
            tfm::scraper::TraktAuthClient auth{*httpClient_};
            (void)auth.revokeToken(creds, tokens.accessToken);
        }
        (void)tfm::scraper::TraktAuthStore::clear(fs_, authPath);
        if (req.jsonOutput) {
            out_ << "{\"status\":\"logged-out\"}\n";
        } else {
            out_ << "Trakt disconnected.\n";
        }
        return CliExitCode::Ok;
    }

    if (httpClient_ == nullptr) {
        err_ << "Error: No HTTP client configured for Trakt network operations\n";
        return CliExitCode::RuntimeError;
    }

    if (req.traktAction == TraktAction::Auth) {
        tfm::scraper::TraktCredentials creds{};
        tfm::scraper::TraktTokenSet tokens{};
        (void)tfm::scraper::TraktAuthStore::load(fs_, authPath, creds, tokens);
        if (!req.traktClientId.empty()) {
            creds.clientId = req.traktClientId;
        }
        if (!req.traktClientSecret.empty()) {
            creds.clientSecret = req.traktClientSecret;
        }
        tfm::scraper::TraktAuthClient auth{*httpClient_};
        if (req.traktDeviceCode.empty()) {
            tfm::scraper::TraktDeviceCode code{};
            const tfm::scraper::TraktAuthStatus st{auth.requestDeviceCode(creds, code)};
            if (st != tfm::scraper::TraktAuthStatus::Ok) {
                err_ << "Trakt auth error: " << tfm::scraper::TraktAuthClient::statusSlug(st) << "\n";
                return CliExitCode::RuntimeError;
            }
            (void)tfm::scraper::TraktAuthStore::save(fs_, authPath, creds, tokens);
            if (req.jsonOutput) {
                out_ << "{\"verificationUrl\":\"" << CliOutput::escapeJson(code.verificationUrl)
                     << "\",\"userCode\":\"" << CliOutput::escapeJson(code.userCode)
                     << "\",\"deviceCode\":\"" << CliOutput::escapeJson(code.deviceCode) << "\"}\n";
            } else {
                out_ << "Open " << code.verificationUrl << " and enter code: " << code.userCode
                     << "\nThen run: tfm-cli trakt auth --device-code " << code.deviceCode << "\n";
            }
            return CliExitCode::Ok;
        }
        const tfm::scraper::TraktAuthStatus st{
            auth.pollDeviceToken(creds, req.traktDeviceCode, tokens)};
        if (st != tfm::scraper::TraktAuthStatus::Ok) {
            err_ << "Trakt poll status: " << tfm::scraper::TraktAuthClient::statusSlug(st) << "\n";
            return CliExitCode::RuntimeError;
        }
        (void)tfm::scraper::TraktAuthStore::save(fs_, authPath, creds, tokens);
        if (req.jsonOutput) {
            out_ << "{\"authorized\":true,\"token\":\""
                 << CliOutput::escapeJson(tfm::scraper::TraktTokenSet::redactToken(tokens.accessToken))
                 << "\"}\n";
        } else {
            out_ << "Trakt authorized ("
                 << tfm::scraper::TraktTokenSet::redactToken(tokens.accessToken) << ")\n";
        }
        return CliExitCode::Ok;
    }

    // TraktAction::Sync
    tfm::scraper::TraktCredentials creds{};
    tfm::scraper::TraktTokenSet tokens{};
    (void)tfm::scraper::TraktAuthStore::load(fs_, authPath, creds, tokens);
    if (!tokens.isValid()) {
        err_ << "Trakt not authorized. Run `tfm-cli trakt auth` first.\n";
        return CliExitCode::RuntimeError;
    }

    tfm::file::ScanOptions scanOpts{};
    tfm::file::CancelToken cancel{};
    std::vector<tfm::file::ScannedEntry> entries{};
    if (tfm::file::FileScanner::scan(fs_, req.targetDir, scanOpts, cancel, entries) !=
        tfm::file::FileError::Ok) {
        err_ << "Scan failed for Trakt sync root: " << req.targetDir << "\n";
        return CliExitCode::RuntimeError;
    }

    tfm::media::MediaScanSettings mCfg{};
    mCfg.probeMediaOnScan = false;
    std::vector<tfm::media::Movie> movies{
        tfm::media::MediaLibraryIndexer::indexMovies(
            fs_, tfm::media::MediaId{1U}, req.targetDir, entries, mCfg)};
    std::vector<tfm::media::TvShow> shows{
        tfm::media::MediaLibraryIndexer::indexTvShows(
            fs_, tfm::media::MediaId{1U}, req.targetDir, entries, mCfg)};

    tfm::scraper::TraktSyncClient sync{*httpClient_};
    tfm::scraper::TraktSyncReport rep{};
    const bool ok{sync.syncLibrary(creds, tokens, movies, shows, req.traktOpts, cancel, rep)};
    if (rep.tokenRefreshed) {
        (void)tfm::scraper::TraktAuthStore::save(fs_, authPath, creds, tokens);
    }
    if (!ok) {
        err_ << "Trakt sync failed: " << rep.errorMessage << "\n";
        return CliExitCode::RuntimeError;
    }
    if (req.jsonOutput) {
        out_ << "{\"moviesMatched\":" << rep.moviesMatched
             << ",\"episodesMatched\":" << rep.episodesMatched
             << ",\"pushedCollection\":" << rep.pushedCollection
             << ",\"pulledWatched\":" << rep.pulledWatched
             << ",\"pushedWatched\":" << rep.pushedWatched
             << ",\"pulledRatings\":" << rep.pulledRatings
             << ",\"pushedRatings\":" << rep.pushedRatings
             << ",\"dryRun\":" << (rep.dryRun ? "true" : "false") << "}\n";
    } else {
        out_ << rep.formatSummary() << "\n";
    }
    return CliExitCode::Ok;
}

CliExitCode CliApp::runPostProcess(const CliRequest& req) {
    const std::string dataDir{
        req.dataDir.empty() ? tfm::file::PlatformPaths::configDir() : req.dataDir};
    const std::string storePath{dataDir.empty() ? std::string{"post_process.json"}
                                                : (dataDir + "/post_process.json")};

    tfm::media::PostProcessStore store{};
    if (tfm::media::PostProcessStore::load(fs_, storePath, store) != tfm::file::FileError::Ok) {
        err_ << "Failed to load post_process.json from: " << storePath << "\n";
        return CliExitCode::RuntimeError;
    }

    if (req.postProcessAction == PostProcessCliAction::List) {
        if (req.jsonOutput) {
            out_ << "{\"count\":" << store.actions.size() << ",\"actions\":[";
            for (std::size_t i{0U}; i < store.actions.size(); ++i) {
                if (i > 0U) {
                    out_ << ",";
                }
                out_ << "{\"name\":\"" << CliOutput::escapeJson(store.actions[i].name)
                     << "\",\"mode\":\"" << tfm::media::PostProcessRunner::modeSlug(store.actions[i].mode)
                     << "\",\"trigger\":\"" << tfm::media::PostProcessRunner::triggerSlug(store.actions[i].trigger)
                     << "\",\"enabled\":" << (store.actions[i].enabled ? "true" : "false") << "}";
            }
            out_ << "]}\n";
        } else {
            out_ << "Post-process actions (" << store.actions.size() << "):\n";
            for (const tfm::media::PostProcessAction& a : store.actions) {
                out_ << "  " << a.name << " [" << tfm::media::PostProcessRunner::modeSlug(a.mode)
                     << ", " << tfm::media::PostProcessRunner::triggerSlug(a.trigger) << "]\n";
            }
        }
        return CliExitCode::Ok;
    }

    const tfm::media::PostProcessAction* act{store.findAction(req.postProcessName)};
    if (act == nullptr) {
        err_ << "Unknown post-process action: " << req.postProcessName << "\n";
        return CliExitCode::RuntimeError;
    }

    tfm::file::ScanOptions scanOpts{};
    tfm::file::CancelToken cancel{};
    std::vector<tfm::file::ScannedEntry> entries{};
    if (tfm::file::FileScanner::scan(fs_, req.targetDir, scanOpts, cancel, entries) !=
        tfm::file::FileError::Ok) {
        err_ << "Scan failed for postprocess root: " << req.targetDir << "\n";
        return CliExitCode::RuntimeError;
    }

    tfm::media::MediaScanSettings mCfg{};
    mCfg.probeMediaOnScan = false;
    const std::vector<tfm::media::Movie> movies{
        tfm::media::MediaLibraryIndexer::indexMovies(
            fs_, tfm::media::MediaId{1U}, req.targetDir, entries, mCfg)};

    tfm::media::SystemProcessRunner defaultRunner{};
    tfm::media::IProcessRunner& runner{
        (processRunner_ != nullptr) ? *processRunner_
                                    : static_cast<tfm::media::IProcessRunner&>(defaultRunner)};
    const bool dryRun{!req.applyChanges};
    std::size_t succeeded{0U};
    std::size_t failed{0U};
    for (const tfm::media::Movie& m : movies) {
        const tfm::media::PostProcessContext ctx{
            tfm::media::PostProcessContext::fromMovie(req.targetDir, m)};
        const tfm::media::PostProcessResult res{
            tfm::media::PostProcessRunner::execute(runner, *act, ctx, cancel, dryRun)};
        if (res.status == tfm::media::DecodeError::Ok) {
            ++succeeded;
        } else {
            ++failed;
        }
    }

    if (req.jsonOutput) {
        out_ << "{\"action\":\"" << CliOutput::escapeJson(act->name)
             << "\",\"dryRun\":" << (dryRun ? "true" : "false")
             << ",\"succeeded\":" << succeeded
             << ",\"failed\":" << failed << "}\n";
    } else {
        out_ << "Post-process '" << act->name << "': succeeded=" << succeeded
             << " failed=" << failed << "\n";
    }
    return (failed == 0U) ? CliExitCode::Ok : CliExitCode::RuntimeError;
}

namespace {

[[nodiscard]] bool parseInt64Ascii(std::string_view raw, std::int64_t& out) noexcept {
    if (raw.empty()) {
        return false;
    }
    bool neg{false};
    std::size_t idx{0U};
    if (raw[0U] == '-') {
        neg = true;
        idx = 1U;
    } else if (raw[0U] == '+') {
        idx = 1U;
    }
    if (idx >= raw.size()) {
        return false;
    }
    std::uint64_t acc{0U};
    constexpr std::uint64_t kMaxPos{9223372036854775807ULL};
    const std::uint64_t limit{neg ? (kMaxPos + 1ULL) : kMaxPos};
    for (; idx < raw.size(); ++idx) {
        const char ch{raw[idx]};
        if (!tfm::file::isAsciiDigit(ch)) {
            return false;
        }
        const std::uint64_t d{static_cast<std::uint64_t>(ch - '0')};
        if (acc > ((limit - d) / 10ULL)) {
            return false;
        }
        acc = (acc * 10ULL) + d;
    }
    if (neg) {
        out = (acc == (kMaxPos + 1ULL)) ? (-9223372036854775807LL - 1LL)
                                        : -static_cast<std::int64_t>(acc);
    } else {
        out = static_cast<std::int64_t>(acc);
    }
    return true;
}

[[nodiscard]] bool parseCliOptionVal(const tfm::scraper::ScraperOptionDef& def,
                                     std::string_view raw,
                                     tfm::scraper::ScraperOptionValue& outVal) {
    using tfm::scraper::ScraperOptionType;
    using tfm::scraper::ScraperOptionValue;

    switch (def.type) {
        case ScraperOptionType::Text:
            outVal = ScraperOptionValue::makeText(std::string{raw});
            return tfm::scraper::validateOptionVal(def, outVal);
        case ScraperOptionType::Secret:
            outVal = ScraperOptionValue::makeSecret(std::string{raw});
            return tfm::scraper::validateOptionVal(def, outVal);
        case ScraperOptionType::Bool:
            if (tfm::file::equalsIgnoreCase(raw, "true") || raw == "1") {
                outVal = ScraperOptionValue::makeBool(true);
                return true;
            }
            if (tfm::file::equalsIgnoreCase(raw, "false") || raw == "0") {
                outVal = ScraperOptionValue::makeBool(false);
                return true;
            }
            return false;
        case ScraperOptionType::Int: {
            std::int64_t parsed{0};
            if (!parseInt64Ascii(raw, parsed)) {
                return false;
            }
            outVal = ScraperOptionValue::makeInt(parsed);
            return tfm::scraper::validateOptionVal(def, outVal);
        }
        case ScraperOptionType::Select:
            outVal = ScraperOptionValue::makeSelect(std::string{raw});
            return tfm::scraper::validateOptionVal(def, outVal);
        case ScraperOptionType::MultiSelect: {
            std::vector<std::string> items{};
            std::size_t start{0U};
            while (start <= raw.size()) {
                const std::size_t comma{raw.find(',', start)};
                const std::string_view tok{
                    (comma == std::string_view::npos) ? raw.substr(start)
                                                      : raw.substr(start, comma - start)};
                if (!tok.empty()) {
                    items.emplace_back(tok);
                }
                if (comma == std::string_view::npos) {
                    break;
                }
                start = comma + 1U;
            }
            ScraperOptionValue candidate{ScraperOptionValue::makeList(std::move(items))};
            return tfm::scraper::normalizeOptVal(def, candidate, outVal);
        }
        case ScraperOptionType::SectionLabel:
            return false;
    }
    return false;
}

} // namespace

CliExitCode CliApp::runScraper(const CliRequest& req) {
    tfm::scraper::NullHttpClient nullHttp{};
    tfm::scraper::ScraperRegistry registry{};
    registry.registerBuiltins(nullHttp);

    const std::string cfgDir{
        req.dataDir.empty() ? std::string{"data/scrapers"} : (req.dataDir + "/scrapers")};
    const tfm::scraper::ScraperConfigStore store{cfgDir};

    if (req.scraperAction == "list") {
        const auto providers{registry.listAll()};
        if (req.jsonOutput) {
            out_ << "[";
            for (std::size_t i{0U}; i < providers.size(); ++i) {
                const auto& p{providers[i]};
                if (i > 0U) {
                    out_ << ",";
                }
                const auto caps{p->capabilities()};
                out_ << "{\"id\":\"" << CliOutput::escapeJson(p->id().str())
                     << "\",\"name\":\"" << CliOutput::escapeJson(p->displayName())
                     << "\",\"options\":" << p->configSchema().size()
                     << ",\"meta\":" << (caps.metadata ? "true" : "false")
                     << ",\"music\":" << (caps.music ? "true" : "false")
                     << ",\"artwork\":" << (caps.artwork ? "true" : "false")
                     << ",\"subtitles\":" << (caps.subtitles ? "true" : "false")
                     << ",\"trailers\":" << (caps.trailers ? "true" : "false") << "}";
            }
            out_ << "]\n";
        } else {
            for (const auto& p : providers) {
                out_ << p->id().str() << "\t" << p->displayName()
                     << "\toptions=" << p->configSchema().size() << "\n";
            }
        }
        return CliExitCode::Ok;
    }

    if (req.scraperAction == "doctor") {
        tfm::scraper::ScraperRegistry doctorReg{};
        tfm::scraper::NullHttpClient doctorNull{};
        tfm::scraper::IHttpClient& activeHttp{
            (httpClient_ != nullptr)
                ? *httpClient_
                : static_cast<tfm::scraper::IHttpClient&>(doctorNull)};
        doctorReg.registerBuiltins(activeHttp);

        std::vector<std::shared_ptr<tfm::scraper::IScraperProvider>> targets{};
        if (!req.scraperProviderId.empty()) {
            const auto single{doctorReg.findById(req.scraperProviderId)};
            if (!single) {
                err_ << "Error: Unknown scraper provider: " << req.scraperProviderId << "\n";
                return CliExitCode::RuntimeError;
            }
            targets.push_back(single);
        } else {
            targets = doctorReg.listAll();
        }

        std::vector<tfm::scraper::ProviderDiag> diags{};
        diags.reserve(targets.size());
        for (const auto& p : targets) {
            const auto schema{p->configSchema()};
            tfm::scraper::ScraperConfig cfg{};
            if (store.load(fs_, p->id().str(), schema, cfg) != tfm::file::FileError::Ok) {
                tfm::scraper::ProviderDiag failed{};
                failed.providerId = p->id().str();
                failed.displayName = std::string{p->displayName()};
                failed.status = tfm::scraper::ProviderHealth::BlockedUrl;
                failed.detail = "Invalid config or blocked baseUrl";
                diags.push_back(std::move(failed));
                continue;
            }
            diags.push_back(tfm::scraper::ScraperDoctor::probeOne(
                *p, cfg, httpClient_ != nullptr));
        }

        if (req.jsonOutput) {
            out_ << tfm::scraper::formatDiagJson(diags);
        } else {
            for (const auto& d : diags) {
                out_ << d.providerId << "\t"
                     << tfm::scraper::healthLabel(d.status) << "\t"
                     << d.latencyMs << "ms\t"
                     << (d.hasApiKey ? "key=set" : "key=empty") << "\t"
                     << d.detail << "\n";
            }
        }
        return tfm::scraper::ScraperDoctor::allHealthyOrUnconfigured(diags)
                   ? CliExitCode::Ok
                   : CliExitCode::RuntimeError;
    }

    if (req.scraperAction == "pins" || req.scraperAction == "pin" ||
        req.scraperAction == "unpin" || req.scraperAction == "reject") {
        const std::string pinsPath{
            (req.dataDir.empty() ? std::string{"data"} : req.dataDir) + "/match_pins.json"};
        tfm::scraper::MatchPinStore pinStore{};
        (void)pinStore.load(fs_, pinsPath);

        if (req.scraperAction == "pins") {
            if (req.jsonOutput) {
                out_ << "{\"count\":" << pinStore.size() << "}\n";
            } else {
                out_ << "Match pins entries: " << pinStore.size() << "\n";
            }
            return CliExitCode::Ok;
        }

        tfm::scraper::ScraperMediaKind mediaKind{tfm::scraper::ScraperMediaKind::Movie};
        if (tfm::file::equalsIgnoreCase(req.scraperMediaKind, "movie")) {
            mediaKind = tfm::scraper::ScraperMediaKind::Movie;
        } else if (tfm::file::equalsIgnoreCase(req.scraperMediaKind, "tvshow") ||
                   tfm::file::equalsIgnoreCase(req.scraperMediaKind, "tv")) {
            mediaKind = tfm::scraper::ScraperMediaKind::TvShow;
        } else if (tfm::file::equalsIgnoreCase(req.scraperMediaKind, "episode")) {
            mediaKind = tfm::scraper::ScraperMediaKind::Episode;
        } else if (tfm::file::equalsIgnoreCase(req.scraperMediaKind, "artist")) {
            mediaKind = tfm::scraper::ScraperMediaKind::Artist;
        } else if (tfm::file::equalsIgnoreCase(req.scraperMediaKind, "album")) {
            mediaKind = tfm::scraper::ScraperMediaKind::Album;
        } else if (tfm::file::equalsIgnoreCase(req.scraperMediaKind, "song")) {
            mediaKind = tfm::scraper::ScraperMediaKind::Song;
        } else {
            err_ << "Error: Invalid media kind: " << req.scraperMediaKind << "\n";
            return CliExitCode::UsageError;
        }

        std::optional<tfm::media::ReleaseYear> yearOpt{};
        if (req.scraperYear > 0U) {
            yearOpt = tfm::media::ReleaseYear::create(req.scraperYear);
        }
        const tfm::scraper::MatchPinKey pinKey{mediaKind, req.scraperTitle, yearOpt};
        const std::int64_t nowMs{
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch())
                .count()};

        if (req.scraperAction == "pin") {
            tfm::media::ExternalId extId{};
            extId.id = req.scraperExternalId;
            extId.provider = tfm::media::parseProvider(req.scraperProviderId);
            if (!pinStore.pinMatch(pinKey, req.scraperProviderId, extId, nowMs) ||
                !pinStore.save(fs_, pinsPath)) {
                err_ << "Error: Failed to save match pin\n";
                return CliExitCode::RuntimeError;
            }
            out_ << "Pinned " << req.scraperProviderId << ":" << req.scraperExternalId
                 << " for \"" << req.scraperTitle << "\"\n";
            return CliExitCode::Ok;
        }
        if (req.scraperAction == "reject") {
            tfm::media::ExternalId extId{};
            extId.id = req.scraperExternalId;
            extId.provider = tfm::media::parseProvider(req.scraperProviderId);
            if (!pinStore.rejectCandidate(pinKey, req.scraperProviderId, extId, nowMs) ||
                !pinStore.save(fs_, pinsPath)) {
                err_ << "Error: Failed to save match rejection\n";
                return CliExitCode::RuntimeError;
            }
            out_ << "Rejected " << req.scraperProviderId << ":" << req.scraperExternalId
                 << " for \"" << req.scraperTitle << "\"\n";
            return CliExitCode::Ok;
        }
        (void)pinStore.unpinMatch(pinKey);
        if (!pinStore.save(fs_, pinsPath)) {
            err_ << "Error: Failed to save match pin update\n";
            return CliExitCode::RuntimeError;
        }
        out_ << "Unpinned \"" << req.scraperTitle << "\"\n";
        return CliExitCode::Ok;
    }

    if (req.scraperAction == "retry") {
        const std::string queuePath{
            (req.dataDir.empty() ? std::string{"data"} : req.dataDir) + "/batch_retry.json"};
        tfm::scraper::BatchRetryQueue queue{};
        (void)queue.load(fs_, queuePath);
        if (req.scraperKey == "prune") {
            const std::size_t pruned{queue.pruneExhausted()};
            if (!queue.save(fs_, queuePath)) {
                err_ << "Error: Failed to save retry queue\n";
                return CliExitCode::RuntimeError;
            }
            if (req.jsonOutput) {
                out_ << "{\"pruned\":" << pruned << ",\"remaining\":" << queue.size() << "}\n";
            } else {
                out_ << "Pruned " << pruned << " exhausted item(s); remaining: "
                     << queue.size() << "\n";
            }
            return CliExitCode::Ok;
        }
        if (req.scraperKey == "run") {
            tfm::scraper::RetryRunnerConfig rCfg{};
            rCfg.queuePath = queuePath;
            rCfg.autoSave = true;
            tfm::scraper::BatchRetryRunner runner{
                fs_,
                queue,
                [this](const tfm::scraper::RetryItem&,
                       const tfm::file::CancelToken&) -> tfm::scraper::RetryOutcome {
                    if (httpClient_ == nullptr) {
                        return {tfm::scraper::RetryDisposition::RetryableFail,
                                tfm::scraper::ScraperError::NetworkError,
                                0};
                    }
                    return {tfm::scraper::RetryDisposition::Succeeded,
                            tfm::scraper::ScraperError::Ok,
                            0};
                },
                rCfg};
            const std::int64_t nowMs{static_cast<std::int64_t>(
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::system_clock::now().time_since_epoch())
                    .count())};
            tfm::file::CancelSource cs{};
            const tfm::scraper::RetryTickStats st{runner.runOnce(nowMs, cs.token())};
            if (req.jsonOutput) {
                out_ << "{\"attempted\":" << st.attempted
                     << ",\"succeeded\":" << st.succeeded
                     << ",\"rescheduled\":" << st.rescheduled
                     << ",\"dropped\":" << st.dropped
                     << ",\"skippedRateLimit\":" << st.skippedRateLimit
                     << ",\"pruned\":" << st.pruned
                     << ",\"remaining\":" << queue.size()
                     << ",\"saved\":" << (st.saved ? "true" : "false") << "}\n";
            } else {
                out_ << "Retry tick: attempted=" << st.attempted
                     << " succeeded=" << st.succeeded
                     << " rescheduled=" << st.rescheduled
                     << " pruned=" << st.pruned
                     << " remaining=" << queue.size() << "\n";
            }
            return CliExitCode::Ok;
        }
        if (req.jsonOutput) {
            out_ << "{\"count\":" << queue.size() << "}\n";
        } else {
            out_ << "Pending retry items: " << queue.size() << "\n";
        }
        return CliExitCode::Ok;
    }

    if (req.scraperAction == "cache") {
        const std::string dbPath{
            (req.dataDir.empty() ? std::string{"data"} : req.dataDir) + "/http_cache.sqlite"};
        tfm::scraper::SqliteResponseCacheStore::Config cfg{};
        cfg.dbPath = dbPath;
        tfm::scraper::SqliteResponseCacheStore cacheStore{cfg};
        if (!cacheStore.open()) {
            err_ << "Error: Failed to open HTTP cache: " << dbPath << "\n";
            return CliExitCode::RuntimeError;
        }
        const std::int64_t nowMs{static_cast<std::int64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch())
                .count())};
        if (req.scraperKey == "prune") {
            const std::size_t pruned{cacheStore.pruneExpired(nowMs)};
            const std::size_t remaining{cacheStore.entryCount()};
            const std::size_t bytes{cacheStore.totalBytes()};
            if (req.jsonOutput) {
                out_ << "{\"pruned\":" << pruned << ",\"remaining\":" << remaining
                     << ",\"bytes\":" << bytes << "}\n";
            } else {
                out_ << "Pruned " << pruned << " expired cache entry(ies); remaining=" << remaining
                     << " bytes=" << bytes << "\n";
            }
            return CliExitCode::Ok;
        }
        if (req.scraperKey == "clear") {
            cacheStore.clear();
            if (req.jsonOutput) {
                out_ << "{\"cleared\":true,\"remaining\":0,\"bytes\":0}\n";
            } else {
                out_ << "Cleared HTTP response cache\n";
            }
            return CliExitCode::Ok;
        }
        const std::size_t entries{cacheStore.entryCount()};
        const std::size_t bytes{cacheStore.totalBytes()};
        if (req.jsonOutput) {
            out_ << "{\"entries\":" << entries << ",\"bytes\":" << bytes << "}\n";
        } else {
            out_ << "HTTP cache entries: " << entries << " (" << bytes << " bytes)\n";
        }
        return CliExitCode::Ok;
    }

    if (req.scraperAction == "prov") {
        tfm::media::ProvenanceTarget target{tfm::media::ProvenanceTarget::Movie};
        if (req.scraperMediaKind == "movie") {
            target = tfm::media::ProvenanceTarget::Movie;
        } else if (req.scraperMediaKind == "tvshow") {
            target = tfm::media::ProvenanceTarget::TvShow;
        } else if (req.scraperMediaKind == "episode") {
            target = tfm::media::ProvenanceTarget::Episode;
        } else if (req.scraperMediaKind == "artist") {
            target = tfm::media::ProvenanceTarget::Artist;
        } else if (req.scraperMediaKind == "album") {
            target = tfm::media::ProvenanceTarget::Album;
        } else if (req.scraperMediaKind == "song") {
            target = tfm::media::ProvenanceTarget::Song;
        } else {
            err_ << "Error: Invalid media kind: " << req.scraperMediaKind << "\n";
            return CliExitCode::UsageError;
        }

        std::uint64_t rawId{0U};
        if (req.scraperExternalId.empty()) {
            err_ << "Error: Invalid entity ID\n";
            return CliExitCode::UsageError;
        }
        for (const char ch : req.scraperExternalId) {
            if (!tfm::file::isAsciiDigit(ch)) {
                err_ << "Error: Invalid entity ID: " << req.scraperExternalId << "\n";
                return CliExitCode::UsageError;
            }
            const std::uint64_t digit{static_cast<std::uint64_t>(ch - '0')};
            if (rawId > ((UINT64_MAX - digit) / 10U)) {
                err_ << "Error: Entity ID overflow\n";
                return CliExitCode::UsageError;
            }
            rawId = (rawId * 10U) + digit;
        }
        if (rawId == 0U) {
            err_ << "Error: Entity ID must be > 0\n";
            return CliExitCode::UsageError;
        }
        const tfm::media::MediaId entityId{rawId};

        if (req.scraperKey == "lock" || req.scraperKey == "unlock") {
            bool validKey{!req.scraperValue.empty() && (req.scraperValue.size() <= 64U)};
            for (const char ch : req.scraperValue) {
                const bool ok{tfm::file::isAsciiAlpha(ch) || tfm::file::isAsciiDigit(ch) ||
                              (ch == '_') || (ch == '-')};
                if (!ok) {
                    validKey = false;
                    break;
                }
            }
            if (!validKey) {
                err_ << "Error: Invalid field key: " << req.scraperValue << "\n";
                return CliExitCode::UsageError;
            }
        }

        const std::string dbPath{
            (req.dataDir.empty() ? std::string{"data"} : req.dataDir) + "/catalog.sqlite"};
        if (dbPath.find("..") != std::string::npos || dbPath.find('\0') != std::string::npos) {
            err_ << "Error: Unsafe catalog path: " << dbPath << "\n";
            return CliExitCode::RuntimeError;
        }
        tfm::media::SqliteCatalogStore catStore{};
        if (catStore.open(dbPath) != tfm::media::CatalogError::Ok) {
            err_ << "Error: Failed to open catalog database: " << dbPath << "\n";
            return CliExitCode::RuntimeError;
        }

        if (req.scraperKey == "clear") {
            if (catStore.clearProvenance(target, entityId) != tfm::media::CatalogError::Ok) {
                err_ << "Error: Failed to clear provenance\n";
                return CliExitCode::RuntimeError;
            }
            if (req.jsonOutput) {
                out_ << "{\"cleared\":true,\"count\":0}\n";
            } else {
                out_ << "Cleared provenance for " << req.scraperMediaKind << " " << rawId << "\n";
            }
            return CliExitCode::Ok;
        }

        tfm::media::FieldProvenanceMap prov{};
        if (catStore.loadProvenance(target, entityId, prov) != tfm::media::CatalogError::Ok) {
            err_ << "Error: Failed to load provenance\n";
            return CliExitCode::RuntimeError;
        }

        if (req.scraperKey == "lock" || req.scraperKey == "unlock") {
            const std::int64_t nowMs{static_cast<std::int64_t>(
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::system_clock::now().time_since_epoch())
                    .count())};
            if (req.scraperKey == "lock") {
                tfm::media::markFieldManual(prov, req.scraperValue, nowMs);
            } else {
                tfm::media::clearFieldManual(prov, req.scraperValue);
            }
            if (catStore.saveProvenance(target, entityId, prov) != tfm::media::CatalogError::Ok) {
                err_ << "Error: Failed to save provenance\n";
                return CliExitCode::RuntimeError;
            }
            if (req.jsonOutput) {
                out_ << "{\"field\":\"" << CliOutput::escapeJson(req.scraperValue)
                     << "\",\"locked\":" << (req.scraperKey == "lock" ? "true" : "false")
                     << ",\"count\":" << prov.size() << "}\n";
            } else {
                out_ << (req.scraperKey == "lock" ? "Locked " : "Unlocked ")
                     << req.scraperValue << " on " << req.scraperMediaKind << " " << rawId << "\n";
            }
            return CliExitCode::Ok;
        }

        if (req.jsonOutput) {
            out_ << "{\"count\":" << prov.size() << ",\"fields\":{";
            bool first{true};
            for (const auto& kv : prov) {
                if (!first) {
                    out_ << ",";
                }
                first = false;
                out_ << "\"" << CliOutput::escapeJson(kv.first) << "\":{\"provider\":\""
                     << CliOutput::escapeJson(kv.second.providerId)
                     << "\",\"updatedAtMs\":" << kv.second.updatedAtMs
                     << ",\"isManualEdit\":" << (kv.second.isManualEdit ? "true" : "false") << "}";
            }
            out_ << "}}\n";
        } else {
            out_ << "Provenance entries: " << prov.size() << "\n";
            for (const auto& kv : prov) {
                out_ << kv.first << "\t" << kv.second.providerId
                     << "\tmanual=" << (kv.second.isManualEdit ? "true" : "false")
                     << "\tupdatedAtMs=" << kv.second.updatedAtMs << "\n";
            }
        }
        return CliExitCode::Ok;
    }

    const auto provider{registry.findById(req.scraperProviderId)};
    if (!provider) {
        err_ << "Error: Unknown scraper provider: " << req.scraperProviderId << "\n";
        return CliExitCode::RuntimeError;
    }
    const auto schema{provider->configSchema()};

    if (req.scraperAction == "show") {
        tfm::scraper::ScraperConfig cfg{};
        if (store.load(fs_, req.scraperProviderId, schema, cfg) != tfm::file::FileError::Ok) {
            err_ << "Error: Failed to load config for " << req.scraperProviderId << "\n";
            return CliExitCode::RuntimeError;
        }
        const std::string_view defUrl{provider->defaultBaseUrl()};
        const std::string_view effUrl{
            cfg.baseUrl.empty() ? defUrl : std::string_view{cfg.baseUrl}};
        std::string json{tfm::scraper::ScraperConfigStore::toRedactedJson(cfg, schema)};
        const std::size_t closeBrace{json.rfind('}')};
        if (closeBrace != std::string::npos) {
            const std::string extra{
                ",\n  \"defaultBaseUrl\": \"" + CliOutput::escapeJson(defUrl) +
                "\",\n  \"effectiveBaseUrl\": \"" + CliOutput::escapeJson(effUrl) + "\"\n"};
            json.insert(closeBrace, extra);
        }
        out_ << json;
        return CliExitCode::Ok;
    }

    if (req.scraperAction == "reset") {
        if (store.reset(fs_, req.scraperProviderId, schema) != tfm::file::FileError::Ok) {
            err_ << "Error: Failed to reset config for " << req.scraperProviderId << "\n";
            return CliExitCode::RuntimeError;
        }
        out_ << "Reset scraper config for " << req.scraperProviderId << "\n";
        return CliExitCode::Ok;
    }

    if (req.scraperAction == "set") {
        tfm::scraper::ScraperConfig cfg{};
        if (store.load(fs_, req.scraperProviderId, schema, cfg) != tfm::file::FileError::Ok) {
            err_ << "Error: Failed to load config for " << req.scraperProviderId << "\n";
            return CliExitCode::RuntimeError;
        }
        if (req.scraperKey == "apiKey") {
            cfg.apiKey = tfm::scraper::ApiKey{req.scraperValue};
        } else if (req.scraperKey == "baseUrl") {
            cfg.baseUrl = req.scraperValue;
        } else if (req.scraperKey == "timeoutMs") {
            std::int64_t parsed{0};
            if (!parseInt64Ascii(req.scraperValue, parsed) ||
                parsed <= 0 || parsed > 0xFFFFFFFFLL) {
                err_ << "Error: Invalid timeoutMs value: " << req.scraperValue << "\n";
                return CliExitCode::UsageError;
            }
            cfg.timeoutMs = static_cast<std::uint32_t>(parsed);
        } else {
            const tfm::scraper::ScraperOptionDef* matched{nullptr};
            for (const auto& def : schema) {
                if (def.key == req.scraperKey) {
                    matched = &def;
                    break;
                }
            }
            if (matched == nullptr) {
                err_ << "Error: Unknown option '" << req.scraperKey
                     << "' for provider " << req.scraperProviderId << "\n";
                return CliExitCode::UsageError;
            }
            tfm::scraper::ScraperOptionValue newVal{};
            if (!parseCliOptionVal(*matched, req.scraperValue, newVal)) {
                err_ << "Error: Invalid value '" << req.scraperValue
                     << "' for option '" << req.scraperKey << "'\n";
                return CliExitCode::UsageError;
            }
            cfg.options[req.scraperKey] = std::move(newVal);
        }
        if (store.save(fs_, schema, cfg) != tfm::file::FileError::Ok) {
            err_ << "Error: Failed to save config for " << req.scraperProviderId << "\n";
            return CliExitCode::RuntimeError;
        }
        out_ << tfm::scraper::ScraperConfigStore::toRedactedJson(cfg, schema);
        return CliExitCode::Ok;
    }

    return CliExitCode::UsageError;
}

} // namespace tfm::cli
