/// @file KodiRpcClient.cpp
/// @brief Implementation of zero-Qt Kodi JSON-RPC 2.0 client over IHttpClient.
#include "KodiRpcClient.h"

#include <cstddef>
#include <cstdint>

#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "IHttpClient.h"
#include "JsonLite.h"
#include "MediaValueObjects.h"

namespace tfm::scraper {

namespace {

[[nodiscard]] bool hasControlChars(std::string_view text) noexcept {
    for (const char ch : text) {
        const std::uint8_t byte{static_cast<std::uint8_t>(static_cast<unsigned char>(ch))};
        if ((byte < 0x20U) || (byte == 0x7FU)) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] std::string encodeBase64(std::string_view input) {
    static constexpr std::array<char, 64U> kTable{
        'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P',
        'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', 'a', 'b', 'c', 'd', 'e', 'f',
        'g', 'h', 'i', 'j', 'k', 'l', 'm', 'n', 'o', 'p', 'q', 'r', 's', 't', 'u', 'v',
        'w', 'x', 'y', 'z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', '+', '/'};

    std::string out{};
    out.reserve(((input.size() + 2U) / 3U) * 4U);
    std::size_t i{0U};
    while (i < input.size()) {
        const std::uint32_t b0{static_cast<std::uint8_t>(static_cast<unsigned char>(input[i]))};
        const bool has1{(i + 1U) < input.size()};
        const bool has2{(i + 2U) < input.size()};
        const std::uint32_t b1{has1 ? static_cast<std::uint8_t>(static_cast<unsigned char>(input[i + 1U])) : 0U};
        const std::uint32_t b2{has2 ? static_cast<std::uint8_t>(static_cast<unsigned char>(input[i + 2U])) : 0U};
        const std::uint32_t triple{(b0 << 16U) | (b1 << 8U) | b2};

        out.push_back(kTable[(triple >> 18U) & 0x3FU]);
        out.push_back(kTable[(triple >> 12U) & 0x3FU]);
        out.push_back(has1 ? kTable[(triple >> 6U) & 0x3FU] : '=');
        out.push_back(has2 ? kTable[triple & 0x3FU] : '=');
        i += 3U;
    }
    return out;
}

[[nodiscard]] std::string_view findExternalId(const std::vector<tfm::media::ExternalId>& ids,
                                              tfm::media::ExternalProvider provider) noexcept {
    for (const tfm::media::ExternalId& e : ids) {
        if ((e.provider == provider) && !e.id.empty()) {
            return e.id;
        }
    }
    return {};
}

[[nodiscard]] KodiRpcResult checkRpcEnvelope(std::string_view body, tfm::file::JsonValue& outRoot) {
    if (body.size() > KodiRpcClient::kMaxResponseBytes) {
        return KodiRpcResult{KodiRpcError::ParseError, 0, "Response exceeds maximum size"};
    }
    if (tfm::file::JsonLite::parse(body, outRoot) != tfm::file::JsonError::Ok || !outRoot.isObject()) {
        return KodiRpcResult{KodiRpcError::ParseError, 0, "Malformed JSON-RPC response"};
    }
    if (outRoot.getString("jsonrpc") != "2.0") {
        return KodiRpcResult{KodiRpcError::ParseError, 0, "Missing jsonrpc 2.0 marker"};
    }
    const tfm::file::JsonValue* errObj{outRoot.find("error")};
    if ((errObj != nullptr) && errObj->isObject()) {
        const std::int64_t code{errObj->getInt64("code", -1)};
        const std::string_view msg{errObj->getString("message")};
        return KodiRpcResult{KodiRpcError::RpcError, code,
                             msg.empty() ? std::string{"RPC error"} : std::string{msg}};
    }
    return KodiRpcResult{};
}

} // namespace

bool KodiRpcClient::validateConfig(const KodiRpcConfig& cfg) noexcept {
    if (cfg.baseUrl.empty() || hasControlChars(cfg.baseUrl) ||
        hasControlChars(cfg.username) || hasControlChars(cfg.password)) {
        return false;
    }

    const std::string_view url{cfg.baseUrl};
    std::size_t hostStart{0U};
    if ((url.size() > 7U) && tfm::file::equalsIgnoreCase(url.substr(0U, 7U), "http://")) {
        hostStart = 7U;
    } else if ((url.size() > 8U) && tfm::file::equalsIgnoreCase(url.substr(0U, 8U), "https://")) {
        hostStart = 8U;
    } else {
        return false;
    }

    const std::string_view rest{url.substr(hostStart)};
    if (rest.empty() || (rest.front() == '/') || (rest.front() == '?') || (rest.front() == '#')) {
        return false;
    }
    return true;
}

KodiRpcClient::KodiRpcClient(IHttpClient& http, KodiRpcConfig cfg)
    : http_{http}, cfg_{std::move(cfg)} {}

std::string KodiRpcClient::endpointUrl() const {
    std::string out{cfg_.baseUrl};
    while (!out.empty() && (out.back() == '/')) {
        out.pop_back();
    }
    out.append("/jsonrpc");
    return out;
}

std::string KodiRpcClient::escapeJson(std::string_view raw) const {
    static constexpr std::array<char, 16U> kHex{
        '0', '1', '2', '3', '4', '5', '6', '7',
        '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'};

    std::string out{};
    out.reserve(raw.size());
    for (const char ch : raw) {
        if (ch == '"') {
            out.append("\\\"");
        } else if (ch == '\\') {
            out.append("\\\\");
        } else if (ch == '\b') {
            out.append("\\b");
        } else if (ch == '\f') {
            out.append("\\f");
        } else if (ch == '\n') {
            out.append("\\n");
        } else if (ch == '\r') {
            out.append("\\r");
        } else if (ch == '\t') {
            out.append("\\t");
        } else {
            const std::uint8_t byte{static_cast<std::uint8_t>(static_cast<unsigned char>(ch))};
            if (byte < 0x20U) {
                out.append("\\u00");
                out.push_back(kHex[(byte >> 4U) & 0x0FU]);
                out.push_back(kHex[byte & 0x0FU]);
            } else {
                out.push_back(ch);
            }
        }
    }
    return out;
}

KodiRpcResult KodiRpcClient::callRpc(std::string_view method,
                                     std::string_view paramsJson,
                                     std::string& outBody) const {
    outBody.clear();
    if (!validateConfig(cfg_)) {
        return KodiRpcResult{KodiRpcError::InvalidConfig, 0, "Invalid Kodi server configuration"};
    }

    HttpRequest req{};
    req.url = endpointUrl();
    req.maxBodyBytes = kMaxResponseBytes;
    req.timeoutMs = cfg_.timeoutMs;
    req.headers.emplace_back("Content-Type", "application/json");
    if (!cfg_.username.empty() || !cfg_.password.empty()) {
        req.headers.emplace_back("Authorization", "Basic " + encodeBase64(cfg_.username + ":" + cfg_.password));
    }

    std::string payload{"{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\""};
    payload.append(escapeJson(method));
    payload.push_back('"');
    if (!paramsJson.empty()) {
        payload.append(",\"params\":");
        payload.append(paramsJson);
    }
    payload.push_back('}');

    HttpResponse resp{};
    if (!http_.post(req, payload, resp)) {
        return KodiRpcResult{KodiRpcError::TransportError, 0, "HTTP POST transport failure"};
    }
    if ((resp.statusCode == 401U) || (resp.statusCode == 403U)) {
        return KodiRpcResult{KodiRpcError::AuthFailed, 0, "Authentication failed"};
    }
    if ((resp.statusCode < 200U) || (resp.statusCode >= 300U)) {
        return KodiRpcResult{KodiRpcError::HttpError, 0,
                             "HTTP error " + std::to_string(resp.statusCode)};
    }
    outBody = std::move(resp.body);
    return KodiRpcResult{};
}

KodiRpcResult KodiRpcClient::ping() const {
    std::string body{};
    KodiRpcResult res{callRpc("JSONRPC.Ping", {}, body)};
    if (res.error != KodiRpcError::Ok) {
        return res;
    }
    tfm::file::JsonValue root{};
    res = checkRpcEnvelope(body, root);
    if (res.error != KodiRpcError::Ok) {
        return res;
    }
    if (root.getString("result") != "pong") {
        return KodiRpcResult{KodiRpcError::ParseError, 0, "Unexpected ping response"};
    }
    return KodiRpcResult{KodiRpcError::Ok, 0, "pong"};
}

KodiRpcResult KodiRpcClient::scanVideo(std::string_view directory) const {
    const std::string params{
        directory.empty() ? std::string{} : ("{\"directory\":\"" + escapeJson(directory) + "\"}")};
    std::string body{};
    KodiRpcResult res{callRpc("VideoLibrary.Scan", params, body)};
    if (res.error != KodiRpcError::Ok) {
        return res;
    }
    tfm::file::JsonValue root{};
    return checkRpcEnvelope(body, root);
}

KodiRpcResult KodiRpcClient::scanAudio(std::string_view directory) const {
    const std::string params{
        directory.empty() ? std::string{} : ("{\"directory\":\"" + escapeJson(directory) + "\"}")};
    std::string body{};
    KodiRpcResult res{callRpc("AudioLibrary.Scan", params, body)};
    if (res.error != KodiRpcError::Ok) {
        return res;
    }
    tfm::file::JsonValue root{};
    return checkRpcEnvelope(body, root);
}

KodiRpcResult KodiRpcClient::cleanVideo() const {
    std::string body{};
    KodiRpcResult res{callRpc("VideoLibrary.Clean", {}, body)};
    if (res.error != KodiRpcError::Ok) {
        return res;
    }
    tfm::file::JsonValue root{};
    return checkRpcEnvelope(body, root);
}

KodiRpcResult KodiRpcClient::cleanAudio() const {
    std::string body{};
    KodiRpcResult res{callRpc("AudioLibrary.Clean", {}, body)};
    if (res.error != KodiRpcError::Ok) {
        return res;
    }
    tfm::file::JsonValue root{};
    return checkRpcEnvelope(body, root);
}

KodiRpcResult KodiRpcClient::getMovies(std::vector<KodiMovieEntry>& outMovies) const {
    outMovies.clear();
    std::string body{};
    KodiRpcResult res{
        callRpc("VideoLibrary.GetMovies",
                "{\"properties\":[\"title\",\"year\",\"playcount\",\"uniqueid\"]}",
                body)};
    if (res.error != KodiRpcError::Ok) {
        return res;
    }
    tfm::file::JsonValue root{};
    res = checkRpcEnvelope(body, root);
    if (res.error != KodiRpcError::Ok) {
        return res;
    }

    const tfm::file::JsonValue* resultObj{root.find("result")};
    const tfm::file::JsonValue* moviesArr{(resultObj != nullptr) ? resultObj->find("movies") : nullptr};
    if ((moviesArr == nullptr) || !moviesArr->isArray()) {
        return KodiRpcResult{};
    }

    outMovies.reserve(moviesArr->arrayVal.size());
    for (const tfm::file::JsonValue& item : moviesArr->arrayVal) {
        if (!item.isObject()) {
            continue;
        }
        KodiMovieEntry entry{};
        entry.movieId = item.getInt64("movieid", 0);
        entry.title = std::string{item.getString("title")};
        const std::int64_t yr{item.getInt64("year", 0)};
        if ((yr >= 0) && (yr <= 65535)) {
            entry.year = static_cast<std::uint16_t>(yr);
        }
        const std::int64_t pc{item.getInt64("playcount", 0)};
        if (pc > 0) {
            entry.playCount = static_cast<std::uint32_t>(pc);
        }
        const tfm::file::JsonValue* uid{item.find("uniqueid")};
        if ((uid != nullptr) && uid->isObject()) {
            entry.imdbId = std::string{uid->getString("imdb")};
            entry.tmdbId = std::string{uid->getString("tmdb")};
        }
        outMovies.push_back(std::move(entry));
    }
    return KodiRpcResult{};
}

KodiRpcResult KodiRpcClient::setMovieWatched(std::int64_t movieId,
                                             std::uint32_t playCount) const {
    const std::string params{
        "{\"movieid\":" + std::to_string(movieId) +
        ",\"playcount\":" + std::to_string(playCount) + "}"};
    std::string body{};
    KodiRpcResult res{callRpc("VideoLibrary.SetMovieDetails", params, body)};
    if (res.error != KodiRpcError::Ok) {
        return res;
    }
    tfm::file::JsonValue root{};
    return checkRpcEnvelope(body, root);
}

KodiSyncReport KodiRpcClient::syncMovieWatched(std::vector<tfm::media::Movie>& movies,
                                               KodiSyncPolicy policy,
                                               bool dryRun) const {
    KodiSyncReport report{};
    std::vector<KodiMovieEntry> remote{};
    const KodiRpcResult listRes{getMovies(remote)};
    if (listRes.error != KodiRpcError::Ok) {
        report.error = listRes.error;
        report.detail = listRes.detail;
        return report;
    }

    for (tfm::media::Movie& local : movies) {
        const std::string_view localImdb{
            findExternalId(local.externalIds, tfm::media::ExternalProvider::Imdb)};
        const std::string_view localTmdb{
            findExternalId(local.externalIds, tfm::media::ExternalProvider::Tmdb)};

        const KodiMovieEntry* match{nullptr};
        for (const KodiMovieEntry& r : remote) {
            if (!localImdb.empty() && !r.imdbId.empty() &&
                tfm::file::equalsIgnoreCase(localImdb, r.imdbId)) {
                match = &r;
                break;
            }
            if (!localTmdb.empty() && !r.tmdbId.empty() && (localTmdb == r.tmdbId)) {
                match = &r;
                break;
            }
        }
        if (match == nullptr) {
            continue;
        }
        ++report.matched;

        const std::uint32_t localPc{local.watched ? ((local.playCount > 0U) ? local.playCount : 1U) : local.playCount};
        const std::uint32_t remotePc{match->playCount};

        const bool pushWanted{(policy == KodiSyncPolicy::PushLocal) ||
                              (policy == KodiSyncPolicy::TwoWayMax)};
        const bool pullWanted{(policy == KodiSyncPolicy::PullRemote) ||
                              (policy == KodiSyncPolicy::TwoWayMax)};

        if (pushWanted && (localPc > remotePc)) {
            if (!dryRun) {
                const KodiRpcResult setRes{setMovieWatched(match->movieId, localPc)};
                if (setRes.error != KodiRpcError::Ok) {
                    ++report.failed;
                    continue;
                }
            }
            ++report.pushed;
        } else if (pullWanted && (remotePc > localPc)) {
            if (!dryRun) {
                local.playCount = remotePc;
                local.watched = true;
            }
            ++report.pulled;
        }
    }
    return report;
}

} // namespace tfm::scraper
