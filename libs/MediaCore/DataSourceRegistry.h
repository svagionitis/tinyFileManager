/// @file DataSourceRegistry.h
/// @brief Multi-source directory registry with atomic persistence for MediaCore.
#pragma once

#include <cstddef>
#include <cstdint>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "FileTypes.h"
#include "IFileSystem.h"
#include "MediaEntities.h"

namespace tfm::media {

/// @struct ManagedDataSource
/// @brief Configured scan root directory with enable toggle and last scan count.
struct ManagedDataSource final {
    DataSource source{};
    bool enabled{true};
    std::size_t lastItemCount{0U};
};

/// @class DataSourceRegistry
/// @brief Manages multiple scan root directories per DataSourceKind with atomic persistence.
class DataSourceRegistry final {
public:
    /// @brief Add a new root directory (rejects empty or duplicate paths).
    /// @param[in] rootPath Root directory path.
    /// @param[in] kind Library type for this source.
    /// @param[in] name Optional display label (defaults to rootPath).
    /// @return Assigned MediaId, or invalid MediaId if empty or duplicate.
    [[nodiscard]] MediaId addSource(std::string_view rootPath,
                                    DataSourceKind kind,
                                    std::string_view name = "");

    /// @brief Remove a configured source by its MediaId.
    /// @param[in] id Source identifier.
    /// @return True if found and removed.
    [[nodiscard]] bool removeSource(MediaId id);

    /// @brief Enable or disable a source without removing it.
    /// @param[in] id Source identifier.
    /// @param[in] enabled True to include in multi-source scans.
    /// @return True if found and updated.
    [[nodiscard]] bool setEnabled(MediaId id, bool enabled);

    /// @brief Update the cached item count for a source after scanning.
    /// @param[in] id Source identifier.
    /// @param[in] count Scanned file count.
    void setLastCount(MediaId id, std::size_t count);

    /// @brief Return all configured data sources in order.
    [[nodiscard]] const std::vector<ManagedDataSource>& sources() const noexcept {
        return sources_;
    }

    /// @brief Replace all configured sources (e.g. loaded from AppConfig config.json).
    /// @param[in] sources Ordered list of ManagedDataSource records.
    void setSources(std::vector<ManagedDataSource> sources);

    /// @brief Return enabled sources, optionally filtered by DataSourceKind.
    /// @param[in] kindFilter Optional kind filter (std::nullopt = all kinds).
    /// @return Filtered list of enabled ManagedDataSource copies.
    [[nodiscard]] std::vector<ManagedDataSource> enabledSources(
        std::optional<DataSourceKind> kindFilter = std::nullopt) const;

    /// @brief Persist registry atomically via IFileSystem::writeAtomic.
    /// @param[in] fs Filesystem seam.
    /// @param[in] filePath Destination path (e.g. ".tfm/sources.db").
    /// @return FileError::Ok on success.
    [[nodiscard]] tfm::file::FileError save(tfm::file::IFileSystem& fs,
                                            std::string_view filePath) const;

    /// @brief Load registry from disk via IFileSystem (missing file -> empty Ok).
    /// @param[in] fs Filesystem seam.
    /// @param[in] filePath Source registry file path.
    /// @return FileError::Ok on success.
    [[nodiscard]] tfm::file::FileError load(const tfm::file::IFileSystem& fs,
                                            std::string_view filePath);

private:
    std::vector<ManagedDataSource> sources_{};
    std::uint64_t nextId_{1U};
};

} // namespace tfm::media
