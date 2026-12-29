/// @file FileManagerControllerScrape.cpp
/// @brief Scraping, entity edit, Trakt sync, and actor caching.
#include "FileManagerController.h"
#include "FileManagerControllerHelpers.h"
#include "ICatalogStore.h"
#include "SqliteCatalogStore.h"

#include <cstddef>
#include <cstdint>

#include <chrono>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <QByteArray>
#include <QMetaObject>
#include <QPixmap>

#include "AppConfig.h"
#include "ArtworkDownloader.h"
#include "AsciiUtils.h"
#include "AspectRatioDetector.h"
#include "BackupRotator.h"
#include "BatchMediaRunner.h"
#include "BoundedApiJobQueue.h"
#include "BuiltinMediaProbe.h"
#include "CancelToken.h"
#include "CatalogSnapshotCodec.h"
#include "CompositeMediaProbe.h"
#include "DisplayFormat.h"
#include "ExactDuplicateFinder.h"
#include "FileScanner.h"
#include "FileTypes.h"
#include "LocalFolderSyncChannel.h"
#include "MediaDuplicateFinder.h"
#include "MediaFingerprinter.h"
#include "MediaInfoFormatter.h"
#include "MediaInspectorBuilder.h"
#include "MediaLibraryIndexer.h"
#include "NfoCodec.h"
#include "OpenSubtitlesHash.h"
#include "PlatformPaths.h"
#include "ProcessPipe.h"
#include "RenameJournal.h"
#include "RenamerEngine.h"
#include "ScanSettings.h"
#include "ScrapeMatchSession.h"
#include "SrtCodec.h"
#include "StillFrameGrabber.h"
#include "SubtitleDownloader.h"
#include "SyncEngine.h"
#include "SyncValueObjects.h"

