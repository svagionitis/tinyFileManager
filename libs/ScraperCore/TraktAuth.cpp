/// @file TraktAuth.cpp
/// @brief Implementation of Trakt.tv v2 OAuth 2.0 Device Flow client and token store.
#include "TraktAuth.h"

#include <cstddef>
#include <cstdint>

#include <chrono>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "CatalogExporter.h"
#include "JsonLite.h"

namespace tfm::scraper {

namespace {

[[nodiscard]] std::string makeUrl(const TraktCredentials& creds, std::string_view endpoint) {
    std::string base{creds.apiBaseUrl.empty() ? std::string{"https://api.trakt.tv"}
                                              : creds.apiBaseUrl};
    while (!base.empty() && base.back() == '/') {
        base.pop_back();
    }
    base.append(endpoint);
    return base;
}

[[nodiscard]] HttpRequest makeJsonPostReq(const TraktCredentials& creds,
                                          std::string_view endpoint) {
    HttpRequest req{};
    req.url = makeUrl(creds, endpoint);
    req.maxBodyBytes = TraktAuthStore::kMaxAuthBytes;
    req.headers.emplace_back("Content-Type", "application/json");
    req.headers.emplace_back("trakt-api-version", "2");
    req.headers.emplace_back("trakt-api-key", creds.clientId);
    req.headers.emplace_back("User-Agent", "tinyFileManager/1.0");
    return req;
}

[[nodiscard]] std::int64_t currentEpochSec() noexcept {
    const auto now{std::chrono::system_clock::now().time_since_epoch()};
    return std::chrono::duration_cast<std::chrono::seconds>(now).count();
}

[[nodiscard]] bool parseTokenResponse(std::string_view body, TraktTokenSet& outTokens) {
    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return false;
    }
    const std::string_view acc{root.getString("access_token")};
    if (acc.empty()) {
        return false;
    }
    outTokens = TraktTokenSet{};
    outTokens.accessToken = std::string{acc};
    outTokens.refreshToken = std::string{root.getString("refresh_token")};
    const std::int64_t created{root.getInt64("created_at", 0)};
    outTokens.createdAtSec = (created > 0) ? created : currentEpochSec();
    const std::int64_t exp{root.getInt64("expires_in", 0)};
    outTokens.expiresInSec =
        (exp > 0 && exp <= static_cast<std::int64_t>(std::numeric_limits<std::uint32_t>::max()))
            ? static_cast<std::uint32_t>(exp)
            : 0U;
    return true;
}

} // namespace

bool TraktTokenSet::isExpired(std::int64_t nowSec) const noexcept {
    if (accessToken.empty()) {
        return true;
    }
    if (expiresInSec == 0U || createdAtSec <= 0) {
        return false;
    }
    const std::int64_t expDelta{static_cast<std::int64_t>(expiresInSec)};
    if (createdAtSec > (std::numeric_limits<std::int64_t>::max() - expDelta)) {
        return false;
    }
    return nowSec >= (createdAtSec + expDelta);
}

bool TraktTokenSet::needsRefresh(std::int64_t nowSec, std::uint32_t marginSec) const noexcept {
    if (accessToken.empty() || refreshToken.empty()) {
        return false;
    }
    if (expiresInSec == 0U || createdAtSec <= 0) {
        return false;
    }
    const std::int64_t expDelta{static_cast<std::int64_t>(expiresInSec)};
    if (createdAtSec > (std::numeric_limits<std::int64_t>::max() - expDelta)) {
        return false;
    }
    const std::int64_t expiresAt{createdAtSec + expDelta};
    const std::int64_t margin{static_cast<std::int64_t>(marginSec)};
    const std::int64_t refreshAt{(expiresAt > margin) ? (expiresAt - margin) : 0};
    return nowSec >= refreshAt;
}

std::string TraktTokenSet::redactToken(std::string_view token) {
    if (token.empty()) {
        return std::string{"(empty)"};
    }
    if (token.size() <= 4U) {
        return std::string{"****"};
    }
    std::string out{"****"};
    out.append(token.substr(token.size() - 4U));
    return out;
}

