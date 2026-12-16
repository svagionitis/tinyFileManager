/// @file LogExporter.cpp
/// @brief Implementation of PlainText, JSON Lines, and CSV LogExporter.
#include "LogExporter.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "IFileSystem.h"

namespace tfm::log {

namespace {

bool isSafeExportPath(std::string_view path) noexcept {
    if (path.empty()) {
        return false;
    }
    for (const char ch : path) {
        if (ch == '\0') {
            return false;
        }
    }
    std::size_t segStart{0U};
    for (std::size_t i{0U}; i <= path.size(); ++i) {
        if (i == path.size() || path[i] == '/' || path[i] == '\\') {
            const std::string_view seg{path.substr(segStart, i - segStart)};
            if (seg == "..") {
                return false;
            }
            segStart = i + 1U;
        }
    }
    return true;
}

void appendJsonEscaped(std::string& out, std::string_view text) {
    static constexpr char kHex[]{"0123456789abcdef"};
    out.push_back('"');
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
    out.push_back('"');
}

bool needsCsvFormulaGuard(std::string_view text) noexcept {
    if (text.empty()) {
        return false;
    }
    const char first{text[0]};
    return (first == '=') || (first == '+') || (first == '-') ||
           (first == '@') || (first == '\t') || (first == '\r');
}

void appendCsvCell(std::string& out, std::string_view text) {
    const bool formulaRisk{needsCsvFormulaGuard(text)};
    bool needsQuotes{formulaRisk};
    if (!needsQuotes) {
        for (const char ch : text) {
            if (ch == ',' || ch == '"' || ch == '\n' || ch == '\r') {
                needsQuotes = true;
                break;
            }
        }
    }

    if (!needsQuotes) {
        out.append(text);
        return;
    }

    out.push_back('"');
    if (formulaRisk) {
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
}

void appendPlainLine(std::string& out, const LogRecord& rec) {
    char tsBuf[32]{};
    const std::size_t tsLen{formatUtcIso8601(rec.timestampMs, tsBuf, sizeof(tsBuf))};
    out.append(tsBuf, tsLen);
    out.append(" [");
    out.append(logLevelName(rec.level));
    out.append("] [");
    out.append(logCategoryName(rec.category));
    out.append("] [");
    out.append(tfm::file::storageKindName(rec.storageKind));
    const std::string_view dev{rec.deviceTagView()};
    if (!dev.empty()) {
        out.push_back(':');
        out.append(dev);
    }
    out.append("] ");
    out.append(rec.messageView());
    out.push_back('\n');
}

void appendJsonLine(std::string& out, const LogRecord& rec) {
    char tsBuf[32]{};
    const std::size_t tsLen{formatUtcIso8601(rec.timestampMs, tsBuf, sizeof(tsBuf))};
    out.append("{\"ts\":");
    appendJsonEscaped(out, std::string_view{tsBuf, tsLen});
    out.append(",\"seq\":");
    out.append(std::to_string(rec.sequenceId));
    out.append(",\"tid\":");
    out.append(std::to_string(rec.threadId));
    out.append(",\"level\":");
    appendJsonEscaped(out, logLevelName(rec.level));
    out.append(",\"category\":");
    appendJsonEscaped(out, logCategoryName(rec.category));
    out.append(",\"storage\":");
    appendJsonEscaped(out, tfm::file::storageKindName(rec.storageKind));
    out.append(",\"device\":");
    appendJsonEscaped(out, rec.deviceTagView());
    out.append(",\"msg\":");
    appendJsonEscaped(out, rec.messageView());
    out.append("}\n");
}

void appendCsvLine(std::string& out, const LogRecord& rec) {
    char tsBuf[32]{};
    const std::size_t tsLen{formatUtcIso8601(rec.timestampMs, tsBuf, sizeof(tsBuf))};
    appendCsvCell(out, std::string_view{tsBuf, tsLen});
    out.push_back(',');
    out.append(std::to_string(rec.sequenceId));
    out.push_back(',');
    out.append(std::to_string(rec.threadId));
    out.push_back(',');
    appendCsvCell(out, logLevelName(rec.level));
    out.push_back(',');
    appendCsvCell(out, logCategoryName(rec.category));
    out.push_back(',');
    appendCsvCell(out, tfm::file::storageKindName(rec.storageKind));
    out.push_back(',');
    appendCsvCell(out, rec.deviceTagView());
    out.push_back(',');
    appendCsvCell(out, rec.messageView());
    out.push_back('\n');
}

} // namespace

std::string LogExporter::formatRecords(const std::vector<LogRecord>& records,
                                       LogExportFormat format,
                                       const LogFilter& filter,
                                       const tfm::file::CancelToken& cancel) {
    std::string out{};
    out.reserve(records.size() * 112U);

    if (format == LogExportFormat::Csv) {
        out.append("timestamp,seq,thread_id,level,category,storage_kind,device,message\n");
    }

    for (const LogRecord& rec : records) {
        if (cancel.isCanceled()) {
            break;
        }
        if (!filter.matches(rec)) {
            continue;
        }
        switch (format) {
        case LogExportFormat::PlainText:
            appendPlainLine(out, rec);
            break;
        case LogExportFormat::JsonLines:
            appendJsonLine(out, rec);
            break;
        case LogExportFormat::Csv:
            appendCsvLine(out, rec);
            break;
        default:
            appendPlainLine(out, rec);
            break;
        }
    }
    return out;
}

tfm::file::FileError LogExporter::exportToFile(tfm::file::IFileSystem& fs,
                                               std::string_view destPath,
                                               const std::vector<LogRecord>& records,
                                               LogExportFormat format,
                                               const LogFilter& filter,
                                               const tfm::file::CancelToken& cancel) {
    if (!isSafeExportPath(destPath)) {
        return tfm::file::FileError::InvalidPath;
    }
    if (cancel.isCanceled()) {
        return tfm::file::FileError::IoError;
    }

    const std::string formatted{formatRecords(records, format, filter, cancel)};
    if (cancel.isCanceled()) {
        return tfm::file::FileError::IoError;
    }

    std::vector<std::uint8_t> bytes{};
    bytes.reserve(formatted.size());
    for (const char ch : formatted) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return fs.writeAtomic(destPath, bytes);
}

} // namespace tfm::log
