/// @file ScraperConfigStore.cpp
/// @brief Implementation of atomic JSON persistence for per-provider ScraperConfig.
#include "ScraperConfigStore.h"

#include <cstddef>
#include <cstdint>

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "JsonLite.h"
#include "ScraperUtils.h"
#include "ScraperValueObjects.h"

namespace tfm::scraper {

namespace {

void appendEscaped(std::string& out, std::string_view raw) {
    out.push_back('"');
    for (const char ch : raw) {
        const auto byte{static_cast<std::uint8_t>(ch)};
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

void appendStringList(std::string& out, const std::vector<std::string>& items) {
    out.push_back('[');
    for (std::size_t i{0U}; i < items.size(); ++i) {
        if (i > 0U) {
            out += ", ";
        }
        appendEscaped(out, items[i]);
    }
    out.push_back(']');
}

[[nodiscard]] std::string serialize(const ScraperConfig& config,
                                    const std::vector<ScraperOptionDef>& schema,
                                    bool redactSecrets) {
    std::string out{};
    out.reserve(512U);
    out += "{\n";
    out += "  \"version\": " + std::to_string(ScraperConfigStore::kCurrentVersion) + ",\n";
    out += "  \"providerId\": ";
    appendEscaped(out, config.providerId);
    out += ",\n";
    out += "  \"baseUrl\": ";
    appendEscaped(out, config.baseUrl);
    out += ",\n";
    out += "  \"allowPrivateBaseUrl\": ";
    out += config.allowPrivateBaseUrl ? "true" : "false";
    out += ",\n";
    out += "  \"timeoutMs\": " + std::to_string(config.timeoutMs) + ",\n";
    out += "  \"apiKey\": ";
    if (redactSecrets) {
        appendEscaped(out, config.apiKey.redacted());
    } else {
        appendEscaped(out, config.apiKey.raw());
    }
    out += ",\n";
    out += "  \"options\": {";

    bool first{true};
    for (const ScraperOptionDef& def : schema) {
        if (def.type == ScraperOptionType::SectionLabel) {
            continue;
        }
        const auto it{config.options.find(def.key)};
        const ScraperOptionValue& val{(it != config.options.end()) ? it->second : def.defaultValue};

        if (!first) {
            out.push_back(',');
        }
        first = false;
        out += "\n    ";
        appendEscaped(out, def.key);
        out += ": ";

        switch (def.type) {
            case ScraperOptionType::Text:
                appendEscaped(out, val.textValue);
                break;
            case ScraperOptionType::Secret:
                if (redactSecrets) {
                    appendEscaped(out, val.textValue.empty() ? "<EMPTY>" : "<REDACTED>");
                } else {
                    appendEscaped(out, val.textValue);
                }
                break;
            case ScraperOptionType::Bool:
                out += val.boolValue ? "true" : "false";
                break;
            case ScraperOptionType::Int:
                out += std::to_string(val.intValue);
                break;
            case ScraperOptionType::Select:
                appendEscaped(out, val.textValue);
                break;
            case ScraperOptionType::MultiSelect:
                appendStringList(out, val.listValue);
                break;
            case ScraperOptionType::SectionLabel:
                break;
        }
    }

    if (!first) {
        out.push_back('\n');
        out += "  ";
    }
    out += "}\n}\n";
    return out;
}

[[nodiscard]] bool parseOptionNode(const ScraperOptionDef& def,
                                   const tfm::file::JsonValue& node,
                                   ScraperOptionValue& outValue) {
    ScraperOptionValue raw{};
    raw.type = def.type;

    switch (def.type) {
        case ScraperOptionType::Text:
        case ScraperOptionType::Secret:
        case ScraperOptionType::Select:
            if (!node.isString()) {
                return false;
            }
            raw.textValue = node.stringVal;
            return normalizeOptVal(def, raw, outValue);

        case ScraperOptionType::Bool:
            if (!node.isBool()) {
                return false;
            }
            raw.boolValue = node.boolVal;
            outValue = raw;
            return true;

        case ScraperOptionType::Int: {
            std::int64_t parsed{0};
            if (!node.readInt64(parsed)) {
                return false;
            }
            raw.intValue = parsed;
            (void)normalizeOptVal(def, raw, outValue);
            return true;
        }

        case ScraperOptionType::MultiSelect: {
            if (!node.isArray() || (node.arrayVal.size() > ScraperOptionDef::kMaxChoices)) {
                return false;
            }
            raw.listValue.reserve(node.arrayVal.size());
            for (const tfm::file::JsonValue& elem : node.arrayVal) {
                if (!elem.isString()) {
                    return false;
                }
                raw.listValue.push_back(elem.stringVal);
            }
            (void)normalizeOptVal(def, raw, outValue);
            return true;
        }

        case ScraperOptionType::SectionLabel:
            return true;
    }
    return false;
}

} // namespace

ScraperConfigStore::ScraperConfigStore(std::string configDir)
    : configDir_{std::move(configDir)} {}

bool ScraperConfigStore::configPathFor(std::string_view providerId, std::string& outPath) const {
    const std::optional<ScraperId> valid{ScraperId::create(providerId)};
    if (!valid.has_value() || configDir_.empty()) {
        return false;
    }
    outPath = configDir_;
    if (outPath.back() != '/' && outPath.back() != '\\') {
        outPath.push_back('/');
    }
    outPath += valid->str();
    outPath += ".json";
    return true;
}

ScraperConfig ScraperConfigStore::defaultsFor(std::string_view providerId,
                                              const std::vector<ScraperOptionDef>& schema) {
    ScraperConfig cfg{};
    cfg.providerId = std::string{providerId};
    for (const ScraperOptionDef& def : schema) {
        if (def.type == ScraperOptionType::SectionLabel) {
            continue;
        }
        cfg.options[def.key] = def.defaultValue;
    }
    return cfg;
}

std::string ScraperConfigStore::toJson(const ScraperConfig& config,
                                       const std::vector<ScraperOptionDef>& schema) {
    return serialize(config, schema, false);
}

std::string ScraperConfigStore::toRedactedJson(const ScraperConfig& config,
                                               const std::vector<ScraperOptionDef>& schema) {
    return serialize(config, schema, true);
}

bool ScraperConfigStore::fromJson(std::string_view jsonText,
                                  std::string_view expectedProviderId,
                                  const std::vector<ScraperOptionDef>& schema,
                                  ScraperConfig& outConfig) {
    if (jsonText.empty() || (jsonText.size() > kMaxConfigBytes)) {
        return false;
    }
    if (!ScraperId::create(expectedProviderId).has_value()) {
        return false;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(jsonText, root) != tfm::file::JsonError::Ok) {
        return false;
    }
    if (!root.isObject()) {
        return false;
    }

    std::uint32_t version{0U};
    if (!root.readU32("version", version) || (version != kCurrentVersion)) {
        return false;
    }

    std::string providerId{};
    if (!root.readStr("providerId", providerId) || (providerId != expectedProviderId)) {
        return false;
    }

    ScraperConfig parsed{defaultsFor(expectedProviderId, schema)};

    if (!root.readStr("baseUrl", parsed.baseUrl) ||
        (parsed.baseUrl.size() > ScraperOptionDef::kMaxTextBytes)) {
        return false;
    }
    if (!root.readBool("allowPrivateBaseUrl", parsed.allowPrivateBaseUrl)) {
        return false;
    }
    if (!parsed.baseUrl.empty() &&
        (validateBaseUrl(parsed.baseUrl, parsed.allowPrivateBaseUrl) != UrlGuardResult::Ok)) {
        return false;
    }

    std::uint32_t timeoutMs{parsed.timeoutMs};
    if (!root.readU32("timeoutMs", timeoutMs)) {
        return false;
    }
    if (timeoutMs == 0U) {
        return false;
    }
    parsed.timeoutMs = timeoutMs;

    std::string apiKeyRaw{};
    if (!root.readStr("apiKey", apiKeyRaw) ||
        (apiKeyRaw.size() > ScraperOptionDef::kMaxTextBytes)) {
        return false;
    }
    parsed.apiKey = ApiKey{std::move(apiKeyRaw)};

    const tfm::file::JsonValue* optsNode{root.find("options")};
    if (optsNode != nullptr) {
        if (!optsNode->isObject()) {
            return false;
        }
        for (const ScraperOptionDef& def : schema) {
            if (def.type == ScraperOptionType::SectionLabel) {
                continue;
            }
            const tfm::file::JsonValue* valNode{optsNode->find(def.key)};
            if (valNode == nullptr) {
                continue;
            }
            ScraperOptionValue normalized{};
            if (!parseOptionNode(def, *valNode, normalized)) {
                return false;
            }
            parsed.options[def.key] = std::move(normalized);
        }
    }

    outConfig = std::move(parsed);
    return true;
}

tfm::file::FileError ScraperConfigStore::load(const tfm::file::IFileSystem& fs,
                                              std::string_view providerId,
                                              const std::vector<ScraperOptionDef>& schema,
                                              ScraperConfig& outConfig) const {
    std::string path{};
    if (!configPathFor(providerId, path)) {
        return tfm::file::FileError::InvalidPath;
    }

    std::vector<std::uint8_t> raw{};
    const tfm::file::FileError readErr{fs.readBytes(path, raw)};
    if (readErr == tfm::file::FileError::NotFound) {
        outConfig = defaultsFor(providerId, schema);
        return tfm::file::FileError::Ok;
    }
    if (readErr != tfm::file::FileError::Ok) {
        return readErr;
    }
    if (raw.size() > kMaxConfigBytes) {
        return tfm::file::FileError::IoError;
    }

    std::string bytes{};
    bytes.reserve(raw.size());
    for (const std::uint8_t b : raw) {
        bytes.push_back(static_cast<char>(b));
    }

    if (!fromJson(bytes, providerId, schema, outConfig)) {
        return tfm::file::FileError::IoError;
    }

    // Resolve keychain sentinels when an available ISecretStore is attached.
    // Never leave the literal sentinel "__keychain__" as an active credential.
    auto resolveSecret = [&](std::string_view key, std::string& val) {
        if (val != kKeychainSentinel) {
            return;
        }
        val.clear();
        if ((secretStore_ != nullptr) && secretStore_->isAvailable()) {
            std::string resolved{};
            if (secretStore_->get(key, resolved) == SecretError::Ok) {
                val = std::move(resolved);
            }
        }
    };

    const std::string keyPrefix{"scraper." + std::string{providerId} + "."};
    if (outConfig.apiKey.raw() == kKeychainSentinel) {
        std::string apiVal{outConfig.apiKey.raw()};
        resolveSecret(keyPrefix + "apiKey", apiVal);
        outConfig.apiKey = ApiKey{apiVal};
        secureZeroStr(apiVal);
    }
    for (const ScraperOptionDef& def : schema) {
        if (def.type != ScraperOptionType::Secret) {
            continue;
        }
        const auto it{outConfig.options.find(def.key)};
        if (it != outConfig.options.end()) {
            resolveSecret(keyPrefix + def.key, it->second.textValue);
        }
    }
    return tfm::file::FileError::Ok;
}

tfm::file::FileError ScraperConfigStore::save(tfm::file::IFileSystem& fs,
                                              const std::vector<ScraperOptionDef>& schema,
                                              const ScraperConfig& config) const {
    std::string path{};
    if (!configPathFor(config.providerId, path)) {
        return tfm::file::FileError::InvalidPath;
    }
    if (!config.baseUrl.empty() &&
        (validateBaseUrl(config.baseUrl, config.allowPrivateBaseUrl) != UrlGuardResult::Ok)) {
        return tfm::file::FileError::InvalidPath;
    }

    ScraperConfig toPersist{config};
    const bool keychainActive{(secretStore_ != nullptr) && secretStore_->isAvailable()};
    bool hasPlaintextSecret{false};
    if (keychainActive) {
        const std::string keyPrefix{"scraper." + config.providerId + "."};
        // Fail closed on keychain write errors: never downgrade to plaintext on disk.
        auto offloadSecret = [&](std::string_view key, std::string& val) -> bool {
            if (val.empty()) {
                const SecretError er{secretStore_->erase(key)};
                return (er == SecretError::Ok) || (er == SecretError::NotFound);
            }
            if (secretStore_->set(key, val) != SecretError::Ok) {
                return false;
            }
            secureZeroStr(val);
            val = std::string{kKeychainSentinel};
            return true;
        };

        std::string apiVal{toPersist.apiKey.raw()};
        if (!offloadSecret(keyPrefix + "apiKey", apiVal)) {
            secureZeroStr(apiVal);
            return tfm::file::FileError::IoError;
        }
        toPersist.apiKey = ApiKey{apiVal};
        secureZeroStr(apiVal);

        for (const ScraperOptionDef& def : schema) {
            if (def.type != ScraperOptionType::Secret) {
                continue;
            }
            const auto it{toPersist.options.find(def.key)};
            if (it == toPersist.options.end()) {
                continue;
            }
            if (!offloadSecret(keyPrefix + def.key, it->second.textValue)) {
                return tfm::file::FileError::IoError;
            }
        }
    } else {
        hasPlaintextSecret = !toPersist.apiKey.empty();
        if (!hasPlaintextSecret) {
            for (const ScraperOptionDef& def : schema) {
                if (def.type != ScraperOptionType::Secret) {
                    continue;
                }
                const auto it{toPersist.options.find(def.key)};
                if ((it != toPersist.options.end()) && !it->second.textValue.empty()) {
                    hasPlaintextSecret = true;
                    break;
                }
            }
        }
    }

    const tfm::file::FileError dirErr{fs.createDirs(configDir_)};
    if (dirErr != tfm::file::FileError::Ok) {
        return dirErr;
    }

    std::string payload{toJson(toPersist, schema)};
    std::vector<std::uint8_t> raw{};
    raw.reserve(payload.size());
    for (const char ch : payload) {
        raw.push_back(static_cast<std::uint8_t>(ch));
    }
    const tfm::file::FileError writeErr{fs.writeAtomic(path, raw)};
    if (hasPlaintextSecret) {
        secureZeroStr(payload);
        secureZero(raw.data(), raw.size());
    }
    if (writeErr != tfm::file::FileError::Ok) {
        return writeErr;
    }
    if (hasPlaintextSecret) {
        const tfm::file::FileError modeErr{fs.setPrivateMode(path)};
        if (modeErr != tfm::file::FileError::Ok) {
            return modeErr;
        }
    }
    return tfm::file::FileError::Ok;
}

tfm::file::FileError ScraperConfigStore::reset(tfm::file::IFileSystem& fs,
                                               std::string_view providerId,
                                               const std::vector<ScraperOptionDef>& schema) const {
    if ((secretStore_ != nullptr) && secretStore_->isAvailable()) {
        const std::string keyPrefix{"scraper." + std::string{providerId} + "."};
        static_cast<void>(secretStore_->erase(keyPrefix + "apiKey"));
        for (const ScraperOptionDef& def : schema) {
            if (def.type == ScraperOptionType::Secret) {
                static_cast<void>(secretStore_->erase(keyPrefix + def.key));
            }
        }
    }
    const ScraperConfig defaults{defaultsFor(providerId, schema)};
    return save(fs, schema, defaults);
}

} // namespace tfm::scraper
