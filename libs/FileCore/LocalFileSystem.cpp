/// @file LocalFileSystem.cpp
/// @brief Cross-platform implementation of LocalFileSystem (POSIX and Win32).
#include "LocalFileSystem.h"
#include "OsTrash.h"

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
#include <aclapi.h>
#include <winioctl.h>
#else
#include <cerrno>
#include <cstdio>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#if defined(__linux__)
#include <sys/vfs.h>
#endif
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

#if defined(_WIN32)
FileError mapWin32Error(DWORD err) noexcept {
    if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
        return FileError::NotFound;
    }
    if (err == ERROR_ACCESS_DENIED) {
        return FileError::PermissionDenied;
    }
    if (err == ERROR_FILE_EXISTS || err == ERROR_ALREADY_EXISTS) {
        return FileError::AlreadyExists;
    }
    if (err == ERROR_INVALID_NAME || err == ERROR_BAD_PATHNAME) {
        return FileError::InvalidPath;
    }
    return FileError::IoError;
}
#endif

FileError atomicReplace(const fs::path& src, const fs::path& dst) noexcept {
#if defined(_WIN32)
    const BOOL ok{::MoveFileExW(
        src.c_str(),
        dst.c_str(),
        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)};
    if (ok == 0) {
        return mapWin32Error(::GetLastError());
    }
    return FileError::Ok;
#else
    if (std::rename(src.c_str(), dst.c_str()) != 0) {
        return FileError::IoError;
    }
    return FileError::Ok;
#endif
}

#if defined(_WIN32)

class FindHandleGuard final {
public:
    explicit FindHandleGuard(HANDLE h) noexcept : handle_{h} {}
    ~FindHandleGuard() {
        if (handle_ != INVALID_HANDLE_VALUE) {
            (void)::FindClose(handle_);
        }
    }
    FindHandleGuard(const FindHandleGuard&) = delete;
    FindHandleGuard& operator=(const FindHandleGuard&) = delete;

    [[nodiscard]] HANDLE get() const noexcept { return handle_; }

private:
    HANDLE handle_{INVALID_HANDLE_VALUE};
};

class WinHandleGuard final {
public:
    explicit WinHandleGuard(HANDLE h) noexcept : handle_{h} {}
    ~WinHandleGuard() {
        if (handle_ != INVALID_HANDLE_VALUE && handle_ != nullptr) {
            (void)::CloseHandle(handle_);
        }
    }
    WinHandleGuard(const WinHandleGuard&) = delete;
    WinHandleGuard& operator=(const WinHandleGuard&) = delete;

    [[nodiscard]] HANDLE get() const noexcept { return handle_; }

private:
    HANDLE handle_{INVALID_HANDLE_VALUE};
};

std::string wideToUtf8(const wchar_t* wstr) {
    if (wstr == nullptr || wstr[0] == L'\0') {
        return std::string{};
    }
    const int needed{::WideCharToMultiByte(CP_UTF8, 0U, wstr, -1, nullptr, 0, nullptr, nullptr)};
    if (needed <= 1) {
        return std::string{};
    }
    std::string out(static_cast<std::size_t>(needed - 1), '\0');
    (void)::WideCharToMultiByte(CP_UTF8, 0U, wstr, -1, out.data(), needed, nullptr, nullptr);
    return out;
}

std::int64_t fileTimeToEpochMs(const FILETIME& ft) noexcept {
    constexpr std::uint64_t kEpochDiff100Ns{116444736000000000ULL};
    const std::uint64_t ticks{
        (static_cast<std::uint64_t>(ft.dwHighDateTime) << 32U) |
        static_cast<std::uint64_t>(ft.dwLowDateTime)};
    if (ticks < kEpochDiff100Ns) {
        return 0;
    }
    return static_cast<std::int64_t>((ticks - kEpochDiff100Ns) / 10000ULL);
}

StorageKind queryWinSeekPenalty(const std::wstring& volRoot) noexcept {
    if (volRoot.size() < 2U || volRoot[1] != L':') {
        return StorageKind::Unknown;
    }
    const std::wstring devPath{L"\\\\.\\" + volRoot.substr(0U, 2U)};
    const WinHandleGuard hDev{::CreateFileW(
        devPath.c_str(),
        0U,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        0U,
        nullptr)};
    if (hDev.get() == INVALID_HANDLE_VALUE) {
        return StorageKind::Unknown;
    }

    STORAGE_PROPERTY_QUERY query{};
    query.PropertyId = StorageDeviceSeekPenaltyProperty;
    query.QueryType = PropertyStandardQuery;
    DEVICE_SEEK_PENALTY_DESCRIPTOR desc{};
    DWORD bytesReturned{0U};
    const BOOL ok{::DeviceIoControl(
        hDev.get(),
        IOCTL_STORAGE_QUERY_PROPERTY,
        &query,
        static_cast<DWORD>(sizeof(query)),
        &desc,
        static_cast<DWORD>(sizeof(desc)),
        &bytesReturned,
        nullptr)};
    if (ok == 0 || bytesReturned < sizeof(desc)) {
        return StorageKind::Unknown;
    }
    return (desc.IncursSeekPenalty == FALSE) ? StorageKind::LocalSsd : StorageKind::LocalHdd;
}

