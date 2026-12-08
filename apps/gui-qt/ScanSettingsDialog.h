/// @file ScanSettingsDialog.h
/// @brief Client-side FreeFileSync-style scan concurrency and comparison settings dialog.
#pragma once

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QTableWidget>
#include <QWidget>

#include "FileManagerController.h"
#include "ScanSettings.h"

namespace tfm::gui {

/// @class ScanSettingsDialog
/// @brief Dialog allowing users to configure per-device scan threads and comparison rules.
class ScanSettingsDialog final : public QDialog {
    Q_OBJECT

public:
    /// @brief Construct ScanSettingsDialog bound to a Tier 2 FileManagerController.
    /// @param[in] controller Non-owning reference to FileManagerController.
    /// @param[in] parent Optional parent widget.
    explicit ScanSettingsDialog(tfm::qt::FileManagerController& controller,
                                QWidget* parent = nullptr);

    /// @brief Build a ScanSettings value object from current UI widget values.
    /// @return Populated ScanSettings struct.
    [[nodiscard]] tfm::file::ScanSettings currentSettings() const;

    /// @brief Load a ScanSettings value object into the dialog widgets.
    /// @param[in] settings Settings to display.
    void loadFromSettings(const tfm::file::ScanSettings& settings);

    /// @brief Apply current widget values to the controller and accept the dialog.
    void applyAndAccept();

    /// @brief Restore default ScanSettings values into the dialog widgets.
    void resetDefaults();

private:
    void setupUi();
    void populateDeviceTable(const tfm::file::ScanSettings& settings);

    tfm::qt::FileManagerController& controller_;
    QComboBox* modeCombo_{nullptr};
    QSpinBox* fixedOpsSpin_{nullptr};
    QSpinBox* ssdOpsSpin_{nullptr};
    QSpinBox* hddOpsSpin_{nullptr};
    QSpinBox* netOpsSpin_{nullptr};
    QSpinBox* unkOpsSpin_{nullptr};
    QTableWidget* deviceTable_{nullptr};

    QComboBox* compareCombo_{nullptr};
    QSpinBox* toleranceSpin_{nullptr};
    QComboBox* symlinkCombo_{nullptr};
    QSpinBox* maxDepthSpin_{nullptr};
    QCheckBox* hiddenCheck_{nullptr};
    QPlainTextEdit* ignoreEdit_{nullptr};
};

} // namespace tfm::gui
