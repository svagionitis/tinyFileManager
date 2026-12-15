/// @file CatalogExporter.h
/// @brief Pure C++17 catalog exporter supporting CSV, HTML, Markdown, JSON, and custom templates.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "FileScanner.h"
#include "FileTypes.h"
#include "IFileSystem.h"
#include "MediaEntities.h"

namespace tfm::media {

/// @enum ExportFormat
/// @brief Output format and context-aware escaping mode for CatalogExporter.
enum class ExportFormat : std::uint8_t {
    Csv = 0U,
    Html,
    Markdown,
    Json,
    CustomTemplate
};

/// @enum ExportCatalogKind
/// @brief Media or generic file catalog category being exported.
enum class ExportCatalogKind : std::uint8_t {
    Movies = 0U,
    TvShows,
    Music,
    Files
};

/// @struct ExportRow
/// @brief Unified flat catalog row normalized across Movies, TV Shows, Music, and Files.
struct ExportRow final {
    std::string title{};
    std::string year{};
    std::string secondary{}; ///< Director, Artist, Show status, or file extension.
    std::string tertiary{};  ///< Album, Season/Episode summary, or MediaFileKind.
    std::string genres{};
    std::string tags{};
    std::string rating{};
    std::string watched{};
    std::string duration{};
    std::uint64_t sizeBytes{0U};
    std::string path{};
    std::string badges{};
};

/// @struct ExportTemplate
/// @brief Customizable header/row/footer template using linear `${token}` substitution.
struct ExportTemplate final {
    std::string header{};
    std::string row{};
    std::string footer{};
    ExportFormat escapeFormat{ExportFormat::Markdown};
};

/// @struct ExportOptions
/// @brief Configuration for CatalogExporter::render() and exportToFile().
struct ExportOptions final {
    ExportFormat format{ExportFormat::Csv};
    ExportCatalogKind catalogKind{ExportCatalogKind::Movies};
    std::string documentTitle{"tinyFileManager Catalog"};
    ExportTemplate customTemplate{};
    bool guardCsvFormula{true};
};

/// @class CatalogExporter
/// @brief Renders filtered media/file catalogs to CSV, HTML, Markdown, JSON, or custom templates
///        with strict XSS, CSV formula-injection, and RFC 8259 JSON escaping.
class CatalogExporter final {
public:
    static constexpr std::size_t kMaxTemplateBytes{64U * 1024U};

    /// @brief Parse an ASCII format slug (`csv`, `html`, `md`, `markdown`, `json`, `custom`).
    /// @details Zero heap allocations (CERT ERR55-CPP).
    /// @param[in] slug Input format token.
    /// @param[out] outFmt Populated when parsing succeeds.
    /// @return True if slug matched a known ExportFormat.
    [[nodiscard]] static bool parseFormat(std::string_view slug, ExportFormat& outFmt) noexcept;

    /// @brief Check whether a CSV cell requires RFC 4180 quoting or formula neutralization.
    /// @details Zero heap allocations (CERT ERR55-CPP).
    /// @param[in] text Cell text.
    /// @param[in] guardFormula When true, leading `=`, `+`, `-`, `@`, `\t`, `\r` trigger quoting.
    /// @return True if quoting/escaping is required.
    [[nodiscard]] static bool needsCsvQuoting(std::string_view text,
                                              bool guardFormula = true) noexcept;

    /// @brief Escape a single cell for RFC 4180 CSV with optional OWASP formula guard.
    [[nodiscard]] static std::string escapeCsv(std::string_view text, bool guardFormula = true);

    /// @brief Escape text for safe HTML content/attribute emission (`&`, `<`, `>`, `"`, `'`).
    [[nodiscard]] static std::string escapeHtml(std::string_view text);

    /// @brief Escape text for GitHub-Flavored Markdown table cells (`|`, `\`, newlines).
    [[nodiscard]] static std::string escapeMarkdown(std::string_view text);

    /// @brief Escape text for RFC 8259 JSON string literals (quotes, slashes, control bytes).
    [[nodiscard]] static std::string escapeJson(std::string_view text);

    /// @brief Convert Movie entities into normalized ExportRow records.
    [[nodiscard]] static std::vector<ExportRow> fromMovies(const std::vector<Movie>& movies);

    /// @brief Convert TvShow entities into normalized ExportRow records.
    [[nodiscard]] static std::vector<ExportRow> fromShows(const std::vector<TvShow>& shows);

    /// @brief Convert Song entities into normalized ExportRow records.
    [[nodiscard]] static std::vector<ExportRow> fromSongs(const std::vector<Song>& songs);

    /// @brief Convert ScannedEntry file records into normalized ExportRow records.
    [[nodiscard]] static std::vector<ExportRow> fromFiles(
        const std::vector<tfm::file::ScannedEntry>& entries);

    /// @brief Render catalog rows into a UTF-8 output string according to opts.
    /// @param[in] rows Normalized rows to export.
    /// @param[in] opts Format, title, and optional custom template configuration.
    /// @param[out] outText Cleared and populated on success.
    /// @return True on success; false if custom template exceeds kMaxTemplateBytes or is empty.
    [[nodiscard]] static bool render(const std::vector<ExportRow>& rows,
                                     const ExportOptions& opts,
                                     std::string& outText);

    /// @brief Render and atomically write a catalog export to outPath via IFileSystem.
    /// @param[in,out] fs Filesystem seam.
    /// @param[in] outPath Destination file path.
    /// @param[in] rows Normalized rows to export.
    /// @param[in] opts Format and template options.
    /// @return FileError::Ok on success, or an error code on invalid template/path/I/O failure.
    [[nodiscard]] static tfm::file::FileError exportToFile(tfm::file::IFileSystem& fs,
                                                           std::string_view outPath,
                                                           const std::vector<ExportRow>& rows,
                                                           const ExportOptions& opts);
};

} // namespace tfm::media