bool tryParseUncShare(std::string_view raw, DeviceRootInfo& outInfo) {
    const bool backslashUnc{raw.size() > 2U && raw[0] == '\\' && raw[1] == '\\'};
    const bool slashUnc{raw.size() > 2U && raw[0] == '/' && raw[1] == '/'};
    if (!backslashUnc && !slashUnc) {
        return false;
    }
    const char sep{backslashUnc ? '\\' : '/'};
    const std::size_t hostEnd{raw.find(sep, 2U)};
    if (hostEnd == std::string_view::npos || hostEnd == 2U) {
        return false;
    }
    const std::size_t shareStart{hostEnd + 1U};
    if (shareStart >= raw.size()) {
        return false;
    }
    const std::size_t shareEnd{raw.find(sep, shareStart)};
    const std::string_view host{raw.substr(2U, hostEnd - 2U)};
    const std::string_view share{
        (shareEnd == std::string_view::npos) ? raw.substr(shareStart)
                                             : raw.substr(shareStart, shareEnd - shareStart)};
    if (share.empty()) {
        return false;
    }
    outInfo.deviceId = "smb:" + std::string{host} + "/" + std::string{share};
    outInfo.storageKind = StorageKind::NetworkShare;
    return true;
}

#else

class PosixDirGuard final {
public:
    explicit PosixDirGuard(DIR* dir) noexcept : dir_{dir} {}
    ~PosixDirGuard() {
        if (dir_ != nullptr) {
            (void)::closedir(dir_);
        }
    }
    PosixDirGuard(const PosixDirGuard&) = delete;
    PosixDirGuard& operator=(const PosixDirGuard&) = delete;

    [[nodiscard]] DIR* get() const noexcept { return dir_; }

private:
    DIR* dir_{nullptr};
};

class PosixFdGuard final {
public:
    explicit PosixFdGuard(int fd) noexcept : fd_{fd} {}
    ~PosixFdGuard() {
        if (fd_ >= 0) {
            (void)::close(fd_);
        }
    }
    PosixFdGuard(const PosixFdGuard&) = delete;
    PosixFdGuard& operator=(const PosixFdGuard&) = delete;

    [[nodiscard]] int get() const noexcept { return fd_; }

private:
    int fd_{-1};
};

FileError mapErrno(int err) noexcept {
    if (err == ENOENT || err == ENOTDIR) {
        return FileError::NotFound;
    }
    if (err == EACCES || err == EPERM) {
        return FileError::PermissionDenied;
    }
    if (err == EEXIST) {
        return FileError::AlreadyExists;
    }
    return FileError::IoError;
}

#endif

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
        outStat.deviceId = 0U;
        outStat.fileId = 0U;
#if defined(_WIN32)
        const WinHandleGuard hFile{::CreateFileW(
            fpath.c_str(),
            0U,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS,
            nullptr)};
        if (hFile.get() != INVALID_HANDLE_VALUE) {
            BY_HANDLE_FILE_INFORMATION fileInfo{};
            if (::GetFileInformationByHandle(hFile.get(), &fileInfo) != 0) {
                outStat.deviceId = static_cast<std::uint64_t>(fileInfo.dwVolumeSerialNumber);
                outStat.fileId = (static_cast<std::uint64_t>(fileInfo.nFileIndexHigh) << 32U) |
                                 static_cast<std::uint64_t>(fileInfo.nFileIndexLow);
            }
        }
#else
        struct stat stBuf{};
        if (::stat(fpath.c_str(), &stBuf) == 0) {
            outStat.deviceId = static_cast<std::uint64_t>(stBuf.st_dev);
            outStat.fileId = static_cast<std::uint64_t>(stBuf.st_ino);
        }
#endif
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

