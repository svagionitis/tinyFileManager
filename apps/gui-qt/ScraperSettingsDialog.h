/// @file ScraperSettingsDialog.h
/// @brief Dynamic schema-driven Qt6 dialog for per-provider scraper settings.
#pragma once

#include <map>
#include <string>
#include <vector>

#include <QDialog>
#include <QString>

#include "ScraperConfigSchema.h"

class QCheckBox;
class QComboBox;
class QFormLayout;
class QLineEdit;
class QListWidget;
class QSpinBox;
class QWidget;

namespace tfm::qt {

class FileManagerController;

/// @class ScraperSettingsDialog
/// @brief Lets users view, edit, save, and reset per-provider ScraperConfig entries.
class ScraperSettingsDialog final : public QDialog {
    Q_OBJECT

public:
    /// @brief Construct dialog bound to a FileManagerController.
    explicit ScraperSettingsDialog(FileManagerController& controller,
                                   QWidget* parent = nullptr);

private slots:
    void onProviderChanged(int row);
    void onSaveClicked();
    void onResetClicked();

private:
    void rebuildForm(const QString& providerId);
    void clearFormWidgets();

    FileManagerController& controller_;
    QListWidget* providerList_{nullptr};
    QWidget* formContainer_{nullptr};
    QFormLayout* formLayout_{nullptr};
    QLineEdit* apiKeyEdit_{nullptr};
    QLineEdit* baseUrlEdit_{nullptr};
    QSpinBox* timeoutSpin_{nullptr};

    QString activeProviderId_{};
    std::vector<tfm::scraper::ScraperOptionDef> activeSchema_{};
    std::map<std::string, QLineEdit*> textEdits_{};
    std::map<std::string, QCheckBox*> boolEdits_{};
    std::map<std::string, QSpinBox*> intEdits_{};
    std::map<std::string, QComboBox*> selectEdits_{};
    std::map<std::string, QListWidget*> listEdits_{};
};

} // namespace tfm::qt
