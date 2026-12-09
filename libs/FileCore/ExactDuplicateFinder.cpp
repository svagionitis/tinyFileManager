/// @file ExactDuplicateFinder.cpp
/// @brief Implementation of ExactDuplicateFinder (FreeFileSync-style direct byte compare and
///        4-stage hash-accelerated exact deduplication).
#include "ExactDuplicateFinder.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

#include <algorithm>
#include <atomic>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "CancelToken.h"
#include "ContentHasher.h"
#include "FileScanner.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "IFileSystem.h"
#include "ScanSettings.h"
#include "TaskScheduler.h"

namespace tfm::file {

namespace {

std::string joinRootAndRel(std::string_view rootDir, std::string_view relPath) {
    if (rootDir.empty()) {
        return std::string{relPath};
    }
    if (relPath.empty()) {
        return std::string{rootDir};
    }
    const char last{rootDir.back()};
    if (last == '/' || last == '\\') {
        return std::string{rootDir} + std::string{relPath};
    }
    return std::string{rootDir} + "/" + std::string{relPath};
}

void emitProgress(const ExactDupProgressFn& fn,
                  DupStage stage,
                  std::uint64_t completed,
                  std::uint64_t total,
                  std::uint64_t bytesRead) {
    if (fn) {
        fn(ExactDupProgress{stage, completed, total, bytesRead});
    }
}

struct HashKey final {
    std::uint64_t sizeBytes{0U};
    ContentHash::DigestArray digest{};

    [[nodiscard]] bool operator<(const HashKey& other) const noexcept {
        if (sizeBytes != other.sizeBytes) {
            return sizeBytes < other.sizeBytes;
        }
        return digest < other.digest;
    }
};

struct InodeKey final {
    std::uint64_t deviceId{0U};
    std::uint64_t fileId{0U};

