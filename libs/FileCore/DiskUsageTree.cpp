/// @file DiskUsageTree.cpp
/// @brief Implementation of arena-indexed, iterative DiskUsageTree aggregation.
#include "DiskUsageTree.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <limits>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "FileScanner.h"
#include "FileValueObjects.h"

namespace tfm::file {

namespace {

[[nodiscard]] std::uint64_t saturatingAdd(std::uint64_t a, std::uint64_t b) noexcept {
    const std::uint64_t maxVal{std::numeric_limits<std::uint64_t>::max()};
    if (a > maxVal - b) {
        return maxVal;
    }
    return a + b;
}

[[nodiscard]] std::string joinSegPath(std::string_view base, std::string_view seg) {
    if (base.empty()) {
        return std::string{seg};
    }
    if (seg.empty()) {
        return std::string{base};
    }
    std::string out{base};
    if (out.back() != '/' && out.back() != '\\') {
        out.push_back('/');
    }
    out.append(seg);
    return out;
}

struct ChildLookupKey final {
    std::uint32_t parentIdx{0U};
    std::string name{};

    [[nodiscard]] bool operator==(const ChildLookupKey& other) const noexcept {
        return parentIdx == other.parentIdx && name == other.name;
    }
};

struct ChildKeyHash final {
    [[nodiscard]] std::size_t operator()(const ChildLookupKey& key) const noexcept {
        const std::size_t h1{std::hash<std::uint32_t>{}(key.parentIdx)};
        const std::size_t h2{std::hash<std::string>{}(key.name)};
        return h1 ^ (h2 + 0x9E3779B9U + (h1 << 6U) + (h1 >> 2U));
    }
};

void insertRootEntries(std::vector<DiskNode>& nodes,
                       std::unordered_map<ChildLookupKey, std::uint32_t, ChildKeyHash>& childMap,
                       std::uint32_t rootNodeIdx,
                       const std::vector<ScannedEntry>& entries) {
    const auto getOrCreateChild = [&](std::uint32_t parentIdx,
                                      std::string_view seg,
                                      bool isDir,
                                      MediaFileKind kind) -> std::uint32_t {
        ChildLookupKey key{parentIdx, std::string{seg}};
        const auto it{childMap.find(key)};
        if (it != childMap.end()) {
            return it->second;
        }
        const std::uint32_t newIdx{static_cast<std::uint32_t>(nodes.size())};
        const std::uint16_t childDepth{
            static_cast<std::uint16_t>(nodes[parentIdx].depth + 1U)};
        const std::string full{joinSegPath(nodes[parentIdx].fullPath, seg)};

        DiskNode node{};
        node.parentIdx = parentIdx;
        node.firstChildIdx = kInvalidDiskNode;
        node.nextSiblingIdx = nodes[parentIdx].firstChildIdx;
        node.depth = childDepth;
        node.kind = kind;
        node.isDirectory = isDir;
        node.name = std::string{seg};
        node.fullPath = full;

        nodes[parentIdx].firstChildIdx = newIdx;
        nodes.push_back(std::move(node));
        childMap.emplace(std::move(key), newIdx);
        return newIdx;
    };

    for (const ScannedEntry& entry : entries) {
        const std::string_view rel{entry.path.str()};
        if (rel.empty()) {
            continue;
        }

        // Split POSIX relative path iteratively, capping nesting at kMaxTreeDepth.
        std::vector<std::string_view> segments{};
        std::size_t pos{0U};
        while (pos < rel.size()) {
            const std::size_t slash{rel.find('/', pos)};
            if (slash == std::string_view::npos) {
                segments.push_back(rel.substr(pos));
                break;
            }
            if (slash > pos) {
                segments.push_back(rel.substr(pos, slash - pos));
            }
            pos = slash + 1U;
        }
        if (segments.empty()) {
            continue;
        }

        std::uint32_t cur{rootNodeIdx};
        for (std::size_t s{0U}; s < segments.size(); ++s) {
            const bool isLast{(s + 1U) == segments.size()};
            if (nodes[cur].depth >= DiskUsageTree::kMaxTreeDepth) {
                // Fold overly deep entries into the depth-capped directory node.
                if (!entry.stat.isDirectory) {
                    nodes[cur].ownBytes = saturatingAdd(nodes[cur].ownBytes, entry.stat.sizeBytes);
                    ++nodes[cur].fileCount;
                }
                break;
            }
            const bool makeDir{!isLast || entry.stat.isDirectory};
            const MediaFileKind segKind{isLast ? entry.kind : MediaFileKind::Other};
            cur = getOrCreateChild(cur, segments[s], makeDir, segKind);
            if (isLast && !entry.stat.isDirectory) {
                nodes[cur].ownBytes = saturatingAdd(nodes[cur].ownBytes, entry.stat.sizeBytes);
                nodes[cur].totalBytes = nodes[cur].ownBytes;
                nodes[cur].fileCount = 1U;
                nodes[cur].kind = entry.kind;
            }
        }
    }
}

void aggregateBottomUp(std::vector<DiskNode>& nodes) {
    // Nodes are created parent-before-child, so reverse index order is guaranteed bottom-up.
    for (std::size_t i{nodes.size()}; i > 0U; --i) {
        const std::uint32_t idx{static_cast<std::uint32_t>(i - 1U)};
        DiskNode& node{nodes[idx]};
        if (!node.isDirectory) {
            node.totalBytes = node.ownBytes;
            continue;
        }
        std::uint64_t sumBytes{node.ownBytes};
        std::uint32_t sumFiles{node.fileCount};
        std::uint32_t sumDirs{0U};
        std::uint64_t bestKindBytes{0U};
        MediaFileKind bestKind{MediaFileKind::Other};

        for (std::uint32_t child{node.firstChildIdx};
             child != kInvalidDiskNode;
             child = nodes[child].nextSiblingIdx) {
            const DiskNode& ch{nodes[child]};
            sumBytes = saturatingAdd(sumBytes, ch.totalBytes);
            sumFiles += ch.fileCount;
            sumDirs += ch.dirCount + (ch.isDirectory ? 1U : 0U);
            if (ch.totalBytes > bestKindBytes && ch.kind != MediaFileKind::Other) {
                bestKindBytes = ch.totalBytes;
                bestKind = ch.kind;
            }
        }
        node.totalBytes = sumBytes;
        node.fileCount = sumFiles;
        node.dirCount = sumDirs;
        node.kind = bestKind;
    }
}

} // namespace

DiskUsageTree DiskUsageTree::build(const std::vector<ScanRootResult>& results) {
    DiskUsageTree tree{};
    if (results.empty()) {
        return tree;
    }
    if (results.size() == 1U) {
        return buildSingle(results[0U].rootDir, results[0U].entries);
    }

    DiskNode virtualRoot{};
    virtualRoot.isDirectory = true;
    virtualRoot.depth = 0U;
    virtualRoot.name = "All Sources";
    virtualRoot.fullPath = "";
    tree.nodes_.push_back(std::move(virtualRoot));

    std::unordered_map<ChildLookupKey, std::uint32_t, ChildKeyHash> childMap{};
    for (const ScanRootResult& rr : results) {
        const std::uint32_t subIdx{static_cast<std::uint32_t>(tree.nodes_.size())};
        DiskNode sub{};
        sub.parentIdx = 0U;
        sub.nextSiblingIdx = tree.nodes_[0U].firstChildIdx;
        sub.depth = 1U;
        sub.isDirectory = true;
        sub.name = rr.rootDir.empty() ? std::string{"Root"} : rr.rootDir;
        sub.fullPath = rr.rootDir;
        tree.nodes_[0U].firstChildIdx = subIdx;
        tree.nodes_.push_back(std::move(sub));

        insertRootEntries(tree.nodes_, childMap, subIdx, rr.entries);
    }

    aggregateBottomUp(tree.nodes_);
    return tree;
}

DiskUsageTree DiskUsageTree::buildSingle(std::string_view rootDir,
                                         const std::vector<ScannedEntry>& entries) {
    DiskUsageTree tree{};
    DiskNode root{};
    root.isDirectory = true;
    root.depth = 0U;
    root.name = rootDir.empty() ? std::string{"Root"} : std::string{rootDir};
    root.fullPath = std::string{rootDir};
    tree.nodes_.push_back(std::move(root));

    std::unordered_map<ChildLookupKey, std::uint32_t, ChildKeyHash> childMap{};
    insertRootEntries(tree.nodes_, childMap, 0U, entries);
    aggregateBottomUp(tree.nodes_);
    return tree;
}

const DiskNode* DiskUsageTree::nodeAt(std::uint32_t idx) const noexcept {
    if (idx >= nodes_.size()) {
        return nullptr;
    }
    return &nodes_[idx];
}

std::vector<std::uint32_t> DiskUsageTree::childrenOf(std::uint32_t idx) const {
    std::vector<std::uint32_t> out{};
    if (idx >= nodes_.size()) {
        return out;
    }
    for (std::uint32_t ch{nodes_[idx].firstChildIdx};
         ch != kInvalidDiskNode;
         ch = nodes_[ch].nextSiblingIdx) {
        out.push_back(ch);
    }
    std::sort(out.begin(), out.end(), [this](std::uint32_t a, std::uint32_t b) {
        if (nodes_[a].totalBytes != nodes_[b].totalBytes) {
            return nodes_[a].totalBytes > nodes_[b].totalBytes;
        }
        return nodes_[a].name < nodes_[b].name;
    });
    return out;
}

std::vector<std::uint32_t> DiskUsageTree::breadcrumbPath(std::uint32_t idx) const {
    std::vector<std::uint32_t> path{};
    std::uint32_t cur{idx};
    std::size_t guard{0U};
    while (cur != kInvalidDiskNode && cur < nodes_.size() && guard <= nodes_.size()) {
        path.push_back(cur);
        cur = nodes_[cur].parentIdx;
        ++guard;
    }
    std::reverse(path.begin(), path.end());
    return path;
}

} // namespace tfm::file
