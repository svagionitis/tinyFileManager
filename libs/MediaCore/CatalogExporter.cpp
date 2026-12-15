/// @file CatalogExporter.cpp
/// @brief Implementation of zero-Qt CatalogExporter with XSS/CSV-injection/JSON escaping.
#include "CatalogExporter.h"

#include <cstddef>
#include <cstdint>

#include <cmath>
#include <string>
#include <string_view>
#include <vector>

#include "AsciiUtils.h"
#include "DisplayFormat.h"
#include "FileClassifier.h"
#include "MediaBadgeFormatter.h"

namespace tfm::media {

namespace {

[[nodiscard]] bool isFormulaLead(char ch) noexcept {
    return (ch == '=') || (ch == '+') || (ch == '-') || (ch == '@') || (ch == '\t') || (ch == '\r');
}

[[nodiscard]] std::string joinCsvTokens(const std::vector<std::string>& items) {
    std::string out{};
    for (std::size_t i{0U}; i < items.size(); ++i) {
        if (i > 0U) {
            out.append(", ");
        }
        out.append(items[i]);
    }
    return out;
}

[[nodiscard]] std::string formatTenths(float score) {
    const std::int32_t tenths{static_cast<std::int32_t>(std::lround(score * 10.0F))};
    const std::int32_t whole{tenths / 10};
    const std::int32_t frac{(tenths >= 0) ? (tenths % 10) : ((-tenths) % 10)};
    return std::to_string(whole) + "." + std::to_string(frac);
}

[[nodiscard]] std::string pickRatingText(const std::vector<RatingEntry>& ratings) {
    for (const RatingEntry& r : ratings) {
        if (r.isDefault && r.score.has_value()) {
            return formatTenths(r.score->value());
        }
    }
    for (const RatingEntry& r : ratings) {
        if (r.score.has_value()) {
            return formatTenths(r.score->value());
        }
    }
    return std::string{};
}

[[nodiscard]] std::string_view catalogKindSlug(ExportCatalogKind kind) noexcept {
    switch (kind) {
        case ExportCatalogKind::Movies:
            return "Movies";
        case ExportCatalogKind::TvShows:
            return "TV Shows";
        case ExportCatalogKind::Music:
            return "Music";
        case ExportCatalogKind::Files:
            return "Files";
    }
    return "Catalog";
}

[[nodiscard]] std::string escapeByFormat(std::string_view text,
                                         ExportFormat fmt,
                                         bool guardCsvFormula) {
    switch (fmt) {
        case ExportFormat::Csv:
            return CatalogExporter::escapeCsv(text, guardCsvFormula);
        case ExportFormat::Html:
            return CatalogExporter::escapeHtml(text);
        case ExportFormat::Markdown:
            return CatalogExporter::escapeMarkdown(text);
        case ExportFormat::Json:
            return CatalogExporter::escapeJson(text);
        case ExportFormat::CustomTemplate:
        default:
            return std::string{text};
    }
}

[[nodiscard]] std::string resolveToken(std::string_view token,
                                       const ExportRow* row,
                                       std::size_t rowIndex,
                                       std::size_t totalRows,
                                       const ExportOptions& opts) {
    if (token == "count") {
        return std::to_string(totalRows);
    }
    if (token == "catalog") {
        return std::string{catalogKindSlug(opts.catalogKind)};
    }
    if (token == "index") {
        return std::to_string(rowIndex + 1U);
    }
    if (row == nullptr) {
        return std::string{};
    }
    if (token == "title") {
        return row->title;
    }
    if (token == "year") {
        return row->year;
    }
    if (token == "secondary") {
        return row->secondary;
    }
    if (token == "tertiary") {
        return row->tertiary;
    }
    if (token == "genres") {
        return row->genres;
    }
    if (token == "tags") {
        return row->tags;
    }
    if (token == "rating") {
        return row->rating;
    }
    if (token == "watched") {
        return row->watched;
    }
    if (token == "duration") {
        return row->duration;
    }
    if (token == "size") {
        return tfm::file::formatFileSize(row->sizeBytes);
    }
    if (token == "path") {
        return row->path;
    }
    if (token == "badges") {
        return row->badges;
    }
    return std::string{};
}

void substituteTemplate(std::string_view tmpl,
                        const ExportRow* row,
                        std::size_t rowIndex,
                        std::size_t totalRows,
                        const ExportOptions& opts,
                        ExportFormat escFmt,
                        std::string& out) {
    std::size_t pos{0U};
    while (pos < tmpl.size()) {
        const std::size_t open{tmpl.find("${", pos)};
        if (open == std::string_view::npos) {
            out.append(tmpl.substr(pos));
            break;
        }
        out.append(tmpl.substr(pos, open - pos));
        const std::size_t close{tmpl.find('}', open + 2U)};
        if (close == std::string_view::npos) {
            out.append(tmpl.substr(open));
            break;
        }
        const std::string_view token{tmpl.substr(open + 2U, close - (open + 2U))};
        const std::string val{resolveToken(token, row, rowIndex, totalRows, opts)};
        out.append(escapeByFormat(val, escFmt, opts.guardCsvFormula));
        pos = close + 1U;
    }
}

void renderCsv(const std::vector<ExportRow>& rows, const ExportOptions& opts, std::string& out) {
    out.append("Title,Year,Secondary,Tertiary,Genres,Tags,Rating,Watched,Duration,SizeBytes,Path,Badges\n");
    for (const ExportRow& r : rows) {
        out.append(CatalogExporter::escapeCsv(r.title, opts.guardCsvFormula));
        out.push_back(',');
        out.append(CatalogExporter::escapeCsv(r.year, opts.guardCsvFormula));
        out.push_back(',');
        out.append(CatalogExporter::escapeCsv(r.secondary, opts.guardCsvFormula));
        out.push_back(',');
        out.append(CatalogExporter::escapeCsv(r.tertiary, opts.guardCsvFormula));
        out.push_back(',');
        out.append(CatalogExporter::escapeCsv(r.genres, opts.guardCsvFormula));
        out.push_back(',');
        out.append(CatalogExporter::escapeCsv(r.tags, opts.guardCsvFormula));
        out.push_back(',');
        out.append(CatalogExporter::escapeCsv(r.rating, opts.guardCsvFormula));
        out.push_back(',');
        out.append(CatalogExporter::escapeCsv(r.watched, opts.guardCsvFormula));
        out.push_back(',');
        out.append(CatalogExporter::escapeCsv(r.duration, opts.guardCsvFormula));
        out.push_back(',');
        out.append(std::to_string(r.sizeBytes));
        out.push_back(',');
        out.append(CatalogExporter::escapeCsv(r.path, opts.guardCsvFormula));
        out.push_back(',');
        out.append(CatalogExporter::escapeCsv(r.badges, opts.guardCsvFormula));
        out.push_back('\n');
    }
}

void renderHtml(const std::vector<ExportRow>& rows, const ExportOptions& opts, std::string& out) {
    out.append("<!DOCTYPE html>\n<html lang=\"en\"><head><meta charset=\"utf-8\"><title>");
    out.append(CatalogExporter::escapeHtml(opts.documentTitle));
    out.append("</title></head><body><h1>");
    out.append(CatalogExporter::escapeHtml(opts.documentTitle));
    out.append("</h1><table><thead><tr>"
               "<th>Title</th><th>Year</th><th>Genres</th><th>Rating</th>"
               "<th>Watched</th><th>Size</th><th>Path</th>"
               "</tr></thead><tbody>\n");
    for (const ExportRow& r : rows) {
        out.append("<tr><td>");
        out.append(CatalogExporter::escapeHtml(r.title));
        out.append("</td><td>");
        out.append(CatalogExporter::escapeHtml(r.year));
        out.append("</td><td>");
        out.append(CatalogExporter::escapeHtml(r.genres));
        out.append("</td><td>");
        out.append(CatalogExporter::escapeHtml(r.rating));
        out.append("</td><td>");
        out.append(CatalogExporter::escapeHtml(r.watched));
        out.append("</td><td>");
        out.append(CatalogExporter::escapeHtml(tfm::file::formatFileSize(r.sizeBytes)));
        out.append("</td><td>");
        out.append(CatalogExporter::escapeHtml(r.path));
        out.append("</td></tr>\n");
    }
    out.append("</tbody></table></body></html>\n");
}

void renderMarkdown(const std::vector<ExportRow>& rows,
                    const ExportOptions& opts,
                    std::string& out) {
    out.append("# ");
    out.append(CatalogExporter::escapeMarkdown(opts.documentTitle));
    out.append("\n\n| Title | Year | Genres | Rating | Watched | Size | Path |\n"
               "| :--- | :--- | :--- | :--- | :--- | :--- | :--- |\n");
    for (const ExportRow& r : rows) {
        out.append("| ");
        out.append(CatalogExporter::escapeMarkdown(r.title));
        out.append(" | ");
        out.append(CatalogExporter::escapeMarkdown(r.year));
        out.append(" | ");
        out.append(CatalogExporter::escapeMarkdown(r.genres));
        out.append(" | ");
        out.append(CatalogExporter::escapeMarkdown(r.rating));
        out.append(" | ");
        out.append(CatalogExporter::escapeMarkdown(r.watched));
        out.append(" | ");
        out.append(CatalogExporter::escapeMarkdown(tfm::file::formatFileSize(r.sizeBytes)));
        out.append(" | ");
        out.append(CatalogExporter::escapeMarkdown(r.path));
        out.append(" |\n");
    }
}

void renderJson(const std::vector<ExportRow>& rows, const ExportOptions& opts, std::string& out) {
    out.append("{\"catalog\":\"");
    out.append(CatalogExporter::escapeJson(catalogKindSlug(opts.catalogKind)));
    out.append("\",\"count\":");
    out.append(std::to_string(rows.size()));
    out.append(",\"items\":[");
    for (std::size_t i{0U}; i < rows.size(); ++i) {
        if (i > 0U) {
            out.push_back(',');
        }
        const ExportRow& r{rows[i]};
        out.append("{\"title\":\"");
        out.append(CatalogExporter::escapeJson(r.title));
        out.append("\",\"year\":\"");
        out.append(CatalogExporter::escapeJson(r.year));
        out.append("\",\"secondary\":\"");
        out.append(CatalogExporter::escapeJson(r.secondary));
        out.append("\",\"tertiary\":\"");
        out.append(CatalogExporter::escapeJson(r.tertiary));
        out.append("\",\"genres\":\"");
        out.append(CatalogExporter::escapeJson(r.genres));
        out.append("\",\"tags\":\"");
        out.append(CatalogExporter::escapeJson(r.tags));
        out.append("\",\"rating\":\"");
        out.append(CatalogExporter::escapeJson(r.rating));
        out.append("\",\"watched\":\"");
        out.append(CatalogExporter::escapeJson(r.watched));
        out.append("\",\"sizeBytes\":");
        out.append(std::to_string(r.sizeBytes));
        out.append(",\"path\":\"");
        out.append(CatalogExporter::escapeJson(r.path));
        out.append("\"}");
    }
    out.append("]}\n");
}

} // namespace

bool CatalogExporter::parseFormat(std::string_view slug, ExportFormat& outFmt) noexcept {
    if (tfm::file::equalsIgnoreCase(slug, "csv")) {
        outFmt = ExportFormat::Csv;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "html")) {
        outFmt = ExportFormat::Html;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "md") || tfm::file::equalsIgnoreCase(slug, "markdown")) {
        outFmt = ExportFormat::Markdown;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "json")) {
        outFmt = ExportFormat::Json;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "custom")) {
        outFmt = ExportFormat::CustomTemplate;
        return true;
    }
    return false;
}

