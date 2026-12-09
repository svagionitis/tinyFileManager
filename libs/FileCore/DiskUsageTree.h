/// @file DiskUsageTree.h
/// @brief Arena-indexed, iterative hierarchical disk-usage tree for FileCore visualizations.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "FileScanner.h"
#include "FileValueObjects.h"

namespace tfm::file {

/// @brief Sentinel node index representing an absent parent, child, or sibling.
inline constexpr std::uint32_t kInvalidDiskNode{0xFFFFFFFFU};

/// @struct DiskNode
/// @brief Single directory or file node stored contiguously inside DiskUsageTree.
struct DiskNode final {
    std::uint32_t parentIdx{kInvalidDiskNode};      ///< Index of parent node (kInvalidDiskNode for root).
    std::uint32_t firstChildIdx{kInvalidDiskNode};  ///< Head of intrusive sibling linked list.
    std::uint32_t nextSiblingIdx{kInvalidDiskNode}; ///< Next sibling under the same parent.
    std::uint64_t ownBytes{0U};                     ///< Direct file size in bytes (0 for directories).
    std::uint64_t totalBytes{0U};                   ///< Aggregated subtree size in bytes (saturating).
    std::uint32_t fileCount{0U};                    ///< Number of files in subtree.
    std::uint32_t dirCount{0U};                     ///< Number of subdirectories in subtree.
    std::uint16_t depth{0U};                        ///< Distance from root (root = 0).
    MediaFileKind kind{MediaFileKind::Other};       ///< File kind or dominant child kind.
    bool isDirectory{false};                        ///< True for directories and virtual roots.
    std::string name{};                             ///< Single path segment display label.
    std::string fullPath{};                         ///< Full filesystem path.
};

/// @class DiskUsageTree
/// @brief Zero-Qt, zero-recursion arena tree aggregating scanned files into a size hierarchy.
class DiskUsageTree final {
public:
    static constexpr std::uint16_t kMaxTreeDepth{64U};

    /// @brief Build a hierarchical disk-usage tree from one or more ScanRootResult lists.
    /// @param[in] results Per-root scan results from FileScanner::scanMulti().
    /// @return Populated DiskUsageTree (root node is always index 0 when non-empty).
    [[nodiscard]] static DiskUsageTree build(const std::vector<ScanRootResult>& results);

    /// @brief Build a hierarchical disk-usage tree from a single scanned root directory.
    /// @param[in] rootDir Root directory path.
    /// @param[in] entries Scanned entries under rootDir.
    /// @return Populated DiskUsageTree (root node is index 0).
    [[nodiscard]] static DiskUsageTree buildSingle(std::string_view rootDir,
                                                   const std::vector<ScannedEntry>& entries);

    /// @brief Return total number of nodes stored in the arena.
    /// @return Node count (0 if empty).
    [[nodiscard]] std::size_t nodeCount() const noexcept { return nodes_.size(); }

    /// @brief Check whether the tree contains no nodes.
    /// @return True if empty.
    [[nodiscard]] bool empty() const noexcept { return nodes_.empty(); }

    /// @brief Safe bounds-checked node lookup by arena index.
    /// @param[in] idx Arena index.
    /// @return Pointer to DiskNode, or nullptr if out of range.
    [[nodiscard]] const DiskNode* nodeAt(std::uint32_t idx) const noexcept;

    /// @brief Return direct children of idx sorted by (totalBytes desc, name asc).
    /// @param[in] idx Parent arena index.
    /// @return Ordered vector of child arena indices.
    [[nodiscard]] std::vector<std::uint32_t> childrenOf(std::uint32_t idx) const;

    /// @brief Return the path of node indices from root (0) down to idx.
    /// @param[in] idx Target arena index.
    /// @return Ordered breadcrumb indices (empty if idx is invalid).
    [[nodiscard]] std::vector<std::uint32_t> breadcrumbPath(std::uint32_t idx) const;

private:
    std::vector<DiskNode> nodes_{};
};

} // namespace tfm::file
