/// @file ContentHasher.h
/// @brief Zero-dependency FIPS 180-4 SHA-256 streaming content hasher.
#pragma once

#include <cstddef>
#include <cstdint>

#include <array>
#include <string_view>

#include "FileTypes.h"
#include "FileValueObjects.h"

namespace tfm::file {

class CancelToken;
class IFileSystem;

/// @class ContentHasher
/// @brief Incremental SHA-256 hasher with zero-heap core operations (CERT ERR55-CPP).
class ContentHasher final {
public:
    /// @brief Construct and initialize SHA-256 state.
    ContentHasher() noexcept;

    /// @brief Reset internal SHA-256 state for a new message.
    void reset() noexcept;

    /// @brief Feed raw bytes into the running SHA-256 digest.
    /// @param[in] data Pointer to input bytes (ignored if len == 0 or data == nullptr).
    /// @param[in] len Number of bytes to hash.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    void update(const std::uint8_t* data, std::size_t len) noexcept;

    /// @brief Finalize padding and produce the 32-byte ContentHash digest.
    /// @return Final SHA-256 ContentHash.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] ContentHash finalize() noexcept;

    /// @brief Convenience helper to hash a file via IFileSystem with cooperative cancellation.
    /// @param[in] fs Filesystem seam to read from.
    /// @param[in] path File path to hash.
    /// @param[in] cancel Cooperative cancellation token.
    /// @param[out] outHash Populated on FileError::Ok.
    /// @return FileError::Ok on success, or an error code on read failure or cancellation.
    [[nodiscard]] static FileError hashFile(const IFileSystem& fs,
                                            std::string_view path,
                                            const CancelToken& cancel,
                                            ContentHash& outHash);

private:
    void compressBlock(const std::uint8_t block[64]) noexcept;

    std::array<std::uint32_t, 8U> state_{};
    std::array<std::uint8_t, 64U> buffer_{};
    std::uint64_t totalBits_{0U};
    std::size_t bufferLen_{0U};
};

} // namespace tfm::file
