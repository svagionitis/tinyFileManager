/// @file FileManagerControllerPrefs.cpp
/// @brief External tools, journal, UI prefs, presets, post-process.
#include "FileManagerController.h"
#include "FileManagerControllerHelpers.h"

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
QStringList FileManagerController::checkExternalTools() const
{
    auto probe = [](const char* name) -> QString {
        std::string path { };
        const bool found { tfm::media::findExecutableInPath(name, path) };
        if (found) {
            return QStringLiteral("%1 : OK (%2)")
                .arg(QString::fromLatin1(name), QString::fromUtf8(path.c_str()));
        }
        return QStringLiteral("%1 : missing").arg(QString::fromLatin1(name));
    };
    const std::string pendingPath { workspace_.pendingRenameJournalPath() };
    const QString journalLine { pendingPath.empty()
            ? QStringLiteral("rename_journal: OK (none)")
            : QStringLiteral("rename_journal: PENDING (%1)")
                  .arg(QString::fromUtf8(pendingPath.c_str(), static_cast<qsizetype>(pendingPath.size()))) };
    return QStringList {
        probe("ffmpeg"),
        probe("gst-launch-1.0"),
        probe("whisper-cli"),
        probe("yt-dlp"),
        journalLine
    };
}

bool FileManagerController::hasPendingRenameJournal() const
{
    return !workspace_.pendingRenameJournalPath().empty();
}

QString FileManagerController::pendingRenameJournalPath() const
{
    const std::string path { workspace_.pendingRenameJournalPath() };
    return QString::fromUtf8(path.c_str(), static_cast<qsizetype>(path.size()));
}

QString FileManagerController::recoverRenameJournal(tfm::file::JournalRecoveryMode mode)
{
    const tfm::file::RecoveryReport rep { workspace_.recoverRenameJournal(mode) };
    emit pendingJournalChanged(hasPendingRenameJournal());
    if (!rep.foundJournal) {
        const QString msg { QStringLiteral("No pending rename journal found") };
        emit statusChanged(msg);
        return msg;
    }
    const QString msg { QStringLiteral("Journal recovery %1 (reverted: %2, resumed: %3, conflicts: %4)")
            .arg(rep.ok ? QStringLiteral("complete") : QStringLiteral("incomplete"))
            .arg(static_cast<qulonglong>(rep.reverted))
            .arg(static_cast<qulonglong>(rep.resumed))
            .arg(static_cast<qulonglong>(rep.conflicts)) };
    emit statusChanged(msg);
    return msg;
}

int FileManagerController::cleanOrphanTempFiles()
{
    const tfm::file::SweepReport rep { workspace_.sweepOrphanTempFiles(0, 0) };
    emit statusChanged(QStringLiteral("Cleaned %1 orphan temp file(s) (%2 reclaimed)")
            .arg(static_cast<qulonglong>(rep.removedFiles))
            .arg(QString::fromStdString(tfm::file::formatFileSize(rep.reclaimedBytes))));
    return static_cast<int>(rep.removedFiles);
}

QString FileManagerController::uiPrefsPath() const
{
    const std::string& dir { workspace_.dataDir() };
    if (dir.empty()) {
        return QString { };
    }
    const std::string full { joinRootRel(dir, "ui_prefs.json") };
    return QString::fromUtf8(full.c_str(), static_cast<qsizetype>(full.size()));
}

void FileManagerController::loadUiPrefs()
{
    uiPrefs_ = tfm::media::UiViewPrefs { };
    const std::string& dir { workspace_.dataDir() };
    if (!dir.empty()) {
        const std::string path { joinRootRel(dir, "ui_prefs.json") };
        tfm::media::UiViewPrefs loaded { };
        if (tfm::media::UiViewPrefs::load(fs_, path, loaded) == tfm::file::FileError::Ok) {
            uiPrefs_ = std::move(loaded);
        }
    }
    emit uiPrefsChanged();
}

void FileManagerController::persistUiPrefs()
{
    const std::string& dir { workspace_.dataDir() };
    if (dir.empty()) {
        return;
    }
    (void)fs_.createDirs(dir);
    const std::string path { joinRootRel(dir, "ui_prefs.json") };
    (void)tfm::media::UiViewPrefs::save(fs_, path, uiPrefs_);
}

