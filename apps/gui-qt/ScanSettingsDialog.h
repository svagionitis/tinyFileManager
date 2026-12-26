/// @file ScanSettingsDialog.h
/// @brief Client-side FreeFileSync-style scan concurrency and tinyMediaManager grouping settings dialog.
#pragma once

#include <cstdint>

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QTableWidget>
#include <QWidget>

#include "FileManagerController.h"
#include "MediaScanSettings.h"
#include "NfoCodec.h"
#include "NfoNamingPolicy.h"
#include "ScanSettings.h"

namespace tfm::gui {

/// @class ScanSettingsDialog
/// @brief Dialog allowing users to configure per-device scan threads, comparison rules, and media grouping.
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

    /// @brief Build a MediaScanSettings value object from current UI widget values.
    /// @return Populated MediaScanSettings struct.
    [[nodiscard]] tfm::media::MediaScanSettings currentMediaSettings() const;

    /// @brief Load a ScanSettings value object into the dialog widgets.
    /// @param[in] settings Settings to display.
    void loadFromSettings(const tfm::file::ScanSettings& settings);

    /// @brief Load a MediaScanSettings value object into the dialog widgets.
    /// @param[in] settings Media grouping settings to display.
    void loadMediaSettings(const tfm::media::MediaScanSettings& settings);

    /// @brief Return the currently selected NFO serialization dialect.
    /// @return Selected NfoDialect.
    [[nodiscard]] tfm::media::NfoDialect currentNfoDialect() const;

    /// @brief Select an NFO dialect in the dialog combo box.
    /// @param[in] dialect Dialect to select.
    void loadNfoDialect(tfm::media::NfoDialect dialect);

    /// @brief Return currently selected NfoNamingPolicy from dialog widgets.
    [[nodiscard]] tfm::media::NfoNamingPolicy currentNfoNamingPolicy() const;

    /// @brief Load an NfoNamingPolicy into dialog checkboxes and disc placement combo.
    void loadNfoNamingPolicy(const tfm::media::NfoNamingPolicy& policy);

    /// @brief Return whether local `.actors/` headshot caching is checked.
    [[nodiscard]] bool cacheActorThumbs() const;

    /// @brief Set local `.actors/` headshot caching checkbox.
    void setCacheActorThumbs(bool enabled);

    /// @brief Return whether OS folder auto-watch is checked.
    [[nodiscard]] bool autoWatchEnabled() const;

    /// @brief Return configured OS folder auto-watch debounce window (ms).
    [[nodiscard]] std::uint32_t autoWatchDebounceMs() const;

    /// @brief Set OS folder auto-watch checkbox and debounce spinbox values.
    void setAutoWatchOptions(bool enabled, std::uint32_t debounceMs);

    /// @brief Return whether the embedded HTTP REST API server checkbox is checked.
    [[nodiscard]] bool apiEnabled() const;

    /// @brief Return the configured REST API bind host (IPv4, IPv6, or hostname).
    [[nodiscard]] QString apiHost() const;

    /// @brief Return the configured REST API TCP port (0 selects an ephemeral port).
    [[nodiscard]] std::uint16_t apiPort() const;

    /// @brief Return the configured REST API secret key.
    [[nodiscard]] QString apiKey() const;

    /// @brief Populate the REST API server controls.
    void setApiOptions(bool enabled,
                       const QString& host,
                       std::uint16_t port,
                       const QString& key);

    /// @brief Apply current widget values to the controller and accept the dialog.
    void applyAndAccept();

    /// @brief Restore default ScanSettings and MediaScanSettings values into the dialog widgets.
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
    QCheckBox* autoWatchCheck_{nullptr};
    QSpinBox* autoWatchDebounceSpin_{nullptr};
    QPlainTextEdit* ignoreEdit_{nullptr};

    QCheckBox* stackingCheck_{nullptr};
    QCheckBox* discFoldersCheck_{nullptr};
    QCheckBox* ignoreSamplesCheck_{nullptr};
    QCheckBox* parseNfoCheck_{nullptr};
    QCheckBox* musicSidecarsCheck_{nullptr};
    QCheckBox* probeOnScanCheck_{nullptr};
    QComboBox* nfoDialectCombo_{nullptr};
    QCheckBox* nfoStemCheck_{nullptr};
    QCheckBox* nfoMovieCheck_{nullptr};
    QCheckBox* nfoDiscCheck_{nullptr};
    QCheckBox* nfoFolderCheck_{nullptr};
    QComboBox* discPlacementCombo_{nullptr};
    QCheckBox* skipMultiMovieCheck_{nullptr};
    QCheckBox* cacheActorsCheck_{nullptr};
    QComboBox* musicLayoutCombo_{nullptr};
    QSpinBox* minVideoMbSpin_{nullptr};
    QSpinBox* minAudioKbSpin_{nullptr};
    QLineEdit* markerFilesEdit_{nullptr};
    QLineEdit* excludeFoldersEdit_{nullptr};
    QLineEdit* extrasFoldersEdit_{nullptr};
    QLineEdit* subsFoldersEdit_{nullptr};
    QLineEdit* trailersFoldersEdit_{nullptr};
    QLineEdit* artworkFoldersEdit_{nullptr};
    QLineEdit* cleanTokensEdit_{nullptr};

    QCheckBox* apiEnabledCheck_{nullptr};
    QLineEdit* apiHostEdit_{nullptr};
    QSpinBox* apiPortSpin_{nullptr};
    QLineEdit* apiKeyEdit_{nullptr};
    QLabel* apiStatusLabel_{nullptr};
};

} // namespace tfm::gui
