/// @file RenameJournal.cpp
/// @brief Implementation of bounded, power-cut-safe RenameJournal persistence and recovery.
#include "RenameJournal.h"

#include <cstddef>
#include <cstdint>

#include <array>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "AsciiUtils.h"
#include "ContentHasher.h"
#include "FileValueObjects.h"

namespace tfm::file {
namespace {

[[nodiscard]] bool isSafeJournalPath(std::string_view path) noexcept {
    if (path.empty() || (path.size() > 4096U)) {
        return false;
    }
    for (const char ch : path) {
        if ((ch == '\0') || (ch == '\n') || (ch == '\r') || (ch == '\t')) {
            return false;
        }
    }
    // Reject '..' traversal segments.
    std::size_t pos{0U};
    while (pos < path.size()) {
        std::size_t end{pos};
        while ((end < path.size()) && (path[end] != '/') && (path[end] != '\\')) {
            ++end;
        }
        const std::string_view seg{path.substr(pos, end - pos)};
        if (seg == "..") {
            return false;
        }
        pos = (end < path.size()) ? (end + 1U) : end;
    }
    return true;
}

[[nodiscard]] bool parseU64Strict(std::string_view sv, std::uint64_t& out) noexcept {
    if (sv.empty() || (sv.size() > 20U)) {
        return false;
    }
    std::uint64_t acc{0U};
    constexpr std::uint64_t kMax{std::numeric_limits<std::uint64_t>::max()};
    for (const char ch : sv) {
        if (!isAsciiDigit(ch)) {
            return false;
        }
        const std::uint64_t d{static_cast<std::uint64_t>(ch - '0')};
        if (acc > ((kMax - d) / 10U)) {
            return false;
        }
        acc = (acc * 10U) + d;
    }
    out = acc;
    return true;
}

[[nodiscard]] ContentHash hashJournalBody(std::string_view body) noexcept {
    ContentHasher hasher{};
    std::array<std::uint8_t, 256U> buf{};
    std::size_t off{0U};
    while (off < body.size()) {
        const std::size_t remain{body.size() - off};
        const std::size_t chunk{(remain < buf.size()) ? remain : buf.size()};
        for (std::size_t i{0U}; i < chunk; ++i) {
            buf[i] = static_cast<std::uint8_t>(static_cast<unsigned char>(body[off + i]));
        }
        hasher.update(buf.data(), chunk);
        off += chunk;
    }
    return hasher.finalize();
}

} // namespace

std::string RenameJournalStore::defaultPath(std::string_view dataDir) {
    while (!dataDir.empty() && ((dataDir.back() == '/') || (dataDir.back() == '\\'))) {
        dataDir.remove_suffix(1U);
    }
    if (dataDir.empty()) {
        return std::string{};
    }
    std::string out{dataDir};
    out.push_back('/');
    out.append(kDefaultFileName);
    return out;
}

std::string RenameJournalStore::serialize(const RenameJournal& journal) {
    std::string out{};
    out.reserve(64U + (journal.moves.size() * 96U));
    out.append("TFM_RENAME_JOURNAL_V");
    out.append(std::to_string(journal.version));
    out.push_back('\n');
    out.append("CREATED=");
    out.append(std::to_string(journal.createdEpochMs));
    out.push_back('\n');
    for (const RenameJournalEntry& e : journal.moves) {
        out.append("MOVE\t");
        out.append(e.fromPath);
        out.push_back('\t');
        out.append(e.toPath);
        out.push_back('\n');
    }
    const ContentHash digest{hashJournalBody(out)};
    out.append("END\t");
    out.append(std::to_string(journal.moves.size()));
    out.push_back('\t');
    out.append(digest.toHexString());
    out.push_back('\n');
    return out;
}

bool RenameJournalStore::parse(std::string_view text, RenameJournal& outJournal) {
    outJournal = RenameJournal{};
    if (text.empty() || (text.size() > RenameJournal::kMaxJournalBytes)) {
        return false;
    }

    bool sawHeader{false};
    bool sawEnd{false};
    std::size_t pos{0U};
    while (pos < text.size()) {
        const std::size_t lineStart{pos};
        const std::size_t nl{text.find('\n', pos)};
        const std::size_t end{(nl == std::string_view::npos) ? text.size() : nl};
        std::string_view line{text.substr(pos, end - pos)};
        if (!line.empty() && (line.back() == '\r')) {
            line.remove_suffix(1U);
        }
        pos = (nl == std::string_view::npos) ? text.size() : (nl + 1U);

        if (line.empty()) {
            continue;
        }
        if (sawEnd) {
            return false;
        }
        if (!sawHeader) {
            if (line != "TFM_RENAME_JOURNAL_V1") {
                return false;
            }
            outJournal.version = RenameJournal::kFormatVersion;
            sawHeader = true;
            continue;
        }
        if (line.rfind("CREATED=", 0U) == 0U) {
            std::uint64_t ts{0U};
            if (!parseU64Strict(line.substr(8U), ts)) {
                return false;
            }
            outJournal.createdEpochMs = ts;
            continue;
        }
        if (line.rfind("MOVE\t", 0U) == 0U) {
            if (outJournal.moves.size() >= RenameJournal::kMaxEntries) {
                return false;
            }
            const std::string_view rest{line.substr(5U)};
            const std::size_t tab{rest.find('\t')};
            if ((tab == std::string_view::npos) || (rest.find('\t', tab + 1U) != std::string_view::npos)) {
                return false;
            }
            const std::string_view fromP{rest.substr(0U, tab)};
            const std::string_view toP{rest.substr(tab + 1U)};
            if (!isSafeJournalPath(fromP) || !isSafeJournalPath(toP)) {
                return false;
            }
            outJournal.moves.push_back(RenameJournalEntry{std::string{fromP}, std::string{toP}});
            continue;
        }
        if (line.rfind("END\t", 0U) == 0U) {
            const std::string_view rest{line.substr(4U)};
            const std::size_t tab{rest.find('\t')};
            if ((tab == std::string_view::npos) || (rest.find('\t', tab + 1U) != std::string_view::npos)) {
                return false;
            }
            std::uint64_t expectedCount{0U};
            if (!parseU64Strict(rest.substr(0U, tab), expectedCount)) {
                return false;
            }
            if (expectedCount != static_cast<std::uint64_t>(outJournal.moves.size())) {
                return false;
            }
            const std::optional<ContentHash> expectedHash{
                ContentHash::fromHex(rest.substr(tab + 1U))};
            if (!expectedHash.has_value()) {
                return false;
            }
            const ContentHash actualHash{hashJournalBody(text.substr(0U, lineStart))};
            if (actualHash != *expectedHash) {
                return false;
            }
            sawEnd = true;
            continue;
        }
        return false;
    }
    return sawHeader && sawEnd;
}

FileError RenameJournalStore::save(IFileSystem& fs,
                                   std::string_view journalPath,
                                   const RenameJournal& journal) {
    if (journal.moves.size() > RenameJournal::kMaxEntries) {
        return FileError::InvalidPath;
    }
    for (const RenameJournalEntry& e : journal.moves) {
        if (!isSafeJournalPath(e.fromPath) || !isSafeJournalPath(e.toPath)) {
            return FileError::InvalidPath;
        }
    }
    const std::string text{serialize(journal)};
    if (text.size() > RenameJournal::kMaxJournalBytes) {
        return FileError::InvalidPath;
    }
    std::vector<std::uint8_t> bytes{};
    bytes.reserve(text.size());
    for (const char ch : text) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    const std::size_t slash{journalPath.find_last_of("/\\")};
    if ((slash != std::string_view::npos) && (slash > 0U)) {
        (void)fs.createDirs(journalPath.substr(0U, slash));
    }
    return fs.writeAtomic(journalPath, bytes);
}

FileError RenameJournalStore::load(const IFileSystem& fs,
                                   std::string_view journalPath,
                                   RenameJournal& outJournal) {
    outJournal = RenameJournal{};
    std::vector<std::uint8_t> raw{};
    const FileError err{fs.readBytes(journalPath, raw)};
    if (err != FileError::Ok) {
        return err;
    }
    if (raw.size() > RenameJournal::kMaxJournalBytes) {
        return FileError::IoError;
    }
    std::string text{};
    text.reserve(raw.size());
    for (const std::uint8_t b : raw) {
        text.push_back(static_cast<char>(b));
    }
    if (!parse(text, outJournal)) {
        return FileError::IoError;
    }
    return FileError::Ok;
}

RecoveryReport RenameJournalStore::recover(IFileSystem& fs,
                                           std::string_view journalPath,
                                           JournalRecoveryMode mode) {
    RecoveryReport rep{};
    if (!fs.exists(journalPath)) {
        rep.ok = true;
        rep.foundJournal = false;
        return rep;
    }
    rep.foundJournal = true;

    RenameJournal journal{};
    if (load(fs, journalPath, journal) != FileError::Ok) {
        rep.ok = false;
        return rep;
    }

    if (mode == JournalRecoveryMode::Rollback) {
        for (std::size_t idx{journal.moves.size()}; idx > 0U; --idx) {
            const RenameJournalEntry& e{journal.moves[idx - 1U]};
            const bool hasFrom{fs.exists(e.fromPath)};
            const bool hasTo{fs.exists(e.toPath)};
            const std::string caseTmp{e.fromPath + std::string{kCaseTmpSuffix}};
            const bool hasCaseTmp{fs.exists(caseTmp)};
            if (!hasFrom && hasTo && !hasCaseTmp) {
                if (fs.renameFile(e.toPath, e.fromPath) == FileError::Ok) {
                    ++rep.reverted;
                } else {
                    ++rep.conflicts;
                }
            } else if (!hasFrom && !hasTo && hasCaseTmp) {
                if (fs.renameFile(caseTmp, e.fromPath) == FileError::Ok) {
                    ++rep.reverted;
                } else {
                    ++rep.conflicts;
                }
            } else if ((hasFrom && hasTo) || hasCaseTmp) {
                ++rep.conflicts;
            }
        }
    } else {
        for (const RenameJournalEntry& e : journal.moves) {
            const bool hasFrom{fs.exists(e.fromPath)};
            const bool hasTo{fs.exists(e.toPath)};
            const std::string caseTmp{e.fromPath + std::string{kCaseTmpSuffix}};
            const bool hasCaseTmp{fs.exists(caseTmp)};
            if (hasFrom && !hasTo && !hasCaseTmp) {
                if (fs.renameFile(e.fromPath, e.toPath) == FileError::Ok) {
                    ++rep.resumed;
                } else {
                    ++rep.conflicts;
                }
            } else if (!hasFrom && !hasTo && hasCaseTmp) {
                if (fs.renameFile(caseTmp, e.toPath) == FileError::Ok) {
                    ++rep.resumed;
                } else {
                    ++rep.conflicts;
                }
            } else if ((hasFrom && hasTo) || hasCaseTmp) {
                ++rep.conflicts;
            }
        }
    }

    if (rep.conflicts == 0U) {
        const FileError rmErr{fs.removeFile(journalPath)};
        rep.ok = (rmErr == FileError::Ok) || (rmErr == FileError::NotFound);
    } else {
        rep.ok = false;
    }
    return rep;
}

} // namespace tfm::file