FileError LocalFileSystem::readRange(std::string_view path,
                                     std::uint64_t offset,
                                     std::size_t maxBytes,
                                     std::vector<std::uint8_t>& outBytes) const {
    outBytes.clear();
    if (!hasValidRawPath(path)) {
        return FileError::InvalidPath;
    }
    if (maxBytes > maxReadBytes_) {
        return FileError::IoError;
    }

    FileStat st{};
    const FileError stErr{stat(path, st)};
    if (stErr != FileError::Ok) {
        return stErr;
    }
    if (st.isDirectory) {
        return FileError::InvalidPath;
    }
    if ((maxBytes == 0U) || (offset >= st.sizeBytes)) {
        return FileError::Ok;
    }

    const std::uint64_t avail{st.sizeBytes - offset};
    const std::size_t toRead{(avail < static_cast<std::uint64_t>(maxBytes))
                                 ? static_cast<std::size_t>(avail)
                                 : maxBytes};
    outBytes.resize(toRead);

#if defined(_WIN32)
    const fs::path fpath{toFsPath(path)};
    const WinHandleGuard hFile{::CreateFileW(
        fpath.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr)};
    if (hFile.get() == INVALID_HANDLE_VALUE) {
        outBytes.clear();
        return mapWin32Error(::GetLastError());
    }

    LARGE_INTEGER seekPos{};
    seekPos.QuadPart = static_cast<LONGLONG>(offset);
    if (::SetFilePointerEx(hFile.get(), seekPos, nullptr, FILE_BEGIN) == 0) {
        outBytes.clear();
        return FileError::IoError;
    }

    std::size_t totalRead{0U};
    while (totalRead < toRead) {
        const std::size_t remain{toRead - totalRead};
        constexpr std::size_t kMaxWinChunk{16U * 1024U * 1024U};
        const DWORD chunk{static_cast<DWORD>((remain < kMaxWinChunk) ? remain : kMaxWinChunk)};
        DWORD got{0U};
        if (::ReadFile(hFile.get(), outBytes.data() + totalRead, chunk, &got, nullptr) == 0) {
            outBytes.clear();
            return mapWin32Error(::GetLastError());
        }
        if (got == 0U) {
            break;
        }
        totalRead += static_cast<std::size_t>(got);
    }
    outBytes.resize(totalRead);
#else
    const fs::path fpath{toFsPath(path)};
    const PosixFdGuard fdGuard{::open(fpath.c_str(), O_RDONLY | O_CLOEXEC)};
    if (fdGuard.get() < 0) {
        outBytes.clear();
        return mapErrno(errno);
    }

    std::size_t totalRead{0U};
    while (totalRead < toRead) {
        const std::size_t remain{toRead - totalRead};
        const off_t curOff{static_cast<off_t>(offset + static_cast<std::uint64_t>(totalRead))};
        const ssize_t got{::pread(fdGuard.get(), outBytes.data() + totalRead, remain, curOff)};
        if (got < 0) {
            if (errno == EINTR) {
                continue;
            }
            outBytes.clear();
            return mapErrno(errno);
        }
        if (got == 0) {
            break;
        }
        totalRead += static_cast<std::size_t>(got);
    }
    outBytes.resize(totalRead);
#endif
    return FileError::Ok;
}

FileError LocalFileSystem::writeRange(std::string_view path,
                                      std::uint64_t offset,
                                      const std::vector<std::uint8_t>& data,
                                      bool truncate) {
    if (!hasValidRawPath(path)) {
        return FileError::InvalidPath;
    }

    const fs::path fpath{toFsPath(path)};
    const fs::path parent{fpath.parent_path()};
    if (!parent.empty()) {
        std::error_code ec{};
        if (!fs::exists(parent, ec) || ec) {
            return FileError::NotFound;
        }
    }

#if defined(_WIN32)
    const DWORD disp{truncate ? static_cast<DWORD>(CREATE_ALWAYS)
                              : static_cast<DWORD>(OPEN_ALWAYS)};
    const WinHandleGuard hFile{::CreateFileW(
        fpath.c_str(),
        GENERIC_WRITE,
        FILE_SHARE_READ,
        nullptr,
        disp,
        FILE_ATTRIBUTE_NORMAL,
        nullptr)};
    if (hFile.get() == INVALID_HANDLE_VALUE) {
        return mapWin32Error(::GetLastError());
    }

    LARGE_INTEGER seekPos{};
    seekPos.QuadPart = static_cast<LONGLONG>(offset);
    if (::SetFilePointerEx(hFile.get(), seekPos, nullptr, FILE_BEGIN) == 0) {
        return FileError::IoError;
    }

    std::size_t totalWritten{0U};
    while (totalWritten < data.size()) {
        const std::size_t remain{data.size() - totalWritten};
        constexpr std::size_t kMaxWinChunk{16U * 1024U * 1024U};
        const DWORD chunk{static_cast<DWORD>((remain < kMaxWinChunk) ? remain : kMaxWinChunk)};
        DWORD wrote{0U};
        if (::WriteFile(hFile.get(), data.data() + totalWritten, chunk, &wrote, nullptr) == 0) {
            return mapWin32Error(::GetLastError());
        }
        totalWritten += static_cast<std::size_t>(wrote);
    }
#else
    const int flags{O_WRONLY | O_CREAT | O_CLOEXEC | (truncate ? O_TRUNC : 0)};
    const PosixFdGuard fdGuard{::open(fpath.c_str(), flags, 0644)};
    if (fdGuard.get() < 0) {
        return mapErrno(errno);
    }

    std::size_t totalWritten{0U};
    while (totalWritten < data.size()) {
        const ssize_t wrote{::pwrite(
            fdGuard.get(),
            data.data() + totalWritten,
            data.size() - totalWritten,
            static_cast<off_t>(offset + static_cast<std::uint64_t>(totalWritten)))};
        if (wrote < 0) {
            if (errno == EINTR) {
                continue;
            }
            return mapErrno(errno);
        }
        totalWritten += static_cast<std::size_t>(wrote);
    }
#endif
    return FileError::Ok;
}