namespace tfm::qt {
QStringList FileManagerController::availableScrapers(tfm::scraper::ScraperMediaKind kind) const
{
    QStringList out { QStringLiteral("all") };
    if (scraperRegistry_ == nullptr) {
        return out;
    }
    const tfm::scraper::ScrapeMatchSession session { *scraperRegistry_ };
    const std::vector<std::string> slugs { session.listProviders(kind) };
    for (const std::string& slug : slugs) {
        out.push_back(QString::fromUtf8(slug.c_str(), static_cast<qsizetype>(slug.size())));
    }
    return out;
}

QStringList FileManagerController::allScraperIds() const
{
    QStringList out { };
    if (scraperRegistry_ == nullptr) {
        return out;
    }
    const auto providers { scraperRegistry_->listAll() };
    for (const auto& provider : providers) {
        if (!provider) {
            continue;
        }
        const std::string& slug { provider->id().str() };
        out.push_back(QString::fromUtf8(slug.c_str(), static_cast<qsizetype>(slug.size())));
    }
    return out;
}

std::vector<tfm::scraper::ScraperOptionDef> FileManagerController::scraperConfigSchema(
    const QString& providerId) const
{
    if (scraperRegistry_ == nullptr) {
        return { };
    }
    const std::string slug { providerId.trimmed().toUtf8().toStdString() };
    const auto provider { scraperRegistry_->findById(slug) };
    if (!provider) {
        return { };
    }
    return provider->configSchema();
}

QString FileManagerController::defaultBaseUrl(const QString& providerId) const
{
    if (scraperRegistry_ == nullptr) {
        return QString {};
    }
    const std::string slug { providerId.trimmed().toUtf8().toStdString() };
    const auto provider { scraperRegistry_->findById(slug) };
    if (!provider) {
        return QString {};
    }
    const std::string_view url { provider->defaultBaseUrl() };
    return QString::fromUtf8(url.data(), static_cast<qsizetype>(url.size()));
}

tfm::scraper::MetaPolicy FileManagerController::buildMetaPolicy(
    const tfm::media::ScrapeSettings& settings)
{
    tfm::scraper::MetaPolicy pol { };
    if (!settings.preferredScraper.empty()) {
        pol.coreOrder.push_back(settings.preferredScraper);
    }
    for (const std::string& fb : settings.fallbackScrapers) {
        if (!fb.empty() && fb != settings.preferredScraper) {
            pol.coreOrder.push_back(fb);
        }
    }
    pol.artworkOrder = settings.artworkScrapers;
    pol.fieldOrder = settings.fieldProviders;
    const auto rateIt { settings.fieldProviders.find("ratings") };
    if ((rateIt != settings.fieldProviders.end()) && !rateIt->second.empty()) {
        pol.ratingOrder = rateIt->second;
    } else {
        pol.ratingOrder = pol.coreOrder;
    }
    return pol;
}

tfm::scraper::ScrapeOptions FileManagerController::buildScrapeOpts(
    const tfm::media::ScrapeSettings& settings)
{
    tfm::scraper::ScrapeOptions opts { };
    const auto langOpt { tfm::scraper::LanguageCode::create(settings.language) };
    opts.language = langOpt.value_or(tfm::scraper::LanguageCode::english());
    opts.certificationCountry = settings.certificationCountry;
    opts.releaseDateCountry = settings.releaseDateCountry;
    return opts;
}

bool FileManagerController::loadScraperConfig(const QString& providerId,
    tfm::scraper::ScraperConfig& outCfg) const
{
    if (scraperRegistry_ == nullptr) {
        return false;
    }
    const std::string slug { providerId.trimmed().toUtf8().toStdString() };
    const auto provider { scraperRegistry_->findById(slug) };
    if (!provider) {
        return false;
    }
    const tfm::scraper::ScraperConfigStore store { workspace_.dataDir() + "/scrapers" };
    return store.load(fs_, slug, provider->configSchema(), outCfg) == tfm::file::FileError::Ok;
}

bool FileManagerController::saveScraperConfig(const QString& providerId,
    const tfm::scraper::ScraperConfig& cfg)
{
    if (scraperRegistry_ == nullptr) {
        return false;
    }
    const std::string slug { providerId.trimmed().toUtf8().toStdString() };
    const auto provider { scraperRegistry_->findById(slug) };
    if (!provider) {
        return false;
    }
    tfm::scraper::ScraperConfig normalized { cfg };
    normalized.providerId = slug;
    const auto schema { provider->configSchema() };
    const tfm::scraper::ScraperConfigStore store { workspace_.dataDir() + "/scrapers" };
    if (store.save(fs_, schema, normalized) != tfm::file::FileError::Ok) {
        return false;
    }
    provider->configure(normalized);
    return true;
}

bool FileManagerController::resetScraperConfig(const QString& providerId)
{
    if (scraperRegistry_ == nullptr) {
        return false;
    }
    const std::string slug { providerId.trimmed().toUtf8().toStdString() };
    const auto provider { scraperRegistry_->findById(slug) };
    if (!provider) {
        return false;
    }
    const auto schema { provider->configSchema() };
    const tfm::scraper::ScraperConfigStore store { workspace_.dataDir() + "/scrapers" };
    if (store.reset(fs_, slug, schema) != tfm::file::FileError::Ok) {
        return false;
    }
    provider->configure(tfm::scraper::ScraperConfigStore::defaultsFor(slug, schema));
    return true;
}

void FileManagerController::runScraperDoctor(const QString& providerId)
{
    if (scraperRegistry_ == nullptr) {
        lastDoctorResults_.clear();
        emit scraperDoctorCompleted(0, 0);
        return;
    }

    const std::string slug { providerId.trimmed().toUtf8().toStdString() };
    std::vector<std::shared_ptr<tfm::scraper::IScraperProvider>> targets { };
    if (!slug.empty()) {
        const auto single { scraperRegistry_->findById(slug) };
        if (!single) {
            lastDoctorResults_.clear();
            emit scraperDoctorCompleted(0, 0);
            return;
        }
        targets.push_back(single);
    } else {
        targets = scraperRegistry_->listAll();
    }

    struct DoctorJob final {
        std::shared_ptr<tfm::scraper::IScraperProvider> provider;
        tfm::scraper::ScraperConfig config;
        bool configOk { true };
    };

    const tfm::scraper::ScraperConfigStore store { workspace_.dataDir() + "/scrapers" };
    std::vector<DoctorJob> jobs { };
    jobs.reserve(targets.size());
    for (const auto& provider : targets) {
        if (!provider) {
            continue;
        }
        DoctorJob dj { };
        dj.provider = provider;
        dj.configOk = (store.load(fs_, provider->id().str(), provider->configSchema(), dj.config)
                       == tfm::file::FileError::Ok);
        jobs.push_back(std::move(dj));
    }

    const bool hasHttp { httpClient_ != nullptr };
    const auto job { taskTracker_.createTask("Scraper health check", 1U) };
    refreshTaskModel();

    const auto submitStatus { scheduler_.submit(
        [this, movedJobs = std::move(jobs), hasHttp, jobId = job.id](
            const tfm::file::CancelToken& cancel) {
            taskTracker_.markRunning(jobId);
            std::vector<tfm::scraper::ProviderDiag> results { };
            results.reserve(movedJobs.size());
            int unhealthy { 0 };
            for (const auto& dj : movedJobs) {
                if (cancel.isCanceled()) {
                    break;
                }
                tfm::scraper::ProviderDiag diag { };
                if (!dj.configOk) {
                    diag.providerId = dj.provider->id().str();
                    diag.displayName = std::string { dj.provider->displayName() };
                    diag.status = tfm::scraper::ProviderHealth::BlockedUrl;
                    diag.detail = "Invalid config or blocked baseUrl";
                } else {
                    diag = tfm::scraper::ScraperDoctor::probeOne(*dj.provider, dj.config, hasHttp);
                }
                if ((diag.status != tfm::scraper::ProviderHealth::Ok) &&
                    (diag.status != tfm::scraper::ProviderHealth::Unconfigured)) {
                    ++unhealthy;
                }
                results.push_back(std::move(diag));
            }
            taskTracker_.markFinished(jobId, tfm::file::TaskState::Completed);
            const int count { static_cast<int>(results.size()) };
            QMetaObject::invokeMethod(
                this,
                [this, out = std::move(results), count, unhealthy]() mutable {
                    lastDoctorResults_ = std::move(out);
                    refreshTaskModel();
                    emit scraperDoctorCompleted(count, unhealthy);
                },
                Qt::QueuedConnection);
        }) };
    if (submitStatus != tfm::file::SubmitStatus::Accepted) {
        taskTracker_.markFinished(job.id, tfm::file::TaskState::Failed);
        emit scraperDoctorCompleted(0, 0);
    }
}

void FileManagerController::searchScrapeMatches(const QString& providerSlug,
    tfm::scraper::ScraperMediaKind kind,
    const QString& title,
    int year,
    const QString& language)
{
    if (scraperRegistry_ == nullptr) {
        scrapeCandidateModel_.clear();
        emit scrapeSearchCompleted(0, QStringLiteral("No scraper registry configured"));
        return;
    }
    const std::string titleUtf8 { title.trimmed().toUtf8().toStdString() };
    if (titleUtf8.empty()) {
        scrapeCandidateModel_.clear();
        emit scrapeSearchCompleted(0, QStringLiteral("Search title is empty"));
        return;
    }

    tfm::scraper::ScraperQuery query { };
    query.title = titleUtf8;
    query.mediaKind = kind;
    if (year >= static_cast<int>(tfm::media::ReleaseYear::kMinYear) &&
        year <= static_cast<int>(tfm::media::ReleaseYear::kMaxYear)) {
        query.year = tfm::media::ReleaseYear::create(static_cast<std::uint16_t>(year));
    }
    const std::optional<tfm::scraper::LanguageCode> langOpt {
        tfm::scraper::LanguageCode::create(language.trimmed().toUtf8().toStdString())
    };
    query.options.language = langOpt.value_or(tfm::scraper::LanguageCode::english());

    const std::string slugUtf8 { providerSlug.trimmed().toUtf8().toStdString() };
    tfm::scraper::ScraperRegistry* reg { scraperRegistry_ };
    const auto job { taskTracker_.createTask("Scrape search: " + titleUtf8, 1U) };
    refreshTaskModel();

    const auto submitStatus { scheduler_.submit(
        [this, reg, slugUtf8, query, jobId = job.id](const tfm::file::CancelToken&) {
            taskTracker_.markRunning(jobId);
            const tfm::scraper::ScrapeMatchSession session { *reg };
            std::vector<tfm::scraper::SearchResult> results { };
            const tfm::scraper::ScraperError err { session.search(slugUtf8, query, results, &matchPinStore_) };
            taskTracker_.markFinished(jobId,
                err == tfm::scraper::ScraperError::Ok ? tfm::file::TaskState::Completed
                                                      : tfm::file::TaskState::Failed);

            QString errMsg { };
            if (err != tfm::scraper::ScraperError::Ok) {
                errMsg = (err == tfm::scraper::ScraperError::NotFound)
                    ? QStringLiteral("No matching candidates found")
                    : QStringLiteral("Scraper search failed");
            }
            const int count { static_cast<int>(results.size()) };
            QMetaObject::invokeMethod(
                this,
                [this, moved = std::move(results), count, errMsg]() mutable {
                    scrapeCandidateModel_.setCandidates(std::move(moved));
                    refreshTaskModel();
                    emit scrapeSearchCompleted(count, errMsg);
                },
                Qt::QueuedConnection);
        }) };
    if (submitStatus != tfm::file::SubmitStatus::Accepted) {
        taskTracker_.markFinished(job.id, tfm::file::TaskState::Failed);
        emit scrapeSearchCompleted(0, QStringLiteral("Task queue busy"));
    }
}

bool FileManagerController::pinScrapeCandidate(tfm::scraper::ScraperMediaKind kind,
    const QString& title,
    int year,
    const QString& providerId,
    const QString& externalId)
{
    std::optional<tfm::media::ReleaseYear> yearOpt { };
    if (year >= static_cast<int>(tfm::media::ReleaseYear::kMinYear) &&
        year <= static_cast<int>(tfm::media::ReleaseYear::kMaxYear)) {
        yearOpt = tfm::media::ReleaseYear::create(static_cast<std::uint16_t>(year));
    }
    const tfm::scraper::MatchPinKey key { kind, title.toUtf8().toStdString(), yearOpt };
    tfm::media::ExternalId extId { };
    extId.id = externalId.toUtf8().toStdString();
    extId.provider = tfm::media::parseProvider(providerId.toUtf8().toStdString());
    const std::int64_t nowMs {
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count()
    };
    const bool ok { matchPinStore_.pinMatch(key, providerId.toUtf8().toStdString(), extId, nowMs) };
    if (ok && !matchPinsPath_.empty()) {
        (void)matchPinStore_.save(fs_, matchPinsPath_);
    }
    if (ok) {
        emit statusChanged(QStringLiteral("Pinned match %1:%2").arg(providerId, externalId));
    }
    return ok;
}

bool FileManagerController::unpinScrapeMatch(tfm::scraper::ScraperMediaKind kind,
    const QString& title,
    int year)
{
    std::optional<tfm::media::ReleaseYear> yearOpt { };
    if (year >= static_cast<int>(tfm::media::ReleaseYear::kMinYear) &&
        year <= static_cast<int>(tfm::media::ReleaseYear::kMaxYear)) {
        yearOpt = tfm::media::ReleaseYear::create(static_cast<std::uint16_t>(year));
    }
    const tfm::scraper::MatchPinKey key { kind, title.toUtf8().toStdString(), yearOpt };
    const bool ok { matchPinStore_.unpinMatch(key) };
    if (ok && !matchPinsPath_.empty()) {
        (void)matchPinStore_.save(fs_, matchPinsPath_);
    }
    return ok;
}

std::vector<std::pair<std::string, tfm::scraper::MatchPinEntry>>
FileManagerController::listPinEntries() const
{
    return matchPinStore_.listEntries();
}

bool FileManagerController::unpinByKey(const QString& mapKey)
{
    const bool ok { matchPinStore_.unpinKey(mapKey.toUtf8().toStdString()) };
    if (ok && !matchPinsPath_.empty()) {
        (void)matchPinStore_.save(fs_, matchPinsPath_);
    }
    return ok;
}

bool FileManagerController::clearRejectionsByKey(const QString& mapKey)
{
    const bool ok { matchPinStore_.clearRejKey(mapKey.toUtf8().toStdString()) };
    if (ok && !matchPinsPath_.empty()) {
        (void)matchPinStore_.save(fs_, matchPinsPath_);
    }
    return ok;
}

std::vector<tfm::scraper::RetryItem> FileManagerController::listRetryItems() const
{
    return retryQueue_.listAll();
}

bool FileManagerController::dropRetryItem(const QString& itemKey)
{
    const bool ok { retryQueue_.markSucceeded(itemKey.toUtf8().toStdString()) };
    if (ok && !retryQueuePath_.empty()) {
        (void)retryQueue_.save(fs_, retryQueuePath_);
    }
    return ok;
}

void FileManagerController::clearRetryQueue()
{
    retryQueue_.clear();
    if (!retryQueuePath_.empty()) {
        (void)retryQueue_.save(fs_, retryQueuePath_);
    }
}

void FileManagerController::recordHttpLog(const tfm::scraper::HttpLogEvent& ev)
{
    constexpr qsizetype kMaxLines { 256 };
    constexpr std::size_t kMaxFieldLen { 128U };
    auto cleanField { [](std::string_view src, std::string_view fallback) -> std::string {
        const std::string_view eff { src.empty() ? fallback : src };
        const std::size_t lim { (eff.size() < kMaxFieldLen) ? eff.size() : kMaxFieldLen };
        std::string out { };
        out.reserve(lim + 3U);
        for (std::size_t i { 0U }; i < lim; ++i) {
            const unsigned char ch { static_cast<unsigned char>(eff[i]) };
            if ((ch < 0x20U) || (ch == 0x7FU)) {
                out.push_back('?');
            } else {
                out.push_back(static_cast<char>(ch));
            }
        }
        if (eff.size() > kMaxFieldLen) {
            out.append("...");
        }
        return out;
    } };
    std::string line { cleanField(ev.method, "HTTP") };
    line.push_back(' ');
    line.append(cleanField(ev.host, "unknown"));
    line.append(" -> ");
    line.append(std::to_string(static_cast<std::uint32_t>(ev.statusCode)));
    line.append(" (");
    if (ev.statusCode == 0U) {
        line.append(cleanField(ev.error, "error"));
        line.append(", ");
        line.append(std::to_string(ev.elapsedMs));
        line.append(" ms)");
    } else {
        line.append(std::to_string(ev.elapsedMs));
        line.append(" ms, ");
        line.append(std::to_string(ev.bodyBytes));
        line.append(" B)");
    }
    const QString qLine { QString::fromStdString(line) };
    if (httpLogLines_.size() >= kMaxLines) {
        httpLogLines_.removeFirst();
    }
    httpLogLines_.push_back(qLine);
    emit httpLogRecorded(qLine);
}

QStringList FileManagerController::httpLogLines() const
{
    return httpLogLines_;
}

void FileManagerController::clearHttpLog()
{
    httpLogLines_.clear();
}

bool FileManagerController::rejectScrapeCandidate(tfm::scraper::ScraperMediaKind kind,
    const QString& title,
    int year,
    const QString& providerId,
    const QString& externalId)
{
    std::optional<tfm::media::ReleaseYear> yearOpt { };
    if (year >= static_cast<int>(tfm::media::ReleaseYear::kMinYear) &&
        year <= static_cast<int>(tfm::media::ReleaseYear::kMaxYear)) {
        yearOpt = tfm::media::ReleaseYear::create(static_cast<std::uint16_t>(year));
    }
    const tfm::scraper::MatchPinKey key { kind, title.toUtf8().toStdString(), yearOpt };
    tfm::media::ExternalId extId { };
    extId.id = externalId.toUtf8().toStdString();
    extId.provider = tfm::media::parseProvider(providerId.toUtf8().toStdString());
    const std::int64_t nowMs {
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count()
    };
    const bool ok { matchPinStore_.rejectCandidate(key, providerId.toUtf8().toStdString(), extId, nowMs) };
    if (ok && !matchPinsPath_.empty()) {
        (void)matchPinStore_.save(fs_, matchPinsPath_);
    }
    if (ok) {
        emit statusChanged(QStringLiteral("Rejected candidate %1:%2").arg(providerId, externalId));
    }
    return ok;
}

bool FileManagerController::loadMatchPins(const QString& filePath)
{
    matchPinsPath_ = filePath.toUtf8().toStdString();
    if (matchPinsPath_.empty()) {
        return false;
    }
    return matchPinStore_.load(fs_, matchPinsPath_);
}

int FileManagerController::refreshStaleMovieFields(int movieRow,
    const tfm::media::Movie& scraped,
    tfm::media::FieldProvenanceMap& provMap,
    std::int64_t nowMs,
    std::int64_t maxAgeDays,
    std::string_view providerId)
{
    std::vector<tfm::media::Movie> movies { movieModel_.movies() };
    if (movieRow < 0 || static_cast<std::size_t>(movieRow) >= movies.size() || maxAgeDays < 0) {
        return 0;
    }
    constexpr std::int64_t kMsPerDay { 86400000LL };
    const std::int64_t maxAgeMs {
        (maxAgeDays > (0x7FFFFFFFFFFFFFFFLL / kMsPerDay)) ? 0x7FFFFFFFFFFFFFFFLL
                                                          : (maxAgeDays * kMsPerDay)
    };
    const tfm::scraper::ScrapeFieldMask mask {
        tfm::scraper::MetadataMerge::computeStaleMask(provMap, nowMs, maxAgeMs)
    };
    const tfm::scraper::MergeReport rep {
        tfm::scraper::MetadataMerge::mergeMovieProv(
            movies[static_cast<std::size_t>(movieRow)], scraped, mask,
            tfm::scraper::OverwriteMode::OverwriteAll, provMap, providerId, nowMs)
    };
    if (rep.fieldsUpdated > 0U) {
        if (!workspace_.movies().empty()) {
            workspace_.replaceMovies(movies);
        }
        const tfm::media::MediaId updatedId { movies[static_cast<std::size_t>(movieRow)].id };
        movieModel_.setMovies(std::move(movies));
        if (updatedId.isValid()) {
            tfm::media::SqliteCatalogStore store { };
            const std::string dbPath { catalogDbPath().toUtf8().toStdString() };
            if (!dbPath.empty() && store.open(dbPath) == tfm::media::CatalogError::Ok) {
                (void)store.saveProvenance(tfm::media::ProvenanceTarget::Movie, updatedId, provMap);
            }
        }
        selectMovie(movieRow);
        emit statusChanged(QStringLiteral("Refreshed %1 stale movie field(s)").arg(rep.fieldsUpdated));
    }
    return static_cast<int>(rep.fieldsUpdated);
}

std::vector<tfm::scraper::FieldDiffProvRow> FileManagerController::diffMovieWithProv(
    int movieRow,
    const tfm::media::Movie& scraped,
    const tfm::media::FieldProvenanceMap& provMap,
    std::string_view nextProvider) const
{
    const auto movies { movieModel_.movies() };
    if (movieRow < 0 || static_cast<std::size_t>(movieRow) >= movies.size()) {
        return { };
    }
    return tfm::scraper::MetadataMerge::diffMovieProv(
        movies[static_cast<std::size_t>(movieRow)], scraped, provMap, nextProvider);
}

bool FileManagerController::loadMovieProvenance(int movieRow,
    tfm::media::FieldProvenanceMap& outProv) const
{
    outProv.clear();
    const auto movies { movieModel_.movies() };
    if (movieRow < 0 || static_cast<std::size_t>(movieRow) >= movies.size()) {
        return false;
    }
    const tfm::media::MediaId id { movies[static_cast<std::size_t>(movieRow)].id };
    if (!id.isValid()) {
        return false;
    }
    tfm::media::SqliteCatalogStore store { };
    const std::string dbPath { catalogDbPath().toUtf8().toStdString() };
    if (dbPath.empty() || store.open(dbPath) != tfm::media::CatalogError::Ok) {
        return false;
    }
    return store.loadProvenance(tfm::media::ProvenanceTarget::Movie, id, outProv)
        == tfm::media::CatalogError::Ok;
}

bool FileManagerController::saveMovieProvenance(int movieRow,
    const tfm::media::FieldProvenanceMap& prov)
{
    const auto movies { movieModel_.movies() };
    if (movieRow < 0 || static_cast<std::size_t>(movieRow) >= movies.size()) {
        return false;
    }
    const tfm::media::MediaId id { movies[static_cast<std::size_t>(movieRow)].id };
    if (!id.isValid()) {
        return false;
    }
    tfm::media::SqliteCatalogStore store { };
    const std::string dbPath { catalogDbPath().toUtf8().toStdString() };
    if (dbPath.empty() || store.open(dbPath) != tfm::media::CatalogError::Ok) {
        return false;
    }
    return store.saveProvenance(tfm::media::ProvenanceTarget::Movie, id, prov)
        == tfm::media::CatalogError::Ok;
}

bool FileManagerController::loadRetryQueue(const QString& filePath)
{
    retryQueuePath_ = filePath.toUtf8().toStdString();
    if (retryQueuePath_.empty()) {
        return false;
    }
    return retryQueue_.load(fs_, retryQueuePath_);
}

bool FileManagerController::enqueueRetryItem(std::string_view itemKey,
    tfm::scraper::ScraperMediaKind kind,
    std::string_view providerId,
    tfm::scraper::ScraperError err,
    std::int64_t nowMs,
    std::int64_t retryAfterMs)
{
    const bool ok { retryQueue_.enqueue(itemKey, kind, providerId, err, nowMs, retryAfterMs) };
    if (ok && !retryQueuePath_.empty()) {
        (void)retryQueue_.save(fs_, retryQueuePath_);
    }
    return ok;
}

std::size_t FileManagerController::pruneRetryQueue(std::uint32_t maxAttempts)
{
    const std::size_t pruned { retryQueue_.pruneExhausted(maxAttempts) };
    if (!retryQueuePath_.empty()) {
        (void)retryQueue_.save(fs_, retryQueuePath_);
    }
    return pruned;
}

tfm::scraper::RetryTickStats FileManagerController::runRetryTickOnce(
    std::int64_t nowMs,
    const tfm::scraper::RetryHandlerFn& handler)
{
    tfm::scraper::RetryRunnerConfig cfg {};
    cfg.queuePath = retryQueuePath_;
    cfg.autoSave = true;
    tfm::scraper::BatchRetryRunner runner { fs_, retryQueue_, handler, cfg };
    tfm::file::CancelSource cs {};
    return runner.runOnce(nowMs, cs.token());
}

bool FileManagerController::attachHttpCache(const QString& dbPath)
{
    const std::string path { dbPath.toUtf8().toStdString() };
    tfm::scraper::SqliteResponseCacheStore::Config cfg {};
    cfg.dbPath = path;
    auto store { std::make_shared<tfm::scraper::SqliteResponseCacheStore>(cfg) };
    if (!store->open()) {
        return false;
    }
    httpCacheStore_ = store;
    responseCache_.attachStore(store);
    return true;
}

std::size_t FileManagerController::pruneHttpCache()
{
    if (!httpCacheStore_) {
        return 0U;
    }
    const std::int64_t nowMs { static_cast<std::int64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count()) };
    return httpCacheStore_->pruneExpired(nowMs);
}

