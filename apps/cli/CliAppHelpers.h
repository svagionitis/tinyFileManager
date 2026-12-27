/// @file CliAppHelpers.h
/// @brief Private inline helpers shared across CliApp command-group translation units.
#pragma once

#include <cstdint>

#include <string_view>
#include <vector>

#include "CliTypes.h"
#include "DataSourceRegistry.h"

namespace tfm::cli {

/// @brief Convert LibraryKind to its canonical lowercase CLI label.
[[nodiscard]] inline std::string_view libraryKindLabel(LibraryKind kind) noexcept {
    switch (kind) {
        case LibraryKind::Files:
            return "files";
        case LibraryKind::Movies:
            return "movies";
        case LibraryKind::TvShows:
            return "tvshows";
        case LibraryKind::Music:
            return "music";
    }
    return "files";
}

/// @brief Map CLI LibraryKind to MediaCore DataSourceKind.
[[nodiscard]] inline tfm::media::DataSourceKind toDataSourceKind(LibraryKind kind) noexcept {
    switch (kind) {
        case LibraryKind::Files:
            return tfm::media::DataSourceKind::GenericFiles;
        case LibraryKind::Movies:
            return tfm::media::DataSourceKind::Movies;
        case LibraryKind::TvShows:
            return tfm::media::DataSourceKind::TvShows;
        case LibraryKind::Music:
            return tfm::media::DataSourceKind::Music;
    }
    return tfm::media::DataSourceKind::GenericFiles;
}

/// @brief Convert MediaCore DataSourceKind to its canonical lowercase label.
[[nodiscard]] inline std::string_view dataSourceKindStr(tfm::media::DataSourceKind kind) noexcept {
    switch (kind) {
        case tfm::media::DataSourceKind::GenericFiles:
            return "files";
        case tfm::media::DataSourceKind::Movies:
            return "movies";
        case tfm::media::DataSourceKind::TvShows:
            return "tvshows";
        case tfm::media::DataSourceKind::Music:
            return "music";
    }
    return "files";
}

/// @brief Copy a UTF-8 string view into a byte vector.
[[nodiscard]] inline std::vector<std::uint8_t> strToBytes(std::string_view s) {
    std::vector<std::uint8_t> out{};
    out.reserve(s.size());
    for (const char ch : s) {
        out.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return out;
}

} // namespace tfm::cli
