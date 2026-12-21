/// @file TempFileCleaner.cpp
/// @brief Implementation of zero-regex TempFileCleaner for orphaned `.tfm-tmp-<pid>-<seq>` files.
#include "TempFileCleaner.h"

#include <cstddef>
#include <cstdint>

#include <limits>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "AsciiUtils.h"
#include "FileTypes.h"

namespace tfm::file {
namespace {

[[nodiscard]] std::uint64_t currentProcessPid() noexcept {
#if defined(_WIN32)
    return static_cast<std::uint64_t>(::GetCurrentProcessId());
#else
    return static_cast<std::uint64_t>(::getpid());
#endif
}

[[nodiscard]] bool parsePositiveU64(std::string_view sv, std::uint64_t& out) noexcept {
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

[[nodiscard]] std::string joinDirChild(std::string_view dirPath, std::string_view name) {
    std::string out{dirPath};
    if (!out.empty() && (out.back() != '/') && (out.back() != '\\')) {
        out.push_back('/');
    }
    out.append(name);
    return out;
}

} // namespace

bool TempFileCleaner::isTempFileName(std::string_view name, std::uint64_t& outPid) noexcept {
    outPid = 0U;
    constexpr std::string_view kPrefix{".tfm-tmp-"};
    if ((name.size() <= kPrefix.size()) || (name.rfind(kPrefix, 0U) != 0U)) {
        return false;
    }
    const std::string_view rest{name.substr(kPrefix.size())};
    const std::size_t dash{rest.find('-')};
    if ((dash == std::string_view::npos) || (dash == 0U) || ((dash + 1U) >= rest.size())) {
        return false;
    }
    const std::string_view pidPart{rest.substr(0U, dash)};
    const std::string_view seqPart{rest.substr(dash + 1U)};
    std::uint64_t pid{0U};
    std::uint64_t seq{0U};
    if (!parsePositiveU64(pidPart, pid) || !parsePositiveU64(seqPart, seq)) {
        return false;
    }
    outPid = pid;
    return true;
}

SweepReport TempFileCleaner::sweep(IFileSystem& fs,
                                   std::string_view dirPath,
                                   std::int64_t nowEpochMs,
                                   std::int64_t minAgeMs,
                                   std::uint64_t livePid) {
    SweepReport rep{};
    std::vector<DirEntry> entries{};
    if (fs.listDir(dirPath, entries) != FileError::Ok) {
        return rep;
    }

    const std::uint64_t activePid{(livePid > 0U) ? livePid : currentProcessPid()};
    const std::int64_t safeMinAge{(minAgeMs < 0) ? 0 : minAgeMs};

    for (const DirEntry& entry : entries) {
        if (entry.stat.isDirectory) {
            continue;
        }
        std::uint64_t filePid{0U};
        if (!isTempFileName(entry.name, filePid)) {
            continue;
        }
        const std::int64_t ageMs{nowEpochMs - entry.stat.mtimeMs};
        if ((filePid == activePid) || (ageMs < safeMinAge)) {
            ++rep.skippedActive;
            continue;
        }
        const std::string fullPath{joinDirChild(dirPath, entry.name)};
        if (fs.removeFile(fullPath) == FileError::Ok) {
            ++rep.removedFiles;
            rep.reclaimedBytes += entry.stat.sizeBytes;
        }
    }
    return rep;
}

} // namespace tfm::file