void FileManagerController::clearHttpCache()
{
    responseCache_.clear();
}

std::size_t FileManagerController::httpCacheEntryCount() const
{
    return httpCacheStore_ ? httpCacheStore_->entryCount() : 0U;
}

std::size_t FileManagerController::httpCacheTotalBytes() const
{
    return httpCacheStore_ ? httpCacheStore_->totalBytes() : 0U;
}

void FileManagerController::fetchScrapePoster(const QString& posterUrl)
{
    if (posterUrl.isEmpty() || httpClient_ == nullptr) {
        return;
    }
    const std::string urlStr { posterUrl.toUtf8().toStdString() };
    QPixmap existing { };
    if (artworkCache_.get(urlStr, existing)) {
        emit scrapePosterReady(posterUrl);
        return;
    }
    if (!tfm::scraper::ArtworkDownloader::isSafeHttpUrl(urlStr)) {
        return;
    }

    tfm::scraper::IHttpClient* http { httpClient_ };
    static_cast<void>(scheduler_.submit(
        [this, http, urlStr, posterUrl](const tfm::file::CancelToken&) {
            tfm::scraper::HttpRequest req { };
            req.url = urlStr;
            req.maxBodyBytes = 4U * 1024U * 1024U;
            req.timeoutMs = 8000U;
            tfm::scraper::HttpResponse resp { };
            if (!http->get(req, resp) || resp.statusCode < 200U || resp.statusCode >= 300U ||
                resp.body.empty()) {
                return;
            }
            QByteArray bytes { resp.body.data(), static_cast<qsizetype>(resp.body.size()) };
            QMetaObject::invokeMethod(
                this,
                [this, posterUrl, bytes = std::move(bytes)]() {
                    QPixmap pm { };
                    if (pm.loadFromData(bytes)) {
                        scrapeCandidateModel_.setPosterPixmap(posterUrl, pm);
                        emit scrapePosterReady(posterUrl);
                    }
                },
                Qt::QueuedConnection);
        }));
}

