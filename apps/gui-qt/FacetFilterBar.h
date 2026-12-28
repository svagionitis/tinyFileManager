/// @file FacetFilterBar.h
/// @brief Compact Qt6 faceted & missing-metadata filter bar for Movies and TV Shows views.
#pragma once

#include <cstdint>

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QObject>
#include <QPair>
#include <QPushButton>
#include <QSpinBox>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include "MediaFilter.h"

class QTimer;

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

    /// @brief Populate all facet UI controls from criteria and emit criteriaChanged once.
    /// @param[in] criteria Filter criteria to apply.
    void applyCriteria(const tfm::media::MediaFilterCriteria& criteria);

    /// @brief Populate the saved-preset selector dropdown without emitting loadPresetRequested.
    /// @param[in] names Saved preset labels.
    void setPresetNames(const QStringList& names);

    /// @brief Select a named preset in the dropdown if present (index 0 if empty/not found).
    /// @param[in] name Preset label.
    void selectPreset(const QString& name);

    /// @brief Return currently selected preset name, or empty if placeholder is active.
    [[nodiscard]] QString selectedPresetName() const;

    /// @brief Update the live "Showing X / Y" match counter label.
    /// @param[in] shown Visible filtered row count.
    /// @param[in] total Total source row count.
    void updateMatchCount(int shown, int total);

    /// @brief Refresh dynamic Genre/Tag/Cert/Studio/MovieSet dropdowns preserving current selection.
    /// @param[in] opts Distinct sorted facet values from the active catalog.
    void setFacetOptions(const tfm::media::MediaFacetOptions& opts);

    /// @brief Refresh Data Source dropdown entries without emitting criteriaChanged.
    /// @param[in] sources Ordered `(sourceId, displayLabel)` pairs.
    void setDataSources(const QVector<QPair<std::uint64_t, QString>>& sources);

    /// @brief Show or hide the collapsible primary-facets drawer.
    /// @param[in] visible True to display the drawer.
    void setDrawerVisible(bool visible);

    /// @brief Check whether the collapsible primary-facets drawer is currently visible.
    [[nodiscard]] bool isDrawerVisible() const noexcept;

    /// @brief Count active UI-bound facet filters (excludes textQuery).
    /// @return Number of active facets.
    [[nodiscard]] int activeFilterCount() const;

    /// @brief Show or hide the secondary extended-facets row.
    /// @param[in] visible True to display Row 2.
    void setExtendedVisible(bool visible);

    /// @brief Check whether the secondary extended-facets row is currently visible.
    [[nodiscard]] bool isExtendedVisible() const noexcept;

    /// @brief Cancel any pending debounce timer and emit criteriaChanged immediately.
    void flushCriteria();

    /// @brief Check whether a coalesced criteriaChanged emission is currently pending.
    [[nodiscard]] bool hasPendingEmit() const noexcept;

signals:
    /// @brief Emitted whenever any facet control changes.
    void criteriaChanged(const tfm::media::MediaFilterCriteria& criteria);

    /// @brief Emitted when the user clicks "Save..." to store current criteria as a preset.
    void savePresetRequested();

    /// @brief Emitted when the user picks a saved preset from the dropdown.
    void loadPresetRequested(const QString& name);

    /// @brief Emitted when the user clicks "Del" to remove the selected preset.
    void deletePresetRequested(const QString& name);

private:
    void emitCurrent();
    void updateSummaryControls();

    bool updating_{false};
    QTimer* emitTimer_{nullptr};
    QPushButton* filtersBtn_{nullptr};
    QWidget* drawerRow_{nullptr};
    QComboBox* presetCombo_{nullptr};
    QPushButton* savePresetBtn_{nullptr};
    QPushButton* delPresetBtn_{nullptr};
    QCheckBox* missingNfoCheck_{nullptr};
    QCheckBox* missingArtCheck_{nullptr};
    QCheckBox* missingSubsCheck_{nullptr};
    QCheckBox* missingTrailerCheck_{nullptr};
    QCheckBox* duplicatesCheck_{nullptr};
    QComboBox* watchedCombo_{nullptr};
    QComboBox* resCombo_{nullptr};
    QComboBox* codecCombo_{nullptr};
    QSpinBox* minYearSpin_{nullptr};
    QSpinBox* maxYearSpin_{nullptr};
    QPushButton* moreBtn_{nullptr};
    QPushButton* clearBtn_{nullptr};
    QLabel* countLabel_{nullptr};

    QWidget* extendedRow_{nullptr};
    QComboBox* genreCombo_{nullptr};
    QComboBox* tagCombo_{nullptr};
    QComboBox* certCombo_{nullptr};
    QComboBox* studioCombo_{nullptr};
    QComboBox* mediaSourceCombo_{nullptr};
    QComboBox* dataSourceCombo_{nullptr};
    QComboBox* movieSetCombo_{nullptr};
};

} // namespace tfm::gui
