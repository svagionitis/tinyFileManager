/// @file LocalFileSystem.cpp
/// @brief Cross-platform implementation of LocalFileSystem (POSIX and Win32).
#include "LocalFileSystem.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cstdio>
#include <unistd.h>
#endif

#include "FileTypes.h"

namespace tfm::file {

namespace {

namespace fs = std::filesystem;

std::atomic<std::uint64_t> gTempSeq{0U};

bool hasValidRawPath(std::string_view path) noexcept {
    if (path.empty()) {
        return false;
    }
    return path.find('\0') == std::string_view::npos;
}

fs::path toFsPath(std::string_view utf8Path) {
    return fs::u8path(utf8Path.begin(), utf8Path.end());
}

FileError mapErrorCode(const std::error_code& ec) noexcept {
    if (!ec) {
        return FileError::Ok;
    }
    if (ec == std::errc::no_such_file_or_directory) {
        return FileError::NotFound;
    }
    if (ec == std::errc::permission_denied || ec == std::errc::operation_not_permitted) {
        return FileError::PermissionDenied;
    }
    if (ec == std::errc::file_exists) {
        return FileError::AlreadyExists;
    }
    return FileError::IoError;
}

std::int64_t toEpochMs(fs::file_time_type ftime) noexcept {
    const auto nowSys{std::chrono::system_clock::now()};
    const auto nowFile{fs::file_time_type::clock::now()};
    const auto sysTime{std::chrono::time_point_cast<std::chrono::milliseconds>(
        (ftime - nowFile) + nowSys)};
    return static_cast<std::int64_t>(sysTime.time_since_epoch().count());
}

std::uint64_t currentPid() noexcept {
#if defined(_WIN32)
    return static_cast<std::uint64_t>(::GetCurrentProcessId());
#else
    return static_cast<std::uint64_t>(::getpid());
#endif
}

FileError atomicReplace(const fs::path& src, const fs::path& dst) noexcept {
#if defined(_WIN32)
    const BOOL ok{::MoveFileExW(
        src.c_str(),
        dst.c_str(),
        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)};
    if (ok == 0) {
        return FileError::IoError;
    }
    return FileError::Ok;
#else
    if (std::rename(src.c_str(), dst.c_str()) != 0) {
        return FileError::IoError;
    }
    return FileError::Ok;
#endif
}

} // namespace

LocalFileSystem::LocalFileSystem(std::size_t maxReadBytes) noexcept
    : maxReadBytes_{maxReadBytes} {}

bool LocalFileSystem::exists(std::string_view path) const noexcept {
    if (!hasValidRawPath(path)) {
        return false;
    }
    try {
        std::error_code ec{};
        const bool found{fs::exists(toFsPath(path), ec)};
        return (!ec) && found;
    } catch (...) {
        return false;
    }
}

FileError LocalFileSystem::stat(std::string_view path, FileStat& outStat) const noexcept {
    if (!hasValidRawPath(path)) {
        return FileError::InvalidPath;
    }

    try {
        const fs::path fpath{toFsPath(path)};
        std::error_code ec{};
        const fs::file_status st{fs::status(fpath, ec)};
        if (ec) {
            return mapErrorCode(ec);
        }
        if (!fs::exists(st)) {
            return FileError::NotFound;
        }

        const bool isDir{fs::is_directory(st)};
        outStat.isDirectory = isDir;
        outStat.sizeBytes = 0U;
        if (!isDir) {
            const std::uintmax_t sz{fs::file_size(fpath, ec)};
            if (ec) {
                return mapErrorCode(ec);
            }
            outStat.sizeBytes = static_cast<std::uint64_t>(sz);
        }

        const fs::file_time_type ftime{fs::last_write_time(fpath, ec)};
        outStat.mtimeMs = ec ? 0 : toEpochMs(ftime);
        return FileError::Ok;
    } catch (...) {
        return FileError::IoError;
    }
}

FileError LocalFileSystem::readBytes(std::string_view path,
                                     std::vector<std::uint8_t>& outBytes) const {
    outBytes.clear();
    if (!hasValidRawPath(path)) {
        return FileError::InvalidPath;
    }

    FileStat st{};
    const FileError stErr{stat(path, st)};
    if (stErr != FileError::Ok) {
        return stErr;
    }
    if (st.isDirectory) {
        return FileError::InvalidPath;
    }
    if (st.sizeBytes > static_cast<std::uint64_t>(maxReadBytes_)) {
        return FileError::IoError;
    }

    std::ifstream in{toFsPath(path), std::ios::binary};
    if (!in.is_open()) {
        return FileError::IoError;
    }

    const std::size_t byteCount{static_cast<std::size_t>(st.sizeBytes)};
    outBytes.resize(byteCount);
    if (byteCount > 0U) {
        in.read(reinterpret_cast<char*>(outBytes.data()),
                static_cast<std::streamsize>(byteCount));
        if (!in || static_cast<std::size_t>(in.gcount()) != byteCount) {
            outBytes.clear();
            return FileError::IoError;
        }
    }
    return FileError::Ok;
}

FileError LocalFileSystem::writeAtomic(std::string_view path,
                                       const std::vector<std::uint8_t>& data) {
    if (!hasValidRawPath(path)) {
        return FileError::InvalidPath;
    }

    const fs::path dstPath{toFsPath(path)};
    const fs::path parent{dstPath.parent_path()};
    if (!parent.empty()) {
        std::error_code ec{};
        if (!fs::exists(parent, ec) || ec) {
            return FileError::NotFound;
        }
    }

    const std::uint64_t seq{gTempSeq.fetch_add(1U, std::memory_order_relaxed)};
    const std::string tmpName{".tfm-tmp-" + std::to_string(currentPid()) + "-" +
                              std::to_string(seq)};
    const fs::path tmpPath{parent / fs::u8path(tmpName)};

    {
        std::ofstream out{tmpPath, std::ios::binary | std::ios::trunc};
        if (!out.is_open()) {
            return FileError::IoError;
        }
        if (!data.empty()) {
            out.write(reinterpret_cast<const char*>(data.data()),
                      static_cast<std::streamsize>(data.size()));
        }
        out.flush();
        if (!out.good()) {
            out.close();
            std::error_code rmEc{};
            fs::remove(tmpPath, rmEc);
            return FileError::IoError;
        }
    }

    const FileError repErr{atomicReplace(tmpPath, dstPath)};
    if (repErr != FileError::Ok) {
        std::error_code rmEc{};
        fs::remove(tmpPath, rmEc);
    }
    return repErr;
}

FileError LocalFileSystem::renameFile(std::string_view fromPath, std::string_view toPath) {
    if (!hasValidRawPath(fromPath) || !hasValidRawPath(toPath)) {
        return FileError::InvalidPath;
    }

    const fs::path src{toFsPath(fromPath)};
    const fs::path dst{toFsPath(toPath)};
    std::error_code ec{};
    if (!fs::exists(src, ec) || ec) {
        return FileError::NotFound;
    }

    fs::rename(src, dst, ec);
    return mapErrorCode(ec);
}

FileError LocalFileSystem::removeFile(std::string_view path) {
    if (!hasValidRawPath(path)) {
        return FileError::InvalidPath;
    }

    std::error_code ec{};
    const bool removed{fs::remove(toFsPath(path), ec)};
    if (ec) {
        return mapErrorCode(ec);
    }
    return removed ? FileError::Ok : FileError::NotFound;
}

FileError LocalFileSystem::createDirs(std::string_view path) {
    if (!hasValidRawPath(path)) {
        return FileError::InvalidPath;
    }

    std::error_code ec{};
    (void)fs::create_directories(toFsPath(path), ec);
    return mapErrorCode(ec);
}

FileError LocalFileSystem::listDir(std::string_view dirPath,
                                   std::vector<DirEntry>& outEntries) const {
    outEntries.clear();
    if (!hasValidRawPath(dirPath)) {
        return FileError::InvalidPath;
    }

    const fs::path root{toFsPath(dirPath)};
    std::error_code ec{};
    if (!fs::exists(root, ec) || ec) {
        return FileError::NotFound;
    }
    if (!fs::is_directory(root, ec) || ec) {
        return FileError::InvalidPath;
    }

    fs::directory_iterator it{root, ec};
    if (ec) {
        return mapErrorCode(ec);
    }

    for (const fs::directory_entry& de : it) {
        DirEntry entry{};
        entry.name = de.path().filename().u8string();

        std::error_code itemEc{};
        const bool isDir{de.is_directory(itemEc)};
        entry.stat.isDirectory = (!itemEc) && isDir;
        if (!entry.stat.isDirectory) {
            const std::uintmax_t sz{de.file_size(itemEc)};
            entry.stat.sizeBytes = itemEc ? 0U : static_cast<std::uint64_t>(sz);
        }

        const fs::file_time_type ft{de.last_write_time(itemEc)};
        entry.stat.mtimeMs = itemEc ? 0 : toEpochMs(ft);
        outEntries.push_back(entry);
    }

    std::sort(outEntries.begin(), outEntries.end(),
              [](const DirEntry& a, const DirEntry& b) {
                  return a.name < b.name;
              });
    return FileError::Ok;
}

} // namespace tfm::file