bool FileManagerController::fetchScrapeMovie(int candidateRow,
    const QString& language,
    tfm::media::Movie& outMovie,
    QString& outError) const
{
    outError.clear();
    if (scraperRegistry_ == nullptr) {
        outError = QStringLiteral("No scraper registry configured");
        return false;
    }
    const tfm::scraper::SearchResult* cand { scrapeCandidateModel_.candidateAt(candidateRow) };
    if (cand == nullptr) {
        outError = QStringLiteral("Invalid candidate row");
        return false;
    }
    const std::optional<tfm::scraper::LanguageCode> langOpt {
        tfm::scraper::LanguageCode::create(language.trimmed().toUtf8().toStdString())
    };
    const tfm::scraper::ScrapeMatchSession session { *scraperRegistry_ };
    const tfm::scraper::ScraperError err {
        session.fetchMovie(*cand, langOpt.value_or(tfm::scraper::LanguageCode::english()), outMovie)
    };
    if (err != tfm::scraper::ScraperError::Ok) {
        outError = QStringLiteral("Failed to fetch movie details");
        return false;
    }
    return true;
}

bool FileManagerController::fetchScrapeShow(int candidateRow,
    const QString& language,
    tfm::media::TvShow& outShow,
    QString& outError) const
{
    outError.clear();
    if (scraperRegistry_ == nullptr) {
        outError = QStringLiteral("No scraper registry configured");
        return false;
    }
    const tfm::scraper::SearchResult* cand { scrapeCandidateModel_.candidateAt(candidateRow) };
    if (cand == nullptr) {
        outError = QStringLiteral("Invalid candidate row");
        return false;
    }
    const std::optional<tfm::scraper::LanguageCode> langOpt {
        tfm::scraper::LanguageCode::create(language.trimmed().toUtf8().toStdString())
    };
    const tfm::scraper::ScrapeMatchSession session { *scraperRegistry_ };
    const tfm::scraper::ScraperError err {
        session.fetchTvShow(*cand, langOpt.value_or(tfm::scraper::LanguageCode::english()), outShow)
    };
    if (err != tfm::scraper::ScraperError::Ok) {
        outError = QStringLiteral("Failed to fetch TV show details");
        return false;
    }
    return true;
}

