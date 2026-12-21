/// @file StreamingCopier.cpp
/// @brief Implementation of bounded-chunk resumable StreamingCopier with SHA-256 verification.
#include "StreamingCopier.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "AsciiUtils.h"
#include "BandwidthLimiter.h"
#include "CancelToken.h"
#include "ContentHasher.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "IFileSystem.h"

namespace tfm::file {

namespace {

struct PartCheckpoint final {
    std::uint64_t expectedSize{0U};
    std::int64_t srcMtimeMs{0};
    std::string expectedSha256{};
    std::uint64_t writtenBytes{0U};
};

bool parseU64(std::string_view s, std::uint64_t& out) noexcept {
    if (s.empty() || s.size() > 20U) {
        return false;
    }
    std::uint64_t acc{0U};
    for (char ch : s) {
        if (!isAsciiDigit(ch)) {
            return false;
        }
        const std::uint64_t d{static_cast<std::uint64_t>(ch - '0')};
        if (acc > (0xFFFFFFFFFFFFFFFFULL - d) / 10ULL) {
            return false;
        }
        acc = (acc * 10ULL) + d;
    }
    out = acc;
    return true;
}

bool parseI64(std::string_view s, std::int64_t& out) noexcept {
    if (s.empty()) {
        return false;
    }
    bool neg{false};
    if (s.front() == '-') {
        neg = true;
        s.remove_prefix(1U);
    }
    std::uint64_t mag{0U};
    if (!parseU64(s, mag) || mag > 0x7FFFFFFFFFFFFFFFULL) {
        return false;
    }
    out = neg ? -static_cast<std::int64_t>(mag) : static_cast<std::int64_t>(mag);
    return true;
}

bool loadCheckpoint(const IFileSystem& fs, std::string_view metaPath, PartCheckpoint& outCp) {
    std::vector<std::uint8_t> raw{};
    if (fs.readBytes(metaPath, raw) != FileError::Ok || raw.size() > 4096U) {
        return false;
    }
    std::string text{};
    text.reserve(raw.size());
    for (std::uint8_t b : raw) {
        text.push_back(static_cast<char>(b));
    }

    PartCheckpoint cp{};
    std::size_t pos{0U};
    while (pos < text.size()) {
        const std::size_t nl{text.find('\n', pos)};
        const std::size_t end{(nl == std::string::npos) ? text.size() : nl};
        std::string_view line{text.data() + pos, end - pos};
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1U);
        }
        const std::size_t eq{line.find('=')};
        if (eq != std::string_view::npos) {
            const std::string_view k{line.substr(0U, eq)};
            const std::string_view v{line.substr(eq + 1U)};
            if (k == "size") {
                (void)parseU64(v, cp.expectedSize);
            } else if (k == "mtime") {
                (void)parseI64(v, cp.srcMtimeMs);
            } else if (k == "sha256") {
                cp.expectedSha256 = std::string{v};
            } else if (k == "written") {
                (void)parseU64(v, cp.writtenBytes);
            }
        }
        if (nl == std::string::npos) {
            break;
        }
        pos = nl + 1U;
    }
    outCp = cp;
    return cp.expectedSize > 0U;
}

FileError saveCheckpoint(IFileSystem& fs, std::string_view metaPath, const PartCheckpoint& cp) {
    const std::string text{
        "size=" + std::to_string(cp.expectedSize) + "\n" +
        "mtime=" + std::to_string(cp.srcMtimeMs) + "\n" +
        "sha256=" + cp.expectedSha256 + "\n" +
        "written=" + std::to_string(cp.writtenBytes) + "\n"};
    std::vector<std::uint8_t> bytes{};
    bytes.reserve(text.size());
    for (char ch : text) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return fs.writeAtomic(metaPath, bytes);
}

std::size_t clampChunkBytes(std::size_t requested) noexcept {
    if (requested < StreamCopyOptions::kMinChunkBytes) {
        return StreamCopyOptions::kMinChunkBytes;
    }
    if (requested > StreamCopyOptions::kMaxChunkBytes) {
        return StreamCopyOptions::kMaxChunkBytes;
    }
    return requested;
}

} // namespace

std::string StreamingCopier::partPathFor(std::string_view dstPath) {
    std::string out{dstPath};
    out.append(".tfm-part");
    return out;
}

std::string StreamingCopier::metaPathFor(std::string_view dstPath) {
    std::string out{dstPath};
    out.append(".tfm-part.meta");
    return out;
}

