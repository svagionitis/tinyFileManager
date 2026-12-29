/// @file MatchPinStore.cpp
/// @brief Implementation of bounded, atomic JSON MatchPinStore.
#include "MatchPinStore.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "FileTypes.h"
#include "IFileSystem.h"
#include "JsonLite.h"
#include "MediaValueObjects.h"
#include "ScraperTypes.h"

namespace tfm::scraper {

namespace {

[[nodiscard]] bool isSafeStorePath(std::string_view path) noexcept {
    if (path.empty() || path.find('\0') != std::string_view::npos) {
        return false;
    }
    std::size_t pos{0U};
    while (pos < path.size()) {
        const std::size_t next{path.find_first_of("/\\", pos)};
        const std::size_t len{(next == std::string_view::npos) ? (path.size() - pos)
                                                               : (next - pos)};
        if (path.substr(pos, len) == "..") {
            return false;
        }
        if (next == std::string_view::npos) {
            break;
        }
        pos = next + 1U;
    }
    return true;
}

[[nodiscard]] std::string toLowerCopy(std::string_view s) {
    std::string out{};
    out.reserve(s.size());
    for (const char ch : s) {
        out.push_back(tfm::file::toLowerAscii(ch));
    }
    return out;
}

[[nodiscard]] std::string_view mediaKindKey(ScraperMediaKind kind) noexcept {
    switch (kind) {
        case ScraperMediaKind::Movie:
            return "movie";
        case ScraperMediaKind::TvShow:
            return "tvshow";
        case ScraperMediaKind::Episode:
            return "episode";
        case ScraperMediaKind::Artist:
            return "artist";
        case ScraperMediaKind::Album:
            return "album";
        case ScraperMediaKind::Song:
            return "song";
    }
    return "movie";
}

void appendJsonStr(std::string& out, std::string_view raw) {
    out.push_back('"');
    for (const char ch : raw) {
        const auto byte{static_cast<std::uint8_t>(static_cast<unsigned char>(ch))};
        switch (ch) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\b':
                out += "\\b";
                break;
            case '\f':
                out += "\\f";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                if (byte < 0x20U) {
                    static constexpr char kHex[] = "0123456789abcdef";
                    out += "\\u00";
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

[[nodiscard]] std::string serializeEntries(
    const std::map<std::string, MatchPinEntry, std::less<>>& entries) {
    std::string out{};
    out.reserve(256U + (entries.size() * 128U));
    out += "{\n";
    out += "  \"version\": " + std::to_string(MatchPinStore::kCurrentVersion) + ",\n";
    out += "  \"entries\": {\n";

    std::size_t idx{0U};
    for (const auto& [k, entry] : entries) {
        out += "    ";
        appendJsonStr(out, k);
        out += ": {\n";
        out += "      \"updatedAtMs\": " + std::to_string(entry.updatedAtMs) + ",\n";
        if (entry.pinnedId.has_value()) {
            out += "      \"pinnedProvider\": ";
            appendJsonStr(out, entry.pinnedProvider);
            out += ",\n";
            out += "      \"pinnedIdProvider\": ";
            appendJsonStr(out, tfm::media::providerSlug(entry.pinnedId->provider));
            out += ",\n";
            out += "      \"pinnedId\": ";
            appendJsonStr(out, entry.pinnedId->id);
            out += ",\n";
        }
        out += "      \"rejected\": [";
        for (std::size_t r{0U}; r < entry.rejectedKeys.size(); ++r) {
            if (r > 0U) {
                out += ", ";
            }
            appendJsonStr(out, entry.rejectedKeys[r]);
        }
        out += "]\n    }";
        ++idx;
        if (idx < entries.size()) {
            out.push_back(',');
        }
        out.push_back('\n');
    }

    out += "  }\n}\n";
    return out;
}

[[nodiscard]] bool parseEntry(const tfm::file::JsonValue& node, MatchPinEntry& outEntry) {
    if (!node.isObject()) {
        return false;
    }
    MatchPinEntry entry{};
    if (!node.readI64("updatedAtMs", entry.updatedAtMs)) {
        return false;
    }
    std::string pinnedIdVal{};
    std::string pinnedIdProv{};
    if (!node.readStr("pinnedProvider", entry.pinnedProvider) ||
        !node.readStr("pinnedId", pinnedIdVal) ||
        !node.readStr("pinnedIdProvider", pinnedIdProv)) {
        return false;
    }
    if (!pinnedIdVal.empty()) {
        const tfm::media::ExternalProvider parsedProv{tfm::media::parseProvider(pinnedIdProv)};
        tfm::media::ExternalId id{};
        id.id = std::move(pinnedIdVal);
        id.provider = parsedProv;
        entry.pinnedId = std::move(id);
    }
    if (!node.readStrArr("rejected", entry.rejectedKeys, MatchPinStore::kMaxRejectionsPerKey)) {
        return false;
    }
    outEntry = std::move(entry);
    return true;
}

[[nodiscard]] std::string keyStringOf(const MatchPinKey& key) {
    return MatchPinStore::makeKey(key.mediaKind, key.normalizedTitle, key.year);
}

} // namespace

std::string MatchPinStore::normalizeTitle(std::string_view title) {
    std::string out{};
    out.reserve(title.size());
    bool lastSpace{true};
    for (const char ch : title) {
        const bool isSep{ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '.' ||
                         ch == '_' || ch == '-'};
        if (isSep) {
            if (!lastSpace) {
                out.push_back(' ');
                lastSpace = true;
            }
            continue;
        }
        out.push_back(tfm::file::toLowerAscii(ch));
        lastSpace = false;
    }
    if (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

std::string MatchPinStore::makeKey(ScraperMediaKind kind,
                                   std::string_view title,
                                   std::optional<tfm::media::ReleaseYear> year) {
    const std::string norm{normalizeTitle(title)};
    if (norm.empty()) {
        return {};
    }
    std::string key{mediaKindKey(kind)};
    key.push_back(':');
    key.append(norm);
    if (year.has_value()) {
        key.push_back(':');
        key.append(std::to_string(year->value()));
    }
    return key;
}

std::string MatchPinStore::makeRejectKey(std::string_view providerId,
                                         std::string_view externalId) {
    if (providerId.empty() || externalId.empty()) {
        return {};
    }
    std::string out{toLowerCopy(providerId)};
    out.push_back(':');
    out.append(externalId);
    return out;
}

bool MatchPinStore::load(const tfm::file::IFileSystem& fs, std::string_view filePath) {
    if (!isSafeStorePath(filePath)) {
        return false;
    }
    std::vector<std::uint8_t> rawBytes{};
    if (fs.readBytes(filePath, rawBytes) != tfm::file::FileError::Ok) {
        return false;
    }
    if (rawBytes.empty() || rawBytes.size() > kMaxFileBytes) {
        return false;
    }

    std::string json{};
    json.reserve(rawBytes.size());
    for (const std::uint8_t b : rawBytes) {
        json.push_back(static_cast<char>(static_cast<unsigned char>(b)));
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(json, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return false;
    }

    std::uint32_t version{0U};
    if (!root.readU32("version", version) || version != kCurrentVersion) {
        return false;
    }

    const tfm::file::JsonValue* entriesNode{root.find("entries")};
    if (entriesNode == nullptr || !entriesNode->isObject()) {
        return false;
    }
    if (entriesNode->objectVal.size() > kMaxEntries) {
        return false;
    }

    std::map<std::string, MatchPinEntry, std::less<>> parsed{};
    for (const auto& [k, v] : entriesNode->objectVal) {
        if (k.empty()) {
            return false;
        }
        MatchPinEntry entry{};
        if (!parseEntry(v, entry)) {
            return false;
        }
        parsed.emplace(k, std::move(entry));
    }

    entries_ = std::move(parsed);
    return true;
}

bool MatchPinStore::save(tfm::file::IFileSystem& fs, std::string_view filePath) const {
    if (!isSafeStorePath(filePath)) {
        return false;
    }
    const std::string json{serializeEntries(entries_)};
    if (json.size() > kMaxFileBytes) {
        return false;
    }
    std::vector<std::uint8_t> bytes{};
    bytes.reserve(json.size());
    for (const char ch : json) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return fs.writeAtomic(filePath, bytes) == tfm::file::FileError::Ok;
}

bool MatchPinStore::pinMatch(const MatchPinKey& key,
                             std::string_view providerId,
                             const tfm::media::ExternalId& extId,
                             std::int64_t nowMs) {
    const std::string k{keyStringOf(key)};
    if (k.empty() || extId.id.empty()) {
        return false;
    }
    auto it{entries_.find(k)};
    if (it == entries_.end()) {
        if (entries_.size() >= kMaxEntries) {
            return false;
        }
        it = entries_.emplace(k, MatchPinEntry{}).first;
    }
    it->second.pinnedProvider = toLowerCopy(providerId);
    it->second.pinnedId = extId;
    it->second.updatedAtMs = nowMs;
    return true;
}

bool MatchPinStore::unpinMatch(const MatchPinKey& key) {
    const std::string k{keyStringOf(key)};
    const auto it{entries_.find(k)};
    if (it == entries_.end() || !it->second.pinnedId.has_value()) {
        return false;
    }
    it->second.pinnedId.reset();
    it->second.pinnedProvider.clear();
    if (it->second.rejectedKeys.empty()) {
        entries_.erase(it);
    }
    return true;
}

bool MatchPinStore::rejectCandidate(const MatchPinKey& key,
                                    std::string_view providerId,
                                    const tfm::media::ExternalId& extId,
                                    std::int64_t nowMs) {
    const std::string k{keyStringOf(key)};
    const std::string rk{makeRejectKey(providerId, extId.id)};
    if (k.empty() || rk.empty()) {
        return false;
    }
    auto it{entries_.find(k)};
    if (it == entries_.end()) {
        if (entries_.size() >= kMaxEntries) {
            return false;
        }
        it = entries_.emplace(k, MatchPinEntry{}).first;
    }
    auto& list{it->second.rejectedKeys};
    if (std::find(list.begin(), list.end(), rk) != list.end()) {
        return true;
    }
    if (list.size() >= kMaxRejectionsPerKey) {
        return false;
    }
    list.push_back(rk);
    it->second.updatedAtMs = nowMs;
    return true;
}

void MatchPinStore::clearRejections(const MatchPinKey& key) {
    const std::string k{keyStringOf(key)};
    const auto it{entries_.find(k)};
    if (it == entries_.end()) {
        return;
    }
    it->second.rejectedKeys.clear();
    if (!it->second.pinnedId.has_value()) {
        entries_.erase(it);
    }
}

std::vector<std::pair<std::string, MatchPinEntry>> MatchPinStore::listEntries() const {
    std::vector<std::pair<std::string, MatchPinEntry>> out{};
    out.reserve(entries_.size());
    for (const auto& [k, entry] : entries_) {
        out.emplace_back(k, entry);
    }
    return out;
}

bool MatchPinStore::unpinKey(std::string_view mapKey) {
    const auto it{entries_.find(mapKey)};
    if ((it == entries_.end()) || !it->second.pinnedId.has_value()) {
        return false;
    }
    it->second.pinnedId.reset();
    it->second.pinnedProvider.clear();
    if (it->second.rejectedKeys.empty()) {
        entries_.erase(it);
    }
    return true;
}

bool MatchPinStore::clearRejKey(std::string_view mapKey) {
    const auto it{entries_.find(mapKey)};
    if ((it == entries_.end()) || it->second.rejectedKeys.empty()) {
        return false;
    }
    it->second.rejectedKeys.clear();
    if (!it->second.pinnedId.has_value()) {
        entries_.erase(it);
    }
    return true;
}

std::optional<tfm::media::ExternalId> MatchPinStore::lookupPin(const MatchPinKey& key,
                                                               std::string* outProvider) const {
    const std::string k{keyStringOf(key)};
    const auto it{entries_.find(k)};
    if (it == entries_.end() || !it->second.pinnedId.has_value()) {
        return std::nullopt;
    }
    if (outProvider != nullptr) {
        *outProvider = it->second.pinnedProvider;
    }
    return it->second.pinnedId;
}

bool MatchPinStore::isRejected(const MatchPinKey& key,
                               std::string_view providerId,
                               const tfm::media::ExternalId& extId) const noexcept {
    const std::string k{keyStringOf(key)};
    const auto it{entries_.find(k)};
    if (it == entries_.end()) {
        return false;
    }
    const std::string rk{makeRejectKey(providerId, extId.id)};
    return std::find(it->second.rejectedKeys.begin(), it->second.rejectedKeys.end(), rk) !=
           it->second.rejectedKeys.end();
}

} // namespace tfm::scraper
