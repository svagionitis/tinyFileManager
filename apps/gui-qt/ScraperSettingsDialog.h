/// @file ScraperSettingsDialog.h
/// @brief Tabbed Qt6 dialog for common per-module ScrapeSettings and per-provider ScraperConfig.
#pragma once

#include <map>
#include <string>
#include <vector>

#include <QDialog>
#include <QString>

#include "ScraperConfigSchema.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QTabWidget;
class QWidget;

namespace tfm::qt {

class FileManagerController;

/// @class ScraperSettingsDialog
/// @brief Lets users view, edit, save, and reset common ScrapeSettings and per-provider configs.
class ScraperSettingsDialog final : public QDialog {
    Q_OBJECT

public:
    /// @brief Construct dialog bound to a FileManagerController.
    explicit ScraperSettingsDialog(FileManagerController& controller,
                                   QWidget* parent = nullptr);

private slots:
    void onModuleChanged(int index);
    void onProviderChanged(int row);
    void onSaveClicked();
    void onResetClicked();
    void onCheckHealthClicked();
    void onDoctorCompleted(int count, int unhealthyCount);
    void onHttpLogRecorded(const QString& line);

private:
    QWidget* buildCommonTab();
    QWidget* buildProvidersTab();
    QWidget* buildDoctorTab();
    QWidget* buildPinsRetryTab();
    QWidget* buildHttpLogTab();
    void refreshDoctorTable();
    void refreshPinsRetryTables();
    void loadCommon(int moduleIdx);
    void saveCommon();
    void resetCommon();
    void setAllFields(bool checked);
    void refreshCacheRetryLabels();
    void rebuildForm(const QString& providerId);
    void clearFormWidgets();

    FileManagerController& controller_;
    QTabWidget* tabs_{nullptr};

    // Common tab widgets.
    QComboBox* moduleCombo_{nullptr};
    QComboBox* preferredCombo_{nullptr};
    QLineEdit* fallbackEdit_{nullptr};
    QLineEdit* artworkEdit_{nullptr};
    QLineEdit* subtitleEdit_{nullptr};
    QLineEdit* trailerEdit_{nullptr};
    QComboBox* languageCombo_{nullptr};
    QLineEdit* certCountryEdit_{nullptr};
    QLineEdit* relCountryEdit_{nullptr};
    QDoubleSpinBox* minScoreSpin_{nullptr};
    QCheckBox* enableFallbackChk_{nullptr};
    QComboBox* overwriteCombo_{nullptr};
    QCheckBox* fetchRatingsChk_{nullptr};
    QLineEdit* ratingSourcesEdit_{nullptr};
    QCheckBox* capitalizeTitlesChk_{nullptr};
    QLineEdit* artLangsEdit_{nullptr};
    QCheckBox* textlessFanartChk_{nullptr};
    QLineEdit* subLangsEdit_{nullptr};
    QCheckBox* autoSubChk_{nullptr};
    std::map<std::string, QCheckBox*> fieldChecks_{};
    std::map<std::string, QComboBox*> fieldProviderCombos_{};

    QLabel* cacheStatusLabel_{nullptr};
    QLabel* retryStatusLabel_{nullptr};

    // Providers tab widgets.
    QListWidget* providerList_{nullptr};
    QWidget* formContainer_{nullptr};
    QFormLayout* formLayout_{nullptr};
    QLineEdit* apiKeyEdit_{nullptr};
    QLineEdit* baseUrlEdit_{nullptr};
    QSpinBox* timeoutSpin_{nullptr};
    QCheckBox* allowPrivateChk_{nullptr};
    QPushButton* healthBtn_{nullptr};
    QLabel* healthStatusLabel_{nullptr};

    // Doctor tab widgets.
    QTableWidget* doctorTable_{nullptr};

    // Pins & Retry tab widgets.
    QTableWidget* pinsTable_{nullptr};
    QTableWidget* retryTable_{nullptr};
    QSpinBox* retryMaxAttemptsSpin_{nullptr};

    // HTTP Log tab widgets.
    QPlainTextEdit* httpLogEdit_{nullptr};

    QString activeProviderId_{};
    std::vector<tfm::scraper::ScraperOptionDef> activeSchema_{};
    std::map<std::string, QLineEdit*> textEdits_{};
    std::map<std::string, QCheckBox*> boolEdits_{};
    std::map<std::string, QSpinBox*> intEdits_{};
    std::map<std::string, QComboBox*> selectEdits_{};
    std::map<std::string, QListWidget*> listEdits_{};
};

} // namespace tfm::qt
