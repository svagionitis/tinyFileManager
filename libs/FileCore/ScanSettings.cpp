/// @file ScanSettings.cpp
/// @brief Implementation of ScanSettings concurrency resolution and atomic config persistence.
#include "ScanSettings.h"

#include <cstddef>
#include <cstdint>

#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include "AsciiUtils.h"
#include "FileTypes.h"
#include "IFileSystem.h"

namespace tfm::file {

namespace {

constexpr std::size_t kMaxConfigLines{1024U};

std::string_view trimAscii(std::string_view sv) noexcept {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r')) {
        sv.remove_prefix(1U);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r')) {
        sv.remove_suffix(1U);
    }
    return sv;
}

bool isSafeToken(std::string_view sv) noexcept {
    if (sv.empty()) {
        return false;
    }
    for (char ch : sv) {
        const unsigned char uch{static_cast<unsigned char>(ch)};
        if (uch < 0x20U || ch == '\r' || ch == '\n') {
            return false;
        }
    }
    return true;
}

bool parseUint32(std::string_view sv, std::uint32_t& out) noexcept {
    if (sv.empty()) {
        return false;
    }
    std::uint64_t acc{0U};
    for (char ch : sv) {
        if (ch < '0' || ch > '9') {
            return false;
        }
        const std::uint64_t digit{static_cast<std::uint64_t>(ch - '0')};
        acc = (acc * 10U) + digit;
        if (acc > static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max())) {
            return false;
        }
    }
    out = static_cast<std::uint32_t>(acc);
    return true;
}

bool parseInt64(std::string_view sv, std::int64_t& out) noexcept {
    if (sv.empty()) {
        return false;
    }
    bool negative{false};
    if (sv.front() == '-') {
        negative = true;
        sv.remove_prefix(1U);
    }
    if (sv.empty()) {
        return false;
    }
    std::uint64_t acc{0U};
    const std::uint64_t maxPos{static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())};
    for (char ch : sv) {
        if (ch < '0' || ch > '9') {
            return false;
        }
        const std::uint64_t digit{static_cast<std::uint64_t>(ch - '0')};
        if (acc > (maxPos - digit) / 10U) {
            return false;
        }
        acc = (acc * 10U) + digit;
    }
    out = negative ? -static_cast<std::int64_t>(acc) : static_cast<std::int64_t>(acc);
    return true;
}

bool parseBool(std::string_view sv, bool& out) noexcept {
    if (equalsIgnoreCase(sv, "true") || sv == "1") {
        out = true;
        return true;
    }
    if (equalsIgnoreCase(sv, "false") || sv == "0") {
        out = false;
        return true;
    }
    return false;
}

