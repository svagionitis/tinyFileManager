/// @file FileManagerControllerHelpers.h
/// @brief Internal path helper shared across FileManagerController translation units.
#pragma once

#include <string>

namespace tfm::qt {

/// @brief Join a root directory path and relative path using forward slash when needed.
/// @param[in] root Root directory path.
/// @param[in] rel Relative path component.
/// @return Combined path string, or rel when root or rel is empty.
[[nodiscard]] inline std::string joinRootRel(const std::string& root, const std::string& rel)
{
    if (root.empty() || rel.empty()) {
        return rel;
    }
    if ((root.back() == '/') || (root.back() == '\\')) {
        return root + rel;
    }
    return root + "/" + rel;
}

} // namespace tfm::qt
