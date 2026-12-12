/// @file FacetFilterBar.h
/// @brief Compact Qt6 faceted & missing-metadata filter bar for Movies and TV Shows views.
#pragma once

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QObject>
#include <QPushButton>
#include <QSpinBox>
#include <QWidget>

#include "MediaFilter.h"

namespace tfm::gui {

/// @class FacetFilterBar
/// @brief Horizontal filter strip emitting MediaFilterCriteria on any facet change.
class FacetFilterBar final : public QWidget {
    Q_OBJECT

public:
    /// @brief Construct a FacetFilterBar with all facets reset to default.
    /// @param[in] parent Optional parent widget.
    explicit FacetFilterBar(QWidget* parent = nullptr);

    /// @brief Build current MediaFilterCriteria from all active UI controls.
    /// @return Populated MediaFilterCriteria.
    [[nodiscard]] tfm::media::MediaFilterCriteria currentCriteria() const;

    /// @brief Reset all facet controls back to default (pass-all).
    void clearFilters();

    /// @brief Update the live "Showing X / Y" match counter label.
    /// @param[in] shown Visible filtered row count.
    /// @param[in] total Total source row count.
    void updateMatchCount(int shown, int total);

signals:
    /// @brief Emitted whenever any facet control changes.
    void criteriaChanged(const tfm::media::MediaFilterCriteria& criteria);

private:
    void emitCurrent();

    QCheckBox* missingNfoCheck_{nullptr};
    QCheckBox* missingArtCheck_{nullptr};
    QCheckBox* missingSubsCheck_{nullptr};
    QCheckBox* duplicatesCheck_{nullptr};
    QComboBox* watchedCombo_{nullptr};
    QComboBox* resCombo_{nullptr};
    QComboBox* codecCombo_{nullptr};
    QSpinBox* minYearSpin_{nullptr};
    QSpinBox* maxYearSpin_{nullptr};
    QPushButton* clearBtn_{nullptr};
    QLabel* countLabel_{nullptr};
};

} // namespace tfm::gui