FileError LocalFileSystem::appendBytes(std::string_view path,
                                       const std::vector<std::uint8_t>& data) {
    if (!hasValidRawPath(path)) {
        return FileError::InvalidPath;
    }

    const fs::path fpath{toFsPath(path)};
    const fs::path parent{fpath.parent_path()};
    if (!parent.empty()) {
        std::error_code ec{};
        if (!fs::exists(parent, ec) || ec) {
            return FileError::NotFound;
        }
    }

#if defined(_WIN32)
    const WinHandleGuard hFile{::CreateFileW(
        fpath.c_str(),
        FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr)};
    if (hFile.get() == INVALID_HANDLE_VALUE) {
        return mapWin32Error(::GetLastError());
    }

    std::size_t totalWritten{0U};
    while (totalWritten < data.size()) {
        const std::size_t remain{data.size() - totalWritten};
        constexpr std::size_t kMaxWinChunk{16U * 1024U * 1024U};
        const DWORD chunk{static_cast<DWORD>((remain < kMaxWinChunk) ? remain : kMaxWinChunk)};
        DWORD wrote{0U};
        if (::WriteFile(hFile.get(), data.data() + totalWritten, chunk, &wrote, nullptr) == 0) {
            return mapWin32Error(::GetLastError());
        }
        totalWritten += static_cast<std::size_t>(wrote);
    }
#else
    const int flags{O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC};
    const PosixFdGuard fdGuard{::open(fpath.c_str(), flags, 0644)};
    if (fdGuard.get() < 0) {
        return mapErrno(errno);
    }

    std::size_t totalWritten{0U};
    while (totalWritten < data.size()) {
        const ssize_t wrote{::write(
            fdGuard.get(),
            data.data() + totalWritten,
            data.size() - totalWritten)};
        if (wrote < 0) {
            if (errno == EINTR) {
                continue;
            }
            return mapErrno(errno);
        }
        totalWritten += static_cast<std::size_t>(wrote);
    }
#endif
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

#if defined(_WIN32)
    {
        const WinHandleGuard hFile{::CreateFileW(
            tmpPath.c_str(),
            GENERIC_WRITE,
            0U,
            nullptr,
            CREATE_NEW,
            FILE_ATTRIBUTE_NORMAL,
            nullptr)};
        if (hFile.get() == INVALID_HANDLE_VALUE) {
            return mapWin32Error(::GetLastError());
        }

        std::size_t totalWritten{0U};
        while (totalWritten < data.size()) {
            const std::size_t remain{data.size() - totalWritten};
            constexpr std::size_t kMaxWinChunk{16U * 1024U * 1024U};
            const DWORD chunk{static_cast<DWORD>((remain < kMaxWinChunk) ? remain : kMaxWinChunk)};
            DWORD wrote{0U};
            if (::WriteFile(hFile.get(), data.data() + totalWritten, chunk, &wrote, nullptr) == 0) {
                std::error_code rmEc{};
                fs::remove(tmpPath, rmEc);
                return mapWin32Error(::GetLastError());
            }
            totalWritten += static_cast<std::size_t>(wrote);
        }

        if (::FlushFileBuffers(hFile.get()) == 0) {
            std::error_code rmEc{};
            fs::remove(tmpPath, rmEc);
            return FileError::SyncFailed;
        }
    }
#else
    {
        const int flags{O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC};
        const PosixFdGuard fdGuard{::open(tmpPath.c_str(), flags, 0644)};
        if (fdGuard.get() < 0) {
            return mapErrno(errno);
        }

        std::size_t totalWritten{0U};
        while (totalWritten < data.size()) {
            const ssize_t wrote{::write(
                fdGuard.get(),
                data.data() + totalWritten,
                data.size() - totalWritten)};
            if (wrote < 0) {
                if (errno == EINTR) {
                    continue;
                }
                std::error_code rmEc{};
                fs::remove(tmpPath, rmEc);
                return mapErrno(errno);
            }
            if (wrote == 0) {
                std::error_code rmEc{};
                fs::remove(tmpPath, rmEc);
                return FileError::IoError;
            }
            totalWritten += static_cast<std::size_t>(wrote);
        }

        int syncRc{-1};
        do {
            syncRc = ::fsync(fdGuard.get());
        } while ((syncRc != 0) && (errno == EINTR));
        if (syncRc != 0) {
            std::error_code rmEc{};
            fs::remove(tmpPath, rmEc);
            return FileError::SyncFailed;
        }
    }
#endif

    const FileError repErr{atomicReplace(tmpPath, dstPath)};
    if (repErr != FileError::Ok) {
        std::error_code rmEc{};
        fs::remove(tmpPath, rmEc);
        return repErr;
    }

#if !defined(_WIN32)
    const std::string parentUtf8{parent.empty() ? std::string{"."} : parent.u8string()};
    const FileError dirErr{syncDir(parentUtf8)};
    if (dirErr != FileError::Ok) {
        return dirErr;
    }
#endif
    return FileError::Ok;
}

