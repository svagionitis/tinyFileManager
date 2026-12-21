/// @file DiagnosticsDialog.h
/// @brief Modal Qt6 External Tool Diagnostics dialog (`doctor` parity with tfm-cli/tfm-tui).
#pragma once

#include <QDialog>
#include <QObject>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QString>
#include <QWidget>

#include "FileManagerController.h"

namespace tfm::gui {

/// @class DiagnosticsDialog
/// @brief Displays availability of external tools (ffmpeg, gst-launch-1.0, whisper-cli, yt-dlp).
class DiagnosticsDialog final : public QDialog {
    Q_OBJECT

public:
    /// @brief Construct a DiagnosticsDialog bound to FileManagerController.
    explicit DiagnosticsDialog(tfm::qt::FileManagerController& controller,
                               QWidget* parent = nullptr);

    /// @brief Return rendered diagnostics report text.
    [[nodiscard]] QString reportText() const;

    /// @brief Re-run tool checks and refresh display.
    void refreshReport();

private:
    tfm::qt::FileManagerController& controller_;
    QPlainTextEdit* reportEdit_{nullptr};
    QPushButton* rollbackBtn_{nullptr};
    QPushButton* resumeBtn_{nullptr};
};

} // namespace tfm::gui
