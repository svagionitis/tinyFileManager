/// @file OsTrash.cpp
/// @brief Implementation of cross-platform OS Recycle Bin / FreeDesktop Trash 1.0 helper.
#include "OsTrash.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <ctime>

#include <array>
#include <string>
#include <string_view>
#include <vector>

#include "AsciiUtils.h"
#include "IFileSystem.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace tfm::file {

namespace {

[[nodiscard]] bool hasUnsafeTrashPath(std::string_view path) noexcept {
    if (path.empty()) {
        return true;
    }
    for (const char ch : path) {
        if (ch == '\0') {
            return true;
        }
    }

    // Reject '..' traversal path components without using regex.
    std::size_t segStart{0U};
    while (segStart <= path.size()) {
        const std::size_t slash{path.find_first_of("/\\", segStart)};
        const std::size_t segEnd{(slash == std::string_view::npos) ? path.size() : slash};
        const std::string_view seg{path.substr(segStart, segEnd - segStart)};
        if (seg == "..") {
            return true;
        }
        if (slash == std::string_view::npos) {
            break;
        }
        segStart = slash + 1U;
    }
    return false;
}

[[nodiscard]] std::string_view baseNameOf(std::string_view path) noexcept {
    while ((path.size() > 1U) && ((path.back() == '/') || (path.back() == '\\'))) {
        path.remove_suffix(1U);
    }
    const std::size_t slash{path.find_last_of("/\\")};
    if (slash == std::string_view::npos) {
        return path;
    }
    return path.substr(slash + 1U);
}

[[nodiscard]] std::string joinTrashPath(std::string_view dir, std::string_view leaf) {
    std::string out{dir};
    while (!out.empty() && ((out.back() == '/') || (out.back() == '\\'))) {
        out.pop_back();
    }
    out.push_back('/');
    out.append(leaf);
    return out;
}

[[nodiscard]] std::vector<std::uint8_t> toBytes(std::string_view text) {
    std::vector<std::uint8_t> out{};
    out.reserve(text.size());
    for (const char ch : text) {
        out.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return out;
}

[[nodiscard]] bool isUnreservedUriByte(char ch) noexcept {
    return isAsciiAlpha(ch) || isAsciiDigit(ch) ||
           (ch == '-') || (ch == '_') || (ch == '.') || (ch == '~') || (ch == '/');
}

#ifdef _WIN32
[[nodiscard]] FileError moveToWin32Trash(std::string_view path) {
    if (hasUnsafeTrashPath(path)) {
        return FileError::InvalidPath;
    }

    std::string norm{path};
    for (char& ch : norm) {
        if (ch == '/') {
            ch = '\\';
        }
    }

    const int wideLen{MultiByteToWideChar(
        CP_UTF8, 0, norm.data(), static_cast<int>(norm.size()), nullptr, 0)};
    if (wideLen <= 0) {
        return FileError::InvalidPath;
    }

    // SHFileOperationW requires a double-NUL-terminated UTF-16 buffer.
    std::wstring wide(static_cast<std::size_t>(wideLen) + 2U, L'\0');
    const int converted{MultiByteToWideChar(
        CP_UTF8, 0, norm.data(), static_cast<int>(norm.size()), wide.data(), wideLen)};
    if (converted <= 0) {
        return FileError::InvalidPath;
    }

    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = wide.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;

    const int rc{SHFileOperationW(&op)};
    if ((rc != 0) || (op.fAnyOperationsAborted != FALSE)) {
        return FileError::IoError;
    }
    return FileError::Ok;
}
#endif

} // namespace

std::string OsTrash::percentEncodePath(std::string_view path) {
    static constexpr std::array<char, 16U> kHex{
        '0', '1', '2', '3', '4', '5', '6', '7',
        '8', '9', 'A', 'B', 'C', 'D', 'E', 'F'};

    std::string out{};
    out.reserve(path.size());
    for (const char ch : path) {
        if (isUnreservedUriByte(ch)) {
            out.push_back(ch);
            continue;
        }
        const std::uint8_t byte{static_cast<std::uint8_t>(static_cast<unsigned char>(ch))};
        out.push_back('%');
        out.push_back(kHex[(byte >> 4U) & 0x0FU]);
        out.push_back(kHex[byte & 0x0FU]);
    }
    return out;
}

std::string OsTrash::formatUtcNow() {
    const std::time_t now{std::time(nullptr)};
    std::tm utc{};
#ifdef _WIN32
    if (gmtime_s(&utc, &now) != 0) {
        return "1970-01-01T00:00:00";
    }
#else
    if (gmtime_r(&now, &utc) == nullptr) {
        return "1970-01-01T00:00:00";
    }
#endif
    std::array<char, 32U> buf{};
    const std::size_t n{std::strftime(buf.data(), buf.size(), "%Y-%m-%dT%H:%M:%S", &utc)};
    return (n > 0U) ? std::string{buf.data(), n} : std::string{"1970-01-01T00:00:00"};
}

FileError OsTrash::moveToXdgTrash(IFileSystem& fs,
                                  std::string_view trashRoot,
                                  std::string_view sourcePath,
                                  std::string_view isoTimestamp) {
    if (hasUnsafeTrashPath(trashRoot) || hasUnsafeTrashPath(sourcePath)) {
        return FileError::InvalidPath;
    }
    if (!fs.exists(sourcePath)) {
        return FileError::NotFound;
    }

    const std::string filesDir{joinTrashPath(trashRoot, "files")};
    const std::string infoDir{joinTrashPath(trashRoot, "info")};
    FileError err{fs.createDirs(filesDir)};
    if (err != FileError::Ok) {
        return err;
    }
    err = fs.createDirs(infoDir);
    if (err != FileError::Ok) {
        return err;
    }

    const std::string_view base{baseNameOf(sourcePath)};
    if (base.empty() || (base == ".") || (base == "/")) {
        return FileError::InvalidPath;
    }

    // Reserve a collision-free name across both files/ and info/.
    std::string chosenName{};
    std::string destFile{};
    std::string infoFile{};
    for (std::size_t attempt{0U}; attempt <= kMaxCollisionTries; ++attempt) {
        chosenName = (attempt == 0U)
                         ? std::string{base}
                         : (std::string{base} + "_" + std::to_string(attempt));
        destFile = joinTrashPath(filesDir, chosenName);
        infoFile = joinTrashPath(infoDir, chosenName + ".trashinfo");
        if (!fs.exists(destFile) && !fs.exists(infoFile)) {
            break;
        }
        chosenName.clear();
    }
    if (chosenName.empty()) {
        return FileError::AlreadyExists;
    }

    std::string meta{"[Trash Info]\nPath="};
    meta.append(percentEncodePath(sourcePath));
    meta.append("\nDeletionDate=");
    meta.append(isoTimestamp.empty() ? formatUtcNow() : std::string{isoTimestamp});
    meta.push_back('\n');

    err = fs.writeAtomic(infoFile, toBytes(meta));
    if (err != FileError::Ok) {
        return err;
    }

    err = fs.renameFile(sourcePath, destFile);
    if (err != FileError::Ok) {
        (void)fs.removeFile(infoFile);
        return err;
    }
    return FileError::Ok;
}

FileError OsTrash::moveToOsTrash(IFileSystem& fs, std::string_view path) {
#ifdef _WIN32
    (void)fs;
    return moveToWin32Trash(path);
#else
    const char* xdg{std::getenv("XDG_DATA_HOME")};
    std::string trashRoot{};
    if ((xdg != nullptr) && (xdg[0] != '\0')) {
        trashRoot = joinTrashPath(xdg, "Trash");
    } else {
        const char* home{std::getenv("HOME")};
        if ((home == nullptr) || (home[0] == '\0')) {
            return FileError::IoError;
        }
        trashRoot = joinTrashPath(home, ".local/share/Trash");
    }
    return moveToXdgTrash(fs, trashRoot, path, formatUtcNow());
#endif
}

} // namespace tfm::file