std::string TraktAuthStore::toJson(const TraktCredentials& creds,
                                   const TraktTokenSet& tokens) {
    std::string out{};
    out.reserve(512U);
    out.append("{\n  \"version\": ");
    out.append(std::to_string(kCurrentVersion));
    out.append(",\n  \"clientId\": \"");
    out.append(tfm::media::CatalogExporter::escapeJson(creds.clientId));
    out.append("\",\n  \"clientSecret\": \"");
    out.append(tfm::media::CatalogExporter::escapeJson(creds.clientSecret));
    out.append("\",\n  \"apiBaseUrl\": \"");
    out.append(tfm::media::CatalogExporter::escapeJson(creds.apiBaseUrl));
    out.append("\",\n  \"accessToken\": \"");
    out.append(tfm::media::CatalogExporter::escapeJson(tokens.accessToken));
    out.append("\",\n  \"refreshToken\": \"");
    out.append(tfm::media::CatalogExporter::escapeJson(tokens.refreshToken));
    out.append("\",\n  \"createdAtSec\": ");
    out.append(std::to_string(tokens.createdAtSec));
    out.append(",\n  \"expiresInSec\": ");
    out.append(std::to_string(tokens.expiresInSec));
    out.append("\n}\n");
    return out;
}

bool TraktAuthStore::fromJson(std::string_view jsonText,
                              TraktCredentials& outCreds,
                              TraktTokenSet& outTokens) {
    outCreds = TraktCredentials{};
    outTokens = TraktTokenSet{};
    if (jsonText.empty() || jsonText.size() > kMaxAuthBytes) {
        return false;
    }
    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(jsonText, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return false;
    }
    outCreds.clientId = std::string{root.getString("clientId")};
    outCreds.clientSecret = std::string{root.getString("clientSecret")};
    const std::string_view base{root.getString("apiBaseUrl")};
    if (!base.empty()) {
        outCreds.apiBaseUrl = std::string{base};
    }
    outTokens.accessToken = std::string{root.getString("accessToken")};
    outTokens.refreshToken = std::string{root.getString("refreshToken")};
    outTokens.createdAtSec = root.getInt64("createdAtSec", 0);
    const std::int64_t exp{root.getInt64("expiresInSec", 0)};
    outTokens.expiresInSec =
        (exp > 0 && exp <= static_cast<std::int64_t>(std::numeric_limits<std::uint32_t>::max()))
            ? static_cast<std::uint32_t>(exp)
            : 0U;
    return true;
}

tfm::file::FileError TraktAuthStore::load(const tfm::file::IFileSystem& fs,
                                          std::string_view filePath,
                                          TraktCredentials& outCreds,
                                          TraktTokenSet& outTokens) {
    outCreds = TraktCredentials{};
    outTokens = TraktTokenSet{};
    if (!fs.exists(filePath)) {
        return tfm::file::FileError::Ok;
    }
    std::vector<std::uint8_t> raw{};
    const tfm::file::FileError err{fs.readRange(filePath, 0U, kMaxAuthBytes + 1U, raw)};
    if (err != tfm::file::FileError::Ok) {
        return err;
    }
    const std::string_view text{reinterpret_cast<const char*>(raw.data()), raw.size()};
    if (!fromJson(text, outCreds, outTokens)) {
        outCreds = TraktCredentials{};
        outTokens = TraktTokenSet{};
        return tfm::file::FileError::InvalidPath;
    }
    return tfm::file::FileError::Ok;
}

tfm::file::FileError TraktAuthStore::save(tfm::file::IFileSystem& fs,
                                          std::string_view filePath,
                                          const TraktCredentials& creds,
                                          const TraktTokenSet& tokens) {
    const std::size_t slash{filePath.find_last_of("/\\")};
    if ((slash != std::string_view::npos) && (slash > 0U)) {
        (void)fs.createDirs(filePath.substr(0U, slash));
    }
    const std::string json{toJson(creds, tokens)};
    std::vector<std::uint8_t> bytes{};
    bytes.reserve(json.size());
    for (const char ch : json) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return fs.writeAtomic(filePath, bytes);
}

