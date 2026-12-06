/// @file FileTypes.cpp
/// @brief Implementation of FileCore error formatting helpers.
#include "FileTypes.h"

#include <string_view>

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
    }
    return "Unknown";
}

} // namespace tfm::file
