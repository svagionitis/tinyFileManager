/// @file DirectoryLock.cpp
/// @brief Implementation of RAII exclusive `.tfm.lock` directory lockfile.
#include "DirectoryLock.h"

#include <cstddef>
#include <cstdint>

#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "FileTypes.h"

namespace tfm::sync {

namespace {

std::string joinLockPath(std::string_view rootDir) {
    std::string out{rootDir};
    if (!out.empty() && out.back() != '/' && out.back() != '\\') {
        out.push_back('/');
    }
    out.append(DirectoryLock::kLockFileName);
    return out;
}

bool parseInt64Strict(std::string_view token, std::int64_t& outVal) noexcept {
    if (token.empty()) {
        return false;
    }

    std::size_t idx{0U};
    bool negative{false};
    if (token[0] == '-') {
        negative = true;
        idx = 1U;
    } else if (token[0] == '+') {
        idx = 1U;
    }

    if (idx >= token.size()) {
        return false;
    }

    constexpr std::uint64_t kMaxPos{
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())};
    const std::uint64_t limit{negative ? (kMaxPos + 1ULL) : kMaxPos};
    std::uint64_t acc{0U};

    for (; idx < token.size(); ++idx) {
        const char ch{token[idx]};
        if (ch < '0' || ch > '9') {
            return false;
        }
        const std::uint64_t digit{static_cast<std::uint64_t>(ch - '0')};
        if (acc > (limit - digit) / 10ULL) {
            return false;
        }
        acc = (acc * 10ULL) + digit;
    }

    if (negative) {
        if (acc == kMaxPos + 1ULL) {
            outVal = std::numeric_limits<std::int64_t>::min();
        } else {
            outVal = -static_cast<std::int64_t>(acc);
        }
    } else {
        outVal = static_cast<std::int64_t>(acc);
    }
    return true;
}

std::vector<std::uint8_t> buildLockPayload(std::string_view nodeId,
                                           std::int64_t nowEpochMs,
                                           std::int64_t staleAfterMs) {
    std::string text{};
    text.reserve(96U + nodeId.size());
    text.append("nodeId=");
    text.append(nodeId);
    text.append("\nacquiredMs=");
    text.append(std::to_string(nowEpochMs));
    text.append("\nstaleAfterMs=");
    text.append(std::to_string(staleAfterMs));
    text.push_back('\n');

    std::vector<std::uint8_t> bytes{};
    bytes.reserve(text.size());
    for (const char ch : text) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return bytes;
}

bool isLockStale(const LockMetadata& meta,
                 std::int64_t nowEpochMs,
                 std::int64_t staleAfterMs) noexcept {
    if (staleAfterMs <= 0) {
        return false;
    }
    if (nowEpochMs <= meta.acquiredMs) {
        return false;
    }
    const std::uint64_t age{
        static_cast<std::uint64_t>(nowEpochMs) - static_cast<std::uint64_t>(meta.acquiredMs)};
    return age >= static_cast<std::uint64_t>(staleAfterMs);
}

SyncError mapLockFileError(tfm::file::FileError err) noexcept {
    if (err == tfm::file::FileError::Ok) {
        return SyncError::Ok;
    }
    if (err == tfm::file::FileError::AlreadyExists) {
        return SyncError::Locked;
    }
    if (err == tfm::file::FileError::InvalidPath) {
        return SyncError::InvalidArg;
    }
    if (err == tfm::file::FileError::NotFound) {
        return SyncError::NotFound;
    }
    return SyncError::IoError;
}

} // namespace

DirectoryLock::~DirectoryLock() noexcept {
    release();
}

DirectoryLock::DirectoryLock(DirectoryLock&& other) noexcept
    : fs_{other.fs_}
    , lockPath_{std::move(other.lockPath_)}
    , reclaimed_{other.reclaimed_} {
    other.fs_ = nullptr;
    other.lockPath_.clear();
    other.reclaimed_ = false;
}

DirectoryLock& DirectoryLock::operator=(DirectoryLock&& other) noexcept {
    if (this != &other) {
        release();
        fs_ = other.fs_;
        lockPath_ = std::move(other.lockPath_);
        reclaimed_ = other.reclaimed_;
        other.fs_ = nullptr;
        other.lockPath_.clear();
        other.reclaimed_ = false;
    }
    return *this;
}

