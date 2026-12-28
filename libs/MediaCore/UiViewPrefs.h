/// @file UiViewPrefs.h
/// @brief Pure C++17 zero-Qt persistence for table column layouts and saved filter presets.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "FileTypes.h"
#include "IFileSystem.h"
#include "MediaFilter.h"

namespace tfm::media {

/// @struct TableColumnLayout
/// @brief Persisted visibility, visual order, widths, and sort state for one table view.
struct TableColumnLayout final {
    static constexpr std::uint16_t kMaxColumns{64U};

    std::string tableKey{};                      ///< Canonical table key ("files", "movies", etc.).
    std::vector<std::uint16_t> visualOrder{};    ///< Logical column indices in visual order.
    std::vector<std::uint16_t> hiddenColumns{};  ///< Hidden logical column indices.
    std::vector<std::uint16_t> columnWidths{};   ///< Pixel widths indexed by logical column.
    std::uint16_t sortColumn{0U};                ///< Last sorted logical column.
    bool sortDescending{false};                  ///< True if descending sort order.

    /// @brief Check whether logicalCol is hidden (zero-heap, noexcept).
    [[nodiscard]] bool isHidden(std::uint16_t logicalCol) const noexcept;

    /// @brief Normalize order, hidden set, and widths against columnCount (guarantees >= 1 visible).
    void normalize(std::uint16_t columnCount);
};

/// @struct SavedFilterPreset
/// @brief Named portable MediaFilter DSL query preset.
struct SavedFilterPreset final {
    static constexpr std::size_t kMaxNameLen{64U};
    static constexpr std::size_t kMaxExprLen{512U};

    std::string name{};       ///< User-assigned preset label.
    std::string queryExpr{};  ///< Canonical MediaFilter DSL string.
};

/// @struct WindowLayout
/// @brief Persisted main window size, splitter pane widths, and inspector toggles.
struct WindowLayout final {
    static constexpr std::uint16_t kDefaultWidth{1100U};
    static constexpr std::uint16_t kDefaultHeight{700U};
    static constexpr std::uint16_t kMinWidth{800U};
    static constexpr std::uint16_t kMaxWidth{7680U};
    static constexpr std::uint16_t kMinHeight{600U};
    static constexpr std::uint16_t kMaxHeight{4320U};
    static constexpr std::uint16_t kDefaultNavWidth{170U};
    static constexpr std::uint16_t kMinNavWidth{160U};
    static constexpr std::uint16_t kMaxNavWidth{200U};
    static constexpr std::uint16_t kDefaultCenterWidth{670U};
    static constexpr std::uint16_t kMinCenterWidth{320U};
    static constexpr std::uint16_t kDefaultInspectorWidth{260U};
    static constexpr std::uint16_t kMinInspectorWidth{260U};
    static constexpr std::uint16_t kMaxInspectorWidth{2000U};

    std::uint16_t width{kDefaultWidth};
    std::uint16_t height{kDefaultHeight};
    std::uint16_t navWidth{kDefaultNavWidth};
    std::uint16_t centerWidth{kDefaultCenterWidth};
    std::uint16_t inspectorWidth{kDefaultInspectorWidth};
    bool inspectorVisible{false};
    bool trafficVisible{false};

    /// @brief Clamp dimensions to safe bounds and enforce trafficVisible -> inspectorVisible.
    void normalize() noexcept;
};

/// @struct UiViewPrefs
/// @brief Persistent UI layout and filter preset preferences (`ui_prefs.json`).
struct UiViewPrefs final {
    static constexpr std::uint32_t kCurrentVersion{1U};
    static constexpr std::size_t kMaxPrefsBytes{256U * 1024U};
    static constexpr std::size_t kMaxTables{16U};
    static constexpr std::size_t kMaxPresets{64U};

    std::uint32_t version{kCurrentVersion};
    std::vector<TableColumnLayout> tables{};
    std::vector<SavedFilterPreset> filterPresets{};
    WindowLayout window{};

    /// @brief Find a saved TableColumnLayout by canonical key (case-insensitive ASCII).
    [[nodiscard]] const TableColumnLayout* findTable(std::string_view key) const noexcept;

    /// @brief Insert or update a TableColumnLayout (capped at kMaxTables).
    void upsertTable(TableColumnLayout layout);

    /// @brief Remove a saved TableColumnLayout by key.
    [[nodiscard]] bool resetTable(std::string_view key);

    /// @brief Find a SavedFilterPreset by name (case-insensitive ASCII).
    [[nodiscard]] const SavedFilterPreset* findPreset(std::string_view name) const noexcept;

    /// @brief Insert or update a named filter preset (rejects empty name or cap overflow).
    [[nodiscard]] bool upsertPreset(std::string name, std::string queryExpr);

    /// @brief Remove a named filter preset.
    [[nodiscard]] bool removePreset(std::string_view name);

    /// @brief Format a MediaFilterCriteria into a canonical parseQueryExpr()-compatible DSL string.
    [[nodiscard]] static std::string formatCriteriaQuery(const MediaFilterCriteria& crit);

    /// @brief Serialize UiViewPrefs to formatted UTF-8 JSON.
    [[nodiscard]] static std::string toJson(const UiViewPrefs& prefs);

    /// @brief Parse UiViewPrefs from UTF-8 JSON with strict bounds checks.
    [[nodiscard]] static bool fromJson(std::string_view jsonText, UiViewPrefs& outPrefs);

    /// @brief Load UiViewPrefs from filePath (missing file -> default Ok).
    [[nodiscard]] static tfm::file::FileError load(const tfm::file::IFileSystem& fs,
                                                   std::string_view filePath,
                                                   UiViewPrefs& outPrefs);

    /// @brief Atomically save UiViewPrefs to filePath via IFileSystem::writeAtomic().
    [[nodiscard]] static tfm::file::FileError save(tfm::file::IFileSystem& fs,
                                                   std::string_view filePath,
                                                   const UiViewPrefs& prefs);
};

} // namespace tfm::media