    [[nodiscard]] bool operator<(const InodeKey& other) const noexcept {
        if (deviceId != other.deviceId) {
            return deviceId < other.deviceId;
        }
        return fileId < other.fileId;
    }
};

struct HashSlotResult final {
    FileError err{FileError::Ok};
    ContentHash hash{};
    std::uint64_t bytesRead{0U};
};

[[nodiscard]] FileError hashPartialSlice(const IFileSystem& fs,
                                         const ExactDupItem& item,
                                         std::size_t sliceBytes,
                                         const CancelToken& cancel,
                                         ContentHash& outHash,
                                         std::uint64_t& outBytesRead) {
    outBytesRead = 0U;
    if (cancel.isCanceled()) {
        return FileError::IoError;
    }

    std::vector<std::uint8_t> head{};
    const FileError headErr{fs.readRange(item.fullPath, 0U, sliceBytes, head)};
    if (headErr != FileError::Ok) {
        return headErr;
    }
    outBytesRead += static_cast<std::uint64_t>(head.size());

    if (cancel.isCanceled()) {
        return FileError::IoError;
    }

    const std::uint64_t fileSize{item.stat.sizeBytes};
    const std::uint64_t tailOffset{(fileSize > static_cast<std::uint64_t>(sliceBytes))
                                       ? (fileSize - static_cast<std::uint64_t>(sliceBytes))
                                       : 0U};
    std::vector<std::uint8_t> tail{};
    const FileError tailErr{fs.readRange(item.fullPath, tailOffset, sliceBytes, tail)};
    if (tailErr != FileError::Ok) {
        return tailErr;
    }
    outBytesRead += static_cast<std::uint64_t>(tail.size());

    ContentHasher hasher{};
    hasher.update(head.data(), head.size());
    hasher.update(tail.data(), tail.size());
    outHash = hasher.finalize();
    return FileError::Ok;
}

template <typename WorkFn>
void runParallelSlots(std::size_t count,
                      std::uint32_t parallelOps,
                      const CancelToken& cancel,
                      WorkFn&& workFn) {
    if (count == 0U) {
        return;
    }
    if ((parallelOps <= 1U) || (count == 1U)) {
        for (std::size_t idx{0U}; idx < count; ++idx) {
            if (cancel.isCanceled()) {
                break;
            }
            workFn(idx);
        }
        return;
    }

    const std::size_t workers{std::min<std::size_t>(static_cast<std::size_t>(parallelOps), count)};
    const std::size_t queueCap{std::max<std::size_t>(count, 16U)};
    TaskScheduler scheduler{workers, queueCap};
    for (std::size_t idx{0U}; idx < count; ++idx) {
        if (cancel.isCanceled()) {
            break;
        }
        const SubmitStatus st{scheduler.submit(
            [idx, &workFn](const CancelToken& tok) {
                if (!tok.isCanceled()) {
                    workFn(idx);
                }
            },
            cancel)};
        if (st != SubmitStatus::Accepted) {
            workFn(idx);
        }
    }
    scheduler.waitIdle();
}

void sortGroupItems(ExactDupGroup& group) {
    std::sort(group.items.begin(), group.items.end(),
              [](const ExactDupItem& a, const ExactDupItem& b) {
                  return a.fullPath < b.fullPath;
              });
}

void finalizeReport(ExactDupReport& report) {
    std::uint64_t totalWasted{0U};
    for (ExactDupGroup& group : report.groups) {
        sortGroupItems(group);
        totalWasted += group.wastedBytes();
    }
    report.totalWastedBytes = totalWasted;

    std::sort(report.groups.begin(), report.groups.end(),
              [](const ExactDupGroup& a, const ExactDupGroup& b) {
                  const std::uint64_t wa{a.wastedBytes()};
                  const std::uint64_t wb{b.wastedBytes()};
                  if (wa != wb) {
                      return wa > wb;
                  }
                  if (a.fileSize.value() != b.fileSize.value()) {
                      return a.fileSize.value() > b.fileSize.value();
                  }
                  const std::string_view pa{a.items.empty() ? std::string_view{} : a.items[0U].fullPath};
                  const std::string_view pb{b.items.empty() ? std::string_view{} : b.items[0U].fullPath};
                  return pa < pb;
              });

    std::sort(report.skipped.begin(), report.skipped.end(),
              [](const ExactDupSkip& a, const ExactDupSkip& b) {
                  return a.fullPath < b.fullPath;
              });
}

enum class FailSide : std::uint8_t {
    None = 0U,
    Left,
    Right
};

[[nodiscard]] FileError compareBytesDetail(const IFileSystem& fs,
                                           std::string_view pathA,
                                           std::string_view pathB,
                                           std::size_t chunkBytes,
                                           const CancelToken& cancel,
                                           bool& outEqual,
                                           FailSide& outFailSide) {
    outEqual = false;
    outFailSide = FailSide::None;
    if (cancel.isCanceled()) {
        return FileError::IoError;
    }

    FileStat statA{};
    const FileError errA{fs.stat(pathA, statA)};
    if (errA != FileError::Ok) {
        outFailSide = FailSide::Left;
        return errA;
    }
    if (statA.isDirectory) {
        outFailSide = FailSide::Left;
        return FileError::InvalidPath;
    }

    FileStat statB{};
    const FileError errB{fs.stat(pathB, statB)};
    if (errB != FileError::Ok) {
        outFailSide = FailSide::Right;
        return errB;
    }
    if (statB.isDirectory) {
        outFailSide = FailSide::Right;
        return FileError::InvalidPath;
    }

    if (statA.sizeBytes != statB.sizeBytes) {
        outEqual = false;
        return FileError::Ok;
    }
    if (statA.sizeBytes == 0U) {
        outEqual = true;
        return FileError::Ok;
    }

    const std::size_t step{ExactDupOptions::clampStreamChunk(chunkBytes)};
    std::vector<std::uint8_t> bufA{};
    std::vector<std::uint8_t> bufB{};
    std::uint64_t offset{0U};

    while (offset < statA.sizeBytes) {
        if (cancel.isCanceled()) {
            return FileError::IoError;
        }

        const FileError readErrA{fs.readRange(pathA, offset, step, bufA)};
        if (readErrA != FileError::Ok) {
            outFailSide = FailSide::Left;
            return readErrA;
        }
        if (cancel.isCanceled()) {
            return FileError::IoError;
        }

        const FileError readErrB{fs.readRange(pathB, offset, step, bufB)};
        if (readErrB != FileError::Ok) {
            outFailSide = FailSide::Right;
            return readErrB;
        }

        if (bufA.size() != bufB.size()) {
            outEqual = false;
            return FileError::Ok;
        }
        if (bufA.empty()) {
            break;
        }
        // FreeFileSync-style early exit on the first differing byte.
        if (std::memcmp(bufA.data(), bufB.data(), bufA.size()) != 0) {
            outEqual = false;
            return FileError::Ok;
        }

        offset += static_cast<std::uint64_t>(bufA.size());
        if (bufA.size() < step) {
            break;
        }
    }

    outEqual = (offset == statA.sizeBytes);
    return FileError::Ok;
}

} // namespace

std::size_t ExactDupOptions::clampPartialSlice(std::size_t value) noexcept {
    if (value < kMinPartialSlice) {
        return kMinPartialSlice;
    }
    if (value > kMaxPartialSlice) {
        return kMaxPartialSlice;
    }
    return value;
}

std::size_t ExactDupOptions::clampStreamChunk(std::size_t value) noexcept {
    if (value < kMinStreamChunk) {
        return kMinStreamChunk;
    }
    if (value > kMaxStreamChunk) {
        return kMaxStreamChunk;
    }
    return value;
}

std::uint64_t ExactDupGroup::wastedBytes() const noexcept {
    if (items.size() <= 1U) {
        return 0U;
    }
    return fileSize.value() * static_cast<std::uint64_t>(items.size() - 1U);
}

std::vector<ExactDupInput> ExactDuplicateFinder::fromScanResults(
    const std::vector<ScanRootResult>& results) {
    std::vector<ExactDupInput> out{};
    for (const ScanRootResult& root : results) {
        for (const ScannedEntry& entry : root.entries) {
            if (entry.stat.isDirectory) {
                continue;
            }
            out.push_back(ExactDupInput{root.rootDir, entry.path, entry.stat});
        }
    }
    return out;
}

FileError ExactDuplicateFinder::compareBytes(const IFileSystem& fs,
                                             std::string_view pathA,
                                             std::string_view pathB,
                                             std::size_t chunkBytes,
                                             const CancelToken& cancel,
                                             bool& outEqual) {
    FailSide failSide{FailSide::None};
    return compareBytesDetail(fs, pathA, pathB, chunkBytes, cancel, outEqual, failSide);
}

FileError ExactDuplicateFinder::partitionByBytes(const IFileSystem& fs,
                                                 const std::vector<ExactDupItem>& candidates,
                                                 std::size_t chunkBytes,
                                                 const CancelToken& cancel,
                                                 std::vector<std::vector<ExactDupItem>>& outClasses,
                                                 std::vector<ExactDupSkip>& outSkipped) {
    outClasses.clear();
    if (candidates.empty()) {
        return FileError::Ok;
    }

    std::vector<ExactDupItem> ordered{candidates};
    std::sort(ordered.begin(), ordered.end(),
              [](const ExactDupItem& a, const ExactDupItem& b) {
                  return a.fullPath < b.fullPath;
              });

    const std::size_t step{ExactDupOptions::clampStreamChunk(chunkBytes)};
    for (const ExactDupItem& item : ordered) {
        if (cancel.isCanceled()) {
            return FileError::IoError;
        }

        bool placed{false};
        bool itemFailed{false};
        FileError itemErr{FileError::Ok};

        std::size_t clsIdx{0U};
        while (clsIdx < outClasses.size()) {
            std::vector<ExactDupItem>& cls{outClasses[clsIdx]};
            bool isEqual{false};
            FailSide failSide{FailSide::None};
            const FileError cmpErr{compareBytesDetail(
                fs, cls[0U].fullPath, item.fullPath, step, cancel, isEqual, failSide)};
            if (cancel.isCanceled()) {
                return FileError::IoError;
            }
            if (cmpErr != FileError::Ok) {
                if (failSide == FailSide::Left) {
                    // Representative failed to read: isolate it and retry against remaining members.
                    outSkipped.push_back(ExactDupSkip{cls[0U].fullPath, cmpErr});
                    cls.erase(cls.begin());
                    if (cls.empty()) {
                        outClasses.erase(outClasses.begin() + static_cast<std::ptrdiff_t>(clsIdx));
                    }
                    continue;
                }
                itemFailed = true;
                itemErr = cmpErr;
                break;
            }
            if (isEqual) {
                cls.push_back(item);
                placed = true;
                break;
            }
            ++clsIdx;
        }

        if (itemFailed) {
            outSkipped.push_back(ExactDupSkip{item.fullPath, itemErr});
            continue;
        }
        if (!placed) {
            outClasses.push_back(std::vector<ExactDupItem>{item});
        }
    }

    return FileError::Ok;
}

FileError ExactDuplicateFinder::find(const IFileSystem& fs,
                                     const std::vector<ExactDupInput>& inputs,
                                     const ExactDupOptions& options,
                                     const CancelToken& cancel,
                                     ExactDupReport& outReport,
                                     ExactDupProgressFn progressFn) {
    outReport = ExactDupReport{};
    if (cancel.isCanceled()) {
        return FileError::IoError;
    }

    const std::size_t partialSlice{ExactDupOptions::clampPartialSlice(options.partialSliceBytes)};
    const std::size_t streamChunk{ExactDupOptions::clampStreamChunk(options.streamChunkBytes)};
    const std::uint32_t parallelOps{ScanSettings::clampParallelOps(options.parallelOps)};
    std::atomic<std::uint64_t> bytesReadTotal{0U};

    // Stage 1: Size bucketing, duplicate-path dedup, empty-file & hardlink policies.
    emitProgress(progressFn, DupStage::SizeBucketing, 0U,
                 static_cast<std::uint64_t>(inputs.size()), 0U);

    std::set<std::string, std::less<>> seenPaths{};
    std::vector<ExactDupItem> emptyItems{};
    std::map<std::uint64_t, std::vector<ExactDupItem>> sizeBuckets{};

    for (const ExactDupInput& input : inputs) {
        if (cancel.isCanceled()) {
            return FileError::IoError;
        }
        if (input.stat.isDirectory) {
            continue;
        }

        const std::string fullPath{joinRootAndRel(input.rootDir, input.relativePath.view())};
        if (!seenPaths.insert(fullPath).second) {
            continue;
        }

        ++outReport.filesScanned;
        ExactDupItem item{input.rootDir, input.relativePath, fullPath, input.stat};

        if (item.stat.sizeBytes == 0U) {
            if (options.emptyPolicy == EmptyFilePolicy::GroupEmpty) {
                emptyItems.push_back(std::move(item));
            }
            continue;
        }

        if (item.stat.sizeBytes < options.minFileBytes) {
            continue;
        }

        sizeBuckets[item.stat.sizeBytes].push_back(std::move(item));
    }

    if (emptyItems.size() >= 2U) {
        ExactDupGroup emptyGroup{};
        emptyGroup.fileSize = FileSize{0U};
        ContentHasher emptyHasher{};
        emptyGroup.sha256 = emptyHasher.finalize();
        emptyGroup.byteVerified = true;
        emptyGroup.items = std::move(emptyItems);
        outReport.groups.push_back(std::move(emptyGroup));
    }

    // Apply hardlink deduplication within each size bucket and drop singletons.
    std::vector<std::vector<ExactDupItem>> activeBuckets{};
    for (auto& kv : sizeBuckets) {
        std::vector<ExactDupItem>& bucket{kv.second};
        std::sort(bucket.begin(), bucket.end(),
                  [](const ExactDupItem& a, const ExactDupItem& b) {
                      return a.fullPath < b.fullPath;
                  });

        if (options.hardlinkPolicy == HardlinkPolicy::SkipSameInode) {
            std::set<InodeKey> seenInodes{};
            std::vector<ExactDupItem> filtered{};
            filtered.reserve(bucket.size());
            for (ExactDupItem& item : bucket) {
                if (item.stat.hasFileIdentity()) {
                    const InodeKey key{item.stat.deviceId, item.stat.fileId};
                    if (!seenInodes.insert(key).second) {
                        ++outReport.hardlinksSkipped;
                        continue;
                    }
                }
                filtered.push_back(std::move(item));
            }
            bucket = std::move(filtered);
        }

        if (bucket.size() >= 2U) {
            activeBuckets.push_back(std::move(bucket));
        }
    }

    emitProgress(progressFn, DupStage::SizeBucketing, outReport.filesScanned,
                 outReport.filesScanned, 0U);

    // Strategy A (Default): FreeFileSync-style direct streaming byte-by-byte compare.
    if (options.strategy == ExactCompareStrategy::DirectByteByByte) {
        const std::size_t bucketCount{activeBuckets.size()};
        std::vector<std::vector<std::vector<ExactDupItem>>> perBucketClasses(bucketCount);
        std::vector<std::vector<ExactDupSkip>> perBucketSkipped(bucketCount);
        std::atomic<bool> canceled{false};

        emitProgress(progressFn, DupStage::ByteVerify, 0U,
                     static_cast<std::uint64_t>(bucketCount), 0U);

        runParallelSlots(bucketCount, parallelOps, cancel, [&](std::size_t bIdx) {
            const FileError partErr{partitionByBytes(
                fs, activeBuckets[bIdx], streamChunk, cancel,
                perBucketClasses[bIdx], perBucketSkipped[bIdx])};
            if (partErr != FileError::Ok) {
                canceled.store(true, std::memory_order_relaxed);
            }
        });

        if (canceled.load(std::memory_order_relaxed) || cancel.isCanceled()) {
            return FileError::IoError;
        }

        for (std::size_t bIdx{0U}; bIdx < bucketCount; ++bIdx) {
            outReport.filesByteVerified += static_cast<std::uint64_t>(activeBuckets[bIdx].size());
            for (ExactDupSkip& sk : perBucketSkipped[bIdx]) {
                outReport.skipped.push_back(std::move(sk));
            }
            for (std::vector<ExactDupItem>& cls : perBucketClasses[bIdx]) {
                if (cls.size() < 2U) {
                    continue;
                }
                ExactDupGroup group{};
                group.fileSize = FileSize{cls[0U].stat.sizeBytes};
                group.byteVerified = true;
                if (options.groupHash == GroupHashPolicy::Compute) {
                    ContentHash digest{};
                    const FileError hErr{
                        ContentHasher::hashFile(fs, cls[0U].fullPath, cancel, digest)};
                    if (cancel.isCanceled()) {
                        return FileError::IoError;
                    }
                    if (hErr == FileError::Ok) {
                        group.sha256 = digest;
                        ++outReport.filesHashedFull;
                        bytesReadTotal.fetch_add(cls[0U].stat.sizeBytes, std::memory_order_relaxed);
                    }
                }
                group.items = std::move(cls);
                outReport.groups.push_back(std::move(group));
            }
        }

        finalizeReport(outReport);
        emitProgress(progressFn, DupStage::Done,
                     static_cast<std::uint64_t>(outReport.groups.size()),
                     static_cast<std::uint64_t>(outReport.groups.size()),
                     bytesReadTotal.load(std::memory_order_relaxed));
        return FileError::Ok;
    }

    // Strategy B/C: Hash-accelerated funnel (Stage 2 Partial -> Stage 3 Full -> optional Stage 4).
    std::vector<ExactDupItem> partialCandidates{};
    std::vector<ExactDupItem> fullCandidates{};
    const std::uint64_t bypassLimit{static_cast<std::uint64_t>(partialSlice) * 2U};

    for (std::vector<ExactDupItem>& bucket : activeBuckets) {
        if (bucket[0U].stat.sizeBytes <= bypassLimit) {
            for (ExactDupItem& item : bucket) {
                fullCandidates.push_back(std::move(item));
            }
        } else {
            for (ExactDupItem& item : bucket) {
                partialCandidates.push_back(std::move(item));
            }
        }
    }

    // Stage 2: Partial head + tail SHA-256.
    if (!partialCandidates.empty()) {
        emitProgress(progressFn, DupStage::PartialHash, 0U,
                     static_cast<std::uint64_t>(partialCandidates.size()),
                     bytesReadTotal.load(std::memory_order_relaxed));

        std::vector<HashSlotResult> partialRes(partialCandidates.size());
        runParallelSlots(partialCandidates.size(), parallelOps, cancel, [&](std::size_t idx) {
            HashSlotResult slot{};
            slot.err = hashPartialSlice(fs, partialCandidates[idx], partialSlice, cancel,
                                        slot.hash, slot.bytesRead);
            bytesReadTotal.fetch_add(slot.bytesRead, std::memory_order_relaxed);
            partialRes[idx] = slot;
        });

        if (cancel.isCanceled()) {
            return FileError::IoError;
        }

        std::map<HashKey, std::vector<ExactDupItem>> partialBuckets{};
        for (std::size_t idx{0U}; idx < partialCandidates.size(); ++idx) {
            if (partialRes[idx].err != FileError::Ok) {
                outReport.skipped.push_back(
                    ExactDupSkip{partialCandidates[idx].fullPath, partialRes[idx].err});
                continue;
            }
            ++outReport.filesHashedPartial;
            const HashKey key{partialCandidates[idx].stat.sizeBytes, partialRes[idx].hash.bytes()};
            partialBuckets[key].push_back(std::move(partialCandidates[idx]));
        }

        for (auto& kv : partialBuckets) {
            if (kv.second.size() >= 2U) {
                for (ExactDupItem& item : kv.second) {
                    fullCandidates.push_back(std::move(item));
                }
            }
        }
    }

    // Stage 3: Full streaming SHA-256.
    std::map<HashKey, std::vector<ExactDupItem>> fullBuckets{};
    if (!fullCandidates.empty()) {
        emitProgress(progressFn, DupStage::FullHash, 0U,
                     static_cast<std::uint64_t>(fullCandidates.size()),
                     bytesReadTotal.load(std::memory_order_relaxed));

        std::vector<HashSlotResult> fullRes(fullCandidates.size());
        runParallelSlots(fullCandidates.size(), parallelOps, cancel, [&](std::size_t idx) {
            HashSlotResult slot{};
            slot.err = ContentHasher::hashFile(fs, fullCandidates[idx].fullPath, cancel, slot.hash);
            if (slot.err == FileError::Ok) {
                slot.bytesRead = fullCandidates[idx].stat.sizeBytes;
                bytesReadTotal.fetch_add(slot.bytesRead, std::memory_order_relaxed);
            }
            fullRes[idx] = slot;
        });

        if (cancel.isCanceled()) {
            return FileError::IoError;
        }

        for (std::size_t idx{0U}; idx < fullCandidates.size(); ++idx) {
            if (fullRes[idx].err != FileError::Ok) {
                outReport.skipped.push_back(
                    ExactDupSkip{fullCandidates[idx].fullPath, fullRes[idx].err});
                continue;
            }
            ++outReport.filesHashedFull;
            const HashKey key{fullCandidates[idx].stat.sizeBytes, fullRes[idx].hash.bytes()};
            fullBuckets[key].push_back(std::move(fullCandidates[idx]));
        }
    }

    // Stage 4: Optional streaming byte-by-byte verification.
    for (auto& kv : fullBuckets) {
        if (kv.second.size() < 2U) {
            continue;
        }
        if (cancel.isCanceled()) {
            return FileError::IoError;
        }

        if (options.strategy == ExactCompareStrategy::HashOnly) {
            ExactDupGroup group{};
            group.fileSize = FileSize{kv.first.sizeBytes};
            group.sha256 = ContentHash{kv.first.digest};
            group.byteVerified = false;
            group.items = std::move(kv.second);
            outReport.groups.push_back(std::move(group));
            continue;
        }

        emitProgress(progressFn, DupStage::ByteVerify,
                     outReport.filesByteVerified,
                     outReport.filesByteVerified + static_cast<std::uint64_t>(kv.second.size()),
                     bytesReadTotal.load(std::memory_order_relaxed));

        std::vector<std::vector<ExactDupItem>> classes{};
        const FileError partErr{partitionByBytes(
            fs, kv.second, streamChunk, cancel, classes, outReport.skipped)};
        if (partErr != FileError::Ok) {
            return partErr;
        }
        outReport.filesByteVerified += static_cast<std::uint64_t>(kv.second.size());

        for (std::vector<ExactDupItem>& cls : classes) {
            if (cls.size() < 2U) {
                continue;
            }
            ExactDupGroup group{};
            group.fileSize = FileSize{kv.first.sizeBytes};
            group.sha256 = ContentHash{kv.first.digest};
            group.byteVerified = true;
            group.items = std::move(cls);
            outReport.groups.push_back(std::move(group));
        }
    }

    finalizeReport(outReport);
    emitProgress(progressFn, DupStage::Done,
                 static_cast<std::uint64_t>(outReport.groups.size()),
                 static_cast<std::uint64_t>(outReport.groups.size()),
                 bytesReadTotal.load(std::memory_order_relaxed));
    return FileError::Ok;
}

} // namespace tfm::file