std::optional<tfm::media::TableColumnLayout> FileManagerController::tableLayout(const QString& key) const
{
    const std::string keyStd { key.toUtf8().toStdString() };
    const tfm::media::TableColumnLayout* found { uiPrefs_.findTable(keyStd) };
    if (found == nullptr) {
        return std::nullopt;
    }
    return *found;
}

void FileManagerController::saveTableLayout(const tfm::media::TableColumnLayout& layout)
{
    uiPrefs_.upsertTable(layout);
    persistUiPrefs();
    emit uiPrefsChanged();
}

bool FileManagerController::resetTableLayout(const QString& key)
{
    const std::string keyStd { key.toUtf8().toStdString() };
    const bool removed { uiPrefs_.resetTable(keyStd) };
    if (removed) {
        persistUiPrefs();
        emit uiPrefsChanged();
    }
    return removed;
}

void FileManagerController::saveWindowLayout(tfm::media::WindowLayout layout)
{
    layout.normalize();
    uiPrefs_.window = layout;
    persistUiPrefs();
    emit uiPrefsChanged();
}

QStringList FileManagerController::filterPresetNames() const
{
    QStringList names { };
    for (const tfm::media::SavedFilterPreset& p : uiPrefs_.filterPresets) {
        names.push_back(QString::fromUtf8(p.name.c_str(), static_cast<qsizetype>(p.name.size())));
    }
    return names;
}

bool FileManagerController::saveFilterPreset(const QString& name,
                                             const tfm::media::MediaFilterCriteria& criteria)
{
    const std::string nameStd { name.trimmed().toUtf8().toStdString() };
    const std::string expr { tfm::media::UiViewPrefs::formatCriteriaQuery(criteria) };
    if (!uiPrefs_.upsertPreset(nameStd, expr)) {
        return false;
    }
    persistUiPrefs();
    emit uiPrefsChanged();
    return true;
}

bool FileManagerController::loadFilterPreset(const QString& name,
                                             tfm::media::MediaFilterCriteria& outCriteria) const
{
    const std::string nameStd { name.trimmed().toUtf8().toStdString() };
    const tfm::media::SavedFilterPreset* found { uiPrefs_.findPreset(nameStd) };
    if (found == nullptr) {
        return false;
    }
    outCriteria = tfm::media::MediaFilterCriteria { };
    tfm::media::MediaFilter::parseQueryExpr(found->queryExpr, outCriteria);
    return true;
}

bool FileManagerController::deleteFilterPreset(const QString& name)
{
    const std::string nameStd { name.trimmed().toUtf8().toStdString() };
    if (!uiPrefs_.removePreset(nameStd)) {
        return false;
    }
    persistUiPrefs();
    emit uiPrefsChanged();
    return true;
}

tfm::media::MediaFacetOptions FileManagerController::movieFacetOptions() const
{
    return tfm::media::MediaFilter::collectMovieFacets(movieModel_.movies());
}

tfm::media::MediaFacetOptions FileManagerController::showFacetOptions() const
{
    return tfm::media::MediaFilter::collectShowFacets(tvShowModel_.shows());
}

QVector<QPair<std::uint64_t, QString>> FileManagerController::dataSourceChoices() const
{
    QVector<QPair<std::uint64_t, QString>> out { };
    for (const tfm::media::ManagedDataSource& mds : workspace_.sources()) {
        if (!mds.source.id.isValid()) {
            continue;
        }
        const std::string& labelStr { mds.source.name.empty() ? mds.source.rootPath : mds.source.name };
        const QString label { QString::fromUtf8(labelStr.c_str(), static_cast<qsizetype>(labelStr.size())) };
        out.push_back(QPair<std::uint64_t, QString> { mds.source.id.value(), label });
    }
    return out;
}

void FileManagerController::loadPostProcess()
{
    postProcessStore_ = tfm::media::PostProcessStore { };
    const std::string& dir { workspace_.dataDir() };
    if (!dir.empty()) {
        const std::string path { joinRootRel(dir, "post_process.json") };
        tfm::media::PostProcessStore loaded { };
        if (tfm::media::PostProcessStore::load(fs_, path, loaded) == tfm::file::FileError::Ok) {
            postProcessStore_ = std::move(loaded);
        }
    }
}

void FileManagerController::persistPostProcess()
{
    const std::string& dir { workspace_.dataDir() };
    if (dir.empty()) {
        return;
    }
    const std::string path { joinRootRel(dir, "post_process.json") };
    (void)tfm::media::PostProcessStore::save(fs_, path, postProcessStore_);
}

