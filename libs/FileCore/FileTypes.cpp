/// @file FileTypes.cpp
/// @brief Implementation of FileCore error formatting helpers.
#include "FileTypes.h"

#include <string_view>

#include "AsciiUtils.h"

namespace tfm::file {

std::string_view fileErrorName(FileError err) noexcept {
    switch (err) {
        case FileError::Ok:
            return "Ok";
        case FileError::NotFound:
            return "NotFound";
        case FileError::PermissionDenied:
            return "PermissionDenied";
        case FileError::AlreadyExists:
            return "AlreadyExists";
        case FileError::InvalidPath:
            return "InvalidPath";
        case FileError::IoError:
            return "IoError";
        case FileError::SyncFailed:
            return "SyncFailed";
    }
    return "Unknown";
}

std::string_view storageKindName(StorageKind kind) noexcept {
    switch (kind) {
        case StorageKind::Unknown:
            return "Unknown";
        case StorageKind::LocalSsd:
            return "LocalSsd";
        case StorageKind::LocalHdd:
            return "LocalHdd";
        case StorageKind::NetworkShare:
            return "NetworkShare";
    }
    return "Unknown";
}

std::string_view compareStrategyName(ExactCompareStrategy strategy) noexcept {
    switch (strategy) {
        case ExactCompareStrategy::DirectByteByByte:
            return "byte";
        case ExactCompareStrategy::HashThenByteVerify:
            return "hash-verify";
        case ExactCompareStrategy::HashOnly:
            return "hash";
    }
    return "byte";
}

bool parseCompareStrategy(std::string_view text,
                          ExactCompareStrategy& outStrategy) noexcept {
    if (equalsIgnoreCase(text, "byte")) {
        outStrategy = ExactCompareStrategy::DirectByteByByte;
        return true;
    }
    if (equalsIgnoreCase(text, "hash-verify")) {
        outStrategy = ExactCompareStrategy::HashThenByteVerify;
        return true;
    }
    if (equalsIgnoreCase(text, "hash")) {
        outStrategy = ExactCompareStrategy::HashOnly;
        return true;
    }
    return false;
}

} // namespace tfm::file
