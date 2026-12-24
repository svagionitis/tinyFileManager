/// @file RenamerPresets.cpp
/// @brief Implementation of zero-regex persistent RenamerPresets store.
#include "RenamerPresets.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"

namespace tfm::file {

namespace {

[[nodiscard]] std::string trimSpaces(std::string_view text) {
    std::size_t s{0U};
    std::size_t e{text.size()};
    while ((s < e) && ((text[s] == ' ') || (text[s] == '\t'))) {
        ++s;
    }
    while ((e > s) && ((text[e - 1U] == ' ') || (text[e - 1U] == '\t'))) {
        --e;
    }
    return std::string{text.substr(s, e - s)};
}

[[nodiscard]] bool isSafeField(std::string_view field) noexcept {
    for (const char ch : field) {
        if ((ch == '\0') || (ch == '\n') || (ch == '\r') || (ch == '\t')) {
            return false;
        }
    }
    return true;
}

} // namespace

std::string RenamerPresets::defaultPath(std::string_view dataDir) {
    while (!dataDir.empty() && ((dataDir.back() == '/') || (dataDir.back() == '\\'))) {
        dataDir.remove_suffix(1U);
    }
    if (dataDir.empty()) {
        return {};
    }
    std::string out{dataDir};
    out.push_back('/');
    out.append(kDefaultFileName);
    return out;
}

std::vector<RenamerPreset> RenamerPresets::builtInPresets() {
    return {
        RenamerPreset{"Kodi Movie", "${title} (${year})", "${title} (${year})", true, true},
        RenamerPreset{"Movie + Quality", "${title} (${year})", "${title} (${year}) [${resolution}]", true, true},
        RenamerPreset{"Flat Movie", "", "${title} (${year})", false, true},
        RenamerPreset{"TV Season", "${title}/Season ${season:02}", "${title} - S${season:02}E${episode:02}", true, true}
    };
}

FileError RenamerPresets::load(const IFileSystem& fs,
                               std::string_view path,
                               std::vector<RenamerPreset>& outUserPresets) {
    outUserPresets.clear();
    if (path.empty()) {
        return FileError::InvalidPath;
    }
    if (!fs.exists(path)) {
        return FileError::Ok;
    }

    std::vector<std::uint8_t> raw{};
    const FileError err{fs.readBytes(path, raw)};
    if (err != FileError::Ok) {
        return err;
    }
    if (raw.size() > kMaxFileBytes) {
        return FileError::IoError;
    }
    std::string text{};
    text.reserve(raw.size());
    for (const std::uint8_t b : raw) {
        text.push_back(static_cast<char>(b));
    }

    bool sawHeader{false};
    std::size_t pos{0U};
    while (pos < text.size()) {
        const std::size_t nl{text.find('\n', pos)};
        const std::size_t end{(nl == std::string::npos) ? text.size() : nl};
        std::string_view line{text.data() + pos, end - pos};
        if (!line.empty() && (line.back() == '\r')) {
            line.remove_suffix(1U);
        }
        pos = (nl == std::string::npos) ? text.size() : (nl + 1U);

        if (line.empty()) {
            continue;
        }
        if (!sawHeader) {
            if (line != "TFM_RENAME_PRESETS_V1") {
                outUserPresets.clear();
                return FileError::IoError;
            }
            sawHeader = true;
            continue;
        }
        if (line.rfind("PRESET\t", 0U) != 0U) {
            outUserPresets.clear();
            return FileError::IoError;
        }
        if (outUserPresets.size() >= kMaxPresets) {
            outUserPresets.clear();
            return FileError::IoError;
        }
        const std::string_view rest{line.substr(7U)};
        const std::size_t t1{rest.find('\t')};
        const std::size_t t2{(t1 == std::string_view::npos) ? t1 : rest.find('\t', t1 + 1U)};
        const std::size_t t3{(t2 == std::string_view::npos) ? t2 : rest.find('\t', t2 + 1U)};
        if ((t1 == std::string_view::npos) || (t2 == std::string_view::npos) ||
            (t3 == std::string_view::npos) || (rest.find('\t', t3 + 1U) != std::string_view::npos)) {
            outUserPresets.clear();
            return FileError::IoError;
        }
        const std::string_view name{rest.substr(0U, t1)};
        const std::string_view dirTpl{rest.substr(t1 + 1U, t2 - t1 - 1U)};
        const std::string_view fileTpl{rest.substr(t2 + 1U, t3 - t2 - 1U)};
        const std::string_view cleanFlag{rest.substr(t3 + 1U)};
        if (name.empty() || name.size() > kMaxNameLen || fileTpl.empty() ||
            ((cleanFlag != "0") && (cleanFlag != "1"))) {
            outUserPresets.clear();
            return FileError::IoError;
        }
        outUserPresets.push_back(RenamerPreset{
            std::string{name}, std::string{dirTpl}, std::string{fileTpl}, cleanFlag == "1", false});
    }
    return sawHeader ? FileError::Ok : FileError::IoError;
}

FileError RenamerPresets::save(IFileSystem& fs,
                               std::string_view path,
                               const std::vector<RenamerPreset>& userPresets) {
    if (path.empty() || (userPresets.size() > kMaxPresets)) {
        return FileError::InvalidPath;
    }
    std::string text{"TFM_RENAME_PRESETS_V1\n"};
    for (const RenamerPreset& p : userPresets) {
        const std::string cleanName{trimSpaces(p.name)};
        if (cleanName.empty() || cleanName.size() > kMaxNameLen || p.fileTemplate.empty() ||
            !isSafeField(cleanName) || !isSafeField(p.dirTemplate) || !isSafeField(p.fileTemplate)) {
            return FileError::InvalidPath;
        }
        text.append("PRESET\t");
        text.append(cleanName);
        text.push_back('\t');
        text.append(p.dirTemplate);
        text.push_back('\t');
        text.append(p.fileTemplate);
        text.push_back('\t');
        text.push_back(p.cleanupEmptyDirs ? '1' : '0');
        text.push_back('\n');
    }
    if (text.size() > kMaxFileBytes) {
        return FileError::InvalidPath;
    }
    const std::size_t slash{path.find_last_of("/\\")};
    if ((slash != std::string_view::npos) && (slash > 0U)) {
        const FileError dirErr{fs.createDirs(path.substr(0U, slash))};
        if (dirErr != FileError::Ok) {
            return dirErr;
        }
    }
    std::vector<std::uint8_t> bytes{};
    bytes.reserve(text.size());
    for (const char ch : text) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return fs.writeAtomic(path, bytes);
}

bool RenamerPresets::upsertPreset(std::vector<RenamerPreset>& userPresets,
                                  const RenamerPreset& preset) {
    const std::string cleanName{trimSpaces(preset.name)};
    if (cleanName.empty() || cleanName.size() > kMaxNameLen || preset.fileTemplate.empty() ||
        !isSafeField(cleanName) || !isSafeField(preset.dirTemplate) || !isSafeField(preset.fileTemplate)) {
        return false;
    }
    for (RenamerPreset& existing : userPresets) {
        if (equalsIgnoreCase(existing.name, cleanName)) {
            existing.name = cleanName;
            existing.dirTemplate = preset.dirTemplate;
            existing.fileTemplate = preset.fileTemplate;
            existing.cleanupEmptyDirs = preset.cleanupEmptyDirs;
            existing.isBuiltIn = false;
            return true;
        }
    }
    if (userPresets.size() >= kMaxPresets) {
        return false;
    }
    userPresets.push_back(RenamerPreset{
        cleanName, preset.dirTemplate, preset.fileTemplate, preset.cleanupEmptyDirs, false});
    return true;
}

bool RenamerPresets::removePreset(std::vector<RenamerPreset>& userPresets, std::string_view name) {
    for (std::size_t i{0U}; i < userPresets.size(); ++i) {
        if (equalsIgnoreCase(userPresets[i].name, name)) {
            userPresets.erase(userPresets.begin() + static_cast<std::ptrdiff_t>(i));
            return true;
        }
    }
    return false;
}

const RenamerPreset* RenamerPresets::findPreset(const std::vector<RenamerPreset>& presets,
                                                std::string_view name) noexcept {
    for (const RenamerPreset& p : presets) {
        if (equalsIgnoreCase(p.name, name)) {
            return &p;
        }
    }
    return nullptr;
}

} // namespace tfm::file
