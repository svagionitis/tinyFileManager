/// @file SyncStateDb.h
/// @brief FreeFileSync-inspired 3-way baseline state database and manifest serializer.
#pragma once

#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "IFileSystem.h"
#include "SyncTypes.h"

namespace tfm::sync {

/// @class SyncStateDb
/// @brief Persists and parses deterministic SyncEntry snapshots (inspired by sync.ffs_db).
class SyncStateDb final {
public:
    /// @brief Load baseline SyncEntry records from disk via IFileSystem.
    /// @param[in] fs Filesystem seam.
    /// @param[in] dbPath Path to baseline database file.
    /// @param[out] outEntries Cleared and populated on success (empty if file absent).
    /// @return SyncError::Ok on success (including missing file); error on corrupt/I/O fail.
    [[nodiscard]] static SyncError load(const tfm::file::IFileSystem& fs,
                                        std::string_view dbPath,
                                        std::vector<SyncEntry>& outEntries);

    /// @brief Atomically persist baseline SyncEntry records via IFileSystem::writeAtomic.
    /// @param[in] fs Filesystem seam.
    /// @param[in] dbPath Destination baseline database path.
    /// @param[in] entries Entries to persist.
    /// @return SyncError::Ok on success; SyncError::IoError on write failure.
    [[nodiscard]] static SyncError save(tfm::file::IFileSystem& fs,
                                        std::string_view dbPath,
                                        const std::vector<SyncEntry>& entries);

    /// @brief Serialize SyncEntry records into a deterministic UTF-8 line format.
    /// @param[in] entries Entries to serialize.
    /// @return Serialized byte vector.
    [[nodiscard]] static std::vector<std::uint8_t> serialize(
        const std::vector<SyncEntry>& entries);

    /// @brief Parse and strictly validate SyncEntry records from untrusted bytes.
    /// @param[in] data Raw serialized bytes.
    /// @param[out] outEntries Cleared and populated on success.
    /// @return SyncError::Ok if all records pass path/hash validation; ProtocolError otherwise.
    [[nodiscard]] static SyncError parse(const std::vector<std::uint8_t>& data,
                                         std::vector<SyncEntry>& outEntries);
};

} // namespace tfm::sync