FileError LocalFileSystem::createFileExclusive(std::string_view path,
                                               const std::vector<std::uint8_t>& data) {
    if (!hasValidRawPath(path)) {
        return FileError::InvalidPath;
    }

    const fs::path fpath{toFsPath(path)};
    const fs::path parent{fpath.parent_path()};
    if (!parent.empty()) {
        std::error_code ec{};
        if (!fs::exists(parent, ec) || ec) {
            return FileError::NotFound;
        }
    }

#if defined(_WIN32)
    FileError writeErr{FileError::Ok};
    {
        const WinHandleGuard hFile{::CreateFileW(
            fpath.c_str(),
            GENERIC_WRITE,
            FILE_SHARE_READ,
            nullptr,
            CREATE_NEW,
            FILE_ATTRIBUTE_NORMAL,
            nullptr)};
        if (hFile.get() == INVALID_HANDLE_VALUE) {
            return mapWin32Error(::GetLastError());
        }

        std::size_t totalWritten{0U};
        while (totalWritten < data.size()) {
            const std::size_t remain{data.size() - totalWritten};
            constexpr std::size_t kMaxWinChunk{16U * 1024U * 1024U};
            const DWORD chunk{static_cast<DWORD>((remain < kMaxWinChunk) ? remain : kMaxWinChunk)};
            DWORD wrote{0U};
            if (::WriteFile(hFile.get(), data.data() + totalWritten, chunk, &wrote, nullptr) == 0) {
                writeErr = mapWin32Error(::GetLastError());
                break;
            }
            totalWritten += static_cast<std::size_t>(wrote);
        }
        if ((writeErr == FileError::Ok) && (::FlushFileBuffers(hFile.get()) == 0)) {
            writeErr = FileError::SyncFailed;
        }
    }
    if (writeErr != FileError::Ok) {
        std::error_code rmEc{};
        (void)fs::remove(fpath, rmEc);
        return writeErr;
    }
#else
    FileError writeErr{FileError::Ok};
    {
        const int flags{O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC};
        const PosixFdGuard fdGuard{::open(fpath.c_str(), flags, 0644)};
        if (fdGuard.get() < 0) {
            return mapErrno(errno);
        }

        std::size_t totalWritten{0U};
        while (totalWritten < data.size()) {
            const ssize_t wrote{::write(
                fdGuard.get(),
                data.data() + totalWritten,
                data.size() - totalWritten)};
            if (wrote < 0) {
                if (errno == EINTR) {
                    continue;
                }
                writeErr = mapErrno(errno);
                break;
            }
            totalWritten += static_cast<std::size_t>(wrote);
        }

        if (writeErr == FileError::Ok) {
            int syncRc{-1};
            do {
                syncRc = ::fsync(fdGuard.get());
            } while ((syncRc != 0) && (errno == EINTR));
            if (syncRc != 0) {
                writeErr = FileError::SyncFailed;
            }
        }
    }
    if (writeErr != FileError::Ok) {
        std::error_code rmEc{};
        (void)fs::remove(fpath, rmEc);
        return writeErr;
    }
    const std::string parentUtf8{parent.empty() ? std::string{"."} : parent.u8string()};
    const FileError dirErr{syncDir(parentUtf8)};
    if (dirErr != FileError::Ok) {
        return dirErr;
    }
#endif
    return FileError::Ok;
}

FileError LocalFileSystem::queryFreeSpace(std::string_view path,
                                          std::uint64_t& outFreeBytes) const {
    outFreeBytes = 0U;
    if (!hasValidRawPath(path)) {
        return FileError::InvalidPath;
    }

    std::error_code ec{};
    const fs::space_info info{fs::space(toFsPath(path), ec)};
    if (ec) {
        return mapErrorCode(ec);
    }
    if (info.available == static_cast<std::uintmax_t>(-1)) {
        return FileError::IoError;
    }
    outFreeBytes = static_cast<std::uint64_t>(info.available);
    return FileError::Ok;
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

#if defined(_WIN32)
    const bool srcIsDir{fs::is_directory(src, ec) && !ec};
    const DWORD flags{srcIsDir
                          ? static_cast<DWORD>(MOVEFILE_WRITE_THROUGH)
                          : static_cast<DWORD>(MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)};
    if (::MoveFileExW(src.c_str(), dst.c_str(), flags) == 0) {
        return mapWin32Error(::GetLastError());
    }
    return FileError::Ok;
#else
    fs::rename(src, dst, ec);
    if (ec) {
        return mapErrorCode(ec);
    }

    const fs::path dstParent{dst.parent_path()};
    const std::string dstParentUtf8{dstParent.empty() ? std::string{"."} : dstParent.u8string()};
    const FileError dstSyncErr{syncDir(dstParentUtf8)};
    if (dstSyncErr != FileError::Ok) {
        return dstSyncErr;
    }
    const fs::path srcParent{src.parent_path()};
    if (srcParent != dstParent) {
        const std::string srcParentUtf8{srcParent.empty() ? std::string{"."} : srcParent.u8string()};
        const FileError srcSyncErr{syncDir(srcParentUtf8)};
        if (srcSyncErr != FileError::Ok) {
            return srcSyncErr;
        }
    }
    return FileError::Ok;
#endif
}

FileError LocalFileSystem::moveToTrash(std::string_view path) {
    if (!hasValidRawPath(path)) {
        return FileError::InvalidPath;
    }
    return OsTrash::moveToOsTrash(*this, path);
}