bool FileManagerController::fetchScrapeSong(int candidateRow,
    const QString& language,
    tfm::media::Song& outSong,
    QString& outError) const
{
    outError.clear();
    if (scraperRegistry_ == nullptr) {
        outError = QStringLiteral("No scraper registry configured");
        return false;
    }
    const tfm::scraper::SearchResult* cand { scrapeCandidateModel_.candidateAt(candidateRow) };
    if (cand == nullptr) {
        outError = QStringLiteral("Invalid candidate row");
        return false;
    }
    const std::optional<tfm::scraper::LanguageCode> langOpt {
        tfm::scraper::LanguageCode::create(language.trimmed().toUtf8().toStdString())
    };
    const tfm::scraper::ScrapeMatchSession session { *scraperRegistry_ };
    const tfm::scraper::ScraperError err {
        session.fetchSong(*cand, langOpt.value_or(tfm::scraper::LanguageCode::english()), outSong)
    };
    if (err != tfm::scraper::ScraperError::Ok) {
        outError = QStringLiteral("Failed to fetch song details");
        return false;
    }
    return true;
}

int FileManagerController::applyScrapedMovie(int movieRow,
    const tfm::media::Movie& scraped,
    const tfm::scraper::ScrapeFieldMask& mask,
    tfm::scraper::OverwriteMode mode,
    bool writeNfo)
{
    std::vector<tfm::media::Movie> movies { movieModel_.movies() };
    if (movieRow < 0 || static_cast<std::size_t>(movieRow) >= movies.size()) {
        return 0;
    }
    const tfm::scraper::MergeReport rep {
        tfm::scraper::MetadataMerge::mergeMovie(movies[static_cast<std::size_t>(movieRow)], scraped, mask, mode)
    };
    if (rep.fieldsUpdated > 0U) {
        if (!workspace_.movies().empty()) {
            workspace_.replaceMovies(movies);
        }
        movieModel_.setMovies(std::move(movies));
        selectMovie(movieRow);
        if (writeNfo) {
            const auto& sources { workspace_.sources() };
            QString rootDir { };
            for (const tfm::media::ManagedDataSource& src : sources) {
                if (src.source.kind == tfm::media::DataSourceKind::Movies) {
                    rootDir = QString::fromUtf8(
                        src.source.rootPath.c_str(), static_cast<qsizetype>(src.source.rootPath.size()));
                    break;
                }
            }
            if (!rootDir.isEmpty()) {
                enqueueBatchNfoWrite(rootDir, QList<int> { movieRow });
            }
        }
        emit statusChanged(
            QStringLiteral("Scrape applied (%1 field(s) updated)").arg(static_cast<int>(rep.fieldsUpdated)));
        emit scrapeApplied(static_cast<int>(rep.fieldsUpdated));
    }
    return static_cast<int>(rep.fieldsUpdated);
}

