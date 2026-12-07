/// @file FileManagerController.h
/// @brief Tier 2 QObject facade bridging Tier 1 Core services to Qt6 GUI views.
#pragma once

#include <cstddef>

#include <QObject>
#include <QString>
#include <QStringList>

#include "ArtworkCache.h"
#include "FileTableModel.h"
#include "IFileSystem.h"
#include "MovieTableModel.h"
#include "MusicTableModel.h"
#include "SyncConflictModel.h"
#include "SyncTypes.h"
#include "TaskScheduler.h"

namespace tfm::qt {

/// @class FileManagerController
/// @brief Owns Qt models and marshals Tier 1 Core tasks onto the Qt GUI thread.
class FileManagerController final : public QObject {
    Q_OBJECT

public:
    /// @brief Construct a controller bound to an injectable IFileSystem seam.
    /// @param[in] fs Non-owning reference to IFileSystem (LocalFileSystem or MockFileSystem).
    /// @param[in] parent Optional Qt parent object.
    explicit FileManagerController(tfm::file::IFileSystem& fs, QObject* parent = nullptr);

    /// @brief Destructor stopping any queued background tasks cleanly.
    ~FileManagerController() override;

    /// @brief Access FileTableModel for Qt views.
    [[nodiscard]] FileTableModel* fileModel() noexcept { return &fileModel_; }

    /// @brief Access MovieTableModel for Qt views.
    [[nodiscard]] MovieTableModel* movieModel() noexcept { return &movieModel_; }

    /// @brief Access MusicTableModel for Qt views.
    [[nodiscard]] MusicTableModel* musicModel() noexcept { return &musicModel_; }

    /// @brief Access SyncConflictModel for Qt views.
    [[nodiscard]] SyncConflictModel* conflictModel() noexcept { return &conflictModel_; }

    /// @brief Access bounded ArtworkCache.
    [[nodiscard]] ArtworkCache& artworkCache() noexcept { return artworkCache_; }

    /// @brief Scan a directory synchronously or on the background TaskScheduler.
    /// @param[in] rootDir Directory path to scan.
    Q_INVOKABLE void scanDirectory(const QString& rootDir);

    /// @brief Build a dry-run rename preview list for display in RenamePreviewDialog.
    /// @param[in] rootDir Library root directory.
    /// @param[in] tmpl Template string (e.g. "${title} (${year})").
    /// @param[in] title Title token.
    /// @param[in] year Year token.
    /// @return Formatted "old -> new" lines.
    [[nodiscard]] Q_INVOKABLE QStringList previewRename(const QString& rootDir,
                                                        const QString& tmpl,
                                                        const QString& title,
                                                        int year) const;

    /// @brief Execute a folder-to-folder 3-way sync and populate SyncConflictModel.
    /// @param[in] localDir Local library root.
    /// @param[in] remoteDir Remote folder / USB / SMB mount root.
    /// @param[in] variant Sync direction policy.
    /// @param[in] conflictPolicy Conflict resolution policy.
    Q_INVOKABLE void runFolderSync(const QString& localDir,
                                   const QString& remoteDir,
                                   tfm::sync::SyncVariant variant,
                                   tfm::sync::ConflictPolicy conflictPolicy);

    /// @brief Resolve and dismiss a conflict row in SyncConflictModel.
    /// @param[in] row Zero-based conflict row index.
    /// @return True if removed.
    [[nodiscard]] Q_INVOKABLE bool resolveConflict(int row);

signals:
    /// @brief Emitted on the GUI thread when a directory scan finishes.
    void scanCompleted(int itemCount);

    /// @brief Emitted on the GUI thread when a sync cycle completes.
    void syncCompleted(int pushed, int pulled, int conflicts);

    /// @brief Emitted on status updates for the status bar.
    void statusChanged(const QString& message);

private:
    tfm::file::IFileSystem& fs_;
    tfm::file::TaskScheduler scheduler_{2U, 16U};
    FileTableModel fileModel_{this};
    MovieTableModel movieModel_{this};
    MusicTableModel musicModel_{this};
    SyncConflictModel conflictModel_{this};
    ArtworkCache artworkCache_{128U};
};

} // namespace tfm::qt
