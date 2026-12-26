/// @file EpisodeOrderDialog.h
/// @brief Side-by-side Episode Order Compare dialog with remote group fetch.
#pragma once

#include <vector>

#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QPlainTextEdit>
#include <QWidget>

#include "EpisodeOrdering.h"
#include "FileManagerController.h"

namespace tfm::gui {

/// @class EpisodeOrderDialog
/// @brief Compares and applies Aired/DVD/Absolute/Streaming/Digital episode orders.
class EpisodeOrderDialog final : public QDialog {
    Q_OBJECT

public:
    /// @brief Construct the Episode Order Compare dialog for showRow.
    /// @param[in] controller Non-owning reference to Tier 2 controller.
    /// @param[in] showRow Source row index in tvShowModel().
    /// @param[in] parent Optional parent widget.
    EpisodeOrderDialog(tfm::qt::FileManagerController& controller,
                       int showRow,
                       QWidget* parent = nullptr);

private:
    void seedLocalGroups();
    [[nodiscard]] tfm::media::EpisodeGroup currentGroup() const;
    void refresh();
    void fetchRemote();

    tfm::qt::FileManagerController& controller_;
    int showRow_{0};
    std::vector<tfm::media::EpisodeGroup> groups_{};
    QComboBox* orderCombo_{nullptr};
    QLabel* statusLbl_{nullptr};
    QPlainTextEdit* diffEdit_{nullptr};
};

} // namespace tfm::gui
