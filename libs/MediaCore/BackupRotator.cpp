/// @file BackupRotator.cpp
/// @brief Implementation of rolling atomic catalog backup rotation.
#include "BackupRotator.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "ICatalogStore.h"
#include "SqliteCatalogStore.h"

namespace tfm::media {

namespace {

std::string_view baseFileName(std::string_view path) noexcept {
    const std::size_t pos{path.find_last_of("/\\")};
    if (pos == std::string_view::npos) {
        return path;
    }
    return path.substr(pos + 1U);
}

std::string joinDir(std::string_view dir, std::string_view name) {
    std::string out{dir};
    if (!out.empty() && out.back() != '/' && out.back() != '\\') {
        out.push_back('/');
    }
    out.append(name);
    return out;
}

} // namespace

tfm::file::FileError BackupRotator::rotate(tfm::file::IFileSystem& fs,
                                           std::string_view filePath,
                                           std::string_view backupDir,
                                           std::size_t maxBackups) {
    if (maxBackups == 0U || filePath.empty() || backupDir.empty()) {
        return tfm::file::FileError::Ok;
    }
    if (!fs.exists(filePath)) {
        return tfm::file::FileError::Ok;
    }

    const std::string_view base{baseFileName(filePath)};
    if (base.empty()) {
        return tfm::file::FileError::InvalidPath;
    }

    const tfm::file::FileError dirErr{fs.createDirs(backupDir)};
    if (dirErr != tfm::file::FileError::Ok) {
        return dirErr;
    }

    std::vector<std::uint8_t> bytes{};
    const tfm::file::FileError readErr{fs.readBytes(filePath, bytes)};
    if (readErr != tfm::file::FileError::Ok) {
        return readErr;
    }

    // Shift existing .bak.(N-1) -> .bak.N down to .bak.1 -> .bak.2.
    for (std::size_t idx{maxBackups}; idx >= 2U; --idx) {
        const std::string src{
            joinDir(backupDir, std::string{base} + ".bak." + std::to_string(idx - 1U))};
        const std::string dst{
            joinDir(backupDir, std::string{base} + ".bak." + std::to_string(idx))};
        if (fs.exists(src)) {
            if (fs.exists(dst)) {
                static_cast<void>(fs.removeFile(dst));
            }
            const tfm::file::FileError mvErr{fs.renameFile(src, dst)};
            if (mvErr != tfm::file::FileError::Ok) {
                return mvErr;
            }
        }
    }

    const std::string newest{joinDir(backupDir, std::string{base} + ".bak.1")};
    return fs.writeAtomic(newest, bytes);
}

tfm::file::FileError BackupRotator::rotateSqlite(tfm::file::IFileSystem& fs,
                                                 const SqliteCatalogStore& store,
                                                 std::string_view dbPath,
                                                 std::string_view backupDir,
                                                 std::size_t maxBackups) {
    if (maxBackups == 0U || dbPath.empty() || backupDir.empty()) {
        return tfm::file::FileError::Ok;
    }
    if (!store.isOpen()) {
        return tfm::file::FileError::IoError;
    }

    const std::string_view base{baseFileName(dbPath)};
    if (base.empty()) {
        return tfm::file::FileError::InvalidPath;
    }

    const tfm::file::FileError dirErr{fs.createDirs(backupDir)};
    if (dirErr != tfm::file::FileError::Ok) {
        return dirErr;
    }

    const std::string tmpPath{joinDir(backupDir, std::string{base} + ".bak.tmp")};
    if (fs.exists(tmpPath)) {
        static_cast<void>(fs.removeFile(tmpPath));
    }
    if (store.backupTo(tmpPath) != CatalogError::Ok) {
        static_cast<void>(fs.removeFile(tmpPath));
        return tfm::file::FileError::IoError;
    }

    const tfm::file::FileError syncErr{fs.syncFile(tmpPath)};
    if (syncErr != tfm::file::FileError::Ok) {
        static_cast<void>(fs.removeFile(tmpPath));
        return syncErr;
    }

    for (std::size_t idx{maxBackups}; idx >= 2U; --idx) {
        const std::string src{
            joinDir(backupDir, std::string{base} + ".bak." + std::to_string(idx - 1U))};
        const std::string dst{
            joinDir(backupDir, std::string{base} + ".bak." + std::to_string(idx))};
        if (fs.exists(src)) {
            if (fs.exists(dst)) {
                static_cast<void>(fs.removeFile(dst));
            }
            const tfm::file::FileError mvErr{fs.renameFile(src, dst)};
            if (mvErr != tfm::file::FileError::Ok) {
                static_cast<void>(fs.removeFile(tmpPath));
                return mvErr;
            }
        }
    }

    const std::string newest{joinDir(backupDir, std::string{base} + ".bak.1")};
    const tfm::file::FileError mvErr{fs.renameFile(tmpPath, newest)};
    if (mvErr != tfm::file::FileError::Ok) {
        static_cast<void>(fs.removeFile(tmpPath));
        return mvErr;
    }
    return tfm::file::FileError::Ok;
}

} // namespace tfm::media