FileError LocalFileSystem::removeFile(std::string_view path) {
    if (!hasValidRawPath(path)) {
        return FileError::InvalidPath;
    }

    const fs::path fpath{toFsPath(path)};
    std::error_code ec{};
    const bool removed{fs::remove(fpath, ec)};
    if (ec) {
        return mapErrorCode(ec);
    }
    if (!removed) {
        return FileError::NotFound;
    }

#if !defined(_WIN32)
    const fs::path parent{fpath.parent_path()};
    const std::string parentUtf8{parent.empty() ? std::string{"."} : parent.u8string()};
    const FileError dirErr{syncDir(parentUtf8)};
    if (dirErr != FileError::Ok) {
        return dirErr;
    }
#endif
    return FileError::Ok;
}

FileError LocalFileSystem::syncFile(std::string_view path) {
    if (!hasValidRawPath(path)) {
        return FileError::InvalidPath;
    }
    const fs::path fpath{toFsPath(path)};
#if defined(_WIN32)
    const WinHandleGuard hFile{::CreateFileW(
        fpath.c_str(),
        GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr)};
    if (hFile.get() == INVALID_HANDLE_VALUE) {
        return mapWin32Error(::GetLastError());
    }
    if (::FlushFileBuffers(hFile.get()) == 0) {
        return FileError::SyncFailed;
    }
    return FileError::Ok;
#else
    const PosixFdGuard fdGuard{::open(fpath.c_str(), O_RDONLY | O_CLOEXEC)};
    if (fdGuard.get() < 0) {
        return mapErrno(errno);
    }
    int syncRc{-1};
    do {
        syncRc = ::fsync(fdGuard.get());
    } while ((syncRc != 0) && (errno == EINTR));
    if (syncRc != 0) {
        return FileError::SyncFailed;
    }
    return FileError::Ok;
#endif
}

FileError LocalFileSystem::setPrivateMode(std::string_view path) {
    if (!hasValidRawPath(path)) {
        return FileError::InvalidPath;
    }
    const fs::path fpath{toFsPath(path)};
#if defined(_WIN32)
    HANDLE rawToken{nullptr};
    if (::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &rawToken) == FALSE) {
        return mapWin32Error(::GetLastError());
    }
    const WinHandleGuard tokenGuard{rawToken};

    DWORD tokenBytes{0U};
    (void)::GetTokenInformation(rawToken, TokenUser, nullptr, 0U, &tokenBytes);
    if (tokenBytes == 0U) {
        return FileError::IoError;
    }
    std::vector<std::uint8_t> tokenBuf(tokenBytes, 0U);
    if (::GetTokenInformation(rawToken, TokenUser, tokenBuf.data(), tokenBytes, &tokenBytes) ==
        FALSE) {
        return mapWin32Error(::GetLastError());
    }
    const auto* userInfo{reinterpret_cast<const TOKEN_USER*>(tokenBuf.data())};

    SID_IDENTIFIER_AUTHORITY ntAuth{SECURITY_NT_AUTHORITY};
    PSID rawSystemSid{nullptr};
    if (::AllocateAndInitializeSid(&ntAuth,
                                   1U,
                                   SECURITY_LOCAL_SYSTEM_RID,
                                   0U,
                                   0U,
                                   0U,
                                   0U,
                                   0U,
                                   0U,
                                   0U,
                                   &rawSystemSid) == FALSE) {
        return mapWin32Error(::GetLastError());
    }
    struct SidGuard final {
        PSID sid{nullptr};
        ~SidGuard() {
            if (sid != nullptr) {
                (void)::FreeSid(sid);
            }
        }
    };
    const SidGuard sysSidGuard{rawSystemSid};

    EXPLICIT_ACCESSW ea[2]{};
    ea[0].grfAccessPermissions = GENERIC_ALL;
    ea[0].grfAccessMode = SET_ACCESS;
    ea[0].grfInheritance = NO_INHERITANCE;
    ea[0].Trustee.TrusteeForm = TRUSTEE_IS_SID;
    ea[0].Trustee.TrusteeType = TRUSTEE_IS_USER;
    ea[0].Trustee.ptstrName = static_cast<LPWSTR>(userInfo->User.Sid);

    ea[1].grfAccessPermissions = GENERIC_ALL;
    ea[1].grfAccessMode = SET_ACCESS;
    ea[1].grfInheritance = NO_INHERITANCE;
    ea[1].Trustee.TrusteeForm = TRUSTEE_IS_SID;
    ea[1].Trustee.TrusteeType = TRUSTEE_IS_WELL_KNOWN_GROUP;
    ea[1].Trustee.ptstrName = static_cast<LPWSTR>(rawSystemSid);

    PACL rawDacl{nullptr};
    const DWORD aclErr{::SetEntriesInAclW(2U, ea, nullptr, &rawDacl)};
    if (aclErr != ERROR_SUCCESS) {
        return mapWin32Error(aclErr);
    }
    struct AclGuard final {
        PACL acl{nullptr};
        ~AclGuard() {
            if (acl != nullptr) {
                (void)::LocalFree(acl);
            }
        }
    };
    const AclGuard daclGuard{rawDacl};

    std::wstring widePath{fpath.wstring()};
    const DWORD secErr{::SetNamedSecurityInfoW(
        widePath.data(),
        SE_FILE_OBJECT,
        DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
        nullptr,
        nullptr,
        rawDacl,
        nullptr)};
    if (secErr != ERROR_SUCCESS) {
        return mapWin32Error(secErr);
    }
    return FileError::Ok;
