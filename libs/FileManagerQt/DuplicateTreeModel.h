/// @file DuplicateTreeModel.h
/// @brief Tier 2 Qt6 two-level tree model for exact file and perceptual media duplicate groups.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <vector>

#include <QAbstractItemModel>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QVariant>

#include "ExactDuplicateFinder.h"
#include "MediaDuplicateFinder.h"

namespace tfm::qt {

/// @struct DupCopyNode
/// @brief Leaf item representing a single file copy inside a duplicate group.
struct DupCopyNode final {
    std::string fullPath{};      ///< Full filesystem path used for deletion.
    QString displayPath{};       ///< UTF-8 display path.
    QString sizeText{};          ///< Human-readable formatted size.
    QString infoText{};          ///< Resolution/codec/bitrate or exact-byte summary.
    std::uint64_t sizeBytes{0U}; ///< Physical file size in bytes.
    bool recommendedKeep{false}; ///< True for the highest-quality / canonical copy.
    bool checked{false};         ///< User selection state for safe deletion.
};

/// @struct DupGroupNode
/// @brief Top-level group node aggregating two or more duplicate copies.
struct DupGroupNode final {
    QString title{};                    ///< Group heading (e.g. "Group #1 (Video, 2 copies)").
    QString sizeText{};                 ///< Formatted reclaimable bytes for this group.
    QString confidenceText{};           ///< Formatted confidence percentage (e.g. "98%").
    QString reasonText{};               ///< Match reasons (e.g. "Video FP, External ID").
    std::uint64_t reclaimableBytes{0U}; ///< Sum of non-keep copy sizes.
    std::vector<DupCopyNode> copies{};  ///< Ranked copy children.
};

/// @class DuplicateTreeModel
/// @brief Two-level QAbstractItemModel (Group -> Copy) with checkable safe-cleanup rows.
class DuplicateTreeModel final : public QAbstractItemModel {
    Q_OBJECT

public:
    static constexpr int kColPath{0};
    static constexpr int kColSize{1};
    static constexpr int kColInfo{2};
    static constexpr int kColConfidence{3};
    static constexpr int kColReason{4};
    static constexpr int kColKeep{5};
    static constexpr int kColCount{6};

    /// @brief Construct an empty DuplicateTreeModel.
    /// @param[in] parent Optional Qt parent object.
    explicit DuplicateTreeModel(QObject* parent = nullptr);

    /// @brief Populate the model from an ExactDupReport.
    /// @param[in] report Exact byte-by-byte duplicate report.
    void setExactReport(const tfm::file::ExactDupReport& report);

    /// @brief Populate the model from a MediaDupReport.
    /// @param[in] report Perceptual/metadata media duplicate report.
    void setMediaReport(const tfm::media::MediaDupReport& report);

    /// @brief Clear all duplicate groups from the model.
    void clear();

    /// @brief Check every non-recommended copy and uncheck all recommended Keep copies.
    void selectNonKeep();

    /// @brief Return full paths of all currently checked copy rows.
    /// @return List of filesystem paths selected by the user.
    [[nodiscard]] std::vector<std::string> checkedPaths() const;

    /// @brief Compute total bytes across all currently checked copy rows.
    /// @return Sum of checked copy file sizes in bytes.
    [[nodiscard]] std::uint64_t checkedBytes() const noexcept;

    /// @brief Return number of duplicate groups currently held by the model.
    /// @return Top-level group count.
    [[nodiscard]] std::size_t groupCount() const noexcept { return groups_.size(); }

    /// @brief Compute total reclaimable bytes across all groups.
    /// @return Reclaimable bytes sum.
    [[nodiscard]] std::uint64_t totalReclaimableBytes() const noexcept;

    /// @brief Prune deleted file paths from the model and drop groups with < 2 copies left.
    /// @param[in] removed Paths successfully deleted from storage.
    void removePaths(const std::vector<std::string>& removed);

    /// @copydoc QAbstractItemModel::index
    [[nodiscard]] QModelIndex index(int row,
                                    int column,
                                    const QModelIndex& parent = QModelIndex{}) const override;

    /// @copydoc QAbstractItemModel::parent
    [[nodiscard]] QModelIndex parent(const QModelIndex& child) const override;

    /// @copydoc QAbstractItemModel::rowCount
    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex{}) const override;

    /// @copydoc QAbstractItemModel::columnCount
    [[nodiscard]] int columnCount(const QModelIndex& parent = QModelIndex{}) const override;

    /// @copydoc QAbstractItemModel::data
    [[nodiscard]] QVariant data(const QModelIndex& idx,
                                int role = Qt::DisplayRole) const override;

    /// @copydoc QAbstractItemModel::setData
    bool setData(const QModelIndex& idx,
                 const QVariant& value,
                 int role = Qt::EditRole) override;

    /// @copydoc QAbstractItemModel::flags
    [[nodiscard]] Qt::ItemFlags flags(const QModelIndex& idx) const override;

    /// @copydoc QAbstractItemModel::headerData
    [[nodiscard]] QVariant headerData(int section,
                                      Qt::Orientation orientation,
                                      int role = Qt::DisplayRole) const override;

private:
    static constexpr quintptr kGroupParentId{0U};

    std::vector<DupGroupNode> groups_{};
};

} // namespace tfm::qt