bool CatalogExporter::needsCsvQuoting(std::string_view text, bool guardFormula) noexcept {
    if (guardFormula && !text.empty() && isFormulaLead(text.front())) {
        return true;
    }
    for (const char ch : text) {
        if ((ch == ',') || (ch == '"') || (ch == '\r') || (ch == '\n')) {
            return true;
        }
    }
    return false;
}

std::string CatalogExporter::escapeCsv(std::string_view text, bool guardFormula) {
    if (!needsCsvQuoting(text, guardFormula)) {
        return std::string{text};
    }
    std::string out{};
    out.reserve(text.size() + 4U);
    out.push_back('"');
    if (guardFormula && !text.empty() && isFormulaLead(text.front())) {
        out.push_back('\'');
    }
    for (const char ch : text) {
        if (ch == '"') {
            out.append("\"\"");
        } else {
            out.push_back(ch);
        }
    }
    out.push_back('"');
    return out;
}

std::string CatalogExporter::escapeHtml(std::string_view text) {
    std::string out{};
    out.reserve(text.size());
    for (const char ch : text) {
        switch (ch) {
            case '&':
                out.append("&amp;");
                break;
            case '<':
                out.append("&lt;");
                break;
            case '>':
                out.append("&gt;");
                break;
            case '"':
                out.append("&quot;");
                break;
            case '\'':
                out.append("&#39;");
                break;
            default:
                out.push_back(ch);
                break;
        }
    }
    return out;
}