#else
    if (::chmod(fpath.c_str(), S_IRUSR | S_IWUSR) != 0) {
        return mapErrno(errno);
    }
    return FileError::Ok;
#endif
}

FileError LocalFileSystem::syncDir(std::string_view dirPath) {
    if (!hasValidRawPath(dirPath)) {
        return FileError::InvalidPath;
    }
    const fs::path dpath{toFsPath(dirPath)};
#if defined(_WIN32)
    std::error_code ec{};
    if (!fs::is_directory(dpath, ec) || ec) {
        return FileError::NotFound;
    }
    return FileError::Ok;
#else
    const PosixFdGuard fdGuard{::open(dpath.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC)};
    if (fdGuard.get() < 0) {
        return mapErrno(errno);
    }
    int syncRc{-1};
    do {
        syncRc = ::fsync(fdGuard.get());
    } while ((syncRc != 0) && (errno == EINTR));
    if (syncRc != 0) {
        // Some virtual/network filesystems return EINVAL/EROFS on directory fsync.
        if (errno == EINVAL || errno == EROFS) {
            return FileError::Ok;
        }
        return FileError::SyncFailed;
    }
    return FileError::Ok;
#endif
}

FileError LocalFileSystem::createDirs(std::string_view path) {
    if (!hasValidRawPath(path)) {
        return FileError::InvalidPath;
    }

    std::error_code ec{};
#if defined(_WIN32)
    (void)fs::create_directories(toFsPath(path), ec);
    return mapErrorCode(ec);
#else
    fs::path target{toFsPath(path).lexically_normal()};
    while (!target.empty() && !target.has_filename() && (target != target.root_path())) {
        const fs::path parent{target.parent_path()};
        if (parent == target) {
            break;
        }
        target = parent;
    }

    constexpr std::size_t kMaxDepth{256U};
    std::vector<fs::path> createdDirs{};
    fs::path cur{target};
    while (!cur.empty() && (createdDirs.size() < kMaxDepth)) {
        std::error_code existEc{};
        if (fs::exists(cur, existEc) || existEc) {
            break;
        }
        createdDirs.push_back(cur);
        const fs::path parent{cur.parent_path()};
        if (parent == cur) {
            cur.clear();
            break;
        }
        cur = parent;
    }

    (void)fs::create_directories(target, ec);
    if (ec) {
        return mapErrorCode(ec);
    }

    if (!createdDirs.empty()) {
        const std::string parentUtf8{cur.empty() ? std::string{"."} : cur.u8string()};
        const FileError parentSyncErr{syncDir(parentUtf8)};
        if (parentSyncErr != FileError::Ok) {
            return parentSyncErr;
        }
        for (std::size_t i{createdDirs.size()}; i > 0U; --i) {
            const FileError dirSyncErr{syncDir(createdDirs[i - 1U].u8string())};
            if (dirSyncErr != FileError::Ok) {
                return dirSyncErr;
            }
        }
    }
    return FileError::Ok;
#endif
}

FileError LocalFileSystem::listDir(std::string_view dirPath,
                                   std::vector<DirEntry>& outEntries) const {
    return listDirFast(dirPath, ListOrder::Sorted, SymlinkPolicy::Skip, outEntries);
}

