/// @file SyncEngine.cpp
/// @brief Implementation of transport-agnostic 3-way SyncEngine.
#include "SyncEngine.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "BandwidthLimiter.h"
#include "CancelToken.h"
#include "ConflictResolver.h"
#include "ContentHasher.h"
#include "DirectoryLock.h"
#include "FileTypes.h"
#include "FreeSpaceChecker.h"
#include "StreamingCopier.h"
#include "SyncPlanner.h"
#include "SyncStateDb.h"

namespace tfm::sync {

namespace {

constexpr std::size_t kMaxLocalScanDepth{64U};

[[nodiscard]] bool hasPartSuffix(std::string_view name) noexcept {
    constexpr std::string_view kPart{".tfm-part"};
    constexpr std::string_view kMeta{".tfm-part.meta"};
    const bool isPart{(name.size() >= kPart.size()) &&
                      (name.substr(name.size() - kPart.size()) == kPart)};
    const bool isMeta{(name.size() >= kMeta.size()) &&
                      (name.substr(name.size() - kMeta.size()) == kMeta)};
    return isPart || isMeta;
}

[[nodiscard]] bool isSyncMetaDir(std::string_view name) noexcept {
    return (name == ".tfm-sync") || (name == ".tfm-versions") ||
           (name == DirectoryLock::kLockFileName) || hasPartSuffix(name);
}

class RemoteLockGuard final {
public:
    explicit RemoteLockGuard(ISyncChannel& channel) noexcept : channel_{&channel} {}
    ~RemoteLockGuard() noexcept { release(); }

    RemoteLockGuard(const RemoteLockGuard&) = delete;
    RemoteLockGuard& operator=(const RemoteLockGuard&) = delete;

    void arm() noexcept { armed_ = true; }

