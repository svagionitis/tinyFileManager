/// @file FieldProvenance.cpp
/// @brief Implementation of per-field provenance helpers and bounded JSON codec.
#include "FieldProvenance.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>

#include "JsonLite.h"

namespace tfm::media {

namespace {

void appendEscapedJson(std::string& out, std::string_view raw) {
    out.push_back('"');
    for (const char ch : raw) {
        const auto byte{static_cast<std::uint8_t>(ch)};
        switch (ch) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (byte >= 0x20U) {
                    out.push_back(ch);
                }
                break;
        }
    }
    out.push_back('"');
}

[[nodiscard]] bool isValidFieldKey(std::string_view key) noexcept {
    if (key.empty() || (key.size() > 64U)) {
        return false;
    }
    for (const char ch : key) {
        const bool ok{((ch >= 'a') && (ch <= 'z')) ||
                      ((ch >= 'A') && (ch <= 'Z')) ||
                      ((ch >= '0') && (ch <= '9')) ||
                      (ch == '_') || (ch == '-')};
        if (!ok) {
            return false;
        }
    }
    return true;
}

} // namespace

void markFieldManual(FieldProvenanceMap& prov,
                     std::string_view key,
                     std::int64_t nowMs) {
    if (!isValidFieldKey(key)) {
        return;
    }
    FieldOrigin origin{};
    origin.providerId = "manual";
    origin.updatedAtMs = nowMs;
    origin.isManualEdit = true;
    prov[std::string{key}] = origin;
}

void clearFieldManual(FieldProvenanceMap& prov, std::string_view key) {
    const auto it{prov.find(key)};
    if (it != prov.end()) {
        it->second.isManualEdit = false;
    }
}

bool isFieldManual(const FieldProvenanceMap& prov,
                   std::string_view key) noexcept {
    const auto it{prov.find(key)};
    return (it != prov.end()) && it->second.isManualEdit;
}

bool isFieldFresh(const FieldProvenanceMap& prov,
                  std::string_view key,
                  std::int64_t nowMs,
                  std::int64_t maxAgeMs) noexcept {
    if (maxAgeMs <= 0) {
        return false;
    }
    const auto it{prov.find(key)};
    if (it == prov.end()) {
        return false;
    }
    const std::int64_t updated{it->second.updatedAtMs};
    if ((updated <= 0) || (nowMs < updated)) {
        return false;
    }
    return (nowMs - updated) < maxAgeMs;
}

std::string serializeProvenance(const FieldProvenanceMap& prov) {
    std::string out{};
    out.reserve(prov.size() * 64U + 4U);
    out.push_back('{');
    bool first{true};
    std::size_t count{0U};
    for (const auto& kv : prov) {
        if (count >= kMaxProvenanceEntries) {
            break;
        }
        if (!first) {
            out.push_back(',');
        }
        first = false;
        appendEscapedJson(out, kv.first);
        out += ":{\"provider\":";
        appendEscapedJson(out, kv.second.providerId);
        out += ",\"updatedAtMs\":" + std::to_string(kv.second.updatedAtMs);
        out += std::string{",\"manual\":"} + (kv.second.isManualEdit ? "true" : "false");
        out.push_back('}');
        ++count;
    }
    out.push_back('}');
    return out;
}

bool parseProvenance(std::string_view jsonText, FieldProvenanceMap& outProv) {
    outProv.clear();
    if (jsonText.empty() || (jsonText.size() > kMaxProvenanceBytes)) {
        return false;
    }
    tfm::file::JsonValue root{};
    if ((tfm::file::JsonLite::parse(jsonText, root) != tfm::file::JsonError::Ok) ||
        !root.isObject()) {
        return false;
    }
    if (root.objectVal.size() > kMaxProvenanceEntries) {
        return false;
    }

    FieldProvenanceMap parsed{};
    for (const auto& kv : root.objectVal) {
        if (!isValidFieldKey(kv.first) || !kv.second.isObject()) {
            return false;
        }
        FieldOrigin origin{};
        if (!kv.second.readStr("provider", origin.providerId) ||
            (origin.providerId.size() > 64U) ||
            !kv.second.readI64("updatedAtMs", origin.updatedAtMs) ||
            !kv.second.readBool("manual", origin.isManualEdit)) {
            return false;
        }
        parsed[kv.first] = origin;
    }
    outProv = parsed;
    return true;
}

} // namespace tfm::media
