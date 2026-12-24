/// @file RenamePreviewDialog.h
/// @brief Standalone Qt6 modal dialog for dry-run rename preview and apply via RenamerEngine.
#pragma once

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLineEdit>
#include <QObject>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QString>
#include <QWidget>

#include "FileManagerController.h"

namespace tfm::gui {

/// @class RenamePreviewDialog
/// @brief Displays live "old -> new" token rename diffs with presets and empty-dir cleanup.
class RenamePreviewDialog final : public QDialog {
    Q_OBJECT

public:
    /// @brief Construct a RenamePreviewDialog for a target folder and movie metadata.
    RenamePreviewDialog(tfm::qt::FileManagerController& controller,
                        const QString& rootDir,
                        const QString& title,
                        int year,
                        QWidget* parent = nullptr);

    /// @brief Return current rendered preview text.
    [[nodiscard]] QString previewText() const;

    /// @brief Update template text and refresh preview.
    void setTemplateText(const QString& tmpl);

    /// @brief Return whether empty source directories will be pruned post-apply.
    [[nodiscard]] bool cleanupEmptyDirs() const noexcept;

    /// @brief Set the empty-directory cleanup checkbox state.
    void setCleanupEmptyDirs(bool enabled);

    /// @brief Apply rename via FileManagerController and return applied count.
    [[nodiscard]] int applyRename();

private:
    void reloadPresets();
    void onPresetChanged(int index);
    void onSavePreset();
    void onDeletePreset();
    void refreshPreview();

    tfm::qt::FileManagerController& controller_;
    QString rootDir_{};
    QComboBox* presetCombo_{nullptr};
    QPushButton* deletePresetBtn_{nullptr};
    QLineEdit* templateEdit_{nullptr};
    QLineEdit* titleEdit_{nullptr};
    QSpinBox* yearSpin_{nullptr};
    QCheckBox* cleanupCheck_{nullptr};
    QPlainTextEdit* previewEdit_{nullptr};
};

} // namespace tfm::gui