FileError LocalFileSystem::listDirFast(std::string_view dirPath,
                                       ListOrder order,
                                       SymlinkPolicy symlinks,
                                       std::vector<DirEntry>& outEntries) const {
    outEntries.clear();
    if (!hasValidRawPath(dirPath)) {
        return FileError::InvalidPath;
    }

#if defined(_WIN32)
    const fs::path root{toFsPath(dirPath)};
    const DWORD rootAttrs{::GetFileAttributesW(root.c_str())};
    if (rootAttrs == INVALID_FILE_ATTRIBUTES) {
        return mapWin32Error(::GetLastError());
    }
    if ((rootAttrs & FILE_ATTRIBUTE_DIRECTORY) == 0U) {
        return FileError::InvalidPath;
    }

    std::wstring pattern{root.native()};
    if (!pattern.empty() && pattern.back() != L'\\' && pattern.back() != L'/') {
        pattern.push_back(L'\\');
    }
    pattern.push_back(L'*');

    WIN32_FIND_DATAW ffd{};
    const FindHandleGuard guard{::FindFirstFileExW(
        pattern.c_str(),
        FindExInfoBasic,
        &ffd,
        FindExSearchNameMatch,
        nullptr,
        FIND_FIRST_EX_LARGE_FETCH)};
    if (guard.get() == INVALID_HANDLE_VALUE) {
        const DWORD lastErr{::GetLastError()};
        if (lastErr == ERROR_FILE_NOT_FOUND) {
            return FileError::Ok;
        }
        return mapWin32Error(lastErr);
    }

    do {
        const wchar_t* nameW{ffd.cFileName};
        if ((nameW[0] == L'.' && nameW[1] == L'\0') ||
            (nameW[0] == L'.' && nameW[1] == L'.' && nameW[2] == L'\0')) {
            continue;
        }

        const bool isReparse{(ffd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0U};
        if (isReparse && symlinks == SymlinkPolicy::Skip) {
            continue;
        }

        DirEntry entry{};
        entry.name = wideToUtf8(nameW);
        if (entry.name.empty()) {
            continue;
        }

        const bool isDir{(ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0U};
        entry.stat.isDirectory = isDir;
        if (!isDir) {
            entry.stat.sizeBytes =
                (static_cast<std::uint64_t>(ffd.nFileSizeHigh) << 32U) |
                static_cast<std::uint64_t>(ffd.nFileSizeLow);
        }
        entry.stat.mtimeMs = fileTimeToEpochMs(ffd.ftLastWriteTime);
        outEntries.push_back(std::move(entry));
    } while (::FindNextFileW(guard.get(), &ffd) != 0);
#else
    const std::string dirStr{dirPath};
    struct stat rootSt{};
    if (::stat(dirStr.c_str(), &rootSt) != 0) {
        return mapErrno(errno);
    }
    if (!S_ISDIR(rootSt.st_mode)) {
        return FileError::InvalidPath;
    }

    const PosixDirGuard guard{::opendir(dirStr.c_str())};
    if (guard.get() == nullptr) {
        return mapErrno(errno);
    }

    const int dfd{::dirfd(guard.get())};
    while (struct dirent* ent{::readdir(guard.get())}) {
        const std::string_view name{ent->d_name};
        if (name == "." || name == "..") {
            continue;
        }

        struct stat st{};
        if (::fstatat(dfd, ent->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0) {
            continue;
        }
        if (S_ISLNK(st.st_mode)) {
            if (symlinks == SymlinkPolicy::Skip) {
                continue;
            }
            if (::fstatat(dfd, ent->d_name, &st, 0) != 0) {
                continue;
            }
        }

        DirEntry entry{};
        entry.name = std::string{name};
        entry.stat.isDirectory = S_ISDIR(st.st_mode);
        if (!entry.stat.isDirectory && st.st_size > 0) {
            entry.stat.sizeBytes = static_cast<std::uint64_t>(st.st_size);
        }
        entry.stat.mtimeMs = static_cast<std::int64_t>(st.st_mtime) * 1000;
        entry.stat.deviceId = static_cast<std::uint64_t>(st.st_dev);
        entry.stat.fileId = static_cast<std::uint64_t>(st.st_ino);
        outEntries.push_back(std::move(entry));
    }
#endif

    if (order == ListOrder::Sorted) {
        std::sort(outEntries.begin(), outEntries.end(),
                  [](const DirEntry& a, const DirEntry& b) {
                      return a.name < b.name;
                  });
    }
    return FileError::Ok;
}

FileError LocalFileSystem::resolveDeviceRoot(std::string_view path,
                                             DeviceRootInfo& outInfo) const {
    if (!hasValidRawPath(path)) {
        return FileError::InvalidPath;
    }

#if defined(_WIN32)
    if (tryParseUncShare(path, outInfo)) {
        return FileError::Ok;
    }

    const fs::path fpath{toFsPath(path)};
    wchar_t volBuf[MAX_PATH]{};
    if (::GetVolumePathNameW(fpath.c_str(), volBuf, static_cast<DWORD>(MAX_PATH)) == 0) {
        outInfo = DeviceRootInfo{"default", StorageKind::Unknown};
        return FileError::Ok;
    }

    const std::wstring volW{volBuf};
    std::string volUtf8{wideToUtf8(volBuf)};
    for (char& ch : volUtf8) {
        if (ch == '\\') {
            ch = '/';
        }
    }
    outInfo.deviceId = "vol:" + volUtf8;

    const UINT driveType{::GetDriveTypeW(volBuf)};
    if (driveType == DRIVE_REMOTE) {
        outInfo.storageKind = StorageKind::NetworkShare;
    } else if (driveType == DRIVE_FIXED) {
        outInfo.storageKind = queryWinSeekPenalty(volW);
    } else {
        outInfo.storageKind = StorageKind::Unknown;
    }
    return FileError::Ok;
#else
    const std::string pathStr{path};
    struct stat st{};
    if (::stat(pathStr.c_str(), &st) != 0) {
        return mapErrno(errno);
    }
    outInfo.deviceId = "dev:" + std::to_string(static_cast<std::uint64_t>(st.st_dev));
    outInfo.storageKind = StorageKind::Unknown;
#if defined(__linux__)
    struct statfs sfs{};
    if (::statfs(pathStr.c_str(), &sfs) == 0) {
        const std::uint64_t magic{static_cast<std::uint64_t>(sfs.f_type)};
        if (magic == 0x6969ULL || magic == 0x517BULL ||
            magic == 0xFF534D42ULL || magic == 0x65735546ULL) {
            outInfo.storageKind = StorageKind::NetworkShare;
        }
    }
#endif
    return FileError::Ok;
#endif
}

} // namespace tfm::file