tfm::file::FileError TraktAuthStore::clear(tfm::file::IFileSystem& fs,
                                           std::string_view filePath) {
    if (!fs.exists(filePath)) {
        return tfm::file::FileError::Ok;
    }
    return fs.removeFile(filePath);
}

TraktAuthClient::TraktAuthClient(IHttpClient& http) noexcept : http_{http} {}

std::string_view TraktAuthClient::statusSlug(TraktAuthStatus status) noexcept {
    switch (status) {
        case TraktAuthStatus::Ok:
            return "ok";
        case TraktAuthStatus::Pending:
            return "pending";
        case TraktAuthStatus::SlowDown:
            return "slow-down";
        case TraktAuthStatus::Expired:
            return "expired";
        case TraktAuthStatus::Denied:
            return "denied";
        case TraktAuthStatus::AlreadyUsed:
            return "already-used";
        case TraktAuthStatus::InvalidCode:
            return "invalid-code";
        case TraktAuthStatus::InvalidCredentials:
            return "invalid-credentials";
        case TraktAuthStatus::NetworkError:
            return "network-error";
        case TraktAuthStatus::ParseError:
            return "parse-error";
    }
    return "unknown";
}

TraktAuthStatus TraktAuthClient::requestDeviceCode(const TraktCredentials& creds,
                                                   TraktDeviceCode& outCode) const {
    outCode = TraktDeviceCode{};
    if (creds.clientId.empty()) {
        return TraktAuthStatus::InvalidCredentials;
    }
    const HttpRequest req{makeJsonPostReq(creds, "/oauth/device/code")};
    const std::string body{"{\"client_id\":\"" +
                           tfm::media::CatalogExporter::escapeJson(creds.clientId) + "\"}"};
    HttpResponse resp{};
    if (!http_.post(req, body, resp) || resp.statusCode == 0U) {
        return TraktAuthStatus::NetworkError;
    }
    if (resp.statusCode == 401U || resp.statusCode == 403U) {
        return TraktAuthStatus::InvalidCredentials;
    }
    if (resp.statusCode == 429U) {
        return TraktAuthStatus::SlowDown;
    }
    if (resp.statusCode != 200U) {
        return TraktAuthStatus::NetworkError;
    }
    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(resp.body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return TraktAuthStatus::ParseError;
    }
    outCode.deviceCode = std::string{root.getString("device_code")};
    outCode.userCode = std::string{root.getString("user_code")};
    outCode.verificationUrl = std::string{root.getString("verification_url")};
    if (outCode.deviceCode.empty() || outCode.userCode.empty()) {
        outCode = TraktDeviceCode{};
        return TraktAuthStatus::ParseError;
    }
    const std::int64_t exp{root.getInt64("expires_in", 600)};
    const std::int64_t iv{root.getInt64("interval", 5)};
    outCode.expiresInSec = (exp > 0 && exp <= 86400) ? static_cast<std::uint32_t>(exp) : 600U;
    outCode.intervalSec = (iv > 0 && iv <= 300) ? static_cast<std::uint32_t>(iv) : 5U;
    return TraktAuthStatus::Ok;
}