void applyKeyValue(std::string_view key, std::string_view val, ScanSettings& settings) {
    if (key == "concurrency_mode") {
        if (equalsIgnoreCase(val, "fixed")) {
            settings.concurrencyMode = ConcurrencyMode::Fixed;
        } else if (equalsIgnoreCase(val, "auto")) {
            settings.concurrencyMode = ConcurrencyMode::AutoByDevice;
        }
        return;
    }

    std::uint32_t u32{0U};
    if (key == "fixed_ops" && parseUint32(val, u32)) {
        settings.fixedParallelOps = ScanSettings::clampParallelOps(u32);
        return;
    }
    if (key == "ssd_ops" && parseUint32(val, u32)) {
        settings.ssdParallelOps = ScanSettings::clampParallelOps(u32);
        return;
    }
    if (key == "hdd_ops" && parseUint32(val, u32)) {
        settings.hddParallelOps = ScanSettings::clampParallelOps(u32);
        return;
    }
    if (key == "network_ops" && parseUint32(val, u32)) {
        settings.networkParallelOps = ScanSettings::clampParallelOps(u32);
        return;
    }
    if (key == "unknown_ops" && parseUint32(val, u32)) {
        settings.unknownParallelOps = ScanSettings::clampParallelOps(u32);
        return;
    }
    if (key == "max_depth" && parseUint32(val, u32)) {
        settings.maxDepth = ScanSettings::clampMaxDepth(static_cast<std::size_t>(u32));
        return;
    }

    std::int64_t i64{0};
    if (key == "mtime_tolerance_ms" && parseInt64(val, i64)) {
        settings.mtimeToleranceMs = ScanSettings::clampMtimeTolerance(i64);
        return;
    }

    bool flag{false};
    if (key == "include_hidden" && parseBool(val, flag)) {
        settings.includeHidden = flag;
        return;
    }

    if (key == "compare_variant") {
        if (equalsIgnoreCase(val, "time_size")) {
            settings.compareVariant = CompareVariant::FileTimeAndSize;
        } else if (equalsIgnoreCase(val, "size")) {
            settings.compareVariant = CompareVariant::FileSize;
        } else if (equalsIgnoreCase(val, "content")) {
            settings.compareVariant = CompareVariant::FileContent;
        }
        return;
    }

    if (key == "exact_compare_strategy") {
        ExactCompareStrategy parsed{ExactCompareStrategy::DirectByteByByte};
        if (parseCompareStrategy(val, parsed)) {
            settings.exactCompareStrategy = parsed;
        }
        return;
    }

    if (key == "symlink_policy") {
        if (equalsIgnoreCase(val, "skip")) {
            settings.symlinkPolicy = SymlinkPolicy::Skip;
        } else if (equalsIgnoreCase(val, "follow_direct")) {
            settings.symlinkPolicy = SymlinkPolicy::FollowDirect;
        }
        return;
    }

    if (key == "ignore_glob" && isSafeToken(val)) {
        settings.ignoreGlobs.emplace_back(val);
        return;
    }
    if (key == "ignore_marker" && isSafeToken(val)) {
        settings.ignoreMarkerFiles.emplace_back(val);
        return;
    }
    if (key == "exclude_folder" && isSafeToken(val)) {
        settings.excludeFolderNames.emplace_back(val);
        return;
    }

    constexpr std::string_view kDevPrefix{"device_override."};
    if (key.size() > kDevPrefix.size() && key.substr(0U, kDevPrefix.size()) == kDevPrefix) {
        const std::string_view devId{key.substr(kDevPrefix.size())};
        if (parseUint32(val, u32)) {
            (void)settings.setDeviceOverride(devId, u32);
        }
    }
}

std::string serializeSettings(const ScanSettings& s) {
    std::string out{};
    out.reserve(512U);
    out.append("# tinyFileManager ScanSettings\n");
    out.append("concurrency_mode=");
    out.append((s.concurrencyMode == ConcurrencyMode::Fixed) ? "fixed\n" : "auto\n");
    out.append("fixed_ops=" + std::to_string(ScanSettings::clampParallelOps(s.fixedParallelOps)) + "\n");
    out.append("ssd_ops=" + std::to_string(ScanSettings::clampParallelOps(s.ssdParallelOps)) + "\n");
    out.append("hdd_ops=" + std::to_string(ScanSettings::clampParallelOps(s.hddParallelOps)) + "\n");
    out.append("network_ops=" + std::to_string(ScanSettings::clampParallelOps(s.networkParallelOps)) + "\n");
    out.append("unknown_ops=" + std::to_string(ScanSettings::clampParallelOps(s.unknownParallelOps)) + "\n");

    out.append("compare_variant=");
    if (s.compareVariant == CompareVariant::FileSize) {
        out.append("size\n");
    } else if (s.compareVariant == CompareVariant::FileContent) {
        out.append("content\n");
    } else {
        out.append("time_size\n");
    }

    out.append("exact_compare_strategy=");
    out.append(compareStrategyName(s.exactCompareStrategy));
    out.push_back('\n');

    out.append("mtime_tolerance_ms=" +
               std::to_string(ScanSettings::clampMtimeTolerance(s.mtimeToleranceMs)) + "\n");
    out.append("symlink_policy=");
    out.append((s.symlinkPolicy == SymlinkPolicy::FollowDirect) ? "follow_direct\n" : "skip\n");
    out.append("max_depth=" + std::to_string(ScanSettings::clampMaxDepth(s.maxDepth)) + "\n");
    out.append("include_hidden=");
    out.append(s.includeHidden ? "true\n" : "false\n");

    for (const std::string& glob : s.ignoreGlobs) {
        if (isSafeToken(glob)) {
            out.append("ignore_glob=" + glob + "\n");
        }
    }
    for (const std::string& marker : s.ignoreMarkerFiles) {
        if (isSafeToken(marker)) {
            out.append("ignore_marker=" + marker + "\n");
        }
    }
    for (const std::string& folder : s.excludeFolderNames) {
        if (isSafeToken(folder)) {
            out.append("exclude_folder=" + folder + "\n");
        }
    }
    for (const auto& kv : s.deviceOverrides) {
        if (isSafeToken(kv.first)) {
            out.append("device_override." + kv.first + "=" +
                       std::to_string(ScanSettings::clampParallelOps(kv.second)) + "\n");
        }
    }
    return out;
}

} // namespace