int FileManagerController::applyScrapedShow(int showRow,
    const tfm::media::TvShow& scraped,
    const tfm::scraper::ScrapeFieldMask& mask,
    tfm::scraper::OverwriteMode mode)
{
    std::vector<tfm::media::TvShow> shows { tvShowModel_.shows() };
    if (showRow < 0 || static_cast<std::size_t>(showRow) >= shows.size()) {
        return 0;
    }
    const tfm::scraper::MergeReport rep {
        tfm::scraper::MetadataMerge::mergeTvShow(shows[static_cast<std::size_t>(showRow)], scraped, mask, mode)
    };
    if (rep.fieldsUpdated > 0U) {
        if (!workspace_.shows().empty()) {
            workspace_.replaceShows(shows);
        }
        tvShowModel_.setShows(std::move(shows));
        selectTvShow(showRow);
        emit statusChanged(
            QStringLiteral("Scrape applied (%1 field(s) updated)").arg(static_cast<int>(rep.fieldsUpdated)));
        emit scrapeApplied(static_cast<int>(rep.fieldsUpdated));
    }
    return static_cast<int>(rep.fieldsUpdated);
}

int FileManagerController::applyScrapedSong(int songRow,
    const tfm::media::Song& scraped,
    const tfm::scraper::ScrapeFieldMask& mask,
    tfm::scraper::OverwriteMode mode)
{
    std::vector<tfm::media::Song> songs { musicModel_.songs() };
    if (songRow < 0 || static_cast<std::size_t>(songRow) >= songs.size()) {
        return 0;
    }
    const tfm::scraper::MergeReport rep {
        tfm::scraper::MetadataMerge::mergeSong(songs[static_cast<std::size_t>(songRow)], scraped, mask, mode)
    };
    if (rep.fieldsUpdated > 0U) {
        if (!workspace_.songs().empty()) {
            workspace_.replaceSongs(songs);
        }
        musicModel_.setSongs(std::move(songs));
        selectSong(songRow);
        emit statusChanged(
            QStringLiteral("Scrape applied (%1 field(s) updated)").arg(static_cast<int>(rep.fieldsUpdated)));
        emit scrapeApplied(static_cast<int>(rep.fieldsUpdated));
    }
    return static_cast<int>(rep.fieldsUpdated);
}

bool FileManagerController::updateMovie(int row,
    const tfm::media::Movie& updated,
    bool writeNfo)
{
    std::vector<tfm::media::Movie> movies { movieModel_.movies() };
    if (row < 0 || static_cast<std::size_t>(row) >= movies.size()) {
        return false;
    }
    tfm::media::Movie& dst { movies[static_cast<std::size_t>(row)] };
    const tfm::media::MediaId keepId { dst.id };
    const tfm::media::MediaId keepSourceId { dst.sourceId };
    const std::vector<tfm::media::MediaFile> keepFiles { dst.files };
    dst = updated;
    dst.id = keepId;
    dst.sourceId = keepSourceId;
    dst.files = keepFiles;

    if (!workspace_.movies().empty()) {
        workspace_.replaceMovies(movies);
    }
    movieModel_.setMovies(std::move(movies));
    if (selectedKind_ == 1 && selectedRow_ == row) {
        selectMovie(row);
    }
    if (writeNfo) {
        tfm::media::NfoDialect dialect { tfm::media::NfoDialect::Kodi };
        (void)tfm::media::NfoCodec::parseDialect(workspace_.moduleConfigs().movies.nfoFormat, dialect);
        (void)writeMovieNfo(row, dialect);
    }
    emit statusChanged(QStringLiteral("Movie metadata updated"));
    emit entityUpdated();
    return true;
}

