/// @file CatalogSnapshotCodec.h
/// @brief Versioned, SHA-256-verified per-source scan catalog snapshot persistence.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string_view>
#include <vector>

#include "FileScanner.h"
#include "FileTypes.h"
#include "IFileSystem.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"

namespace tfm::media {

/// @struct SourceCatalogSnapshot
/// @brief Complete persisted scan state for a single configured DataSource.
struct SourceCatalogSnapshot final {
    MediaId sourceId{};
    DataSourceKind kind{DataSourceKind::GenericFiles};
    std::int64_t savedEpochMs{0};
    std::vector<tfm::file::ScannedEntry> files{};
    std::vector<Movie> movies{};
    std::vector<TvShow> shows{};
    std::vector<Song> songs{};
};

/// @class CatalogSnapshotCodec
/// @brief Encodes, verifies, and atomically persists SourceCatalogSnapshot records
///        in the `TFMSNAP1` binary format with trailing SHA-256 integrity checks.
class CatalogSnapshotCodec final {
public:
    static constexpr std::uint32_t kFormatVersion{3U};
    static constexpr std::size_t kMaxEntries{1000000U};
    static constexpr std::size_t kMaxStringBytes{65536U};
    static constexpr std::size_t kMaxStreamsPerKind{64U};

    /// @brief Serialize a SourceCatalogSnapshot into versioned bytes with trailing SHA-256.
    /// @param[in] snap Snapshot to serialize.
    /// @param[out] outBytes Cleared and populated on success.
    /// @return True on success.
    [[nodiscard]] static bool encode(const SourceCatalogSnapshot& snap,
                                     std::vector<std::uint8_t>& outBytes);

    /// @brief Verify SHA-256 integrity and decode a SourceCatalogSnapshot from raw bytes.
    /// @param[in] bytes Raw `TFMSNAP1` payload.
    /// @param[out] outSnap Populated on success.
    /// @return True if magic, version, checksum, and bounds all pass.
    [[nodiscard]] static bool decode(const std::vector<std::uint8_t>& bytes,
                                     SourceCatalogSnapshot& outSnap);

    /// @brief Atomically persist a snapshot to disk via IFileSystem::writeAtomic().
    /// @param[in,out] fs Filesystem seam.
    /// @param[in] filePath Destination snapshot path.
    /// @param[in] snap Snapshot to persist.
    /// @return FileError::Ok on success, or an error code on failure.
    [[nodiscard]] static tfm::file::FileError save(tfm::file::IFileSystem& fs,
                                                   std::string_view filePath,
                                                   const SourceCatalogSnapshot& snap);

    /// @brief Load and verify a snapshot from disk via IFileSystem.
    /// @param[in] fs Filesystem seam.
    /// @param[in] filePath Snapshot file path.
    /// @param[out] outSnap Populated on FileError::Ok.
    /// @return FileError::Ok, FileError::NotFound if absent, or FileError::IoError if corrupt.
    [[nodiscard]] static tfm::file::FileError load(const tfm::file::IFileSystem& fs,
                                                   std::string_view filePath,
                                                   SourceCatalogSnapshot& outSnap);

    /// @brief Merge freshly scanned movies with a prior snapshot, preserving user-edited
    ///        watched state, playCount, tags, genres, and ratings for unchanged files.
    /// @param[in] prior Previously persisted movies for the same source.
    /// @param[in,out] scanned Newly scanned movies updated in place.
    static void mergeMovies(const std::vector<Movie>& prior, std::vector<Movie>& scanned);

    /// @brief Merge freshly scanned TV shows with a prior snapshot, preserving show tags,
    ///        genres, ratings, and per-episode watched state and rating.
    /// @param[in] prior Previously persisted TV shows for the same source.
    /// @param[in,out] scanned Newly scanned TV shows updated in place.
    static void mergeShows(const std::vector<TvShow>& prior, std::vector<TvShow>& scanned);

    /// @brief Merge freshly scanned songs with a prior snapshot, preserving playCount,
    ///        genres, tags, and rating.
    /// @param[in] prior Previously persisted songs for the same source.
    /// @param[in,out] scanned Newly scanned songs updated in place.
    static void mergeSongs(const std::vector<Song>& prior, std::vector<Song>& scanned);
};

} // namespace tfm::media
