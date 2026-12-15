/// @file DataSourceRegistry.cpp
/// @brief Implementation of multi-source DataSourceRegistry with atomic persistence.
#include "DataSourceRegistry.h"

#include <cstddef>
#include <cstdint>

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tfm::media {

namespace {

constexpr std::string_view kSourcesHeader{"TFM_SOURCES_V1"};

[[nodiscard]] std::string normalizeRoot(std::string_view raw) {
    std::string out{};
    out.reserve(raw.size());
    for (const char ch : raw) {
        out.push_back((ch == '\\') ? '/' : ch);
    }
    while ((out.size() > 1U) && (out.back() == '/')) {
        out.pop_back();
    }
    return out;
}

[[nodiscard]] std::string_view kindSlug(DataSourceKind k) noexcept {
    switch (k) {
        case DataSourceKind::GenericFiles:
            return "files";
        case DataSourceKind::Movies:
            return "movies";
        case DataSourceKind::TvShows:
            return "tvshows";
        case DataSourceKind::Music:
            return "music";
    }
    return "files";
}

[[nodiscard]] bool parseKindSlug(std::string_view s, DataSourceKind& out) noexcept {
    if (s == "files") {
        out = DataSourceKind::GenericFiles;
        return true;
    }
    if (s == "movies") {
        out = DataSourceKind::Movies;
        return true;
    }
    if (s == "tvshows") {
        out = DataSourceKind::TvShows;
        return true;
    }
    if (s == "music") {
        out = DataSourceKind::Music;
        return true;
    }
    return false;
}

} // namespace

MediaId DataSourceRegistry::addSource(std::string_view rootPath,
                                      DataSourceKind kind,
                                      std::string_view name) {
    const std::string norm{normalizeRoot(rootPath)};
    if (norm.empty()) {
        return MediaId{};
    }

    for (const ManagedDataSource& existing : sources_) {
        if (existing.source.rootPath == norm) {
            return MediaId{};
        }
    }

    ManagedDataSource item{};
    item.source.id = MediaId{nextId_};
    ++nextId_;
    item.source.rootPath = norm;
    item.source.name = name.empty() ? norm : std::string{name};
    item.source.kind = kind;
    item.enabled = true;
    sources_.push_back(std::move(item));
    return sources_.back().source.id;
}

bool DataSourceRegistry::removeSource(MediaId id) {
    for (auto it{sources_.begin()}; it != sources_.end(); ++it) {
        if (it->source.id == id) {
            sources_.erase(it);
            return true;
        }
    }
    return false;
}

bool DataSourceRegistry::setEnabled(MediaId id, bool enabled) {
    for (ManagedDataSource& item : sources_) {
        if (item.source.id == id) {
            item.enabled = enabled;
            return true;
        }
    }
    return false;
}

void DataSourceRegistry::setLastCount(MediaId id, std::size_t count) {
    for (ManagedDataSource& item : sources_) {
        if (item.source.id == id) {
            item.lastItemCount = count;
            return;
        }
    }
}

void DataSourceRegistry::setSources(std::vector<ManagedDataSource> sources) {
    sources_ = std::move(sources);
    std::uint64_t maxId{0U};
    for (ManagedDataSource& item : sources_) {
        if (!item.source.id.isValid()) {
            item.source.id = MediaId{++maxId};
        } else if (item.source.id.value() > maxId) {
            maxId = item.source.id.value();
        }
    }
    nextId_ = maxId + 1U;
}

std::vector<ManagedDataSource> DataSourceRegistry::enabledSources(
    std::optional<DataSourceKind> kindFilter) const {
    std::vector<ManagedDataSource> out{};
    out.reserve(sources_.size());
    for (const ManagedDataSource& item : sources_) {
        if (!item.enabled) {
            continue;
        }
        if (kindFilter.has_value() && (item.source.kind != *kindFilter)) {
            continue;
        }
        out.push_back(item);
    }
    return out;
}

tfm::file::FileError DataSourceRegistry::save(tfm::file::IFileSystem& fs,
                                              std::string_view filePath) const {
    std::string text{kSourcesHeader};
    text.push_back('\n');
    for (const ManagedDataSource& item : sources_) {
        text.append(kindSlug(item.source.kind));
        text.push_back('\t');
        text.push_back(item.enabled ? '1' : '0');
        text.push_back('\t');
        text.append(item.source.rootPath);
        text.push_back('\t');
        text.append(item.source.name);
        text.push_back('\n');
    }

    std::vector<std::uint8_t> bytes{};
    bytes.reserve(text.size());
    for (const char ch : text) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    const std::size_t slash{filePath.rfind('/')};
    if ((slash != std::string_view::npos) && (slash > 0U)) {
        static_cast<void>(fs.createDirs(filePath.substr(0U, slash)));
    }
    return fs.writeAtomic(filePath, bytes);
}

tfm::file::FileError DataSourceRegistry::load(const tfm::file::IFileSystem& fs,
                                              std::string_view filePath) {
    sources_.clear();
    nextId_ = 1U;
    if (!fs.exists(filePath)) {
        return tfm::file::FileError::Ok;
    }

    std::vector<std::uint8_t> bytes{};
    const tfm::file::FileError readErr{fs.readBytes(filePath, bytes)};
    if (readErr != tfm::file::FileError::Ok) {
        return readErr;
    }

    std::string text{};
    text.reserve(bytes.size());
    for (const std::uint8_t b : bytes) {
        text.push_back(static_cast<char>(b));
    }

    std::size_t pos{0U};
    std::size_t nl{text.find('\n')};
    const std::string_view first{
        (nl == std::string::npos) ? std::string_view{text} : std::string_view{text.data(), nl}};
    if (first != kSourcesHeader) {
        return tfm::file::FileError::InvalidPath;
    }
    if (nl == std::string::npos) {
        return tfm::file::FileError::Ok;
    }
    pos = nl + 1U;

    while (pos < text.size()) {
        nl = text.find('\n', pos);
        const std::size_t end{(nl == std::string::npos) ? text.size() : nl};
        const std::string_view line{text.data() + pos, end - pos};
        if (!line.empty()) {
            const std::size_t t1{line.find('\t')};
            const std::size_t t2{(t1 != std::string_view::npos) ? line.find('\t', t1 + 1U) : std::string_view::npos};
            const std::size_t t3{(t2 != std::string_view::npos) ? line.find('\t', t2 + 1U) : std::string_view::npos};
            if ((t1 == std::string_view::npos) || (t2 == std::string_view::npos) ||
                (t3 == std::string_view::npos)) {
                return tfm::file::FileError::InvalidPath;
            }
            DataSourceKind kind{DataSourceKind::GenericFiles};
            if (!parseKindSlug(line.substr(0U, t1), kind)) {
                return tfm::file::FileError::InvalidPath;
            }
            const bool en{line.substr(t1 + 1U, t2 - t1 - 1U) == "1"};
            const std::string_view root{line.substr(t2 + 1U, t3 - t2 - 1U)};
            const std::string_view label{line.substr(t3 + 1U)};
            const MediaId added{addSource(root, kind, label)};
            if (added.isValid() && !en) {
                static_cast<void>(setEnabled(added, false));
            }
        }
        if (nl == std::string::npos) {
            break;
        }
        pos = nl + 1U;
    }
    return tfm::file::FileError::Ok;
}

} // namespace tfm::media
