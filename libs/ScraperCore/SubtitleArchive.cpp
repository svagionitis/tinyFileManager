/// @file SubtitleArchive.cpp
/// @brief Safe multi-entry PKZIP ranking/extraction and argv-only RAR/7z command builder.
#include "SubtitleArchive.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "AsciiUtils.h"
#include "ZipInflate.h"

namespace tfm::scraper {

namespace {

constexpr std::size_t kMaxArchiveBytes{16U * 1024U * 1024U};
constexpr std::size_t kMaxEntries{256U};
constexpr std::size_t kLocalHeaderLen{30U};
constexpr std::uint32_t kMaxHardOutBytes{4U * 1024U * 1024U};

[[nodiscard]] std::uint16_t readLe16(std::string_view d, std::size_t off) noexcept {
    const auto b0{static_cast<std::uint16_t>(static_cast<unsigned char>(d[off]))};
    const auto b1{static_cast<std::uint16_t>(static_cast<unsigned char>(d[off + 1U]))};
    return static_cast<std::uint16_t>(b0 | static_cast<std::uint16_t>(b1 << 8U));
}

[[nodiscard]] std::uint32_t readLe32(std::string_view d, std::size_t off) noexcept {
    const auto b0{static_cast<std::uint32_t>(static_cast<unsigned char>(d[off]))};
    const auto b1{static_cast<std::uint32_t>(static_cast<unsigned char>(d[off + 1U]))};
    const auto b2{static_cast<std::uint32_t>(static_cast<unsigned char>(d[off + 2U]))};
    const auto b3{static_cast<std::uint32_t>(static_cast<unsigned char>(d[off + 3U]))};
    return b0 | (b1 << 8U) | (b2 << 16U) | (b3 << 24U);
}

[[nodiscard]] bool hasZeroNuls(std::string_view s) noexcept {
    return s.find('\0') == std::string_view::npos;
}

[[nodiscard]] bool containsIgnoreCase(std::string_view hay, std::string_view needle) noexcept {
    if (needle.empty() || needle.size() > hay.size()) {
        return false;
    }
    const std::size_t last{hay.size() - needle.size()};
    for (std::size_t i{0U}; i <= last; ++i) {
        if (tfm::file::equalsIgnoreCase(hay.substr(i, needle.size()), needle)) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] std::int32_t extPriority(std::string_view name) noexcept {
    const std::size_t dot{name.rfind('.')};
    if (dot == std::string_view::npos) {
        return 0;
    }
    const std::string_view ext{name.substr(dot)};
    if (tfm::file::equalsIgnoreCase(ext, ".srt")) {
        return 3;
    }
    if (tfm::file::equalsIgnoreCase(ext, ".ass") || tfm::file::equalsIgnoreCase(ext, ".ssa")) {
        return 2;
    }
    if (tfm::file::equalsIgnoreCase(ext, ".vtt") || tfm::file::equalsIgnoreCase(ext, ".sub")) {
        return 1;
    }
    return 0;
}

[[nodiscard]] bool matchesSeasonEp(std::string_view name,
                                   std::uint16_t season,
                                   std::uint16_t episode) noexcept {
    if ((season == 0U) || (episode == 0U)) {
        return false;
    }
    for (std::size_t i{0U}; i < name.size(); ++i) {
        const char ch{tfm::file::toLowerAscii(name[i])};
        if (ch != 's') {
            continue;
        }
        std::size_t p{i + 1U};
        if ((p >= name.size()) || !tfm::file::isAsciiDigit(name[p])) {
            continue;
        }
        std::uint32_t sVal{0U};
        while ((p < name.size()) && tfm::file::isAsciiDigit(name[p]) && (sVal < 1000U)) {
            sVal = (sVal * 10U) + static_cast<std::uint32_t>(name[p] - '0');
            ++p;
        }
        if ((p >= name.size()) || (tfm::file::toLowerAscii(name[p]) != 'e')) {
            continue;
        }
        ++p;
        if ((p >= name.size()) || !tfm::file::isAsciiDigit(name[p])) {
            continue;
        }
        std::uint32_t eVal{0U};
        while ((p < name.size()) && tfm::file::isAsciiDigit(name[p]) && (eVal < 1000U)) {
            eVal = (eVal * 10U) + static_cast<std::uint32_t>(name[p] - '0');
            ++p;
        }
        if ((sVal == season) && (eVal == episode)) {
            return true;
        }
    }
    return false;
}

} // namespace

ArchiveKind sniffArchiveKind(std::string_view rawBytes) noexcept {
    if (rawBytes.size() >= 4U && rawBytes[0] == 'P' && rawBytes[1] == 'K' &&
        static_cast<unsigned char>(rawBytes[2]) == 0x03U &&
        static_cast<unsigned char>(rawBytes[3]) == 0x04U) {
        return ArchiveKind::Zip;
    }
    if (rawBytes.size() >= 7U && rawBytes[0] == 'R' && rawBytes[1] == 'a' && rawBytes[2] == 'r' &&
        rawBytes[3] == '!' && static_cast<unsigned char>(rawBytes[4]) == 0x1AU &&
        static_cast<unsigned char>(rawBytes[5]) == 0x07U &&
        ((static_cast<unsigned char>(rawBytes[6]) == 0x00U) ||
         (static_cast<unsigned char>(rawBytes[6]) == 0x01U))) {
        return ArchiveKind::Rar;
    }
    if (rawBytes.size() >= 6U && rawBytes[0] == '7' && rawBytes[1] == 'z' &&
        static_cast<unsigned char>(rawBytes[2]) == 0xBCU &&
        static_cast<unsigned char>(rawBytes[3]) == 0xAFU &&
        static_cast<unsigned char>(rawBytes[4]) == 0x27U &&
        static_cast<unsigned char>(rawBytes[5]) == 0x1CU) {
        return ArchiveKind::SevenZ;
    }
    return ArchiveKind::PlainText;
}

bool isSafeArchiveEntry(std::string_view name) noexcept {
    if (name.empty() || !hasZeroNuls(name)) {
        return false;
    }
    if ((name.front() == '/') || (name.front() == '\\')) {
        return false;
    }
    if ((name.size() >= 2U) && tfm::file::isAsciiAlpha(name[0]) && (name[1] == ':')) {
        return false;
    }
    std::size_t start{0U};
    while (start <= name.size()) {
        std::size_t end{name.find_first_of("/\\", start)};
        if (end == std::string_view::npos) {
            end = name.size();
        }
        if (name.substr(start, end - start) == "..") {
            return false;
        }
        if (end == name.size()) {
            break;
        }
        start = end + 1U;
    }
    return true;
}

bool isSubtitleFileName(std::string_view name) noexcept {
    return extPriority(name) > 0;
}

bool listZipEntries(std::string_view rawBytes, std::vector<ArchiveEntry>& outEntries) {
    outEntries.clear();
    if (rawBytes.empty() || (rawBytes.size() > kMaxArchiveBytes)) {
        return false;
    }
    if (sniffArchiveKind(rawBytes) != ArchiveKind::Zip) {
        return false;
    }

    std::size_t offset{0U};
    std::size_t idx{0U};
    while (((offset + kLocalHeaderLen) <= rawBytes.size()) && (idx < kMaxEntries)) {
        const std::uint32_t sig{readLe32(rawBytes, offset)};
        if (sig != 0x04034B50U) {
            break;
        }
        const std::uint16_t flags{readLe16(rawBytes, offset + 6U)};
        const std::uint16_t method{readLe16(rawBytes, offset + 8U)};
        const std::uint32_t compSize{readLe32(rawBytes, offset + 18U)};
        const std::uint32_t uncompSize{readLe32(rawBytes, offset + 22U)};
        const std::uint16_t nameLen{readLe16(rawBytes, offset + 26U)};
        const std::uint16_t extraLen{readLe16(rawBytes, offset + 28U)};
        const std::size_t nameOff{offset + kLocalHeaderLen};
        const std::size_t dataOff{nameOff + nameLen + extraLen};
        if ((dataOff < offset) || (dataOff > rawBytes.size()) ||
            (compSize > (rawBytes.size() - dataOff))) {
            break;
        }

        const std::string_view entryName{rawBytes.substr(nameOff, nameLen)};
        const bool encrypted{(flags & 0x0001U) != 0U};
        if (!encrypted && isSafeArchiveEntry(entryName) && isSubtitleFileName(entryName)) {
            ArchiveEntry e{};
            e.index = idx;
            e.name.assign(entryName);
            e.localOffset = offset;
            e.method = method;
            e.compSize = compSize;
            e.uncompSize = uncompSize;
            e.encrypted = false;
            e.isSubtitle = true;
            outEntries.push_back(std::move(e));
        }

        offset = dataOff + compSize;
        ++idx;
    }
    return !outEntries.empty();
}

std::int32_t selectBestEntry(const std::vector<ArchiveEntry>& entries,
                             const ArchiveSelectQuery& query) noexcept {
    std::int32_t bestIdx{-1};
    std::int32_t bestScore{-1};
    for (std::size_t i{0U}; i < entries.size(); ++i) {
        const ArchiveEntry& e{entries[i]};
        if (!e.isSubtitle || e.encrypted || !isSafeArchiveEntry(e.name)) {
            continue;
        }
        std::int32_t score{extPriority(e.name)};
        if (matchesSeasonEp(e.name, query.season, query.episode)) {
            score += 100;
        }
        if (!query.language.empty() && containsIgnoreCase(e.name, query.language)) {
            score += 20;
        }
        if (!query.videoName.empty() && containsIgnoreCase(e.name, query.videoName)) {
            score += 40;
        }
        if (score > bestScore) {
            bestScore = score;
            bestIdx = static_cast<std::int32_t>(i);
        }
    }
    return bestIdx;
}

bool extractZipEntry(std::string_view rawBytes,
                     const ArchiveEntry& entry,
                     std::size_t maxOutBytes,
                     std::string& outText) {
    outText.clear();
    if (entry.encrypted || !entry.isSubtitle || !isSafeArchiveEntry(entry.name)) {
        return false;
    }
    const std::size_t cap{(maxOutBytes < kMaxHardOutBytes) ? maxOutBytes : kMaxHardOutBytes};
    if ((cap == 0U) || (entry.localOffset + kLocalHeaderLen > rawBytes.size())) {
        return false;
    }
    const std::uint16_t nameLen{readLe16(rawBytes, entry.localOffset + 26U)};
    const std::uint16_t extraLen{readLe16(rawBytes, entry.localOffset + 28U)};
    const std::size_t dataOff{entry.localOffset + kLocalHeaderLen + nameLen + extraLen};
    if ((dataOff > rawBytes.size()) || (entry.compSize > (rawBytes.size() - dataOff)) ||
        (entry.compSize == 0U)) {
        return false;
    }
    const std::string_view slice{rawBytes.substr(dataOff, entry.compSize)};
    if (entry.method == 0U) {
        if ((slice.size() > cap) || !hasZeroNuls(slice)) {
            return false;
        }
        outText.assign(slice);
        return true;
    }
    if (entry.method == 8U) {
        std::vector<std::uint8_t> inflated{};
        const InflateError err{inflateDeflate(
            reinterpret_cast<const std::uint8_t*>(slice.data()), slice.size(), cap, inflated)};
        if ((err != InflateError::Ok) || inflated.empty() || (inflated.size() > cap)) {
            return false;
        }
        const std::string_view view{reinterpret_cast<const char*>(inflated.data()),
                                    inflated.size()};
        if (!hasZeroNuls(view)) {
            return false;
        }
        outText.assign(view);
        return true;
    }
    return false;
}

bool extractBestZipSub(std::string_view rawBytes,
                       const ArchiveSelectQuery& query,
                       std::size_t maxOutBytes,
                       std::string& outText,
                       std::string* outEntryName) {
    outText.clear();
    if (outEntryName != nullptr) {
        outEntryName->clear();
    }
    std::vector<ArchiveEntry> entries{};
    if (!listZipEntries(rawBytes, entries)) {
        return false;
    }
    const std::int32_t chosen{selectBestEntry(entries, query)};
    if (chosen < 0) {
        return false;
    }
    const ArchiveEntry& e{entries[static_cast<std::size_t>(chosen)]};
    if (!extractZipEntry(rawBytes, e, maxOutBytes, outText)) {
        return false;
    }
    if (outEntryName != nullptr) {
        *outEntryName = e.name;
    }
    return true;
}

std::vector<std::string> buildExtExtractArgv(ArchiveKind kind,
                                             std::string_view toolPath,
                                             std::string_view archivePath,
                                             std::string_view entryName) {
    if (toolPath.empty() || archivePath.empty() || !isSafeArchiveEntry(entryName) ||
        !hasZeroNuls(toolPath) || !hasZeroNuls(archivePath)) {
        return {};
    }
    if ((kind != ArchiveKind::Rar) && (kind != ArchiveKind::SevenZ)) {
        return {};
    }
    // Never use a shell: return literal argv array extracting single entry to stdout.
    // "-p-" prevents interactive password prompts; "--" ends option parsing.
    return {std::string{toolPath},
            "e",
            "-so",
            "-p-",
            "-y",
            "--",
            std::string{archivePath},
            std::string{entryName}};
}

bool extractWithExtTool(ArchiveKind kind,
                        std::string_view toolPath,
                        std::string_view archivePath,
                        std::string_view entryName,
                        std::size_t maxOutBytes,
                        const ArchiveExecFn& execFn,
                        std::string& outText) {
    outText.clear();
    if (!execFn || !isSubtitleFileName(entryName)) {
        return false;
    }
    const std::size_t cap{(maxOutBytes < kMaxHardOutBytes) ? maxOutBytes : kMaxHardOutBytes};
    const std::vector<std::string> argv{
        buildExtExtractArgv(kind, toolPath, archivePath, entryName)};
    if (argv.empty()) {
        return false;
    }
    std::string stdoutBuf{};
    if (!execFn(argv, cap, stdoutBuf) || stdoutBuf.empty() || (stdoutBuf.size() > cap) ||
        !hasZeroNuls(stdoutBuf)) {
        return false;
    }
    outText = std::move(stdoutBuf);
    return true;
}

} // namespace tfm::scraper
