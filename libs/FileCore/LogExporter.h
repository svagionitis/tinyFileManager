/// @file LogExporter.h
/// @brief Filtered, atomic log exporter supporting PlainText, JSON Lines, and CSV formats.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "CancelToken.h"
#include "FileTypes.h"
#include "LogTypes.h"

namespace tfm::file {
class IFileSystem;
} // namespace tfm::file

namespace tfm::log {

/// @class LogExporter
/// @brief Serializes and atomically exports filtered LogRecord snapshots to files.
class LogExporter final {
public:
    /// @brief Format matching records into PlainText, JSON Lines, or CSV.
    /// @param[in] records Input log records (typically from MemoryRingSink::snapshot).
    /// @param[in] format Output serialization format.
    /// @param[in] filter Predicate selecting records to include.
    /// @param[in] cancel Cooperative cancellation token.
    /// @return Formatted UTF-8 text payload.
    [[nodiscard]] static std::string formatRecords(
        const std::vector<LogRecord>& records,
        LogExportFormat format,
        const LogFilter& filter = LogFilter{},
        const tfm::file::CancelToken& cancel = tfm::file::CancelToken{});

    /// @brief Format and atomically write matching records to destPath via IFileSystem.
    /// @param[in,out] fs Filesystem seam.
    /// @param[in] destPath Output file path (rejects traversal segments and NUL bytes).
    /// @param[in] records Input log records.
    /// @param[in] format Output serialization format.
    /// @param[in] filter Predicate selecting records to include.
    /// @param[in] cancel Cooperative cancellation token.
    /// @return FileError::Ok on success, InvalidPath on unsafe path, or an I/O error code.
    [[nodiscard]] static tfm::file::FileError exportToFile(
        tfm::file::IFileSystem& fs,
        std::string_view destPath,
        const std::vector<LogRecord>& records,
        LogExportFormat format,
        const LogFilter& filter = LogFilter{},
        const tfm::file::CancelToken& cancel = tfm::file::CancelToken{});
};

} // namespace tfm::log
