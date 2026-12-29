/// @file MockFileSystem.cpp
/// @brief Implementation of thread-safe in-memory MockFileSystem for offline unit tests.
#include "MockFileSystem.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <chrono>
#include <limits>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "FileTypes.h"

namespace tfm::test {

void MockFileSystem::setClockMs(std::int64_t epochMs) noexcept {
    try {
        const std::lock_guard<std::mutex> lock{mutex_};
        clockMs_ = epochMs;
    } catch (...) {
    }
}

void MockFileSystem::setNextError(tfm::file::FileError err) noexcept {
    try {
        const std::lock_guard<std::mutex> lock{mutex_};
        injectedError_ = err;
    } catch (...) {
    }
}

void MockFileSystem::setNextSyncFileError(tfm::file::FileError err) noexcept {
    try {
        const std::lock_guard<std::mutex> lock{mutex_};
        nextSyncFileErr_ = err;
    } catch (...) {
    }
}

void MockFileSystem::setNextSyncDirError(tfm::file::FileError err) noexcept {
    try {
        const std::lock_guard<std::mutex> lock{mutex_};
        nextSyncDirErr_ = err;
    } catch (...) {
    }
}

void MockFileSystem::setRenameFailAfter(std::size_t okCount, tfm::file::FileError err) noexcept {
    try {
        const std::lock_guard<std::mutex> lock{mutex_};
        hasRenameLimit_ = true;
        renameOkRemaining_ = okCount;
        renameLimitErr_ = err;
    } catch (...) {
    }
}

void MockFileSystem::clearRenameFail() noexcept {
    try {
        const std::lock_guard<std::mutex> lock{mutex_};
        hasRenameLimit_ = false;
        renameOkRemaining_ = 0U;
    } catch (...) {
    }
}

std::size_t MockFileSystem::syncFileCount() const noexcept {
    try {
        const std::lock_guard<std::mutex> lock{mutex_};
        return syncFileCount_;
    } catch (...) {
        return 0U;
    }
}

std::size_t MockFileSystem::syncDirCount() const noexcept {
    try {
        const std::lock_guard<std::mutex> lock{mutex_};
        return syncDirCount_;
    } catch (...) {
        return 0U;
    }
}

std::vector<std::string> MockFileSystem::barrierLog() const {
    const std::lock_guard<std::mutex> lock{mutex_};
    return barrierLog_;
}

void MockFileSystem::clearBarrierLog() {
    const std::lock_guard<std::mutex> lock{mutex_};
    syncFileCount_ = 0U;
    syncDirCount_ = 0U;
    barrierLog_.clear();
}

void MockFileSystem::setDeviceRoot(std::string_view prefix, tfm::file::DeviceRootInfo info) {
    std::string norm{};
    if (!normalizePath(prefix, norm)) {
        return;
    }
    const std::lock_guard<std::mutex> lock{mutex_};
    deviceRoots_[norm] = std::move(info);
}

void MockFileSystem::setFreeSpaceBytes(std::string_view prefix, std::uint64_t freeBytes) {
    std::string norm{};
    if (!normalizePath(prefix, norm)) {
        return;
    }
    const std::lock_guard<std::mutex> lock{mutex_};
    freeSpaceBytes_[norm] = freeBytes;
}

void MockFileSystem::setDirError(std::string_view dirPath, tfm::file::FileError err) {
    std::string norm{};
    if (!normalizePath(dirPath, norm)) {
        return;
    }
    const std::lock_guard<std::mutex> lock{mutex_};
    if (err == tfm::file::FileError::Ok) {
        dirErrors_.erase(norm);
    } else {
        dirErrors_[norm] = err;
    }
}

void MockFileSystem::setReadRangeFault(std::string_view path,
                                       std::uint64_t minOffset,
                                       tfm::file::FileError err) {
    std::string norm{};
    if (!normalizePath(path, norm)) {
        return;
    }
    const std::lock_guard<std::mutex> lock{mutex_};
    if (err == tfm::file::FileError::Ok) {
        readRangeFaults_.erase(norm);
    } else {
        readRangeFaults_[norm] = ReadRangeFault{minOffset, err};
    }
}

tfm::file::FileError MockFileSystem::createHardlink(std::string_view existingPath,
                                                    std::string_view linkPath) {
    std::string normSrc{};
    std::string normDst{};
    if (!normalizePath(existingPath, normSrc) || !normalizePath(linkPath, normDst) ||
        normDst == "/") {
        return tfm::file::FileError::InvalidPath;
    }

    const std::lock_guard<std::mutex> lock{mutex_};
    const auto srcIt{files_.find(normSrc)};
    if (srcIt == files_.end()) {
        return tfm::file::FileError::NotFound;
    }
    if (dirs_.find(normDst) != dirs_.end() || files_.find(normDst) != files_.end()) {
        return tfm::file::FileError::AlreadyExists;
    }
    const std::string parent{parentDir(normDst)};
    if (dirs_.find(parent) == dirs_.end()) {
        return tfm::file::FileError::NotFound;
    }

    files_[normDst] = srcIt->second;
    return tfm::file::FileError::Ok;
}

void MockFileSystem::setListDirDelayMs(std::uint32_t delayMs) noexcept {
    try {
        const std::lock_guard<std::mutex> lock{mutex_};
        listDirDelayMs_ = delayMs;
    } catch (...) {
    }
}

std::uint32_t MockFileSystem::peakListOps(std::string_view deviceId) const {
    const std::lock_guard<std::mutex> lock{mutex_};
    const auto it{peakListOps_.find(deviceId)};
    if (it == peakListOps_.end()) {
        return 0U;
    }
    return it->second;
}

void MockFileSystem::resetPeakStats() {
    const std::lock_guard<std::mutex> lock{mutex_};
    activeListOps_.clear();
    peakListOps_.clear();
}

bool MockFileSystem::normalizePath(std::string_view raw, std::string& outNorm) {
    outNorm.clear();
    if (raw.empty()) {
        return false;
    }

    // Reject NUL bytes to guard against path truncation attacks.
    if (raw.find('\0') != std::string_view::npos) {
        return false;
    }

    std::string temp{};
    temp.reserve(raw.size() + 1U);
    for (char ch : raw) {
        temp.push_back((ch == '\\') ? '/' : ch);
    }

    std::vector<std::string_view> parts{};
    std::size_t pos{0U};
    while (pos < temp.size()) {
        const std::size_t slash{temp.find('/', pos)};
        const std::size_t end{(slash == std::string::npos) ? temp.size() : slash};
        const std::string_view seg{temp.data() + pos, end - pos};

        if (seg == "..") {
            return false;
        }
        if (!seg.empty() && seg != ".") {
            parts.push_back(seg);
        }

        if (slash == std::string::npos) {
            break;
        }
        pos = slash + 1U;
    }

    if (parts.empty()) {
        outNorm = "/";
        return true;
    }

    for (std::string_view seg : parts) {
        outNorm.push_back('/');
        outNorm.append(seg);
    }
    return true;
}

std::string MockFileSystem::parentDir(std::string_view normPath) {
    const std::size_t lastSlash{normPath.rfind('/')};
    if (lastSlash == std::string_view::npos || lastSlash == 0U) {
        return "/";
    }
    return std::string{normPath.substr(0U, lastSlash)};
}

tfm::file::FileError MockFileSystem::consumeInjectedError() noexcept {
    const tfm::file::FileError err{injectedError_};
    injectedError_ = tfm::file::FileError::Ok;
    return err;
}

tfm::file::DeviceRootInfo MockFileSystem::lookupDeviceLocked(std::string_view normPath) const {
    tfm::file::DeviceRootInfo best{"default", tfm::file::StorageKind::Unknown};
    std::size_t bestLen{0U};

    for (const auto& kv : deviceRoots_) {
        const std::string& pfx{kv.first};
        const bool exactMatch{normPath == pfx};
        const bool childMatch{pfx == "/" ||
                              (normPath.size() > pfx.size() &&
                               normPath.substr(0U, pfx.size()) == pfx &&
                               normPath[pfx.size()] == '/')};
        if ((exactMatch || childMatch) && pfx.size() >= bestLen) {
            best = kv.second;
            bestLen = pfx.size();
        }
    }
    return best;
}

bool MockFileSystem::exists(std::string_view path) const noexcept {
    tfm::file::FileStat st{};
    return stat(path, st) == tfm::file::FileError::Ok;
}

tfm::file::FileError MockFileSystem::stat(std::string_view path,
                                          tfm::file::FileStat& outStat) const noexcept {
    try {
        std::string norm{};
        if (!normalizePath(path, norm)) {
            return tfm::file::FileError::InvalidPath;
        }

        const std::lock_guard<std::mutex> lock{mutex_};
        const auto fileIt{files_.find(norm)};
        if (fileIt != files_.end()) {
            outStat.sizeBytes = static_cast<std::uint64_t>(fileIt->second.data.size());
            outStat.mtimeMs = fileIt->second.mtimeMs;
            outStat.isDirectory = false;
            outStat.deviceId = fileIt->second.deviceId;
            outStat.fileId = fileIt->second.fileId;
            return tfm::file::FileError::Ok;
        }

        if (dirs_.find(norm) != dirs_.end()) {
            outStat.sizeBytes = 0U;
            outStat.mtimeMs = clockMs_;
            outStat.isDirectory = true;
            outStat.deviceId = 0U;
            outStat.fileId = 0U;
            return tfm::file::FileError::Ok;
        }
        return tfm::file::FileError::NotFound;
    } catch (...) {
        return tfm::file::FileError::IoError;
    }
}

tfm::file::FileError MockFileSystem::readBytes(std::string_view path,
                                               std::vector<std::uint8_t>& outBytes) const {
    outBytes.clear();
    std::string norm{};
    if (!normalizePath(path, norm)) {
        return tfm::file::FileError::InvalidPath;
    }

    const std::lock_guard<std::mutex> lock{mutex_};
    const auto fileIt{files_.find(norm)};
    if (fileIt == files_.end()) {
        return tfm::file::FileError::NotFound;
    }

    outBytes = fileIt->second.data;
    return tfm::file::FileError::Ok;
}

tfm::file::FileError MockFileSystem::readRange(std::string_view path,
                                               std::uint64_t offset,
                                               std::size_t maxBytes,
                                               std::vector<std::uint8_t>& outBytes) const {
    outBytes.clear();
    std::string norm{};
    if (!normalizePath(path, norm)) {
        return tfm::file::FileError::InvalidPath;
    }

    const std::lock_guard<std::mutex> lock{mutex_};
    if (dirs_.find(norm) != dirs_.end()) {
        return tfm::file::FileError::InvalidPath;
    }
    const auto fileIt{files_.find(norm)};
    if (fileIt == files_.end()) {
        return tfm::file::FileError::NotFound;
    }

    const auto faultIt{readRangeFaults_.find(norm)};
    if ((faultIt != readRangeFaults_.end()) && (offset >= faultIt->second.minOffset)) {
        return faultIt->second.err;
    }

    const std::vector<std::uint8_t>& data{fileIt->second.data};
    if ((maxBytes == 0U) || (offset >= static_cast<std::uint64_t>(data.size()))) {
        return tfm::file::FileError::Ok;
    }

    const std::size_t startIdx{static_cast<std::size_t>(offset)};
    const std::size_t remain{data.size() - startIdx};
    const std::size_t count{(remain < maxBytes) ? remain : maxBytes};
    outBytes.assign(data.begin() + static_cast<std::ptrdiff_t>(startIdx),
                    data.begin() + static_cast<std::ptrdiff_t>(startIdx + count));
    return tfm::file::FileError::Ok;
}

tfm::file::FileError MockFileSystem::writeRange(std::string_view path,
                                                std::uint64_t offset,
                                                const std::vector<std::uint8_t>& data,
                                                bool truncate) {
    const std::lock_guard<std::mutex> lock{mutex_};
    const tfm::file::FileError injected{consumeInjectedError()};
    if (injected != tfm::file::FileError::Ok) {
        return injected;
    }

    std::string norm{};
    if (!normalizePath(path, norm) || norm == "/") {
        return tfm::file::FileError::InvalidPath;
    }
    if (dirs_.find(norm) != dirs_.end()) {
        return tfm::file::FileError::InvalidPath;
    }
    const std::string parent{parentDir(norm)};
    if (dirs_.find(parent) == dirs_.end()) {
        return tfm::file::FileError::NotFound;
    }

    FileNode& node{files_[norm]};
    if (node.fileId == 0U) {
        node.fileId = nextFileId_++;
    }
    if (truncate) {
        node.data.clear();
    }
    const std::uint64_t endPos{offset + static_cast<std::uint64_t>(data.size())};
    if (endPos > static_cast<std::uint64_t>(node.data.size())) {
        node.data.resize(static_cast<std::size_t>(endPos), 0U);
    }
    for (std::size_t i{0U}; i < data.size(); ++i) {
        node.data[static_cast<std::size_t>(offset) + i] = data[i];
    }
    node.mtimeMs = clockMs_;
    return tfm::file::FileError::Ok;
}

tfm::file::FileError MockFileSystem::writeAtomic(std::string_view path,
                                                 const std::vector<std::uint8_t>& data) {
    const std::lock_guard<std::mutex> lock{mutex_};
    const tfm::file::FileError injected{consumeInjectedError()};
    if (injected != tfm::file::FileError::Ok) {
        return injected;
    }

    std::string norm{};
    if (!normalizePath(path, norm) || norm == "/") {
        return tfm::file::FileError::InvalidPath;
    }

    if (dirs_.find(norm) != dirs_.end()) {
        return tfm::file::FileError::AlreadyExists;
    }

    const std::string parent{parentDir(norm)};
    if (dirs_.find(parent) == dirs_.end()) {
        return tfm::file::FileError::NotFound;
    }

    barrierLog_.push_back("writeTemp:" + norm);
    if (nextSyncFileErr_ != tfm::file::FileError::Ok) {
        const tfm::file::FileError err{nextSyncFileErr_};
        nextSyncFileErr_ = tfm::file::FileError::Ok;
        return err;
    }
    ++syncFileCount_;
    barrierLog_.push_back("syncFile:" + norm);

    FileNode node{};
    node.data = data;
    node.mtimeMs = clockMs_;
    node.deviceId = 1U;
    node.fileId = nextFileId_++;
    files_[norm] = node;
    barrierLog_.push_back("replace:" + norm);

    if (nextSyncDirErr_ != tfm::file::FileError::Ok) {
        const tfm::file::FileError err{nextSyncDirErr_};
        nextSyncDirErr_ = tfm::file::FileError::Ok;
        return err;
    }
    ++syncDirCount_;
    barrierLog_.push_back("syncDir:" + parent);
    return tfm::file::FileError::Ok;
}

tfm::file::FileError MockFileSystem::renameFile(std::string_view fromPath,
                                                std::string_view toPath) {
    const std::lock_guard<std::mutex> lock{mutex_};
    const tfm::file::FileError injected{consumeInjectedError()};
    if (injected != tfm::file::FileError::Ok) {
        return injected;
    }
    if (hasRenameLimit_) {
        if (renameOkRemaining_ == 0U) {
            return renameLimitErr_;
        }
        --renameOkRemaining_;
    }

    std::string normFrom{};
    std::string normTo{};
    if (!normalizePath(fromPath, normFrom) || !normalizePath(toPath, normTo)) {
        return tfm::file::FileError::InvalidPath;
    }

    const auto srcIt{files_.find(normFrom)};
    if (srcIt == files_.end()) {
        return tfm::file::FileError::NotFound;
    }

    const std::string dstParent{parentDir(normTo)};
    if (dirs_.find(dstParent) == dirs_.end()) {
        return tfm::file::FileError::NotFound;
    }

    FileNode moved{srcIt->second};
    files_.erase(srcIt);
    files_[normTo] = moved;
    barrierLog_.push_back("rename:" + normFrom + "->" + normTo);
    ++syncDirCount_;
    barrierLog_.push_back("syncDir:" + dstParent);
    return tfm::file::FileError::Ok;
}

tfm::file::FileError MockFileSystem::moveToTrash(std::string_view path) {
    const std::lock_guard<std::mutex> lock{mutex_};
    const tfm::file::FileError injected{consumeInjectedError()};
    if (injected != tfm::file::FileError::Ok) {
        return injected;
    }

    std::string norm{};
    if (!normalizePath(path, norm)) {
        return tfm::file::FileError::InvalidPath;
    }

    if (files_.erase(norm) == 0U) {
        return tfm::file::FileError::NotFound;
    }
    trashedPaths_.push_back(norm);
    return tfm::file::FileError::Ok;
}

std::vector<std::string> MockFileSystem::trashedPaths() const {
    const std::lock_guard<std::mutex> lock{mutex_};
    return trashedPaths_;
}

tfm::file::FileError MockFileSystem::removeFile(std::string_view path) {
    const std::lock_guard<std::mutex> lock{mutex_};
    const tfm::file::FileError injected{consumeInjectedError()};
    if (injected != tfm::file::FileError::Ok) {
        return injected;
    }

    std::string norm{};
    if (!normalizePath(path, norm)) {
        return tfm::file::FileError::InvalidPath;
    }

    if (files_.erase(norm) == 0U) {
        if (dirs_.find(norm) == dirs_.end()) {
            return tfm::file::FileError::NotFound;
        }
        // Mirror std::filesystem::remove(): allow removing strictly empty directories.
        const std::string prefix{(norm == "/") ? norm : (norm + "/")};
        for (const auto& kv : files_) {
            if (kv.first.rfind(prefix, 0U) == 0U) {
                return tfm::file::FileError::IoError;
            }
        }
        for (const std::string& d : dirs_) {
            if ((d != norm) && (d.rfind(prefix, 0U) == 0U)) {
                return tfm::file::FileError::IoError;
            }
        }
        dirs_.erase(norm);
    }
    ++syncDirCount_;
    barrierLog_.push_back("syncDir:" + parentDir(norm));
    return tfm::file::FileError::Ok;
}

tfm::file::FileError MockFileSystem::syncFile(std::string_view path) {
    const std::lock_guard<std::mutex> lock{mutex_};
    std::string norm{};
    if (!normalizePath(path, norm)) {
        return tfm::file::FileError::InvalidPath;
    }
    if (files_.find(norm) == files_.end()) {
        return tfm::file::FileError::NotFound;
    }
    if (nextSyncFileErr_ != tfm::file::FileError::Ok) {
        const tfm::file::FileError err{nextSyncFileErr_};
        nextSyncFileErr_ = tfm::file::FileError::Ok;
        return err;
    }
    ++syncFileCount_;
    barrierLog_.push_back("syncFile:" + norm);
    return tfm::file::FileError::Ok;
}

void MockFileSystem::setNextPrivateModeError(tfm::file::FileError err) noexcept {
    const std::lock_guard<std::mutex> lock{mutex_};
    nextPrivateModeErr_ = err;
}

std::size_t MockFileSystem::privateModeCount() const noexcept {
    const std::lock_guard<std::mutex> lock{mutex_};
    return privateModeCount_;
}

tfm::file::FileError MockFileSystem::setPrivateMode(std::string_view path) {
    const std::lock_guard<std::mutex> lock{mutex_};
    std::string norm{};
    if (!normalizePath(path, norm)) {
        return tfm::file::FileError::InvalidPath;
    }
    if (files_.find(norm) == files_.end()) {
        return tfm::file::FileError::NotFound;
    }
    if (nextPrivateModeErr_ != tfm::file::FileError::Ok) {
        const tfm::file::FileError err{nextPrivateModeErr_};
        nextPrivateModeErr_ = tfm::file::FileError::Ok;
        return err;
    }
    ++privateModeCount_;
    barrierLog_.push_back("chmod0600:" + norm);
    return tfm::file::FileError::Ok;
}

tfm::file::FileError MockFileSystem::syncDir(std::string_view dirPath) {
    const std::lock_guard<std::mutex> lock{mutex_};
    std::string norm{};
    if (!normalizePath(dirPath, norm)) {
        return tfm::file::FileError::InvalidPath;
    }
    if (dirs_.find(norm) == dirs_.end()) {
        return tfm::file::FileError::NotFound;
    }
    if (nextSyncDirErr_ != tfm::file::FileError::Ok) {
        const tfm::file::FileError err{nextSyncDirErr_};
        nextSyncDirErr_ = tfm::file::FileError::Ok;
        return err;
    }
    ++syncDirCount_;
    barrierLog_.push_back("syncDir:" + norm);
    return tfm::file::FileError::Ok;
}

tfm::file::FileError MockFileSystem::createDirs(std::string_view path) {
    const std::lock_guard<std::mutex> lock{mutex_};
    const tfm::file::FileError injected{consumeInjectedError()};
    if (injected != tfm::file::FileError::Ok) {
        return injected;
    }

    std::string norm{};
    if (!normalizePath(path, norm)) {
        return tfm::file::FileError::InvalidPath;
    }

    if (files_.find(norm) != files_.end()) {
        return tfm::file::FileError::AlreadyExists;
    }

    // Create every ancestor prefix so nested paths succeed.
    std::size_t pos{1U};
    while (pos < norm.size()) {
        const std::size_t slash{norm.find('/', pos)};
        const std::size_t end{(slash == std::string::npos) ? norm.size() : slash};
        dirs_.insert(norm.substr(0U, end));
        if (slash == std::string::npos) {
            break;
        }
        pos = slash + 1U;
    }
    return tfm::file::FileError::Ok;
}

tfm::file::FileError MockFileSystem::listDir(std::string_view dirPath,
                                             std::vector<tfm::file::DirEntry>& outEntries) const {
    return listDirFast(dirPath, tfm::file::ListOrder::Sorted, tfm::file::SymlinkPolicy::Skip, outEntries);
}

tfm::file::FileError MockFileSystem::listDirFast(std::string_view dirPath,
                                                 tfm::file::ListOrder order,
                                                 tfm::file::SymlinkPolicy /*symlinks*/,
                                                 std::vector<tfm::file::DirEntry>& outEntries) const {
    outEntries.clear();
    std::string norm{};
    if (!normalizePath(dirPath, norm)) {
        return tfm::file::FileError::InvalidPath;
    }

    std::string devId{};
    std::uint32_t delayMs{0U};
    {
        const std::lock_guard<std::mutex> lock{mutex_};
        devId = lookupDeviceLocked(norm).deviceId;
        delayMs = listDirDelayMs_;
        const std::uint32_t active{++activeListOps_[devId]};
        std::uint32_t& peak{peakListOps_[devId]};
        if (active > peak) {
            peak = active;
        }
    }

    // Simulate I/O latency outside the lock so concurrent workers overlap realistically.
    if (delayMs > 0U) {
        std::this_thread::sleep_for(std::chrono::milliseconds(delayMs));
    }

    tfm::file::FileError result{tfm::file::FileError::Ok};
    {
        const std::lock_guard<std::mutex> lock{mutex_};
        const auto activeIt{activeListOps_.find(devId)};
        if (activeIt != activeListOps_.end() && activeIt->second > 0U) {
            --activeIt->second;
        }

        const auto errIt{dirErrors_.find(norm)};
        if (errIt != dirErrors_.end()) {
            return errIt->second;
        }

        if (dirs_.find(norm) == dirs_.end()) {
            return tfm::file::FileError::NotFound;
        }

        const std::string prefix{(norm == "/") ? "/" : (norm + "/")};

        for (const std::string& d : dirs_) {
            if (d == norm || d.rfind(prefix, 0U) != 0U) {
                continue;
            }
            const std::string_view rest{d.data() + prefix.size(), d.size() - prefix.size()};
            if (rest.find('/') != std::string_view::npos) {
                continue;
            }
            tfm::file::DirEntry entry{};
            entry.name = std::string{rest};
            entry.stat.isDirectory = true;
            entry.stat.mtimeMs = clockMs_;
            outEntries.push_back(entry);
        }

        for (const auto& kv : files_) {
            if (kv.first.rfind(prefix, 0U) != 0U) {
                continue;
            }
            const std::string_view rest{kv.first.data() + prefix.size(), kv.first.size() - prefix.size()};
            if (rest.find('/') != std::string_view::npos) {
                continue;
            }
            tfm::file::DirEntry entry{};
            entry.name = std::string{rest};
            entry.stat.sizeBytes = static_cast<std::uint64_t>(kv.second.data.size());
            entry.stat.mtimeMs = kv.second.mtimeMs;
            entry.stat.isDirectory = false;
            entry.stat.deviceId = kv.second.deviceId;
            entry.stat.fileId = kv.second.fileId;
            outEntries.push_back(entry);
        }
    }

    if (order == tfm::file::ListOrder::Sorted) {
        std::sort(outEntries.begin(), outEntries.end(),
                  [](const tfm::file::DirEntry& a, const tfm::file::DirEntry& b) {
                      return a.name < b.name;
                  });
    }
    return result;
}

tfm::file::FileError MockFileSystem::createFileExclusive(
    std::string_view path,
    const std::vector<std::uint8_t>& data) {
    const std::lock_guard<std::mutex> lock{mutex_};
    const tfm::file::FileError injected{consumeInjectedError()};
    if (injected != tfm::file::FileError::Ok) {
        return injected;
    }

    std::string norm{};
    if (!normalizePath(path, norm) || norm == "/") {
        return tfm::file::FileError::InvalidPath;
    }

    if (dirs_.find(norm) != dirs_.end() || files_.find(norm) != files_.end()) {
        return tfm::file::FileError::AlreadyExists;
    }

    const std::string parent{parentDir(norm)};
    if (dirs_.find(parent) == dirs_.end()) {
        return tfm::file::FileError::NotFound;
    }

    FileNode node{};
    node.data = data;
    node.mtimeMs = clockMs_;
    node.deviceId = 1U;
    node.fileId = nextFileId_++;
    files_[norm] = node;
    return tfm::file::FileError::Ok;
}

tfm::file::FileError MockFileSystem::queryFreeSpace(std::string_view path,
                                                    std::uint64_t& outFreeBytes) const {
    outFreeBytes = 0U;
    std::string norm{};
    if (!normalizePath(path, norm)) {
        return tfm::file::FileError::InvalidPath;
    }

    const std::lock_guard<std::mutex> lock{mutex_};
    if (dirs_.find(norm) == dirs_.end() && files_.find(norm) == files_.end()) {
        return tfm::file::FileError::NotFound;
    }

    std::uint64_t best{std::numeric_limits<std::uint64_t>::max()};
    std::size_t bestLen{0U};
    for (const auto& kv : freeSpaceBytes_) {
        const std::string& pfx{kv.first};
        const bool exactMatch{norm == pfx};
        const bool childMatch{pfx == "/" ||
                              (norm.size() > pfx.size() &&
                               norm.substr(0U, pfx.size()) == pfx &&
                               norm[pfx.size()] == '/')};
        if ((exactMatch || childMatch) && pfx.size() >= bestLen) {
            best = kv.second;
            bestLen = pfx.size();
        }
    }
    outFreeBytes = best;
    return tfm::file::FileError::Ok;
}

tfm::file::FileError MockFileSystem::resolveDeviceRoot(std::string_view path,
                                                       tfm::file::DeviceRootInfo& outInfo) const {
    std::string norm{};
    if (!normalizePath(path, norm)) {
        return tfm::file::FileError::InvalidPath;
    }
    const std::lock_guard<std::mutex> lock{mutex_};
    outInfo = lookupDeviceLocked(norm);
    return tfm::file::FileError::Ok;
}

} // namespace tfm::test
