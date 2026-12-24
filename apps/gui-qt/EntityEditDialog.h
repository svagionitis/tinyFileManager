/// @file EntityEditDialog.h
/// @brief Full 7-tab Single-Entity Metadata Editor dialog for Movie, TvShow, and Episode.
#pragma once

#include <cstdint>

#include <vector>

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QObject>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QString>
#include <QTabWidget>
#include <QTableWidget>
#include <QWidget>

#include "MediaEntities.h"

namespace tfm::gui {

/// @enum EntityEditKind
/// @brief Target entity type displayed by EntityEditDialog.
enum class EntityEditKind : std::uint8_t {
    Movie = 0U,
    TvShow,
    Episode
};

/// @class EntityEditDialog
/// @brief Tabbed editor covering Details, Cast, Artwork, Trailers, Media Files, Tags/IDs, and Lock.
class EntityEditDialog final : public QDialog {
    Q_OBJECT

public:
    /// @brief Construct an editor for a Movie entity.
    explicit EntityEditDialog(const tfm::media::Movie& movie, QWidget* parent = nullptr);

    /// @brief Construct an editor for a TvShow entity.
    explicit EntityEditDialog(const tfm::media::TvShow& show, QWidget* parent = nullptr);

    /// @brief Construct an editor for an Episode entity.
    explicit EntityEditDialog(const tfm::media::Episode& episode,
                              const QString& showTitle = {},
                              QWidget* parent = nullptr);

    /// @brief Return the entity kind currently loaded.
    [[nodiscard]] EntityEditKind entityKind() const noexcept { return kind_; }

    /// @brief Validate user inputs before saving.
    [[nodiscard]] bool validateInput(QString& outError) const;

    /// @brief Build the edited Movie payload preserving immutable identity/files.
    [[nodiscard]] tfm::media::Movie buildMovie() const;

    /// @brief Build the edited TvShow payload preserving immutable identity/seasons.
    [[nodiscard]] tfm::media::TvShow buildTvShow() const;

    /// @brief Build the edited Episode payload preserving immutable identity/files.
    [[nodiscard]] tfm::media::Episode buildEpisode() const;

    /// @brief Return true when the user requested an atomic NFO write on save.
    [[nodiscard]] bool writeNfoRequested() const noexcept;

    /// @brief Access the internal QTabWidget (used for inspection and tests).
    [[nodiscard]] QTabWidget* tabWidget() noexcept { return tabs_; }

    /// @brief Programmatically add a cast row (also invoked by the Add button).
    void addCastRow(const QString& name = {}, const QString& role = {}, const QString& thumbUrl = {});

    /// @brief Programmatically move a cast row up or down by delta (-1 or +1).
    void moveCastRow(int row, int delta);

    /// @brief Programmatically remove a cast row.
    void removeCastRow(int row);

    /// @brief Programmatically add an artwork row.
    void addArtworkRow(tfm::media::ArtworkKind kind, const QString& urlOrPath);

    /// @brief Programmatically remove an artwork row.
    void removeArtworkRow(int row);

    /// @brief Set the displayed title directly (helper for tests/automation).
    void setTitleText(const QString& title);

    /// @brief Set the premiered / aired ISO date string directly.
    void setDateText(const QString& isoDate);

    /// @brief Set the release year spinbox directly (0 = unset).
    void setYearValue(int year);

    /// @brief Set the trailer URL string directly.
    void setTrailerUrl(const QString& url);

    /// @brief Set the `<lockdata>` checkbox state directly.
    void setLockData(bool locked);

    /// @brief Set the Write NFO checkbox state directly.
    void setWriteNfo(bool writeNfo);

private:
    void setupUi(const QString& windowTitle, const QString& headerNote);
    void populateMediaFiles(const std::vector<tfm::media::MediaFile>& files);
    void populateExternalIds(const std::vector<tfm::media::ExternalId>& ids);
    void populateRatings(const std::vector<tfm::media::RatingEntry>& ratings);
    void addExtIdRow(tfm::media::ExternalProvider provider, const QString& id, bool isPrimary);
    void addRatingRow(const QString& source, double score, std::uint32_t votes, bool isDefault);
    void onAcceptClicked();
    void updateTrailerStatus();

    EntityEditKind kind_{EntityEditKind::Movie};
    tfm::media::Movie baseMovie_{};
    tfm::media::TvShow baseShow_{};
    tfm::media::Episode baseEpisode_{};

    QTabWidget* tabs_{nullptr};
    QLabel* validationLabel_{nullptr};

    // Tab 1: Details
    QLineEdit* titleEdit_{nullptr};
    QLineEdit* originalTitleEdit_{nullptr};
    QLineEdit* sortTitleEdit_{nullptr};
    QLineEdit* taglineEdit_{nullptr};
    QPlainTextEdit* plotEdit_{nullptr};
    QLineEdit* setNameEdit_{nullptr};
    QSpinBox* yearSpin_{nullptr};
    QSpinBox* runtimeSpin_{nullptr};
    QLineEdit* dateEdit_{nullptr};
    QLineEdit* certEdit_{nullptr};
    QComboBox* statusCombo_{nullptr};
    QComboBox* editionCombo_{nullptr};
    QLineEdit* customEditionEdit_{nullptr};
    QComboBox* sourceCombo_{nullptr};
    QLineEdit* directorsEdit_{nullptr};
    QLineEdit* writersEdit_{nullptr};
    QLineEdit* producersEdit_{nullptr};
    QLineEdit* studiosEdit_{nullptr};
    QLineEdit* countriesEdit_{nullptr};
    QLineEdit* languagesEdit_{nullptr};
    QSpinBox* top250Spin_{nullptr};
    QSpinBox* playCountSpin_{nullptr};
    QCheckBox* watchedCheck_{nullptr};
    QPlainTextEdit* noteEdit_{nullptr};

    // Tab 2: Cast
    QTableWidget* castTable_{nullptr};

    // Tab 3: Artwork
    QTableWidget* artworkTable_{nullptr};

    // Tab 4: Trailers
    QLineEdit* trailerEdit_{nullptr};
    QLabel* trailerStatusLabel_{nullptr};

    // Tab 5: Media Files
    QTableWidget* mediaFilesTable_{nullptr};

    // Tab 6: Tags & IDs
    QLineEdit* genresEdit_{nullptr};
    QLineEdit* tagsEdit_{nullptr};
    QTableWidget* extIdTable_{nullptr};
    QTableWidget* ratingsTable_{nullptr};
    QDoubleSpinBox* epRatingSpin_{nullptr};

    // Tab 7: Lock & Flags
    QCheckBox* lockDataCheck_{nullptr};
    QCheckBox* is3DCheck_{nullptr};
    QCheckBox* isOfflineCheck_{nullptr};
    QCheckBox* writeNfoCheck_{nullptr};
};

} // namespace tfm::gui