StreamCopyResult StreamingCopier::copyFile(const IFileSystem& srcFs,
                                           std::string_view srcPath,
                                           IFileSystem& dstFs,
                                           std::string_view dstPath,
                                           const ContentHash& expectedHash,
                                           const StreamCopyOptions& opts,
                                           const CancelToken& cancel,
                                           const ProgressFn& progress) {
    StreamCopyResult res{};
    if (srcPath.empty() || dstPath.empty()) {
        res.error = CopyError::InvalidArg;
        return res;
    }

    FileStat srcStat{};
    if (srcFs.stat(srcPath, srcStat) != FileError::Ok || srcStat.isDirectory) {
        res.error = CopyError::IoError;
        return res;
    }
    res.totalBytes = srcStat.sizeBytes;

    const std::string partPath{partPathFor(dstPath)};
    const std::string metaPath{metaPathFor(dstPath)};
    const std::string expectedHex{expectedHash.isZero() ? std::string{} : expectedHash.toHexString()};

    std::uint64_t offset{0U};
    if (opts.enableResume && dstFs.exists(partPath) && dstFs.exists(metaPath)) {
        PartCheckpoint cp{};
        FileStat partStat{};
        if (loadCheckpoint(dstFs, metaPath, cp) &&
            dstFs.stat(partPath, partStat) == FileError::Ok &&
            !partStat.isDirectory &&
            cp.expectedSize == srcStat.sizeBytes &&
            partStat.sizeBytes <= srcStat.sizeBytes) {
            const bool hashMatches{!expectedHex.empty() && cp.expectedSha256 == expectedHex};
            const bool mtimeMatches{expectedHex.empty() && cp.srcMtimeMs == srcStat.mtimeMs};
            if (hashMatches || mtimeMatches) {
                offset = partStat.sizeBytes;
                res.resumedFromOffset = offset;
            }
        }
    }

    const std::size_t chunkSz{clampChunkBytes(opts.chunkBytes)};
    BandwidthLimiter limiter{opts.maxBytesPerSec};
    PartCheckpoint cp{};
    cp.expectedSize = srcStat.sizeBytes;
    cp.srcMtimeMs = srcStat.mtimeMs;
    cp.expectedSha256 = expectedHex;
    cp.writtenBytes = offset;

    if (srcStat.sizeBytes == 0U) {
        const std::vector<std::uint8_t> empty{};
        if (dstFs.writeRange(partPath, 0U, empty, true) != FileError::Ok) {
            res.error = CopyError::IoError;
            return res;
        }
    }

    bool firstWrite{offset == 0U};
    std::vector<std::uint8_t> chunk{};
    while (offset < srcStat.sizeBytes) {
        if (cancel.isCanceled()) {
            (void)saveCheckpoint(dstFs, metaPath, cp);
            res.error = CopyError::Canceled;
            return res;
        }
        const std::uint64_t remain{srcStat.sizeBytes - offset};
        const std::size_t toRead{(remain < static_cast<std::uint64_t>(chunkSz))
                                     ? static_cast<std::size_t>(remain)
                                     : chunkSz};
        if (srcFs.readRange(srcPath, offset, toRead, chunk) != FileError::Ok || chunk.empty()) {
            (void)saveCheckpoint(dstFs, metaPath, cp);
            res.error = CopyError::IoError;
            return res;
        }

        limiter.throttle(chunk.size(), opts.clockFn, opts.sleepFn);

        if (dstFs.writeRange(partPath, offset, chunk, firstWrite) != FileError::Ok) {
            (void)saveCheckpoint(dstFs, metaPath, cp);
            res.error = CopyError::IoError;
            return res;
        }
        firstWrite = false;
        offset += static_cast<std::uint64_t>(chunk.size());
        res.transferredBytes += static_cast<std::uint64_t>(chunk.size());
        ++res.chunksTransferred;
        cp.writtenBytes = offset;
        if (saveCheckpoint(dstFs, metaPath, cp) != FileError::Ok) {
            res.error = CopyError::IoError;
            return res;
        }

        if (progress) {
            progress(offset, srcStat.sizeBytes);
        }
    }

    // Verify full SHA-256 via O(1)-memory streaming ContentHasher::hashFile.
    if (opts.verifyHash) {
        ContentHash targetHash{expectedHash};
        if (targetHash.isZero()) {
            if (ContentHasher::hashFile(srcFs, srcPath, cancel, targetHash) != FileError::Ok) {
                res.error = CopyError::IoError;
                return res;
            }
        }
        ContentHash actualHash{};
        if (ContentHasher::hashFile(dstFs, partPath, cancel, actualHash) != FileError::Ok) {
            res.error = CopyError::IoError;
            return res;
        }
        if (actualHash != targetHash) {
            (void)dstFs.removeFile(partPath);
            (void)dstFs.removeFile(metaPath);
            res.error = CopyError::HashMismatch;
            return res;
        }
    }

    // Power-cut barrier: flush staged .tfm-part data to non-volatile storage before promotion.
    if (dstFs.syncFile(partPath) != FileError::Ok) {
        res.error = CopyError::IoError;
        return res;
    }

    // Atomic commit: rename .tfm-part -> final destination and remove checkpoint sidecar.
    if (dstFs.renameFile(partPath, dstPath) != FileError::Ok) {
        res.error = CopyError::IoError;
        return res;
    }
    (void)dstFs.removeFile(metaPath);
    res.error = CopyError::Ok;
    return res;
}

} // namespace tfm::file