std::string CatalogExporter::escapeMarkdown(std::string_view text) {
    std::string out{};
    out.reserve(text.size());
    for (const char ch : text) {
        if (ch == '|') {
            out.append("\\|");
        } else if (ch == '\\') {
            out.append("\\\\");
        } else if (ch == '\r' || ch == '\n') {
            out.push_back(' ');
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

std::string CatalogExporter::escapeJson(std::string_view text) {
    constexpr char kHex[] = "0123456789abcdef";
    std::string out{};
    out.reserve(text.size());
    for (const char ch : text) {
        const std::uint8_t byte{static_cast<std::uint8_t>(static_cast<unsigned char>(ch))};
        switch (ch) {
            case '"':
                out.append("\\\"");
                break;
            case '\\':
                out.append("\\\\");
                break;
            case '\b':
                out.append("\\b");
                break;
            case '\f':
                out.append("\\f");
                break;
            case '\n':
                out.append("\\n");
                break;
            case '\r':
                out.append("\\r");
                break;
            case '\t':
                out.append("\\t");
                break;
            default:
                if (byte < 0x20U) {
                    out.append("\\u00");
                    out.push_back(kHex[(byte >> 4U) & 0x0FU]);
                    out.push_back(kHex[byte & 0x0FU]);
                } else {
                    out.push_back(ch);
                }
                break;
        }
    }
    return out;
}

std::vector<ExportRow> CatalogExporter::fromMovies(const std::vector<Movie>& movies) {
    std::vector<ExportRow> rows{};
    rows.reserve(movies.size());
    for (const Movie& m : movies) {
        ExportRow r{};
        r.title = m.title;
        if (m.year.has_value()) {
            r.year = std::to_string(m.year->value());
        }
        r.secondary = joinCsvTokens(m.directors);
        r.tertiary = m.setName;
        r.genres = joinCsvTokens(m.genres);
        r.tags = joinCsvTokens(m.tags);
        r.rating = pickRatingText(m.ratings);
        r.watched = m.watched ? "Yes" : "No";
        if (m.runtime.has_value()) {
            r.duration = std::to_string(m.runtime->value()) + " min";
        }
        for (const MediaFile& f : m.files) {
            r.sizeBytes += f.size.value();
            if (r.path.empty() && f.kind == tfm::file::MediaFileKind::Video) {
                r.path = f.relativePath;
                r.badges = MediaBadgeFormatter::formatBadgeSummary(f.tech);
            }
        }
        if (r.path.empty() && !m.files.empty()) {
            r.path = m.files.front().relativePath;
        }
        rows.push_back(std::move(r));
    }
    return rows;
}

std::vector<ExportRow> CatalogExporter::fromShows(const std::vector<TvShow>& shows) {
    std::vector<ExportRow> rows{};
    rows.reserve(shows.size());
    for (const TvShow& s : shows) {
        ExportRow r{};
        r.title = s.title;
        if (s.year.has_value()) {
            r.year = std::to_string(s.year->value());
        }
        r.secondary = s.status;
        std::size_t epCount{0U};
        std::size_t watchedCount{0U};
        for (const Season& sea : s.seasons) {
            epCount += sea.episodes.size();
            for (const Episode& ep : sea.episodes) {
                if (ep.watched) {
                    ++watchedCount;
                }
                for (const MediaFile& f : ep.files) {
                    r.sizeBytes += f.size.value();
                }
            }
        }
        r.tertiary = std::to_string(s.seasons.size()) + "S / " + std::to_string(epCount) + "E";
        r.genres = joinCsvTokens(s.genres);
        r.tags = joinCsvTokens(s.tags);
        r.rating = pickRatingText(s.ratings);
        r.watched = (epCount > 0U && watchedCount == epCount) ? "Yes" : "No";
        rows.push_back(std::move(r));
    }
    return rows;
}

std::vector<ExportRow> CatalogExporter::fromSongs(const std::vector<Song>& songs) {
    std::vector<ExportRow> rows{};
    rows.reserve(songs.size());
    for (const Song& s : songs) {
        ExportRow r{};
        r.title = s.title;
        if (s.year.has_value()) {
            r.year = std::to_string(s.year->value());
        }
        r.secondary = s.artistName;
        r.tertiary = s.albumTitle;
        r.genres = joinCsvTokens(s.genres);
        r.tags = joinCsvTokens(s.tags);
        if (s.rating.has_value()) {
            r.rating = formatTenths(s.rating->value());
        }
        r.watched = (s.playCount > 0U) ? "Yes" : "No";
        if (s.durationSec > 0U) {
            r.duration = std::to_string(s.durationSec) + " s";
        }
        r.sizeBytes = s.file.size.value();
        r.path = s.file.relativePath;
        rows.push_back(std::move(r));
    }
    return rows;
}

std::vector<ExportRow> CatalogExporter::fromFiles(
    const std::vector<tfm::file::ScannedEntry>& entries) {
    std::vector<ExportRow> rows{};
    rows.reserve(entries.size());
    for (const tfm::file::ScannedEntry& e : entries) {
        ExportRow r{};
        const std::string_view fname{e.path.fileName()};
        r.title = std::string{fname};
        const std::size_t dot{fname.rfind('.')};
        if (dot != std::string_view::npos && dot + 1U < fname.size()) {
            r.secondary = std::string{fname.substr(dot + 1U)};
        }
        r.sizeBytes = e.stat.sizeBytes;
        r.path = e.path.str();
        rows.push_back(std::move(r));
    }
    return rows;
}

bool CatalogExporter::render(const std::vector<ExportRow>& rows,
                             const ExportOptions& opts,
                             std::string& outText) {
    outText.clear();
    if (opts.format == ExportFormat::Csv) {
        renderCsv(rows, opts, outText);
        return true;
    }
    if (opts.format == ExportFormat::Html) {
        renderHtml(rows, opts, outText);
        return true;
    }
    if (opts.format == ExportFormat::Markdown) {
        renderMarkdown(rows, opts, outText);
        return true;
    }
    if (opts.format == ExportFormat::Json) {
        renderJson(rows, opts, outText);
        return true;
    }

    const ExportTemplate& tpl{opts.customTemplate};
    const std::size_t totalTplSize{tpl.header.size() + tpl.row.size() + tpl.footer.size()};
    if (tpl.row.empty() || totalTplSize > kMaxTemplateBytes) {
        return false;
    }
    if (!tpl.header.empty()) {
        substituteTemplate(tpl.header, nullptr, 0U, rows.size(), opts, tpl.escapeFormat, outText);
    }
    for (std::size_t i{0U}; i < rows.size(); ++i) {
        substituteTemplate(tpl.row, &rows[i], i, rows.size(), opts, tpl.escapeFormat, outText);
        outText.push_back('\n');
    }
    if (!tpl.footer.empty()) {
        substituteTemplate(tpl.footer, nullptr, 0U, rows.size(), opts, tpl.escapeFormat, outText);
    }
    return true;
}

tfm::file::FileError CatalogExporter::exportToFile(tfm::file::IFileSystem& fs,
                                                   std::string_view outPath,
                                                   const std::vector<ExportRow>& rows,
                                                   const ExportOptions& opts) {
    if (outPath.empty()) {
        return tfm::file::FileError::InvalidPath;
    }
    std::string rendered{};
    if (!render(rows, opts, rendered)) {
        return tfm::file::FileError::InvalidPath;
    }
    std::vector<std::uint8_t> bytes{};
    bytes.reserve(rendered.size());
    for (const char ch : rendered) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return fs.writeAtomic(outPath, bytes);
}

} // namespace tfm::media
