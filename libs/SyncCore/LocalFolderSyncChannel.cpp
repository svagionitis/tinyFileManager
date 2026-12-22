/// @file LocalFolderSyncChannel.cpp
/// @brief Implementation of LocalFolderSyncChannel over FileCore::IFileSystem.
#include "LocalFolderSyncChannel.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "CancelToken.h"
#include "ContentHasher.h"
#include "FileTypes.h"
#include "StreamingCopier.h"
#include "SyncStateDb.h"

namespace tfm::sync {

namespace {

constexpr std::size_t kMaxScanDepth{64U};

[[nodiscard]] bool endsWithSuffix(std::string_view s, std::string_view suf) noexcept {
    return (s.size() >= suf.size()) && (s.substr(s.size() - suf.size()) == suf);
}

[[nodiscard]] bool isInternalSyncDir(std::string_view name) noexcept {
    return (name == ".tfm-sync") || (name == ".tfm-versions") ||
           (name == DirectoryLock::kLockFileName) ||
           endsWithSuffix(name, ".tfm-part") || endsWithSuffix(name, ".tfm-part.meta");
}

} // namespace

LocalFolderSyncChannel::LocalFolderSyncChannel(tfm::file::IFileSystem& fs,
                                               LocalFolderConfig config)
    : fs_{fs}, config_{std::move(config)} {}

std::string LocalFolderSyncChannel::joinRemote(std::string_view rel) const {
    if (rel.empty()) {
        return config_.remoteRoot;
    }
    if (!config_.remoteRoot.empty() && config_.remoteRoot.back() == '/') {
        return config_.remoteRoot + std::string{rel};
    }
    return config_.remoteRoot + "/" + std::string{rel};
}

SyncError LocalFolderSyncChannel::connect() {
    if (config_.remoteRoot.empty()) {
        return SyncError::InvalidArg;
    }
    if (!fs_.exists(config_.remoteRoot)) {
        if (fs_.createDirs(config_.remoteRoot) != tfm::file::FileError::Ok) {
            return SyncError::IoError;
        }
    }
    connected_ = true;
    return SyncError::Ok;
}

void LocalFolderSyncChannel::disconnect() noexcept {
    remoteLock_.release();
    connected_ = false;
}

SyncError LocalFolderSyncChannel::acquireRemoteLock(std::string_view nodeId,
                                                    std::int64_t nowEpochMs,
                                                    std::int64_t staleAfterMs) {
    if (!connected_) {
        return SyncError::Disconnected;
    }
    return DirectoryLock::acquire(
        fs_, config_.remoteRoot, nodeId, nowEpochMs, staleAfterMs, remoteLock_);
}

void LocalFolderSyncChannel::releaseRemoteLock() noexcept {
    remoteLock_.release();
}

SyncError LocalFolderSyncChannel::queryRemoteFreeSpace(std::uint64_t& outFreeBytes) const {
    if (!connected_) {
        return SyncError::Disconnected;
    }
    const tfm::file::FileError err{fs_.queryFreeSpace(config_.remoteRoot, outFreeBytes)};
    return (err == tfm::file::FileError::Ok) ? SyncError::Ok : SyncError::IoError;
}

SyncError LocalFolderSyncChannel::archiveVersion(const tfm::file::RelativePath& relPath) {
    if (config_.deletionPolicy != DeletionPolicy::Versioning) {
        return SyncError::Ok;
    }
    const std::string srcFull{joinRemote(relPath.view())};
    if (!fs_.exists(srcFull)) {
        return SyncError::Ok;
    }
    const std::string verRel{
        ".tfm-versions/" + std::to_string(config_.nowEpochMs) + "/" + relPath.str()};
    const std::string verFull{joinRemote(verRel)};
    const std::size_t slash{verFull.rfind('/')};
    if (slash != std::string::npos) {
        static_cast<void>(fs_.createDirs(std::string_view{verFull.data(), slash}));
    }
    const tfm::file::FileError err{fs_.renameFile(srcFull, verFull)};
    return (err == tfm::file::FileError::Ok) ? SyncError::Ok : SyncError::IoError;
}

SyncError LocalFolderSyncChannel::scanRecursive(std::string_view dirPath,
                                                std::string_view relPrefix,
                                                std::size_t depth,
                                                std::vector<SyncEntry>& outEntries) const {
    if (depth > kMaxScanDepth) {
        return SyncError::ProtocolError;
    }

    std::vector<tfm::file::DirEntry> children{};
    const tfm::file::FileError listErr{fs_.listDir(dirPath, children)};
    if (listErr != tfm::file::FileError::Ok) {
        return SyncError::IoError;
    }

    const tfm::file::CancelToken cancel{};
    for (const tfm::file::DirEntry& child : children) {
        if (isInternalSyncDir(child.name)) {
            continue;
        }
        const std::string childRel{
            relPrefix.empty() ? child.name : (std::string{relPrefix} + "/" + child.name)};
        const std::string childFull{joinRemote(childRel)};

        if (child.stat.isDirectory) {
            const SyncError subErr{scanRecursive(childFull, childRel, depth + 1U, outEntries)};
            if (subErr != SyncError::Ok) {
                return subErr;
            }
            continue;
        }

        const auto validRel{tfm::file::RelativePath::create(childRel)};
        if (!validRel.has_value()) {
            continue;
        }

        tfm::file::FileStat st{};
        if (fs_.stat(childFull, st) != tfm::file::FileError::Ok) {
            return SyncError::IoError;
        }
        tfm::file::ContentHash digest{};
        if (tfm::file::ContentHasher::hashFile(fs_, childFull, cancel, digest) !=
            tfm::file::FileError::Ok) {
            return SyncError::IoError;
        }

        SyncEntry entry{};
        entry.path = *validRel;
        entry.hash = digest;
        entry.size = tfm::file::FileSize{st.sizeBytes};
        entry.mtime = tfm::file::FileTimestamp{st.mtimeMs};
        entry.revision = SyncRevision{1U};
        entry.deleted = false;
        outEntries.push_back(std::move(entry));
    }
    return SyncError::Ok;
}

SyncError LocalFolderSyncChannel::fetchManifest(std::vector<SyncEntry>& outEntries) {
    outEntries.clear();
    if (!connected_) {
        return SyncError::Disconnected;
    }
    return scanRecursive(config_.remoteRoot, "", 0U, outEntries);
}

SyncError LocalFolderSyncChannel::publishManifest(const std::vector<SyncEntry>& entries) {
    if (!connected_) {
        return SyncError::Disconnected;
    }
    const std::string syncDir{joinRemote(".tfm-sync")};
    static_cast<void>(fs_.createDirs(syncDir));
    return SyncStateDb::save(fs_, joinRemote(".tfm-sync/sync.tfm_db"), entries);
}

SyncError LocalFolderSyncChannel::pullFile(const tfm::file::RelativePath& relPath,
                                           std::vector<std::uint8_t>& outBytes) {
    outBytes.clear();
    if (!connected_) {
        return SyncError::Disconnected;
    }
    const std::string fullPath{joinRemote(relPath.view())};
    if (!fs_.exists(fullPath)) {
        return SyncError::NotFound;
    }
    const tfm::file::FileError err{fs_.readBytes(fullPath, outBytes)};
    return (err == tfm::file::FileError::Ok) ? SyncError::Ok : SyncError::IoError;
}

SyncError LocalFolderSyncChannel::pushFile(const tfm::file::RelativePath& relPath,
                                           const tfm::file::ContentHash& hash,
                                           const std::vector<std::uint8_t>& data) {
    if (!connected_) {
        return SyncError::Disconnected;
    }

    tfm::file::ContentHasher hasher{};
    if (!data.empty()) {
        hasher.update(data.data(), data.size());
    }
    if (hasher.finalize() != hash) {
        return SyncError::HashMismatch;
    }

    const std::string fullPath{joinRemote(relPath.view())};
    if (fs_.exists(fullPath)) {
        const SyncError archErr{archiveVersion(relPath)};
        if (archErr != SyncError::Ok) {
            return archErr;
        }
    }

    const std::string_view parent{relPath.parentView()};
    if (!parent.empty()) {
        static_cast<void>(fs_.createDirs(joinRemote(parent)));
    }
    const tfm::file::FileError err{fs_.writeAtomic(fullPath, data)};
    return (err == tfm::file::FileError::Ok) ? SyncError::Ok : SyncError::IoError;
}

SyncError LocalFolderSyncChannel::moveRemote(const tfm::file::RelativePath& fromPath,
                                             const tfm::file::RelativePath& toPath) {
    if (!connected_) {
        return SyncError::Disconnected;
    }
    const std::string srcFull{joinRemote(fromPath.view())};
    const std::string dstFull{joinRemote(toPath.view())};
    if (!fs_.exists(srcFull)) {
        return SyncError::NotFound;
    }
    const std::string_view parent{toPath.parentView()};
    if (!parent.empty()) {
        static_cast<void>(fs_.createDirs(joinRemote(parent)));
    }
    const tfm::file::FileError err{fs_.renameFile(srcFull, dstFull)};
    return (err == tfm::file::FileError::Ok) ? SyncError::Ok : SyncError::IoError;
}

SyncError LocalFolderSyncChannel::deleteRemote(const tfm::file::RelativePath& relPath) {
    if (!connected_) {
        return SyncError::Disconnected;
    }
    const std::string fullPath{joinRemote(relPath.view())};
    if (!fs_.exists(fullPath)) {
        return SyncError::Ok;
    }
    if (config_.deletionPolicy == DeletionPolicy::Versioning) {
        return archiveVersion(relPath);
    }
    const tfm::file::FileError err{fs_.removeFile(fullPath)};
    return (err == tfm::file::FileError::Ok) ? SyncError::Ok : SyncError::IoError;
}

SyncError LocalFolderSyncChannel::queryResumeOffset(
    const tfm::file::RelativePath& relPath,
    std::uint64_t expectedSize,
    const tfm::file::ContentHash& expectedHash,
    std::uint64_t& outOffset) {
    outOffset = 0U;
    if (!connected_) {
        return SyncError::Disconnected;
    }
    const std::string dstFull{joinRemote(relPath.view())};
    const std::string partPath{tfm::file::StreamingCopier::partPathFor(dstFull)};
    const std::string metaPath{tfm::file::StreamingCopier::metaPathFor(dstFull)};
    if (!fs_.exists(partPath) || !fs_.exists(metaPath)) {
        return SyncError::Ok;
    }
    tfm::file::FileStat st{};
    if (fs_.stat(partPath, st) != tfm::file::FileError::Ok || st.isDirectory ||
        st.sizeBytes > expectedSize) {
        return SyncError::Ok;
    }
    std::vector<std::uint8_t> metaRaw{};
    if (fs_.readBytes(metaPath, metaRaw) != tfm::file::FileError::Ok) {
        return SyncError::Ok;
    }
    std::string metaStr{};
    metaStr.reserve(metaRaw.size());
    for (std::uint8_t b : metaRaw) {
        metaStr.push_back(static_cast<char>(b));
    }
    const std::string wantSize{"size=" + std::to_string(expectedSize)};
    const std::string wantHash{
        expectedHash.isZero() ? std::string{} : ("sha256=" + expectedHash.toHexString())};
    if (metaStr.find(wantSize) != std::string::npos &&
        (wantHash.empty() || metaStr.find(wantHash) != std::string::npos)) {
        outOffset = st.sizeBytes;
    }
    return SyncError::Ok;
}

SyncError LocalFolderSyncChannel::pullChunk(const tfm::file::RelativePath& relPath,
                                            std::uint64_t offset,
                                            std::size_t maxBytes,
                                            std::vector<std::uint8_t>& outBytes) {
    outBytes.clear();
    if (!connected_) {
        return SyncError::Disconnected;
    }
    const tfm::file::FileError err{
        fs_.readRange(joinRemote(relPath.view()), offset, maxBytes, outBytes)};
    if (err == tfm::file::FileError::NotFound) {
        return SyncError::NotFound;
    }
    return (err == tfm::file::FileError::Ok) ? SyncError::Ok : SyncError::IoError;
}

SyncError LocalFolderSyncChannel::pushChunk(const tfm::file::RelativePath& relPath,
                                            std::uint64_t offset,
                                            const std::vector<std::uint8_t>& data,
                                            bool isFinal,
                                            const tfm::file::ContentHash& expectedHash,
                                            std::uint64_t totalSize) {
    if (!connected_) {
        return SyncError::Disconnected;
    }
    const std::string dstFull{joinRemote(relPath.view())};
    const std::string_view parent{relPath.parentView()};
    if (!parent.empty()) {
        static_cast<void>(fs_.createDirs(joinRemote(parent)));
    }
    const std::string partPath{tfm::file::StreamingCopier::partPathFor(dstFull)};
    const std::string metaPath{tfm::file::StreamingCopier::metaPathFor(dstFull)};

    if (fs_.writeRange(partPath, offset, data, offset == 0U) != tfm::file::FileError::Ok) {
        return SyncError::IoError;
    }
    const std::string metaText{
        "size=" + std::to_string(totalSize) + "\nsha256=" +
        (expectedHash.isZero() ? std::string{} : expectedHash.toHexString()) + "\n"};
    std::vector<std::uint8_t> metaBytes{};
    metaBytes.reserve(metaText.size());
    for (char ch : metaText) {
        metaBytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    if (fs_.writeAtomic(metaPath, metaBytes) != tfm::file::FileError::Ok) {
        return SyncError::IoError;
    }

    if (!isFinal) {
        return SyncError::Ok;
    }

    if (!expectedHash.isZero()) {
        tfm::file::ContentHash actual{};
        const tfm::file::CancelToken cancel{};
        if (tfm::file::ContentHasher::hashFile(fs_, partPath, cancel, actual) !=
            tfm::file::FileError::Ok) {
            return SyncError::IoError;
        }
        if (actual != expectedHash) {
            static_cast<void>(fs_.removeFile(partPath));
            static_cast<void>(fs_.removeFile(metaPath));
            return SyncError::HashMismatch;
        }
    }

    if (fs_.syncFile(partPath) != tfm::file::FileError::Ok) {
        return SyncError::IoError;
    }

    if (fs_.exists(dstFull) && (config_.deletionPolicy == DeletionPolicy::Versioning)) {
        const SyncError archErr{archiveVersion(relPath)};
        if (archErr != SyncError::Ok) {
            return archErr;
        }
    }
    if (fs_.renameFile(partPath, dstFull) != tfm::file::FileError::Ok) {
        return SyncError::IoError;
    }
    static_cast<void>(fs_.removeFile(metaPath));
    return SyncError::Ok;
}

} // namespace tfm::sync
