/// @file SyncStateDb.cpp
/// @brief Implementation of deterministic SyncStateDb baseline and manifest codec.
#include "SyncStateDb.h"

#include <cstddef>
#include <cstdint>

#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "FileTypes.h"

namespace tfm::sync {

namespace {

constexpr std::string_view kHeaderMagic{"TFM_SYNC_DB_V1"};
constexpr std::size_t kMaxManifestEntries{100000U};

[[nodiscard]] bool parseUint64(std::string_view text, std::uint64_t& out) noexcept {
    if (text.empty()) {
        return false;
    }
    std::uint64_t val{0U};
    for (const char ch : text) {
        if (!tfm::file::isAsciiDigit(ch)) {
            return false;
        }
        const std::uint64_t digit{static_cast<std::uint64_t>(ch - '0')};
        if (val > (std::numeric_limits<std::uint64_t>::max() - digit) / 10U) {
            return false;
        }
        val = (val * 10U) + digit;
    }
    out = val;
    return true;
}

[[nodiscard]] bool parseInt64(std::string_view text, std::int64_t& out) noexcept {
    if (text.empty()) {
        return false;
    }
    bool negative{false};
    std::size_t start{0U};
    if (text[0U] == '-') {
        negative = true;
        start = 1U;
    }
    std::uint64_t mag{0U};
    if (!parseUint64(text.substr(start), mag)) {
        return false;
    }
    if (!negative) {
        if (mag > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
            return false;
        }
        out = static_cast<std::int64_t>(mag);
        return true;
    }
    const std::uint64_t maxNeg{
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) + 1U};
    if (mag > maxNeg) {
        return false;
    }
    if (mag == maxNeg) {
        out = std::numeric_limits<std::int64_t>::min();
        return true;
    }
    out = -static_cast<std::int64_t>(mag);
    return true;
}

[[nodiscard]] bool parseLine(std::string_view line, SyncEntry& out) {
    // Format: path\tsha256\tsize\tmtime\trev\tdeleted
    std::size_t fields[6U]{};
    std::size_t lengths[6U]{};
    std::size_t fieldIdx{0U};
    std::size_t start{0U};

    for (std::size_t i{0U}; i <= line.size(); ++i) {
        if ((i == line.size()) || (line[i] == '\t')) {
            if (fieldIdx >= 6U) {
                return false;
            }
            fields[fieldIdx] = start;
            lengths[fieldIdx] = i - start;
            ++fieldIdx;
            start = i + 1U;
        }
    }
    if (fieldIdx != 6U) {
        return false;
    }

    const std::string_view pathView{line.substr(fields[0U], lengths[0U])};
    const std::string_view hashView{line.substr(fields[1U], lengths[1U])};
    const std::string_view sizeView{line.substr(fields[2U], lengths[2U])};
    const std::string_view mtimeView{line.substr(fields[3U], lengths[3U])};
    const std::string_view revView{line.substr(fields[4U], lengths[4U])};
    const std::string_view delView{line.substr(fields[5U], lengths[5U])};

    const auto relPath{tfm::file::RelativePath::create(pathView)};
    if (!relPath.has_value()) {
        return false;
    }

    const auto hashOpt{tfm::file::ContentHash::fromHex(hashView)};
    if (!hashOpt.has_value()) {
        return false;
    }

    std::uint64_t rawSize{0U};
    std::int64_t rawMtime{0};
    std::uint64_t rawRev{0U};
    if (!parseUint64(sizeView, rawSize) ||
        !parseInt64(mtimeView, rawMtime) ||
        !parseUint64(revView, rawRev)) {
        return false;
    }
    if ((delView != "0") && (delView != "1")) {
        return false;
    }

    out.path = *relPath;
    out.hash = *hashOpt;
    out.size = tfm::file::FileSize{rawSize};
    out.mtime = tfm::file::FileTimestamp{rawMtime};
    out.revision = SyncRevision{rawRev};
    out.deleted = (delView == "1");
    return true;
}

} // namespace

SyncError SyncStateDb::load(const tfm::file::IFileSystem& fs,
                            std::string_view dbPath,
                            std::vector<SyncEntry>& outEntries) {
    outEntries.clear();
    if (!fs.exists(dbPath)) {
        return SyncError::Ok;
    }

    std::vector<std::uint8_t> raw{};
    const tfm::file::FileError err{fs.readBytes(dbPath, raw)};
    if (err != tfm::file::FileError::Ok) {
        return SyncError::IoError;
    }
    return parse(raw, outEntries);
}

SyncError SyncStateDb::save(tfm::file::IFileSystem& fs,
                            std::string_view dbPath,
                            const std::vector<SyncEntry>& entries) {
    const std::vector<std::uint8_t> bytes{serialize(entries)};
    const tfm::file::FileError err{fs.writeAtomic(dbPath, bytes)};
    return (err == tfm::file::FileError::Ok) ? SyncError::Ok : SyncError::IoError;
}

std::vector<std::uint8_t> SyncStateDb::serialize(const std::vector<SyncEntry>& entries) {
    std::string out{};
    out.reserve(kHeaderMagic.size() + 1U + (entries.size() * 128U));
    out.append(kHeaderMagic);
    out.push_back('\n');

    for (const SyncEntry& e : entries) {
        out.append(e.path.view());
        out.push_back('\t');
        out.append(e.hash.toHexString());
        out.push_back('\t');
        out.append(std::to_string(e.size.value()));
        out.push_back('\t');
        out.append(std::to_string(e.mtime.value()));
        out.push_back('\t');
        out.append(std::to_string(e.revision.value()));
        out.push_back('\t');
        out.push_back(e.deleted ? '1' : '0');
        out.push_back('\n');
    }

    std::vector<std::uint8_t> bytes{};
    bytes.reserve(out.size());
    for (const char ch : out) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return bytes;
}

SyncError SyncStateDb::parse(const std::vector<std::uint8_t>& data,
                             std::vector<SyncEntry>& outEntries) {
    outEntries.clear();
    if (data.empty()) {
        return SyncError::Ok;
    }

    std::string text{};
    text.reserve(data.size());
    for (const std::uint8_t b : data) {
        text.push_back(static_cast<char>(b));
    }

    std::size_t pos{0U};
    std::size_t nl{text.find('\n', pos)};
    const std::string_view firstLine{
        (nl == std::string::npos)
            ? std::string_view{text}
            : std::string_view{text.data(), nl}};
    if (firstLine != kHeaderMagic) {
        return SyncError::ProtocolError;
    }
    if (nl == std::string::npos) {
        return SyncError::Ok;
    }
    pos = nl + 1U;

    while (pos < text.size()) {
        nl = text.find('\n', pos);
        const std::size_t end{(nl == std::string::npos) ? text.size() : nl};
        const std::string_view line{text.data() + pos, end - pos};
        if (!line.empty()) {
            if (outEntries.size() >= kMaxManifestEntries) {
                outEntries.clear();
                return SyncError::SizeExceeded;
            }
            SyncEntry entry{};
            if (!parseLine(line, entry)) {
                outEntries.clear();
                return SyncError::ProtocolError;
            }
            outEntries.push_back(std::move(entry));
        }
        if (nl == std::string::npos) {
            break;
        }
        pos = nl + 1U;
    }

    return SyncError::Ok;
}

} // namespace tfm::sync