    void release() noexcept {
        if (armed_ && channel_ != nullptr) {
            channel_->releaseRemoteLock();
            armed_ = false;
        }
    }

private:
    ISyncChannel* channel_{nullptr};
    bool armed_{false};
};

} // namespace

SyncEngine::SyncEngine(tfm::file::IFileSystem& localFs,
                       std::string localRoot,
                       ISyncChannel& channel,
                       NodeId localNodeId,
                       SyncConfig config)
    : localFs_{localFs},
      localRoot_{std::move(localRoot)},
      channel_{channel},
      localNodeId_{std::move(localNodeId)},
      config_{config} {}

std::string SyncEngine::joinLocal(std::string_view rel) const {
    if (rel.empty()) {
        return localRoot_;
    }
    if (!localRoot_.empty() && localRoot_.back() == '/') {
        return localRoot_ + std::string{rel};
    }
    return localRoot_ + "/" + std::string{rel};
}

SyncError SyncEngine::scanDir(std::string_view dirPath,
                              std::string_view relPrefix,
                              std::size_t depth,
                              std::vector<SyncEntry>& outEntries) const {
    if (depth > kMaxLocalScanDepth) {
        return SyncError::ProtocolError;
    }

    std::vector<tfm::file::DirEntry> children{};
    if (localFs_.listDir(dirPath, children) != tfm::file::FileError::Ok) {
        return SyncError::IoError;
    }

    const tfm::file::CancelToken cancel{};
    for (const tfm::file::DirEntry& child : children) {
        if (isSyncMetaDir(child.name)) {
            continue;
        }
        const std::string childRel{
            relPrefix.empty() ? child.name : (std::string{relPrefix} + "/" + child.name)};
        const std::string childFull{joinLocal(childRel)};

        if (child.stat.isDirectory) {
            const SyncError subErr{scanDir(childFull, childRel, depth + 1U, outEntries)};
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
        if (localFs_.stat(childFull, st) != tfm::file::FileError::Ok) {
            return SyncError::IoError;
        }
        tfm::file::ContentHash digest{};
        if (tfm::file::ContentHasher::hashFile(localFs_, childFull, cancel, digest) !=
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

SyncError SyncEngine::scanLocal(std::vector<SyncEntry>& outEntries) const {
    outEntries.clear();
    if (!localFs_.exists(localRoot_)) {
        return SyncError::IoError;
    }
    return scanDir(localRoot_, "", 0U, outEntries);
}

SyncError SyncEngine::archiveLocal(const tfm::file::RelativePath& relPath,
                                   SyncSummary& summary) {
    if (config_.deletionPolicy != DeletionPolicy::Versioning) {
        return SyncError::Ok;
    }
    const std::string srcFull{joinLocal(relPath.view())};
    if (!localFs_.exists(srcFull)) {
        return SyncError::Ok;
    }

    const std::string verRel{
        ".tfm-versions/" + std::to_string(config_.nowEpochMs) + "/" + relPath.str()};
    const std::string verFull{joinLocal(verRel)};
    const std::size_t slash{verFull.rfind('/')};
    if (slash != std::string::npos) {
        static_cast<void>(localFs_.createDirs(std::string_view{verFull.data(), slash}));
    }
    if (localFs_.renameFile(srcFull, verFull) != tfm::file::FileError::Ok) {
        return SyncError::IoError;
    }
    ++summary.archivedVersions;
    return SyncError::Ok;
}

SyncError SyncEngine::writeVerifiedLocal(const tfm::file::RelativePath& relPath,
                                         const tfm::file::ContentHash& expectedHash,
                                         const std::vector<std::uint8_t>& bytes,
                                         SyncSummary& summary) {
    if (!expectedHash.isZero()) {
        tfm::file::ContentHasher hasher{};
        if (!bytes.empty()) {
            hasher.update(bytes.data(), bytes.size());
        }
        if (hasher.finalize() != expectedHash) {
            return SyncError::HashMismatch;
        }
    }

    const std::string dstFull{joinLocal(relPath.view())};
    if (localFs_.exists(dstFull)) {
        const SyncError archErr{archiveLocal(relPath, summary)};
        if (archErr != SyncError::Ok) {
            return archErr;
        }
    }

    const std::string_view parent{relPath.parentView()};
    if (!parent.empty()) {
        static_cast<void>(localFs_.createDirs(joinLocal(parent)));
    }
    if (localFs_.writeAtomic(dstFull, bytes) != tfm::file::FileError::Ok) {
        return SyncError::IoError;
    }
    return SyncError::Ok;
}

SyncError SyncEngine::execPush(const SyncEntry& entry, SyncSummary& summary) {
    if ((channel_.channelKind() == SyncChannelKind::Mqtt) &&
        (entry.size.value() > config_.maxInlineFileBytes)) {
        return SyncError::Ok;
    }

    if ((entry.size.value() > config_.maxInlineFileBytes) && channel_.supportsChunkedTransfer()) {
        const std::uint64_t totalSize{entry.size.value()};
        std::uint64_t offset{0U};
        if (config_.enableResume) {
            if (channel_.queryResumeOffset(entry.path, totalSize, entry.hash, offset) ==
                    SyncError::Ok &&
                offset > 0U && offset <= totalSize) {
                ++summary.resumedFiles;
            } else {
                offset = 0U;
            }
        }
        const std::size_t chunkSz{
            (config_.streamChunkBytes < tfm::file::StreamCopyOptions::kMinChunkBytes)
                ? tfm::file::StreamCopyOptions::kMinChunkBytes
                : ((config_.streamChunkBytes > tfm::file::StreamCopyOptions::kMaxChunkBytes)
                       ? tfm::file::StreamCopyOptions::kMaxChunkBytes
                       : config_.streamChunkBytes)};
        tfm::file::BandwidthLimiter limiter{config_.maxBandwidthBytesPerSec};
        std::vector<std::uint8_t> chunk{};
        const std::string srcFull{joinLocal(entry.path.view())};

        while (offset < totalSize) {
            const std::uint64_t remain{totalSize - offset};
            const std::size_t toRead{(remain < static_cast<std::uint64_t>(chunkSz))
                                         ? static_cast<std::size_t>(remain)
                                         : chunkSz};
            if (localFs_.readRange(srcFull, offset, toRead, chunk) != tfm::file::FileError::Ok ||
                chunk.empty()) {
                return SyncError::IoError;
            }
            limiter.throttle(chunk.size());
            const bool isFinal{(offset + static_cast<std::uint64_t>(chunk.size())) >= totalSize};
            const SyncError pErr{
                channel_.pushChunk(entry.path, offset, chunk, isFinal, entry.hash, totalSize)};
            if (pErr != SyncError::Ok) {
                return pErr;
            }
            offset += static_cast<std::uint64_t>(chunk.size());
            summary.streamedBytes += static_cast<std::uint64_t>(chunk.size());
        }
        ++summary.pushedFiles;
        return SyncError::Ok;
    }

    std::vector<std::uint8_t> bytes{};
    if (localFs_.readBytes(joinLocal(entry.path.view()), bytes) != tfm::file::FileError::Ok) {
        return SyncError::IoError;
    }
    const SyncError err{channel_.pushFile(entry.path, entry.hash, bytes)};
    if (err != SyncError::Ok) {
        return err;
    }
    ++summary.pushedFiles;
    return SyncError::Ok;
}

SyncError SyncEngine::execPull(const SyncEntry& entry, SyncSummary& summary) {
    if ((entry.size.value() > config_.maxInlineFileBytes) && channel_.supportsChunkedTransfer()) {
        const std::uint64_t totalSize{entry.size.value()};
        const std::string dstFull{joinLocal(entry.path.view())};
        const std::string_view parent{entry.path.parentView()};
        if (!parent.empty()) {
            static_cast<void>(localFs_.createDirs(joinLocal(parent)));
        }
        const std::string partPath{tfm::file::StreamingCopier::partPathFor(dstFull)};
        const std::string metaPath{tfm::file::StreamingCopier::metaPathFor(dstFull)};

        const std::string expectedHex{
            entry.hash.isZero() ? std::string{} : entry.hash.toHexString()};
        const std::string metaText{
            "size=" + std::to_string(totalSize) + "\nsha256=" + expectedHex + "\n"};
        std::vector<std::uint8_t> metaBytes{};
        metaBytes.reserve(metaText.size());
        for (const char ch : metaText) {
            metaBytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
        }

        std::uint64_t offset{0U};
        if (config_.enableResume && localFs_.exists(partPath) && localFs_.exists(metaPath)) {
            std::vector<std::uint8_t> existingMeta{};
            if (localFs_.readBytes(metaPath, existingMeta) == tfm::file::FileError::Ok &&
                existingMeta == metaBytes) {
                tfm::file::FileStat st{};
                if (localFs_.stat(partPath, st) == tfm::file::FileError::Ok && !st.isDirectory &&
                    st.sizeBytes <= totalSize) {
                    offset = st.sizeBytes;
                    if (offset > 0U) {
                        ++summary.resumedFiles;
                    }
                }
            }
        }

        const std::size_t chunkSz{
            (config_.streamChunkBytes < tfm::file::StreamCopyOptions::kMinChunkBytes)
                ? tfm::file::StreamCopyOptions::kMinChunkBytes
                : ((config_.streamChunkBytes > tfm::file::StreamCopyOptions::kMaxChunkBytes)
                       ? tfm::file::StreamCopyOptions::kMaxChunkBytes
                       : config_.streamChunkBytes)};
        tfm::file::BandwidthLimiter limiter{config_.maxBandwidthBytesPerSec};
        std::vector<std::uint8_t> chunk{};

        while (offset < totalSize) {
            const std::uint64_t remain{totalSize - offset};
            const std::size_t toRead{(remain < static_cast<std::uint64_t>(chunkSz))
                                         ? static_cast<std::size_t>(remain)
                                         : chunkSz};
            const SyncError pErr{channel_.pullChunk(entry.path, offset, toRead, chunk)};
            if (pErr != SyncError::Ok || chunk.empty()) {
                return (pErr == SyncError::Ok) ? SyncError::IoError : pErr;
            }
            limiter.throttle(chunk.size());
            if (localFs_.writeRange(partPath, offset, chunk, offset == 0U) !=
                tfm::file::FileError::Ok) {
                return SyncError::IoError;
            }
            if (localFs_.writeAtomic(metaPath, metaBytes) != tfm::file::FileError::Ok) {
                return SyncError::IoError;
            }
            offset += static_cast<std::uint64_t>(chunk.size());
            summary.streamedBytes += static_cast<std::uint64_t>(chunk.size());
        }

        if (!entry.hash.isZero()) {
            tfm::file::ContentHash actual{};
            const tfm::file::CancelToken cancel{};
            if (tfm::file::ContentHasher::hashFile(localFs_, partPath, cancel, actual) !=
                tfm::file::FileError::Ok) {
                return SyncError::IoError;
            }
            if (actual != entry.hash) {
                static_cast<void>(localFs_.removeFile(partPath));
                static_cast<void>(localFs_.removeFile(metaPath));
                return SyncError::HashMismatch;
            }
        }

        if (localFs_.syncFile(partPath) != tfm::file::FileError::Ok) {
            return SyncError::IoError;
        }

        if (localFs_.exists(dstFull)) {
            const SyncError archErr{archiveLocal(entry.path, summary)};
            if (archErr != SyncError::Ok) {
                return archErr;
            }
        }
        if (localFs_.renameFile(partPath, dstFull) != tfm::file::FileError::Ok) {
            return SyncError::IoError;
        }
        static_cast<void>(localFs_.removeFile(metaPath));
        ++summary.pulledFiles;
        return SyncError::Ok;
    }

    std::vector<std::uint8_t> bytes{};
    const SyncError pullErr{channel_.pullFile(entry.path, bytes)};
    if (pullErr != SyncError::Ok) {
        return pullErr;
    }
    const SyncError writeErr{writeVerifiedLocal(entry.path, entry.hash, bytes, summary)};
    if (writeErr != SyncError::Ok) {
        return writeErr;
    }
    ++summary.pulledFiles;
    return SyncError::Ok;
}

SyncError SyncEngine::execConflict(const SyncAction& action, SyncSummary& summary) {
    const ConflictDecision decision{
        ConflictResolver::resolve(action, config_.conflictPolicy)};

    if (decision == ConflictDecision::QueueManual) {
        SyncConflict conflict{};
        conflict.kind = action.conflictKind;
        conflict.localEntry = action.localEntry;
        conflict.remoteEntry = action.remoteEntry;
        summary.unresolvedConflicts.push_back(std::move(conflict));
        return SyncError::Ok;
    }

    if (decision == ConflictDecision::UseLocal) {
        if (action.localEntry.has_value()) {
            return execPush(*action.localEntry, summary);
        }
        if (action.remoteEntry.has_value()) {
            const SyncError err{channel_.deleteRemote(action.remoteEntry->path)};
            if (err == SyncError::Ok) {
                ++summary.deletedRemote;
            }
            return err;
        }
        return SyncError::Ok;
    }

    if (decision == ConflictDecision::UseRemote) {
        if (action.remoteEntry.has_value()) {
            return execPull(*action.remoteEntry, summary);
        }
        if (action.localEntry.has_value()) {
            const SyncError err{archiveLocal(action.localEntry->path, summary)};
            if (err != SyncError::Ok) {
                return err;
            }
            if (config_.deletionPolicy == DeletionPolicy::Permanent) {
                if (localFs_.removeFile(joinLocal(action.localEntry->path.view())) !=
                    tfm::file::FileError::Ok) {
                    return SyncError::IoError;
                }
            }
            ++summary.deletedLocal;
        }
        return SyncError::Ok;
    }

    // ConflictDecision::KeepBoth: preserve local and save remote under .conflict path.
    if (action.remoteEntry.has_value()) {
        std::vector<std::uint8_t> remoteBytes{};
        const SyncError pullErr{channel_.pullFile(action.remoteEntry->path, remoteBytes)};
        if (pullErr != SyncError::Ok) {
            return pullErr;
        }
        const auto conflictPath{ConflictResolver::makeConflictPath(
            action.remoteEntry->path, localNodeId_.view(), config_.nowEpochMs)};
        if (!conflictPath.has_value()) {
            return SyncError::InvalidArg;
        }
        const SyncError writeErr{
            writeVerifiedLocal(*conflictPath, action.remoteEntry->hash, remoteBytes, summary)};
        if (writeErr != SyncError::Ok) {
            return writeErr;
        }
        ++summary.pulledFiles;
    }
    return SyncError::Ok;
}

SyncError SyncEngine::execActions(const SyncPlan& plan, SyncSummary& outSummary) {
    if (config_.enableFreeSpaceCheck) {
        const SyncError spaceErr{
            FreeSpaceChecker::verify(localFs_, localRoot_, channel_, plan, config_)};
        if (spaceErr != SyncError::Ok) {
            return spaceErr;
        }
    }

    for (const SyncAction& action : plan.actions) {
        SyncError stepErr{SyncError::Ok};
        switch (action.kind) {
            case SyncActionKind::NoOp:
                break;
            case SyncActionKind::PushFile:
                if (!action.localEntry.has_value()) {
                    return SyncError::InvalidArg;
                }
                stepErr = execPush(*action.localEntry, outSummary);
                break;
            case SyncActionKind::PullFile:
                if (!action.remoteEntry.has_value()) {
                    return SyncError::InvalidArg;
                }
                stepErr = execPull(*action.remoteEntry, outSummary);
                break;
            case SyncActionKind::MoveRemote:
                stepErr = channel_.moveRemote(*action.moveFromPath, action.localEntry->path);
                if (stepErr == SyncError::Ok) {
                    ++outSummary.movedRemote;
                }
                break;
            case SyncActionKind::MoveLocal: {
                const std::string srcFull{joinLocal(action.moveFromPath->view())};
                const std::string dstFull{joinLocal(action.remoteEntry->path.view())};
                const std::string_view parent{action.remoteEntry->path.parentView()};
                if (!parent.empty()) {
                    static_cast<void>(localFs_.createDirs(joinLocal(parent)));
                }
                stepErr = (localFs_.renameFile(srcFull, dstFull) == tfm::file::FileError::Ok)
                    ? SyncError::Ok
                    : SyncError::IoError;
                if (stepErr == SyncError::Ok) {
                    ++outSummary.movedLocal;
                }
                break;
            }
            case SyncActionKind::DeleteLocal:
                if (config_.deletionPolicy == DeletionPolicy::Versioning) {
                    stepErr = archiveLocal(action.localEntry->path, outSummary);
                } else {
                    stepErr = (localFs_.removeFile(joinLocal(action.localEntry->path.view())) ==
                               tfm::file::FileError::Ok)
                        ? SyncError::Ok
                        : SyncError::IoError;
                }
                if (stepErr == SyncError::Ok) {
                    ++outSummary.deletedLocal;
                }
                break;
            case SyncActionKind::DeleteRemote:
                stepErr = channel_.deleteRemote(action.remoteEntry->path);
                if (stepErr == SyncError::Ok) {
                    ++outSummary.deletedRemote;
                }
                break;
            case SyncActionKind::Conflict:
                stepErr = execConflict(action, outSummary);
                break;
        }
        if (stepErr != SyncError::Ok) {
            return stepErr;
        }
    }

    // Refresh local snapshot and persist updated 3-way baseline + publish manifest.
    std::vector<SyncEntry> updatedLocal{};
    const SyncError rescanErr{scanLocal(updatedLocal)};
    if (rescanErr != SyncError::Ok) {
        return rescanErr;
    }

    const std::string baselinePath{joinLocal(".tfm-sync/sync.tfm_db")};
    static_cast<void>(localFs_.createDirs(joinLocal(".tfm-sync")));
    const SyncError saveErr{SyncStateDb::save(localFs_, baselinePath, updatedLocal)};
    if (saveErr != SyncError::Ok) {
        return saveErr;
    }

    const SyncError pubErr{channel_.publishManifest(updatedLocal)};
    if (pubErr != SyncError::Ok) {
        return pubErr;
    }

    return outSummary.unresolvedConflicts.empty()
        ? SyncError::Ok
        : SyncError::ConflictPending;
}

SyncError SyncEngine::planOnce(SyncPlan& outPlan, std::size_t& outFilteredOut) {
    outPlan = SyncPlan{};
    outFilteredOut = 0U;

    if (!channel_.isConnected()) {
        const SyncError connErr{channel_.connect()};
        if (connErr != SyncError::Ok) {
            return connErr;
        }
    }

    if (!localFs_.exists(localRoot_)) {
        return SyncError::IoError;
    }

    const std::string baselinePath{joinLocal(".tfm-sync/sync.tfm_db")};
    std::vector<SyncEntry> baseline{};
    const SyncError loadErr{SyncStateDb::load(localFs_, baselinePath, baseline)};
    if (loadErr != SyncError::Ok) {
        return loadErr;
    }

    std::vector<SyncEntry> localEntries{};
    const SyncError scanErr{scanLocal(localEntries)};
    if (scanErr != SyncError::Ok) {
        return scanErr;
    }

    std::vector<SyncEntry> remoteEntries{};
    const SyncError fetchErr{channel_.fetchManifest(remoteEntries)};
    if (fetchErr != SyncError::Ok) {
        return fetchErr;
    }

    outPlan = SyncPlanner::planFiltered(
        baseline, localEntries, remoteEntries, config_.variant, config_.mtimeToleranceMs,
        config_.globalFilter, config_.pairFilter, config_.nowEpochMs, &outFilteredOut);
    return SyncError::Ok;
}

SyncError SyncEngine::executePlan(const SyncPlan& plan, SyncSummary& outSummary) {
    outSummary = SyncSummary{};

    if (!channel_.isConnected()) {
        const SyncError connErr{channel_.connect()};
        if (connErr != SyncError::Ok) {
            return connErr;
        }
    }

    if (!localFs_.exists(localRoot_)) {
        return SyncError::IoError;
    }

    DirectoryLock localLock{};
    RemoteLockGuard remoteLock{channel_};
    if (config_.enableLockfiles) {
        const SyncError locLockErr{DirectoryLock::acquire(
            localFs_, localRoot_, localNodeId_.view(), config_.nowEpochMs,
            config_.lockStaleAfterMs, localLock)};
        if (locLockErr != SyncError::Ok) {
            return locLockErr;
        }
        outSummary.lockReclaimed = localLock.wasReclaimed();

        const SyncError remLockErr{channel_.acquireRemoteLock(
            localNodeId_.view(), config_.nowEpochMs, config_.lockStaleAfterMs)};
        if (remLockErr != SyncError::Ok) {
            return remLockErr;
        }
        remoteLock.arm();
    }

    return execActions(plan, outSummary);
}

SyncError SyncEngine::syncOnce(SyncSummary& outSummary) {
    outSummary = SyncSummary{};

    if (!channel_.isConnected()) {
        const SyncError connErr{channel_.connect()};
        if (connErr != SyncError::Ok) {
            return connErr;
        }
    }

    if (!localFs_.exists(localRoot_)) {
        return SyncError::IoError;
    }

    DirectoryLock localLock{};
    RemoteLockGuard remoteLock{channel_};
    if (config_.enableLockfiles) {
        const SyncError locLockErr{DirectoryLock::acquire(
            localFs_, localRoot_, localNodeId_.view(), config_.nowEpochMs,
            config_.lockStaleAfterMs, localLock)};
        if (locLockErr != SyncError::Ok) {
            return locLockErr;
        }
        outSummary.lockReclaimed = localLock.wasReclaimed();

        const SyncError remLockErr{channel_.acquireRemoteLock(
            localNodeId_.view(), config_.nowEpochMs, config_.lockStaleAfterMs)};
        if (remLockErr != SyncError::Ok) {
            return remLockErr;
        }
        remoteLock.arm();
    }

    const std::string baselinePath{joinLocal(".tfm-sync/sync.tfm_db")};
    std::vector<SyncEntry> baseline{};
    const SyncError loadErr{SyncStateDb::load(localFs_, baselinePath, baseline)};
    if (loadErr != SyncError::Ok) {
        return loadErr;
    }

    std::vector<SyncEntry> localEntries{};
    const SyncError scanErr{scanLocal(localEntries)};
    if (scanErr != SyncError::Ok) {
        return scanErr;
    }

    std::vector<SyncEntry> remoteEntries{};
    const SyncError fetchErr{channel_.fetchManifest(remoteEntries)};
    if (fetchErr != SyncError::Ok) {
        return fetchErr;
    }

    std::size_t filteredCount{0U};
    const SyncPlan plan{SyncPlanner::planFiltered(
        baseline, localEntries, remoteEntries, config_.variant, config_.mtimeToleranceMs,
        config_.globalFilter, config_.pairFilter, config_.nowEpochMs, &filteredCount)};
    outSummary.filteredOut = filteredCount;

    return execActions(plan, outSummary);
}

} // namespace tfm::sync
