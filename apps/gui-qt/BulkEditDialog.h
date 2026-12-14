/// @file BulkEditDialog.h
/// @brief Modal Qt6 Bulk Metadata Editor & Batch Queue Actions dialog.
#pragma once

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QObject>
#include <QString>
#include <QWidget>

#include "BulkMetadataEditor.h"

namespace tfm::gui {

/// @class BulkEditDialog
/// @brief Allows multi-selected Movies, TV Shows, or Songs to be batch-edited for
///        genres, tags, watched state, ratings, and optional NFO/rename queue jobs.
class BulkEditDialog final : public QDialog {
    Q_OBJECT

public:
    /// @brief Construct a BulkEditDialog showing target entity label and selection count.
    /// @param[in] entityLabel Display label (e.g. "Movie(s)", "TV Show(s)", "Song(s)").
    /// @param[in] selectedCount Number of selected rows.
    /// @param[in] allowBatchJobs True when NFO/rename queue actions apply (Movies).
    /// @param[in] parent Optional parent widget.
    explicit BulkEditDialog(const QString& entityLabel,
                            int selectedCount,
                            bool allowBatchJobs = true,
                            QWidget* parent = nullptr);

    /// @brief Build a BulkEditPatch from current dialog controls.
    [[nodiscard]] tfm::media::BulkEditPatch buildPatch() const;

    /// @brief Return whether the user requested a batch NFO sidecar rewrite.
    [[nodiscard]] bool writeNfoRequested() const noexcept;

    /// @brief Return whether the user requested a batch rename job.
    [[nodiscard]] bool renameRequested() const noexcept;

    /// @brief Return the batch rename template entered by the user.
    [[nodiscard]] QString renameTemplate() const;

private:
    QComboBox* genresModeCombo_{nullptr};
    QLineEdit* genresEdit_{nullptr};
    QComboBox* tagsModeCombo_{nullptr};
    QLineEdit* tagsEdit_{nullptr};
    QComboBox* watchedCombo_{nullptr};
    QCheckBox* cascadeEpisodesCheck_{nullptr};
    QComboBox* ratingModeCombo_{nullptr};
    QDoubleSpinBox* ratingSpin_{nullptr};
    QLineEdit* ratingSourceEdit_{nullptr};
    QCheckBox* writeNfoCheck_{nullptr};
    QCheckBox* renameCheck_{nullptr};
    QLineEdit* renameTemplateEdit_{nullptr};
};

} // namespace tfm::gui
