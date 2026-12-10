/// @file SubtitleSearchDialog.h
/// @brief VLsub-inspired Qt6 dialog for searching and saving subtitles alongside videos.
#pragma once

#include <QComboBox>
#include <QDialog>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QString>
#include <QTableView>
#include <QWidget>

#include "FileManagerController.h"
#include "ScraperTypes.h"

namespace tfm::gui {

/// @class SubtitleSearchDialog
/// @brief VLsub-inspired subtitle search & download dialog communicating via FileManagerController.
class SubtitleSearchDialog final : public QDialog {
    Q_OBJECT

public:
    /// @brief Construct a SubtitleSearchDialog for a target video file.
    /// @param[in] controller Non-owning reference to Tier 2 FileManagerController.
    /// @param[in] videoPath Target video path (auto-computes hash and parses title/S/E).
    /// @param[in] parent Optional parent widget.
    explicit SubtitleSearchDialog(tfm::qt::FileManagerController& controller,
                                  const QString& videoPath = QString{},
                                  QWidget* parent = nullptr);

    /// @brief Load a video path, compute its 16-char OpenSubtitles hash, and pre-fill title/S/E.
    /// @param[in] videoPath Target video path.
    void loadVideoPath(const QString& videoPath);

    /// @brief Return the computed 16-char OpenSubtitles hash displayed in the dialog.
    [[nodiscard]] QString movieHashText() const;

    /// @brief Build a SubtitleQuery reflecting the current dialog fields and requested mode.
    /// @param[in] mode HashOnly, NameOnly, or HashThenName.
    /// @return Populated SubtitleQuery.
    [[nodiscard]] tfm::scraper::SubtitleQuery buildQuery(
        tfm::scraper::SubtitleSearchMode mode) const;

    /// @brief Return current text displayed in the live Whisper caption preview pane.
    [[nodiscard]] QString livePreviewText() const;

private:
    tfm::qt::FileManagerController& controller_;
    QLineEdit* videoEdit_{nullptr};
    QLineEdit* hashEdit_{nullptr};
    QLineEdit* titleEdit_{nullptr};
    QSpinBox* seasonSpin_{nullptr};
    QSpinBox* episodeSpin_{nullptr};
    QComboBox* langCombo_{nullptr};
    QComboBox* hiCombo_{nullptr};
    QTableView* resultsView_{nullptr};
    QPlainTextEdit* livePreview_{nullptr};
};

} // namespace tfm::gui