std::uint32_t ScanSettings::clampParallelOps(std::uint32_t value) noexcept {
    if (value < kMinParallelOps) {
        return kMinParallelOps;
    }
    if (value > kMaxParallelOps) {
        return kMaxParallelOps;
    }
    return value;
}

std::int64_t ScanSettings::clampMtimeTolerance(std::int64_t value) noexcept {
    if (value < 0) {
        return 0;
    }
    if (value > kMaxMtimeToleranceMs) {
        return kMaxMtimeToleranceMs;
    }
    return value;
}

std::size_t ScanSettings::clampMaxDepth(std::size_t value) noexcept {
    if (value > kMaxDepthLimit) {
        return kMaxDepthLimit;
    }
    return value;
}

std::uint32_t ScanSettings::resolveOpsForDevice(const DeviceRootInfo& device) const noexcept {
    const auto it{deviceOverrides.find(device.deviceId)};
    if (it != deviceOverrides.end()) {
        return clampParallelOps(it->second);
    }
    if (concurrencyMode == ConcurrencyMode::Fixed) {
        return clampParallelOps(fixedParallelOps);
    }
    switch (device.storageKind) {
        case StorageKind::LocalSsd:
            return clampParallelOps(ssdParallelOps);
        case StorageKind::LocalHdd:
            return clampParallelOps(hddParallelOps);
        case StorageKind::NetworkShare:
            return clampParallelOps(networkParallelOps);
        case StorageKind::Unknown:
            return clampParallelOps(unknownParallelOps);
    }
    return clampParallelOps(unknownParallelOps);
}

bool ScanSettings::setDeviceOverride(std::string_view deviceId, std::uint32_t parallelOps) {
    if (!isSafeToken(deviceId) || deviceId.find('=') != std::string_view::npos) {
        return false;
    }
    deviceOverrides[std::string{deviceId}] = clampParallelOps(parallelOps);
    return true;
}

bool ScanSettings::clearDeviceOverride(std::string_view deviceId) {
    const auto it{deviceOverrides.find(deviceId)};
    if (it == deviceOverrides.end()) {
        return false;
    }
    deviceOverrides.erase(it);
    return true;
}

FileError ScanSettings::load(const IFileSystem& fs,
                             std::string_view path,
                             ScanSettings& outSettings) {
    outSettings = ScanSettings{};

    std::vector<std::uint8_t> bytes{};
    const FileError err{fs.readBytes(path, bytes)};
    if (err != FileError::Ok) {
        return err;
    }

    std::string text{};
    text.reserve(bytes.size());
    for (std::uint8_t b : bytes) {
        text.push_back(static_cast<char>(b));
    }

    bool sawMarker{false};
    bool sawExclude{false};
    std::size_t pos{0U};
    std::size_t lineCount{0U};
    while (pos < text.size() && lineCount < kMaxConfigLines) {
        const std::size_t nl{text.find('\n', pos)};
        const std::size_t end{(nl == std::string::npos) ? text.size() : nl};
        const std::string_view line{trimAscii(std::string_view{text.data() + pos, end - pos})};
        ++lineCount;

        if (!line.empty() && line.front() != '#') {
            const std::size_t eq{line.find('=')};
            if (eq != std::string_view::npos && eq > 0U) {
                const std::string_view key{trimAscii(line.substr(0U, eq))};
                const std::string_view val{trimAscii(line.substr(eq + 1U))};
                if (key == "ignore_marker" && !sawMarker) {
                    outSettings.ignoreMarkerFiles.clear();
                    sawMarker = true;
                }
                if (key == "exclude_folder" && !sawExclude) {
                    outSettings.excludeFolderNames.clear();
                    sawExclude = true;
                }
                applyKeyValue(key, val, outSettings);
            }
        }

        if (nl == std::string::npos) {
            break;
        }
        pos = nl + 1U;
    }
    return FileError::Ok;
}

FileError ScanSettings::save(IFileSystem& fs,
                             std::string_view path,
                             const ScanSettings& settings) {
    const std::string text{serializeSettings(settings)};
    std::vector<std::uint8_t> bytes{};
    bytes.reserve(text.size());
    for (char ch : text) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return fs.writeAtomic(path, bytes);
}

} // namespace tfm::file