bool FileManagerController::updateTvShow(int row,
    const tfm::media::TvShow& updated,
    bool writeNfo)
{
    std::vector<tfm::media::TvShow> shows { tvShowModel_.shows() };
    if (row < 0 || static_cast<std::size_t>(row) >= shows.size()) {
        return false;
    }
    tfm::media::TvShow& dst { shows[static_cast<std::size_t>(row)] };
    const tfm::media::MediaId keepId { dst.id };
    const tfm::media::MediaId keepSourceId { dst.sourceId };
    const std::vector<tfm::media::Season> keepSeasons { dst.seasons };
    dst = updated;
    dst.id = keepId;
    dst.sourceId = keepSourceId;
    dst.seasons = keepSeasons;

    if (writeNfo) {
        std::string root { };
        for (const tfm::media::ManagedDataSource& src : workspace_.sources()) {
            if (src.source.kind == tfm::media::DataSourceKind::TvShows) {
                root = src.source.rootPath;
                break;
            }
        }
        if (!root.empty() && !dst.title.empty()) {
            tfm::media::NfoWriteOpts opts { };
            (void)tfm::media::NfoCodec::parseDialect(
                workspace_.moduleConfigs().tvShows.nfoFormat, opts.dialect);
            const std::string xml { tfm::media::NfoCodec::writeTvShowNfo(dst, opts) };
            std::vector<std::uint8_t> bytes { };
            bytes.reserve(xml.size());
            for (const char ch : xml) {
                bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
            }
            const std::string showDir { joinRootRel(root, dst.title) };
            (void)fs_.createDirs(showDir);
            (void)fs_.writeAtomic(joinRootRel(showDir, "tvshow.nfo"), bytes);
        }
    }

    if (!workspace_.shows().empty()) {
        workspace_.replaceShows(shows);
    }
    tvShowModel_.setShows(std::move(shows));
    if (selectedKind_ == 2 && selectedRow_ == row) {
        selectTvShow(row);
    }
    emit statusChanged(QStringLiteral("TV show metadata updated"));
    emit entityUpdated();
    return true;
}

bool FileManagerController::updateEpisode(int showRow,
    int seasonIdx,
    int epIdx,
    const tfm::media::Episode& updated)
{
    std::vector<tfm::media::TvShow> shows { tvShowModel_.shows() };
    if (showRow < 0 || static_cast<std::size_t>(showRow) >= shows.size()) {
        return false;
    }
    auto& seasons { shows[static_cast<std::size_t>(showRow)].seasons };
    if (seasonIdx < 0 || static_cast<std::size_t>(seasonIdx) >= seasons.size()) {
        return false;
    }
    auto& eps { seasons[static_cast<std::size_t>(seasonIdx)].episodes };
    if (epIdx < 0 || static_cast<std::size_t>(epIdx) >= eps.size()) {
        return false;
    }
    tfm::media::Episode& dst { eps[static_cast<std::size_t>(epIdx)] };
    const tfm::media::MediaId keepId { dst.id };
    const tfm::media::MediaId keepShowId { dst.showId };
    const std::vector<tfm::media::MediaFile> keepFiles { dst.files };
    dst = updated;
    dst.id = keepId;
    dst.showId = keepShowId;
    dst.files = keepFiles;

    if (!workspace_.shows().empty()) {
        workspace_.replaceShows(shows);
    }
    tvShowModel_.setShows(std::move(shows));
    if (selectedKind_ == 2 && selectedRow_ == showRow) {
        selectTvShow(showRow);
    }
    emit statusChanged(QStringLiteral("Episode metadata updated"));
    emit entityUpdated();
    return true;
}

QString FileManagerController::traktAuthPath() const
{
    const std::string& dir { workspace_.dataDir() };
    if (dir.empty()) {
        return QString { };
    }
    const std::string full { joinRootRel(dir, "trakt_auth.json") };
    return QString::fromUtf8(full.c_str(), static_cast<qsizetype>(full.size()));
}

void FileManagerController::loadTraktAuth()
{
    traktCreds_ = tfm::scraper::TraktCredentials { };
    traktTokens_ = tfm::scraper::TraktTokenSet { };
    const std::string& dir { workspace_.dataDir() };
    if (!dir.empty()) {
        const std::string path { joinRootRel(dir, "trakt_auth.json") };
        tfm::scraper::TraktCredentials c { };
        tfm::scraper::TraktTokenSet t { };
        if (tfm::scraper::TraktAuthStore::load(fs_, path, c, t) == tfm::file::FileError::Ok) {
            traktCreds_ = std::move(c);
            traktTokens_ = std::move(t);
        }
    }
    emit traktAuthChanged(traktTokens_.isValid());
}

void FileManagerController::persistTraktAuth()
{
    const std::string& dir { workspace_.dataDir() };
    if (dir.empty()) {
        return;
    }
    const std::string path { joinRootRel(dir, "trakt_auth.json") };
    (void)tfm::scraper::TraktAuthStore::save(fs_, path, traktCreds_, traktTokens_);
}

tfm::scraper::TraktAuthStatus FileManagerController::requestTraktDeviceCode(
    const QString& clientId,
    const QString& clientSecret,
    tfm::scraper::TraktDeviceCode& outCode,
    QString& outError)
{
    outError.clear();
    if (httpClient_ == nullptr) {
        outError = QStringLiteral("No HTTP client configured for Trakt auth");
        return tfm::scraper::TraktAuthStatus::NetworkError;
    }
    traktCreds_.clientId = clientId.trimmed().toUtf8().toStdString();
    traktCreds_.clientSecret = clientSecret.trimmed().toUtf8().toStdString();
    tfm::scraper::TraktAuthClient auth { *httpClient_ };
    const tfm::scraper::TraktAuthStatus st { auth.requestDeviceCode(traktCreds_, outCode) };
    if (st != tfm::scraper::TraktAuthStatus::Ok) {
        const std::string_view slug { tfm::scraper::TraktAuthClient::statusSlug(st) };
        outError = QStringLiteral("Trakt device code failed: %1")
            .arg(QString::fromUtf8(slug.data(), static_cast<qsizetype>(slug.size())));
    }
    return st;
}