TraktAuthStatus TraktAuthClient::pollDeviceToken(const TraktCredentials& creds,
                                                 std::string_view deviceCode,
                                                 TraktTokenSet& outTokens) const {
    outTokens = TraktTokenSet{};
    if (creds.clientId.empty() || creds.clientSecret.empty()) {
        return TraktAuthStatus::InvalidCredentials;
    }
    if (deviceCode.empty()) {
        return TraktAuthStatus::InvalidCode;
    }
    const HttpRequest req{makeJsonPostReq(creds, "/oauth/device/token")};
    const std::string body{
        "{\"code\":\"" + tfm::media::CatalogExporter::escapeJson(deviceCode) +
        "\",\"client_id\":\"" + tfm::media::CatalogExporter::escapeJson(creds.clientId) +
        "\",\"client_secret\":\"" + tfm::media::CatalogExporter::escapeJson(creds.clientSecret) + "\"}"};
    HttpResponse resp{};
    if (!http_.post(req, body, resp) || resp.statusCode == 0U) {
        return TraktAuthStatus::NetworkError;
    }
    if (resp.statusCode == 200U) {
        return parseTokenResponse(resp.body, outTokens) ? TraktAuthStatus::Ok
                                                        : TraktAuthStatus::ParseError;
    }
    if (resp.statusCode == 400U) {
        return TraktAuthStatus::Pending;
    }
    if (resp.statusCode == 401U || resp.statusCode == 403U) {
        return TraktAuthStatus::InvalidCredentials;
    }
    if (resp.statusCode == 404U) {
        return TraktAuthStatus::InvalidCode;
    }
    if (resp.statusCode == 409U) {
        return TraktAuthStatus::AlreadyUsed;
    }
    if (resp.statusCode == 410U) {
        return TraktAuthStatus::Expired;
    }
    if (resp.statusCode == 418U) {
        return TraktAuthStatus::Denied;
    }
    if (resp.statusCode == 429U) {
        return TraktAuthStatus::SlowDown;
    }
    return TraktAuthStatus::NetworkError;
}

TraktAuthStatus TraktAuthClient::refreshAccessToken(const TraktCredentials& creds,
                                                    const TraktTokenSet& current,
                                                    TraktTokenSet& outTokens) const {
    outTokens = TraktTokenSet{};
    if (creds.clientId.empty() || creds.clientSecret.empty() || current.refreshToken.empty()) {
        return TraktAuthStatus::InvalidCredentials;
    }
    const HttpRequest req{makeJsonPostReq(creds, "/oauth/token")};
    const std::string body{
        "{\"refresh_token\":\"" + tfm::media::CatalogExporter::escapeJson(current.refreshToken) +
        "\",\"client_id\":\"" + tfm::media::CatalogExporter::escapeJson(creds.clientId) +
        "\",\"client_secret\":\"" + tfm::media::CatalogExporter::escapeJson(creds.clientSecret) +
        "\",\"redirect_uri\":\"urn:ietf:wg:oauth:2.0:oob\",\"grant_type\":\"refresh_token\"}"};
    HttpResponse resp{};
    if (!http_.post(req, body, resp) || resp.statusCode == 0U) {
        return TraktAuthStatus::NetworkError;
    }
    if (resp.statusCode == 401U || resp.statusCode == 403U) {
        return TraktAuthStatus::InvalidCredentials;
    }
    if (resp.statusCode == 429U) {
        return TraktAuthStatus::SlowDown;
    }
    if (resp.statusCode != 200U) {
        return TraktAuthStatus::NetworkError;
    }
    return parseTokenResponse(resp.body, outTokens) ? TraktAuthStatus::Ok
                                                    : TraktAuthStatus::ParseError;
}

TraktAuthStatus TraktAuthClient::revokeToken(const TraktCredentials& creds,
                                             std::string_view accessToken) const {
    if (creds.clientId.empty() || creds.clientSecret.empty() || accessToken.empty()) {
        return TraktAuthStatus::InvalidCredentials;
    }
    const HttpRequest req{makeJsonPostReq(creds, "/oauth/revoke")};
    const std::string body{
        "{\"token\":\"" + tfm::media::CatalogExporter::escapeJson(accessToken) +
        "\",\"client_id\":\"" + tfm::media::CatalogExporter::escapeJson(creds.clientId) +
        "\",\"client_secret\":\"" + tfm::media::CatalogExporter::escapeJson(creds.clientSecret) + "\"}"};
    HttpResponse resp{};
    if (!http_.post(req, body, resp) || resp.statusCode == 0U) {
        return TraktAuthStatus::NetworkError;
    }
    return (resp.statusCode == 200U) ? TraktAuthStatus::Ok : TraktAuthStatus::NetworkError;
}

} // namespace tfm::scraper
