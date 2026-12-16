/// @file DiscProbeHelper.cpp
/// @brief Implementation of optical disc resolver for BDMV, VIDEO_TS, and ISO targets.
#include "DiscProbeHelper.h"

#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "AsciiUtils.h"
#include "FileTypes.h"

namespace tfm::media {

namespace {

std::string joinChild(std::string_view parent, std::string_view child) {
    std::string out{parent};
    while (!out.empty() && (out.back() == '/' || out.back() == '\\')) {
        out.pop_back();
    }
    out.push_back('/');
    out.append(child);
    return out;
}

bool endsWithIgnoreCase(std::string_view text, std::string_view suffix) noexcept {
    if (text.size() < suffix.size()) {
        return false;
    }
    return tfm::file::equalsIgnoreCase(text.substr(text.size() - suffix.size()), suffix);
}

bool isDirPath(const tfm::file::IFileSystem& fs, std::string_view p) {
    tfm::file::FileStat st{};
    return (fs.stat(p, st) == tfm::file::FileError::Ok) && st.isDirectory;
}

bool resolveBdmvStreamDir(const tfm::file::IFileSystem& fs,
                          std::string_view streamDir,
                          DiscResolution& outRes) {
    std::vector<tfm::file::DirEntry> entries{};
    if (fs.listDir(streamDir, entries) != tfm::file::FileError::Ok) {
        return false;
    }
    std::uint64_t bestSize{0U};
    std::string bestPath{};
    for (const tfm::file::DirEntry& e : entries) {
        if (e.stat.isDirectory) {
            if (tfm::file::equalsIgnoreCase(e.name, "SSIF")) {
                std::vector<tfm::file::DirEntry> ssifEntries{};
                if (fs.listDir(joinChild(streamDir, e.name), ssifEntries) == tfm::file::FileError::Ok &&
                    !ssifEntries.empty()) {
                    outRes.hasBluRay3DSsif = true;
                }
            }
            continue;
        }
        if (!endsWithIgnoreCase(e.name, ".m2ts")) {
            continue;
        }
        if (bestPath.empty() || e.stat.sizeBytes > bestSize) {
            bestSize = e.stat.sizeBytes;
            bestPath = joinChild(streamDir, e.name);
        }
    }
    if (bestPath.empty()) {
        return false;
    }
    outRes.format = DiscFormat::Bdmv;
    outRes.mainStreamPath = bestPath;
    return true;
}

bool resolveVideoTsDir(const tfm::file::IFileSystem& fs,
                       std::string_view videoTsDir,
                       DiscResolution& outRes) {
    std::vector<tfm::file::DirEntry> entries{};
    if (fs.listDir(videoTsDir, entries) != tfm::file::FileError::Ok) {
        return false;
    }
    std::uint64_t bestSize{0U};
    std::string bestPath{};
    for (const tfm::file::DirEntry& e : entries) {
        if (e.stat.isDirectory || !endsWithIgnoreCase(e.name, ".vob")) {
            continue;
        }
        // Skip DVD menu VOBs (VIDEO_TS.VOB and VTS_XX_0.VOB).
        if (tfm::file::equalsIgnoreCase(e.name, "VIDEO_TS.VOB") ||
            endsWithIgnoreCase(e.name, "_0.VOB")) {
            continue;
        }
        if (bestPath.empty() || e.stat.sizeBytes > bestSize) {
            bestSize = e.stat.sizeBytes;
            bestPath = joinChild(videoTsDir, e.name);
        }
    }
    if (bestPath.empty()) {
        return false;
    }
    outRes.format = DiscFormat::VideoTs;
    outRes.mainStreamPath = bestPath;
    return true;
}

} // namespace

bool DiscProbeHelper::resolve(const tfm::file::IFileSystem& fs,
                              std::string_view path,
                              DiscResolution& outRes) {
    outRes = DiscResolution{};
    if (path.empty()) {
        return false;
    }

    if (isDirPath(fs, path)) {
        const std::string nestedBdmv{joinChild(joinChild(path, "BDMV"), "STREAM")};
        if (isDirPath(fs, nestedBdmv) && resolveBdmvStreamDir(fs, nestedBdmv, outRes)) {
            return true;
        }
        const std::string directStream{joinChild(path, "STREAM")};
        if (isDirPath(fs, directStream) && resolveBdmvStreamDir(fs, directStream, outRes)) {
            return true;
        }
        const std::string nestedVideoTs{joinChild(path, "VIDEO_TS")};
        if (isDirPath(fs, nestedVideoTs) && resolveVideoTsDir(fs, nestedVideoTs, outRes)) {
            return true;
        }
        if (resolveVideoTsDir(fs, path, outRes)) {
            return true;
        }
        return false;
    }

    if (endsWithIgnoreCase(path, ".iso")) {
        outRes.format = DiscFormat::IsoImage;
        outRes.mainStreamPath = std::string{path};
        return true;
    }
    return false;
}

} // namespace tfm::media