bool FileManagerController::savePostProcess(const tfm::media::PostProcessAction& action)
{
    if (!postProcessStore_.upsertAction(action)) {
        return false;
    }
    persistPostProcess();
    return true;
}

bool FileManagerController::removePostProcess(const QString& name)
{
    const std::string nameStd { name.trimmed().toUtf8().toStdString() };
    if (!postProcessStore_.removeAction(nameStd)) {
        return false;
    }
    persistPostProcess();
    return true;
}

bool FileManagerController::runPostProcess(const QString& name,
                                           tfm::media::PostProcessScope scope,
                                           int row,
                                           bool dryRun,
                                           tfm::media::PostProcessResult& outResult)
{
    outResult = tfm::media::PostProcessResult { };
    const std::string nameStd { name.trimmed().toUtf8().toStdString() };
    const tfm::media::PostProcessAction* act { postProcessStore_.findAction(nameStd) };
    if (act == nullptr) {
        outResult.status = tfm::media::DecodeError::MalformedStream;
        outResult.errorMessage = "Unknown post-process action";
        return false;
    }

    tfm::media::PostProcessContext ctx { };
    if (scope == tfm::media::PostProcessScope::Movies) {
        const tfm::media::Movie* m { movieModel_.movieAt(row) };
        if (m == nullptr) {
            outResult.status = tfm::media::DecodeError::MalformedStream;
            outResult.errorMessage = "Invalid movie row";
            return false;
        }
        std::string root { };
        for (const tfm::media::ManagedDataSource& src : workspace_.sources()) {
            if (src.source.kind == tfm::media::DataSourceKind::Movies) {
                root = src.source.rootPath;
                break;
            }
        }
        ctx = tfm::media::PostProcessContext::fromMovie(root, *m);
    } else if (scope == tfm::media::PostProcessScope::TvShows) {
        const tfm::media::TvShow* s { tvShowModel_.showAt(row) };
        if (s == nullptr) {
            outResult.status = tfm::media::DecodeError::MalformedStream;
            outResult.errorMessage = "Invalid TV show row";
            return false;
        }
        std::string root { };
        for (const tfm::media::ManagedDataSource& src : workspace_.sources()) {
            if (src.source.kind == tfm::media::DataSourceKind::TvShows) {
                root = src.source.rootPath;
                break;
            }
        }
        ctx = tfm::media::PostProcessContext::fromTvShow(root, *s);
    } else if (scope == tfm::media::PostProcessScope::Music) {
        const tfm::media::Song* song { musicModel_.songAt(row) };
        if (song == nullptr) {
            outResult.status = tfm::media::DecodeError::MalformedStream;
            outResult.errorMessage = "Invalid song row";
            return false;
        }
        std::string root { };
        for (const tfm::media::ManagedDataSource& src : workspace_.sources()) {
            if (src.source.kind == tfm::media::DataSourceKind::Music) {
                root = src.source.rootPath;
                break;
            }
        }
        ctx = tfm::media::PostProcessContext::fromSong(root, *song);
    }

    tfm::media::IProcessRunner& runner {
        (processRunner_ != nullptr) ? *processRunner_ : static_cast<tfm::media::IProcessRunner&>(defaultProcessRunner_)
    };
    tfm::file::CancelToken cancel { };
    outResult = tfm::media::PostProcessRunner::execute(runner, *act, ctx, cancel, dryRun);
    const bool ok { outResult.status == tfm::media::DecodeError::Ok };
    emit statusChanged(ok ? QStringLiteral("Post-process '%1' succeeded").arg(name.trimmed())
                          : QStringLiteral("Post-process '%1' failed").arg(name.trimmed()));
    return ok;
}

void FileManagerController::runPostProcessHooks(tfm::media::PostProcessTrigger trigger,
                                                tfm::media::PostProcessScope scope,
                                                int row)
{
    for (const tfm::media::PostProcessAction& act : postProcessStore_.actions) {
        if (!tfm::media::PostProcessRunner::matchesAction(act, trigger, scope)) {
            continue;
        }
        tfm::media::PostProcessResult res { };
        (void)runPostProcess(QString::fromUtf8(act.name.c_str(), static_cast<qsizetype>(act.name.size())),
                             scope, row, false, res);
    }
}


} // namespace tfm::qt