tfm::scraper::TraktAuthStatus FileManagerController::pollTraktDeviceToken(
    const QString& deviceCode,
    QString& outError)
{
    outError.clear();
    if (httpClient_ == nullptr) {
        outError = QStringLiteral("No HTTP client configured for Trakt auth");
        return tfm::scraper::TraktAuthStatus::NetworkError;
    }
    tfm::scraper::TraktAuthClient auth { *httpClient_ };
    tfm::scraper::TraktTokenSet tokens { };
    const std::string codeStd { deviceCode.trimmed().toUtf8().toStdString() };
    const tfm::scraper::TraktAuthStatus st { auth.pollDeviceToken(traktCreds_, codeStd, tokens) };
    if (st == tfm::scraper::TraktAuthStatus::Ok) {
        traktTokens_ = std::move(tokens);
        persistTraktAuth();
        emit traktAuthChanged(true);
        emit statusChanged(QStringLiteral("Trakt.tv authorized"));
    } else if (st != tfm::scraper::TraktAuthStatus::Pending) {
        const std::string_view slug { tfm::scraper::TraktAuthClient::statusSlug(st) };
        outError = QStringLiteral("Trakt auth error: %1")
            .arg(QString::fromUtf8(slug.data(), static_cast<qsizetype>(slug.size())));
    }
    return st;
}

void FileManagerController::disconnectTrakt()
{
    if (httpClient_ != nullptr && traktTokens_.isValid()) {
        tfm::scraper::TraktAuthClient auth { *httpClient_ };
        (void)auth.revokeToken(traktCreds_, traktTokens_.accessToken);
    }
    traktTokens_ = tfm::scraper::TraktTokenSet { };
    const std::string& dir { workspace_.dataDir() };
    if (!dir.empty()) {
        (void)tfm::scraper::TraktAuthStore::clear(fs_, joinRootRel(dir, "trakt_auth.json"));
    }
    emit traktAuthChanged(false);
    emit statusChanged(QStringLiteral("Disconnected from Trakt.tv"));
}

bool FileManagerController::runTraktSync(const tfm::scraper::TraktSyncOptions& opts,
    tfm::scraper::TraktSyncReport& outReport)
{
    if (httpClient_ == nullptr) {
        outReport = tfm::scraper::TraktSyncReport { };
        outReport.authStatus = tfm::scraper::TraktAuthStatus::NetworkError;
        outReport.errorMessage = "No HTTP client configured for Trakt sync";
        return false;
    }
    std::vector<tfm::media::Movie> movies { movieModel_.movies() };
    std::vector<tfm::media::TvShow> shows { tvShowModel_.shows() };
    tfm::file::CancelToken cancel { };
    tfm::scraper::TraktSyncClient client { *httpClient_ };
    const bool ok { client.syncLibrary(traktCreds_, traktTokens_, movies, shows, opts, cancel, outReport) };
    if (outReport.tokenRefreshed) {
        persistTraktAuth();
    }
    if (ok && !opts.dryRun) {
        if (!workspace_.movies().empty()) {
            workspace_.replaceMovies(movies);
        }
        if (!workspace_.shows().empty()) {
            workspace_.replaceShows(shows);
        }
        movieModel_.setMovies(std::move(movies));
        tvShowModel_.setShows(std::move(shows));
    }
    const std::string summary { ok ? outReport.formatSummary() : outReport.errorMessage };
    const QString summaryQt { QString::fromUtf8(summary.c_str(), static_cast<qsizetype>(summary.size())) };
    emit statusChanged(summaryQt);
    emit traktSyncCompleted(summaryQt);
    return ok;
}

int FileManagerController::cacheMovieActors(int movieRow, bool overwrite)
{
    if (httpClient_ == nullptr) {
        emit statusChanged(QStringLiteral("No HTTP client configured for actor headshot caching"));
        return 0;
    }
    std::vector<tfm::media::Movie> movies { movieModel_.movies() };
    if (movieRow < 0 || static_cast<std::size_t>(movieRow) >= movies.size()) {
        return 0;
    }
    std::string root { };
    for (const tfm::media::ManagedDataSource& src : workspace_.sources()) {
        if (src.source.kind == tfm::media::DataSourceKind::Movies) {
            root = src.source.rootPath;
            break;
        }
    }
    tfm::scraper::ActorCacheOptions opts { };
    opts.overwriteExisting = overwrite;
    tfm::file::CancelToken cancel { };
    const tfm::scraper::ActorCacheReport rep { tfm::scraper::ActorThumbCache::cacheMovieActors(
        *httpClient_, fs_, root, movies[static_cast<std::size_t>(movieRow)], opts, cancel) };
    emit statusChanged(QStringLiteral("Actor headshots: %1 downloaded, %2 skipped")
            .arg(static_cast<int>(rep.downloaded))
            .arg(static_cast<int>(rep.skippedExisting)));
    return static_cast<int>(rep.downloaded);
}

int FileManagerController::cacheShowActors(int showRow, bool overwrite)
{
    if (httpClient_ == nullptr) {
        emit statusChanged(QStringLiteral("No HTTP client configured for actor headshot caching"));
        return 0;
    }
    std::vector<tfm::media::TvShow> shows { tvShowModel_.shows() };
    if (showRow < 0 || static_cast<std::size_t>(showRow) >= shows.size()) {
        return 0;
    }
    std::string root { };
    for (const tfm::media::ManagedDataSource& src : workspace_.sources()) {
        if (src.source.kind == tfm::media::DataSourceKind::TvShows) {
            root = src.source.rootPath;
            break;
        }
    }
    const tfm::media::TvShow& show { shows[static_cast<std::size_t>(showRow)] };
    const std::string showDir { joinRootRel(root, show.title) };
    tfm::scraper::ActorCacheOptions opts { };
    opts.overwriteExisting = overwrite;
    tfm::file::CancelToken cancel { };
    const tfm::scraper::ActorCacheReport rep { tfm::scraper::ActorThumbCache::cacheTvShowActors(
        *httpClient_, fs_, showDir, shows[static_cast<std::size_t>(showRow)], opts, cancel) };
    emit statusChanged(QStringLiteral("Actor headshots: %1 downloaded, %2 skipped")
            .arg(static_cast<int>(rep.downloaded))
            .arg(static_cast<int>(rep.skippedExisting)));
    return static_cast<int>(rep.downloaded);
}


} // namespace tfm::qt
