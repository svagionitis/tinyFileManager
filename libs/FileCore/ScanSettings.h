/// @file ScanSettings.h
/// @brief Client-configurable parallel scan settings, per-device overrides, and persistence.
#pragma once

#include <cstddef>
#include <cstdint>

#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "FileTypes.h"

namespace tfm::file {

class IFileSystem;

/// @enum ConcurrencyMode
/// @brief Policy determining how per-device parallel worker counts are chosen.
enum class ConcurrencyMode : std::uint8_t {
    AutoByDevice = 0U, ///< Choose parallel ops based on detected StorageKind.
    Fixed              ///< Apply fixedParallelOps uniformly unless overridden per device.
};

/// @struct ScanSettings
/// @brief FreeFileSync-inspired parallel scanning and comparison configuration.
struct ScanSettings final {
    static constexpr std::uint32_t kMinParallelOps{1U};
    static constexpr std::uint32_t kMaxParallelOps{64U};
    static constexpr std::int64_t kMaxMtimeToleranceMs{60000};
    static constexpr std::size_t kMaxDepthLimit{256U};

    ConcurrencyMode concurrencyMode{ConcurrencyMode::AutoByDevice};
    std::uint32_t fixedParallelOps{4U};
    std::uint32_t ssdParallelOps{4U};
    std::uint32_t hddParallelOps{1U};
    std::uint32_t networkParallelOps{8U};
    std::uint32_t unknownParallelOps{2U};

    std::map<std::string, std::uint32_t, std::less<>> deviceOverrides{};

    CompareVariant compareVariant{CompareVariant::FileTimeAndSize};
    ExactCompareStrategy exactCompareStrategy{ExactCompareStrategy::DirectByteByByte};
    std::int64_t mtimeToleranceMs{2000};
    SymlinkPolicy symlinkPolicy{SymlinkPolicy::Skip};
    std::size_t maxDepth{32U};
    bool includeHidden{false};
    std::vector<std::string> ignoreGlobs{};
    std::vector<std::string> ignoreMarkerFiles{".tfmignore", ".tmmignore", ".nomedia"};
    std::vector<std::string> excludeFolderNames{
        "@eaDir", "#recycle", "$RECYCLE.BIN", "System Volume Information",
        ".AppleDouble", ".Trashes"};

    /// @brief Clamp parallel operation count to [kMinParallelOps, kMaxParallelOps].
    /// @param[in] value Requested worker count.
    /// @return Clamped worker count in [1, 64].
    [[nodiscard]] static std::uint32_t clampParallelOps(std::uint32_t value) noexcept;

    /// @brief Clamp modification-time tolerance to [0, kMaxMtimeToleranceMs].
    /// @param[in] value Requested tolerance in milliseconds.
    /// @return Clamped tolerance in milliseconds.
    [[nodiscard]] static std::int64_t clampMtimeTolerance(std::int64_t value) noexcept;

    /// @brief Clamp maximum traversal depth to [0, kMaxDepthLimit].
    /// @param[in] value Requested depth limit.
    /// @return Clamped depth limit.
    [[nodiscard]] static std::size_t clampMaxDepth(std::size_t value) noexcept;

    /// @brief Resolve effective parallel ops for a specific physical device root.
    /// @param[in] device Resolved device root information.
    /// @return Clamped worker count in [1, 64].
    [[nodiscard]] std::uint32_t resolveOpsForDevice(const DeviceRootInfo& device) const noexcept;

    /// @brief Set or update a per-device concurrency override (clamped to [1, 64]).
    /// @param[in] deviceId Canonical device root identifier.
    /// @param[in] parallelOps Desired concurrency cap for this device.
    /// @return True if deviceId is non-empty and valid; false otherwise.
    [[nodiscard]] bool setDeviceOverride(std::string_view deviceId, std::uint32_t parallelOps);

    /// @brief Remove a per-device concurrency override if present.
    /// @param[in] deviceId Canonical device root identifier.
    /// @return True if an override was removed; false otherwise.
    [[nodiscard]] bool clearDeviceOverride(std::string_view deviceId);

    /// @brief Load ScanSettings from a key=value config file via IFileSystem.
    /// @param[in] fs Filesystem seam.
    /// @param[in] path Config file path.
    /// @param[out] outSettings Populated with defaults merged with parsed values.
    /// @return FileError::Ok on success, or an error code on read failure.
    [[nodiscard]] static FileError load(const IFileSystem& fs,
                                        std::string_view path,
                                        ScanSettings& outSettings);

    /// @brief Persist ScanSettings atomically via IFileSystem::writeAtomic().
    /// @param[in] fs Filesystem seam.
    /// @param[in] path Destination config file path.
    /// @param[in] settings Settings to serialize.
    /// @return FileError::Ok on success, or an error code on write failure.
    [[nodiscard]] static FileError save(IFileSystem& fs,
                                        std::string_view path,
                                        const ScanSettings& settings);
};

} // namespace tfm::file
