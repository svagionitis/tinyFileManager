/// @file VisualInspectorWidget.h
/// @brief Rich visual inspector panel with artwork preview, links, cast strip, and OS launchers.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <vector>

#include <QString>
#include <QWidget>

#include "MediaInspectorBuilder.h"

class QHBoxLayout;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QScrollArea;

namespace tfm::gui {

/// @class VisualInspectorWidget
/// @brief Displays poster/fanart preview, external ID links, cast thumbnails, launchers, and probe details.
class VisualInspectorWidget final : public QWidget {
    Q_OBJECT

public:
    static constexpr std::int64_t kMaxImageBytes{8LL * 1024LL * 1024LL};

    /// @brief Construct an empty VisualInspectorWidget with placeholder artwork.
    explicit VisualInspectorWidget(QWidget* parent = nullptr);

    /// @brief Populate all inspector sections from a Tier 1 InspectorViewData snapshot.
    void setInspectorData(const tfm::media::InspectorViewData& viewData);

    /// @brief Clear all fields back to placeholder state.
    void clear();

    /// @brief Access the embedded read-only technical details text edit.
    [[nodiscard]] QPlainTextEdit* detailsEdit() const noexcept { return detailsEdit_; }

    /// @brief Access the Play Media launcher button (for tests and accessibility).
    [[nodiscard]] QPushButton* playButton() const noexcept { return playButton_; }

    /// @brief Access the Open Folder launcher button (for tests and accessibility).
    [[nodiscard]] QPushButton* openFolderButton() const noexcept { return openFolderButton_; }

    /// @brief Access the external ID links label.
    [[nodiscard]] QLabel* linksLabel() const noexcept { return linksLabel_; }

    /// @brief Access the poster preview label.
    [[nodiscard]] QLabel* posterLabel() const noexcept { return posterLabel_; }

    /// @brief Return number of cast cards currently rendered in the strip.
    [[nodiscard]] int castCardCount() const noexcept { return castCardCount_; }

private:
    void rebuildCastStrip(const std::vector<tfm::media::CastCard>& cast);
    void updateArtworkLabel(QLabel* label, const std::string& path, int maxW, int maxH,
                            const QString& placeholder);

    QLabel* fanartLabel_{nullptr};
    QLabel* posterLabel_{nullptr};
    QLabel* headingLabel_{nullptr};
    QLabel* subheadingLabel_{nullptr};
    QPushButton* playButton_{nullptr};
    QPushButton* openFolderButton_{nullptr};
    QLabel* linksLabel_{nullptr};
    QScrollArea* castScroll_{nullptr};
    QWidget* castContainer_{nullptr};
    QHBoxLayout* castLayout_{nullptr};
    QPlainTextEdit* detailsEdit_{nullptr};
    QString primaryMediaPath_{};
    QString mediaFolderPath_{};
    int castCardCount_{0};
};

} // namespace tfm::gui
