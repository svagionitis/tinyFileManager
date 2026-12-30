/// @file SubtitleArchive.h
/// @brief Zero-Qt multi-entry ZIP/RAR/7z subtitle archive sniffing, ranking, and safe extraction.
#pragma once

#include <cstddef>
#include <cstdint>

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace tfm::scraper {

/// @enum ArchiveKind
/// @brief Container format detected from magic bytes.
enum class ArchiveKind : std::uint8_t {
    PlainText = 0U, ///< Not a recognized archive (plain .srt/.vtt/.ass).
    Zip,            ///< PKZIP archive (in-process multi-entry via ZipInflate).
    Rar,            ///< RAR v4/v5 archive (external argv-only extractor).
    SevenZ          ///< 7-Zip archive (in-process via SevenZDecode; external 7z fallback).
};

/// @struct ArchiveEntry
/// @brief Metadata for one entry inside a subtitle archive.
struct ArchiveEntry final {
    std::size_t index{0U};           ///< 0-based index in archive.
    std::string name{};              ///< Entry path/name inside archive.
    std::size_t localOffset{0U};     ///< Byte offset of PKZIP local header (ZIP only).
    std::uint16_t method{0U};        ///< Compression method (0=stored, 8=deflate).
    std::uint32_t compSize{0U};      ///< Compressed byte count.
    std::uint32_t uncompSize{0U};    ///< Declared uncompressed byte count.
    bool encrypted{false};           ///< True when encryption flag is set.
    bool isSubtitle{false};          ///< True for .srt/.ass/.ssa/.vtt/.sub extensions.
};

/// @struct ArchiveSelectQuery
/// @brief Context used to rank entries inside multi-entry season-pack archives.
struct ArchiveSelectQuery final {
    std::string_view videoName{};   ///< Optional video filename/stem for token matching.
    std::uint16_t season{0U};       ///< Optional TV season (0 if movie).
    std::uint16_t episode{0U};      ///< Optional TV episode (0 if movie).
    std::string_view language{};    ///< Optional ISO language hint (e.g. "en", "el").
};

/// @brief Callback seam for invoking external archive tools (7z / unrar) with argv only.
/// @return True iff command succeeded with exit code 0 and stdout <= maxOutBytes.
using ArchiveExecFn = std::function<bool(const std::vector<std::string>& argv,
                                         std::size_t maxOutBytes,
                                         std::string& outStdout)>;

/// @brief Sniff archive format from magic bytes (zero-heap, noexcept).
[[nodiscard]] ArchiveKind sniffArchiveKind(std::string_view rawBytes) noexcept;

/// @brief Reject traversal (".."), leading slash/backslash, drive letters, and NUL bytes.
[[nodiscard]] bool isSafeArchiveEntry(std::string_view name) noexcept;

/// @brief Check whether entry name has a supported subtitle extension (zero-heap, noexcept).
[[nodiscard]] bool isSubtitleFileName(std::string_view name) noexcept;

/// @brief List up to 256 safe, unencrypted entries from a PKZIP archive (<= 16 MiB).
[[nodiscard]] bool listZipEntries(std::string_view rawBytes,
                                  std::vector<ArchiveEntry>& outEntries);

/// @brief Pick the best subtitle entry index from entries (-1 if none eligible).
[[nodiscard]] std::int32_t selectBestEntry(const std::vector<ArchiveEntry>& entries,
                                           const ArchiveSelectQuery& query) noexcept;

/// @brief Extract one selected PKZIP entry safely (stored or deflate, <= maxOutBytes, 0 NULs).
[[nodiscard]] bool extractZipEntry(std::string_view rawBytes,
                                   const ArchiveEntry& entry,
                                   std::size_t maxOutBytes,
                                   std::string& outText);

/// @brief Extract the best matching subtitle from a multi-entry PKZIP archive.
[[nodiscard]] bool extractBestZipSub(std::string_view rawBytes,
                                     const ArchiveSelectQuery& query,
                                     std::size_t maxOutBytes,
                                     std::string& outText,
                                     std::string* outEntryName = nullptr);

/// @brief Build safe argv-only command list for extracting a RAR/7z entry to stdout.
[[nodiscard]] std::vector<std::string> buildExtExtractArgv(ArchiveKind kind,
                                                           std::string_view toolPath,
                                                           std::string_view archivePath,
                                                           std::string_view entryName);

/// @brief Extract a RAR/7z entry via an argv-only runner seam (never uses a shell).
[[nodiscard]] bool extractWithExtTool(ArchiveKind kind,
                                      std::string_view toolPath,
                                      std::string_view archivePath,
                                      std::string_view entryName,
                                      std::size_t maxOutBytes,
                                      const ArchiveExecFn& execFn,
                                      std::string& outText);

} // namespace tfm::scraper
