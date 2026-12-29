/// @file BatchRetryQueue.cpp
/// @brief Implementation of bounded, atomic JSON BatchRetryQueue.
#include "BatchRetryQueue.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "FileTypes.h"
#include "IFileSystem.h"
#include "JsonLite.h"
#include "ScraperTypes.h"

namespace tfm::scraper {

namespace {

[[nodiscard]] bool isSafeQueuePath(std::string_view path) noexcept {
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

[[nodiscard]] std::int64_t computeBackoffMs(std::uint32_t attempts) noexcept {
    std::int64_t delay{BatchRetryQueue::kBaseBackoffMs};
    const std::uint32_t shifts{(attempts > 1U) ? (attempts - 1U) : 0U};
    for (std::uint32_t i{0U}; i < shifts; ++i) {
        if (delay >= (BatchRetryQueue::kMaxBackoffMs / 2LL)) {
            return BatchRetryQueue::kMaxBackoffMs;
        }
        delay *= 2LL;
    }
    return std::min(delay, BatchRetryQueue::kMaxBackoffMs);
}

void appendEscapedJson(std::string& out, std::string_view raw) {
    out.push_back('"');
    for (const char ch : raw) {
        const auto byte{static_cast<std::uint8_t>(static_cast<unsigned char>(ch))};
        switch (ch) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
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

[[nodiscard]] std::string serializeQueue(
    const std::map<std::string, RetryItem, std::less<>>& items) {
    std::string out{};
    out.reserve(128U + (items.size() * 128U));
    out += "{\n  \"version\": " + std::to_string(BatchRetryQueue::kCurrentVersion) +
           ",\n  \"items\": [\n";
    std::size_t idx{0U};
    for (const auto& [k, it] : items) {
        (void)k;
        out += "    {\"itemKey\":";
        appendEscapedJson(out, it.itemKey);
        out += ",\"mediaKind\":" + std::to_string(static_cast<std::uint32_t>(it.mediaKind));
        out += ",\"providerId\":";
        appendEscapedJson(out, it.providerId);
        out += ",\"lastError\":" + std::to_string(static_cast<std::uint32_t>(it.lastError));
        out += ",\"attempts\":" + std::to_string(it.attempts);
        out += ",\"nextRetryAtMs\":" + std::to_string(it.nextRetryAtMs);
        out += ",\"updatedAtMs\":" + std::to_string(it.updatedAtMs) + "}";
        ++idx;
        if (idx < items.size()) {
            out.push_back(',');
        }
        out.push_back('\n');
    }
    out += "  ]\n}\n";
    return out;
}

} // namespace

bool BatchRetryQueue::load(const tfm::file::IFileSystem& fs, std::string_view filePath) {
    if (!isSafeQueuePath(filePath)) {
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
    const tfm::file::JsonValue* arr{root.find("items")};
    if (arr == nullptr || !arr->isArray() || arr->arrayVal.size() > kMaxEntries) {
        return false;
    }

    std::map<std::string, RetryItem, std::less<>> parsed{};
    for (const tfm::file::JsonValue& node : arr->arrayVal) {
        if (!node.isObject()) {
            return false;
        }
        RetryItem item{};
        std::uint32_t kindVal{0U};
        std::uint32_t errVal{0U};
        if (!node.readStr("itemKey", item.itemKey) || item.itemKey.empty() ||
            !node.readU32("mediaKind", kindVal) ||
            !node.readStr("providerId", item.providerId) ||
            !node.readU32("lastError", errVal) ||
            !node.readU32("attempts", item.attempts) ||
            !node.readI64("nextRetryAtMs", item.nextRetryAtMs) ||
            !node.readI64("updatedAtMs", item.updatedAtMs)) {
            return false;
        }
        if (kindVal > static_cast<std::uint32_t>(ScraperMediaKind::Song) ||
            errVal > static_cast<std::uint32_t>(ScraperError::NotSupported)) {
            return false;
        }
        item.mediaKind = static_cast<ScraperMediaKind>(kindVal);
        item.lastError = static_cast<ScraperError>(errVal);
        parsed.emplace(item.itemKey, std::move(item));
    }

    items_ = std::move(parsed);
    return true;
}

bool BatchRetryQueue::save(tfm::file::IFileSystem& fs, std::string_view filePath) const {
    if (!isSafeQueuePath(filePath)) {
        return false;
    }
    const std::string json{serializeQueue(items_)};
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

bool BatchRetryQueue::enqueue(std::string_view itemKey,
                              ScraperMediaKind kind,
                              std::string_view providerId,
                              ScraperError err,
                              std::int64_t nowMs,
                              std::int64_t retryAfterMs) {
    if (itemKey.empty()) {
        return false;
    }
    auto it{items_.find(itemKey)};
    if (it == items_.end()) {
        if (items_.size() >= kMaxEntries) {
            return false;
        }
        RetryItem fresh{};
        fresh.itemKey = std::string{itemKey};
        it = items_.emplace(fresh.itemKey, std::move(fresh)).first;
    }
    it->second.mediaKind = kind;
    it->second.providerId = std::string{providerId};
    it->second.lastError = err;
    it->second.attempts += 1U;
    it->second.updatedAtMs = nowMs;
    const std::int64_t delay{(retryAfterMs > 0LL) ? retryAfterMs : computeBackoffMs(it->second.attempts)};
    it->second.nextRetryAtMs = nowMs + delay;
    return true;
}

std::vector<RetryItem> BatchRetryQueue::collectDue(std::int64_t nowMs,
                                                   std::size_t maxItems) const {
    std::vector<RetryItem> due{};
    for (const auto& [k, item] : items_) {
        (void)k;
        if (item.nextRetryAtMs <= nowMs) {
            due.push_back(item);
        }
    }
    std::sort(due.begin(), due.end(), [](const RetryItem& a, const RetryItem& b) {
        if (a.nextRetryAtMs != b.nextRetryAtMs) {
            return a.nextRetryAtMs < b.nextRetryAtMs;
        }
        return a.itemKey < b.itemKey;
    });
    if (due.size() > maxItems) {
        due.resize(maxItems);
    }
    return due;
}

std::vector<RetryItem> BatchRetryQueue::listAll() const {
    std::vector<RetryItem> out{};
    out.reserve(items_.size());
    for (const auto& [k, item] : items_) {
        (void)k;
        out.push_back(item);
    }
    std::sort(out.begin(), out.end(), [](const RetryItem& a, const RetryItem& b) {
        if (a.nextRetryAtMs != b.nextRetryAtMs) {
            return a.nextRetryAtMs < b.nextRetryAtMs;
        }
        return a.itemKey < b.itemKey;
    });
    return out;
}

bool BatchRetryQueue::markSucceeded(std::string_view itemKey) {
    const auto it{items_.find(itemKey)};
    if (it == items_.end()) {
        return false;
    }
    items_.erase(it);
    return true;
}

std::size_t BatchRetryQueue::pruneExhausted(std::uint32_t maxAttempts) {
    std::size_t removed{0U};
    for (auto it{items_.begin()}; it != items_.end();) {
        if (it->second.attempts >= maxAttempts) {
            it = items_.erase(it);
            ++removed;
        } else {
            ++it;
        }
    }
    return removed;
}

} // namespace tfm::scraper
