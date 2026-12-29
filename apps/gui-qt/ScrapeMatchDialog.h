/// @file ScrapeMatchDialog.h
/// @brief Modal Qt6 Interactive Scrape & Match Dialog (search -> pick candidate -> choose fields).
#pragma once

#include <string>
#include <vector>

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QModelIndex>
#include <QObject>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QString>
#include <QTableWidget>
#include <QWidget>

#include "FileManagerController.h"
#include "MediaEntities.h"
#include "MetadataMerge.h"
#include "ScraperTypes.h"

namespace tfm::gui {

/// @class ScrapeMatchDialog
/// @brief 3-stage interactive scrape dialog: search, candidate preview, and field-overwrite picker.
class ScrapeMatchDialog final : public QDialog {
    Q_OBJECT

public:
    /// @brief Construct a ScrapeMatchDialog targeting a specific entity row.
    /// @param[in] controller Non-owning Tier 2 FileManagerController facade.
    /// @param[in] kind Target ScraperMediaKind (Movie, TvShow, or Song).
    /// @param[in] sourceRow Zero-based source row index in the corresponding table model.
    /// @param[in] parent Optional parent widget.
    ScrapeMatchDialog(tfm::qt::FileManagerController& controller,
                      tfm::scraper::ScraperMediaKind kind,
                      int sourceRow,
                      QWidget* parent = nullptr);

    /// @brief Set search title and optional year (0 = Any).
    void setSearchQuery(const QString& title, int year = 0);

    /// @brief Trigger an asynchronous search using the current bar inputs.
    void triggerSearch();

    /// @brief Programmatically select a candidate row and fetch its details for diff preview.
    /// @param[in] row Zero-based row in scrapeCandidateModel().
    /// @return True if details were fetched cleanly.
    [[nodiscard]] bool selectCandidate(int row);

    /// @brief Return the currently selected candidate row (-1 if none).
    [[nodiscard]] int selectedCandidateRow() const noexcept { return selectedCandidateRow_; }

    /// @brief Return the candidate plot/overview preview text.
    [[nodiscard]] QString candidateOverviewText() const;

    /// @brief Return the number of field diff rows currently displayed.
    [[nodiscard]] int fieldRowCount() const;

    /// @brief Toggle a specific field diff row checkbox by canonical key (e.g. "plot").
    void setFieldChecked(const QString& fieldKey, bool checked);

    /// @brief Build a ScrapeFieldMask reflecting the current field checklist state.
    [[nodiscard]] tfm::scraper::ScrapeFieldMask fieldMask() const;

    /// @brief Return the currently selected OverwriteMode.
    [[nodiscard]] tfm::scraper::OverwriteMode overwriteMode() const noexcept;

    /// @brief Set the OverwriteMode dropdown programmatically.
    void setOverwriteMode(tfm::scraper::OverwriteMode mode);

    /// @brief Apply the fetched candidate fields to the target entity via FileManagerController.
    /// @return Number of fields updated on the target entity.
    [[nodiscard]] int applySelection();

private:
    void setupUi();
    void prefillTargetQuery();
    void onSearchClicked();
    void onCandidateChanged(const QModelIndex& current);
    void onPinClicked();
    void onRejectClicked();
    void onPosterReady(const QString& posterUrl);
    void populateDiffTable(const std::vector<tfm::scraper::FieldDiffRow>& rows);
    void setAllFieldsChecked(bool checked);
    void selectChangedFields();
    void updateApplyEnabled();
    void updatePosterLabel(const QString& posterUrl);

    tfm::qt::FileManagerController& controller_;
    tfm::scraper::ScraperMediaKind kind_{tfm::scraper::ScraperMediaKind::Movie};
    int sourceRow_{-1};
    int selectedCandidateRow_{-1};
    QString currentPosterUrl_{};
    bool hasFetchedDetails_{false};
    tfm::media::Movie fetchedMovie_{};
    tfm::media::TvShow fetchedShow_{};
    tfm::media::Song fetchedSong_{};
    std::vector<std::string> diffKeys_{};

    QComboBox* providerCombo_{nullptr};
    QLineEdit* queryEdit_{nullptr};
    QSpinBox* yearSpin_{nullptr};
    QComboBox* langCombo_{nullptr};
    QPushButton* searchBtn_{nullptr};
    QLabel* statusLabel_{nullptr};

    QListView* candidateList_{nullptr};
    QLabel* posterLabel_{nullptr};
    QLabel* metaHeaderLabel_{nullptr};
    QPlainTextEdit* overviewEdit_{nullptr};
    QPushButton* pinBtn_{nullptr};
    QPushButton* rejectBtn_{nullptr};

    QComboBox* overwriteCombo_{nullptr};
    QTableWidget* diffTable_{nullptr};
    QCheckBox* writeNfoCheck_{nullptr};
    QPushButton* applyBtn_{nullptr};
};

} // namespace tfm::gui
