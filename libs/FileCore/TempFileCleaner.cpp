/// @file TempFileCleaner.cpp
/// @brief Implementation of zero-regex TempFileCleaner for orphaned `.tfm-tmp-<pid>-<seq>` files.
#include "TempFileCleaner.h"

#include <cstddef>
#include <cstdint>

#include <limits>
#include <string>
#include <string_view>
#include <utility>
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

[[nodiscard]] bool hasNonEmptyStemWithSuffix(std::string_view name,
                                             std::string_view suffix) noexcept {
    if (name.size() <= suffix.size()) {
        return false;
    }
    return name.substr(name.size() - suffix.size()) == suffix;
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

bool TempFileCleaner::isArtifactFileName(std::string_view name,
                                         bool includePart,
                                         bool includeCaseTmp) noexcept {
    if (includePart &&
        (hasNonEmptyStemWithSuffix(name, ".tfm-part") ||
         hasNonEmptyStemWithSuffix(name, ".tfm-part.meta"))) {
        return true;
    }
    if (includeCaseTmp && hasNonEmptyStemWithSuffix(name, ".tfm-case-tmp")) {
        return true;
    }
    return false;
}

SweepReport TempFileCleaner::sweep(IFileSystem& fs,
                                   std::string_view dirPath,
                                   std::int64_t nowEpochMs,
                                   std::int64_t minAgeMs,
                                   std::uint64_t livePid) {
    SweepOptions opts{};
    opts.minAgeMs = minAgeMs;
    opts.livePid = livePid;
    opts.recursive = false;
    opts.includePartFiles = false;
    opts.includeCaseTmp = false;
    return sweepWithOptions(fs, dirPath, nowEpochMs, opts);
}

SweepReport TempFileCleaner::sweepWithOptions(IFileSystem& fs,
                                              std::string_view dirPath,
                                              std::int64_t nowEpochMs,
                                              const SweepOptions& opts) {
    SweepReport rep{};
    if (dirPath.empty()) {
        return rep;
    }

    const std::uint64_t activePid{(opts.livePid > 0U) ? opts.livePid : currentProcessPid()};
    const std::int64_t safeMinAge{(opts.minAgeMs < 0) ? 0 : opts.minAgeMs};

    struct DirFrame final {
        std::string path{};
        std::size_t depth{0U};
    };

    std::vector<DirFrame> stack{};
    stack.push_back(DirFrame{std::string{dirPath}, 0U});
    std::size_t visitedDirs{0U};

    while (!stack.empty() && (visitedDirs < kMaxDirsVisited)) {
        const DirFrame cur{std::move(stack.back())};
        stack.pop_back();
        ++visitedDirs;

        std::vector<DirEntry> entries{};
        if (fs.listDir(cur.path, entries) != FileError::Ok) {
            continue;
        }

        for (const DirEntry& entry : entries) {
            if (entry.stat.isDirectory) {
                if (opts.recursive && (cur.depth < opts.maxDepth) &&
                    (entry.name != ".") && (entry.name != "..")) {
                    stack.push_back(DirFrame{joinDirChild(cur.path, entry.name), cur.depth + 1U});
                }
                continue;
            }

            std::uint64_t filePid{0U};
            const bool isTmp{isTempFileName(entry.name, filePid)};
            const bool isArtifact{
                !isTmp && isArtifactFileName(entry.name, opts.includePartFiles, opts.includeCaseTmp)};
            if (!isTmp && !isArtifact) {
                continue;
            }

            const std::int64_t ageMs{nowEpochMs - entry.stat.mtimeMs};
            if ((isTmp && (filePid == activePid)) || (ageMs < safeMinAge)) {
                ++rep.skippedActive;
                continue;
            }

            const std::string fullPath{joinDirChild(cur.path, entry.name)};
            if (fs.removeFile(fullPath) == FileError::Ok) {
                ++rep.removedFiles;
                rep.reclaimedBytes += entry.stat.sizeBytes;
            }
        }
    }
    return rep;
}

} // namespace tfm::file
