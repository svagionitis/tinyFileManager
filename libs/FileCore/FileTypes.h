/// @file FileTypes.h
/// @brief Core filesystem status codes, metadata records, and enums for FileCore.
#pragma once

#include <cstdint>

#include <string>
#include <string_view>

namespace tfm::file {

/// @enum FileError
/// @brief Status codes returned by fallible IFileSystem operations.
enum class FileError : std::uint8_t {
    Ok = 0U,           ///< Operation completed successfully.
    NotFound,          ///< Target path does not exist.
    PermissionDenied,  ///< Insufficient permissions for operation.
    AlreadyExists,     ///< Destination path already exists.
    InvalidPath,       ///< Path failed validation (e.g. traversal or NUL byte).
    IoError            ///< Underlying OS or storage I/O failure.
};

/// @struct FileStat
/// @brief Portable file or directory metadata record.
/// @details Fields are ordered largest-alignment-first to minimize padding.
struct FileStat final {
    std::uint64_t sizeBytes{0U};   ///< File size in bytes (0 for directories).
    std::int64_t mtimeMs{0};       ///< Last modification time in UTC epoch milliseconds.
    bool isDirectory{false};       ///< True if entry is a directory.
};

/// @struct DirEntry
/// @brief Single directory entry returned by IFileSystem::listDir.
struct DirEntry final {
    std::string name{};            ///< Bare entry filename (no parent separators).
    FileStat stat{};               ///< Cached metadata for this entry.
};

/// @brief Convert a FileError enumerator to a static ASCII label.
/// @param[in] err Error code to describe.
/// @return Non-owning ASCII view describing the error code.
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] std::string_view fileErrorName(FileError err) noexcept;

} // namespace tfm::file
