/// @file StreamingCopier.h
/// @brief Bounded-chunk resumable file copier with optional bandwidth throttling and SHA-256 verify.
#pragma once

#include <cstddef>
#include <cstdint>

#include <functional>
#include <string>
#include <string_view>

#include "BandwidthLimiter.h"
#include "CancelToken.h"
#include "FileValueObjects.h"
#include "IFileSystem.h"

namespace tfm::file {

/// @enum CopyError
/// @brief Deterministic status codes returned by StreamingCopier::copyFile().
enum class CopyError : std::uint8_t {
    Ok = 0U,      ///< Transfer completed, verified, and atomically committed.
    InvalidArg,   ///< Empty path or invalid source (e.g. directory).
    IoError,      ///< Source read or destination write/rename failed.
    HashMismatch, ///< Final SHA-256 verification failed (.tfm-part cleaned up).
    Canceled      ///< Cooperative cancellation requested (.tfm-part preserved for resume).
};

/// @struct StreamCopyOptions
/// @brief Chunk size, bandwidth ceiling, resume, and hash-verification options.
struct StreamCopyOptions final {
    static constexpr std::size_t kMinChunkBytes{4U * 1024U};
    static constexpr std::size_t kMaxChunkBytes{4U * 1024U * 1024U};

    std::size_t chunkBytes{256U * 1024U};
    std::uint64_t maxBytesPerSec{0U};
    bool enableResume{true};
    bool verifyHash{true};
    BandwidthLimiter::ClockMsFn clockFn{nullptr};
    BandwidthLimiter::SleepMsFn sleepFn{nullptr};
};

/// @struct StreamCopyResult
/// @brief Detailed outcome of a StreamingCopier::copyFile() invocation.
struct StreamCopyResult final {
    CopyError error{CopyError::Ok};
    std::uint64_t totalBytes{0U};
    std::uint64_t transferredBytes{0U};
    std::uint64_t resumedFromOffset{0U};
    std::size_t chunksTransferred{0U};
};

/// @class StreamingCopier
/// @brief O(1)-memory chunked file copier supporting `.tfm-part` resume and MB/s throttling.
class StreamingCopier final {
public:
    using ProgressFn = std::function<void(std::uint64_t doneBytes, std::uint64_t totalBytes)>;

    /// @brief Return staging temp file path (`<dst>.tfm-part`) for a destination path.
    [[nodiscard]] static std::string partPathFor(std::string_view dstPath);

    /// @brief Return checkpoint sidecar path (`<dst>.tfm-part.meta`) for a destination path.
    [[nodiscard]] static std::string metaPathFor(std::string_view dstPath);

    /// @brief Stream srcPath from srcFs to dstPath on dstFs with resume, throttling, and verify.
    /// @param[in] srcFs Source filesystem seam.
    /// @param[in] srcPath Source file path.
    /// @param[in,out] dstFs Destination filesystem seam.
    /// @param[in] dstPath Final destination file path.
    /// @param[in] expectedHash Optional expected SHA-256 digest (zero = compute from source if verifyHash).
    /// @param[in] opts Chunk size, bandwidth cap, resume, and hash options.
    /// @param[in] cancel Cooperative cancellation token.
    /// @param[in] progress Optional progress callback invoked after each chunk.
    /// @return StreamCopyResult with status, transferred bytes, and resumed offset.
    [[nodiscard]] static StreamCopyResult copyFile(const IFileSystem& srcFs,
                                                   std::string_view srcPath,
                                                   IFileSystem& dstFs,
                                                   std::string_view dstPath,
                                                   const ContentHash& expectedHash,
                                                   const StreamCopyOptions& opts,
                                                   const CancelToken& cancel,
                                                   const ProgressFn& progress = nullptr);
};

} // namespace tfm::file
