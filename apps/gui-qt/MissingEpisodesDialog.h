/// @file MissingEpisodesDialog.h
/// @brief Modal dialog displaying missing episodes with Specials/Unaired toggles.
#pragma once

#include <string>

#include <QCheckBox>
#include <QDialog>
#include <QLabel>
#include <QPlainTextEdit>
#include <QWidget>

#include "FileManagerController.h"

namespace tfm::gui {

/// @class MissingEpisodesDialog
/// @brief Diffs local episodes against scraped catalog entries for one TV show.
class MissingEpisodesDialog final : public QDialog {
    Q_OBJECT

public:
    /// @brief Construct the Missing Episodes dialog for showRow.
    /// @param[in] controller Non-owning reference to Tier 2 controller.
    /// @param[in] showRow Source row index in tvShowModel().
    /// @param[in] parent Optional parent widget.
    MissingEpisodesDialog(tfm::qt::FileManagerController& controller,
                          int showRow,
                          QWidget* parent = nullptr);

private:
    void refresh();

    tfm::qt::FileManagerController& controller_;
    int showRow_{0};
    std::string todayIso_{};
    QCheckBox* spCheck_{nullptr};
    QCheckBox* unCheck_{nullptr};
    QLabel* summaryLbl_{nullptr};
    QPlainTextEdit* listEdit_{nullptr};
};

} // namespace tfm::gui
