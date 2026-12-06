/// @file MockFileSystem.cpp
/// @brief Implementation of in-memory MockFileSystem for offline unit tests.
#include "MockFileSystem.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "FileTypes.h"

namespace tfm::test {

void MockFileSystem::setClockMs(std::int64_t epochMs) noexcept {
    clockMs_ = epochMs;
}

void MockFileSystem::setNextError(tfm::file::FileError err) noexcept {
    injectedError_ = err;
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

bool MockFileSystem::exists(std::string_view path) const noexcept {
    tfm::file::FileStat st{};
    return stat(path, st) == tfm::file::FileError::Ok;
}

tfm::file::FileError MockFileSystem::stat(std::string_view path,
                                          tfm::file::FileStat& outStat) const noexcept {
    std::string norm{};
    try {
        if (!normalizePath(path, norm)) {
            return tfm::file::FileError::InvalidPath;
        }
    } catch (...) {
        return tfm::file::FileError::IoError;
    }

    const auto fileIt{files_.find(norm)};
    if (fileIt != files_.end()) {
        outStat.sizeBytes = static_cast<std::uint64_t>(fileIt->second.data.size());
        outStat.mtimeMs = fileIt->second.mtimeMs;
        outStat.isDirectory = false;
        return tfm::file::FileError::Ok;
    }

    if (dirs_.find(norm) != dirs_.end()) {
        outStat.sizeBytes = 0U;
        outStat.mtimeMs = clockMs_;
        outStat.isDirectory = true;
        return tfm::file::FileError::Ok;
    }

    return tfm::file::FileError::NotFound;
}

tfm::file::FileError MockFileSystem::readBytes(std::string_view path,
                                               std::vector<std::uint8_t>& outBytes) const {
    outBytes.clear();
    std::string norm{};
    if (!normalizePath(path, norm)) {
        return tfm::file::FileError::InvalidPath;
    }

    const auto fileIt{files_.find(norm)};
    if (fileIt == files_.end()) {
        return tfm::file::FileError::NotFound;
    }

    outBytes = fileIt->second.data;
    return tfm::file::FileError::Ok;
}

tfm::file::FileError MockFileSystem::writeAtomic(std::string_view path,
                                                 const std::vector<std::uint8_t>& data) {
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

    FileNode node{};
    node.data = data;
    node.mtimeMs = clockMs_;
    files_[norm] = node;
    return tfm::file::FileError::Ok;
}

tfm::file::FileError MockFileSystem::renameFile(std::string_view fromPath,
                                                std::string_view toPath) {
    const tfm::file::FileError injected{consumeInjectedError()};
    if (injected != tfm::file::FileError::Ok) {
        return injected;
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
    return tfm::file::FileError::Ok;
}

tfm::file::FileError MockFileSystem::removeFile(std::string_view path) {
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
    return tfm::file::FileError::Ok;
}

tfm::file::FileError MockFileSystem::createDirs(std::string_view path) {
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
    outEntries.clear();
    std::string norm{};
    if (!normalizePath(dirPath, norm)) {
        return tfm::file::FileError::InvalidPath;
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
        outEntries.push_back(entry);
    }

    std::sort(outEntries.begin(), outEntries.end(),
              [](const tfm::file::DirEntry& a, const tfm::file::DirEntry& b) {
                  return a.name < b.name;
              });
    return tfm::file::FileError::Ok;
}

} // namespace tfm::test