void DirectoryLock::release() noexcept {
    if (fs_ == nullptr || lockPath_.empty()) {
        fs_ = nullptr;
        lockPath_.clear();
        reclaimed_ = false;
        return;
    }
    try {
        (void)fs_->removeFile(lockPath_);
    } catch (...) {
    }
    fs_ = nullptr;
    lockPath_.clear();
    reclaimed_ = false;
}

bool DirectoryLock::parseMetadata(std::string_view text, LockMetadata& outMeta) {
    outMeta = LockMetadata{};
    if (text.empty() || text.size() > kMaxLockBytes) {
        return false;
    }

    bool hasNodeId{false};
    bool hasAcquiredMs{false};

    std::size_t pos{0U};
    while (pos < text.size()) {
        const std::size_t nl{text.find('\n', pos)};
        const std::size_t end{(nl == std::string_view::npos) ? text.size() : nl};
        std::string_view line{text.substr(pos, end - pos)};
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1U);
        }

        if (!line.empty()) {
            const std::size_t eq{line.find('=')};
            if (eq == std::string_view::npos || eq == 0U) {
                return false;
            }
            const std::string_view key{line.substr(0U, eq)};
            const std::string_view val{line.substr(eq + 1U)};

            if (key == "nodeId") {
                if (val.empty()) {
                    return false;
                }
                outMeta.nodeId.assign(val.data(), val.size());
                hasNodeId = true;
            } else if (key == "acquiredMs") {
                if (!parseInt64Strict(val, outMeta.acquiredMs)) {
                    return false;
                }
                hasAcquiredMs = true;
            } else if (key == "staleAfterMs") {
                if (!parseInt64Strict(val, outMeta.staleAfterMs)) {
                    return false;
                }
            }
        }

        if (nl == std::string_view::npos) {
            break;
        }
        pos = nl + 1U;
    }

    return hasNodeId && hasAcquiredMs;
}

SyncError DirectoryLock::acquire(tfm::file::IFileSystem& fs,
                                 std::string_view rootDir,
                                 std::string_view nodeId,
                                 std::int64_t nowEpochMs,
                                 std::int64_t staleAfterMs,
                                 DirectoryLock& outLock) {
    outLock.release();
    if (rootDir.empty() || nodeId.empty()) {
        return SyncError::InvalidArg;
    }

    const std::string path{joinLockPath(rootDir)};
    const std::vector<std::uint8_t> payload{buildLockPayload(nodeId, nowEpochMs, staleAfterMs)};

    const tfm::file::FileError firstErr{fs.createFileExclusive(path, payload)};
    if (firstErr == tfm::file::FileError::Ok) {
        outLock.fs_ = &fs;
        outLock.lockPath_ = path;
        outLock.reclaimed_ = false;
        return SyncError::Ok;
    }
    if (firstErr != tfm::file::FileError::AlreadyExists) {
        return mapLockFileError(firstErr);
    }

    // Lockfile exists: inspect metadata to decide whether it is stale.
    std::vector<std::uint8_t> existingBytes{};
    const tfm::file::FileError readErr{fs.readBytes(path, existingBytes)};
    if (readErr == tfm::file::FileError::NotFound) {
        // Peer released the lock between our create and read; retry once.
        const tfm::file::FileError retryErr{fs.createFileExclusive(path, payload)};
        if (retryErr == tfm::file::FileError::Ok) {
            outLock.fs_ = &fs;
            outLock.lockPath_ = path;
            outLock.reclaimed_ = false;
            return SyncError::Ok;
        }
        return mapLockFileError(retryErr);
    }
    if (readErr != tfm::file::FileError::Ok) {
        return SyncError::Locked;
    }

    const std::string_view text{
        reinterpret_cast<const char*>(existingBytes.data()), existingBytes.size()};
    LockMetadata existingMeta{};
    if (!parseMetadata(text, existingMeta)) {
        // Conservative default: do not break malformed or partially-written lockfiles.
        return SyncError::Locked;
    }

    if (!isLockStale(existingMeta, nowEpochMs, staleAfterMs)) {
        return SyncError::Locked;
    }

    const tfm::file::FileError rmErr{fs.removeFile(path)};
    if (rmErr != tfm::file::FileError::Ok && rmErr != tfm::file::FileError::NotFound) {
        return mapLockFileError(rmErr);
    }

    const tfm::file::FileError retryErr{fs.createFileExclusive(path, payload)};
    if (retryErr != tfm::file::FileError::Ok) {
        return mapLockFileError(retryErr);
    }

    outLock.fs_ = &fs;
    outLock.lockPath_ = path;
    outLock.reclaimed_ = true;
    return SyncError::Ok;
}

} // namespace tfm::sync
