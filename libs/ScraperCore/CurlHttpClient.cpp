/// @file CurlHttpClient.cpp
/// @brief libcurl HTTP/TLS backend with DNS rebinding pinning and manual SSRF redirects.
#include "CurlHttpClient.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if defined(_WIN32) && !defined(NOMINMAX)
#define NOMINMAX
#endif
#include <curl/curl.h>

#include "AsciiUtils.h"
#include "HttpClientUtils.h"
#include "ScraperUtils.h"

namespace tfm::scraper {

namespace {

std::once_flag gCurlInitOnce{};

void ensureCurlInit() {
    std::call_once(gCurlInitOnce, []() {
        (void)::curl_global_init(CURL_GLOBAL_DEFAULT);
    });
}

struct CurlDeleter final {
    void operator()(CURL* handle) const noexcept {
        if (handle != nullptr) {
            ::curl_easy_cleanup(handle);
        }
    }
};

struct SlistDeleter final {
    void operator()(struct curl_slist* list) const noexcept {
        if (list != nullptr) {
            ::curl_slist_free_all(list);
        }
    }
};

using CurlPtr = std::unique_ptr<CURL, CurlDeleter>;
using SlistPtr = std::unique_ptr<struct curl_slist, SlistDeleter>;

struct BodyWriteCtx final {
    std::string* body{nullptr};
    std::size_t maxBytes{0U};
    bool overflowed{false};
};

struct HeaderReadCtx final {
    std::string location{};
    std::uint32_t retryAfterSec{0U};
};

std::size_t writeBodyCb(char* ptr, std::size_t size, std::size_t nmemb, void* userData) {
    auto* ctx{static_cast<BodyWriteCtx*>(userData)};
    if ((ctx == nullptr) || (ctx->body == nullptr)) {
        return 0U;
    }
    if ((size != 0U) && (nmemb > (SIZE_MAX / size))) {
        ctx->overflowed = true;
        return 0U;
    }
    const std::size_t chunk{size * nmemb};
    if (chunk > (ctx->maxBytes - ctx->body->size())) {
        ctx->overflowed = true;
        return 0U;
    }
    ctx->body->append(ptr, chunk);
    return chunk;
}

std::size_t readHeaderCb(char* buffer, std::size_t size, std::size_t nitems, void* userData) {
    auto* ctx{static_cast<HeaderReadCtx*>(userData)};
    if ((size != 0U) && (nitems > (SIZE_MAX / size))) {
        return 0U;
    }
    const std::size_t total{size * nitems};
    if ((ctx == nullptr) || (total == 0U)) {
        return total;
    }
    std::string_view line{buffer, total};
    while (!line.empty() && ((line.back() == '\r') || (line.back() == '\n'))) {
        line.remove_suffix(1U);
    }

    std::uint32_t raSec{0U};
    if (parseRetryAfterLine(line, raSec)) {
        ctx->retryAfterSec = raSec;
        return total;
    }

    constexpr std::string_view kLocPrefix{"location:"};
    if ((line.size() > kLocPrefix.size()) &&
        tfm::file::equalsIgnoreCase(line.substr(0U, kLocPrefix.size()), kLocPrefix)) {
        std::string_view val{line.substr(kLocPrefix.size())};
        while (!val.empty() && ((val.front() == ' ') || (val.front() == '\t'))) {
            val.remove_prefix(1U);
        }
        constexpr std::size_t kMaxLocBytes{4096U};
        if (val.size() <= kMaxLocBytes) {
            ctx->location.assign(val);
        }
    }
    return total;
}

[[nodiscard]] bool isRedirectStatus(std::uint16_t status) noexcept {
    return (status == 301U) || (status == 302U) || (status == 303U) || (status == 307U) ||
           (status == 308U);
}

[[nodiscard]] std::string buildResolveEntry(const ParsedHttpUrl& parsed,
                                            const std::vector<std::string>& ips) {
    std::string entry{parsed.host};
    entry.push_back(':');
    entry += std::to_string(parsed.port);
    entry.push_back(':');
    for (std::size_t i{0U}; i < ips.size(); ++i) {
        if (i > 0U) {
            entry.push_back(',');
        }
        const bool v6Literal{ips[i].find(':') != std::string::npos};
        if (v6Literal) {
            entry.push_back('[');
            entry += ips[i];
            entry.push_back(']');
        } else {
            entry += ips[i];
        }
    }
    return entry;
}

[[nodiscard]] std::uint32_t elapsedSinceMs(std::chrono::steady_clock::time_point start) noexcept {
    const auto now{std::chrono::steady_clock::now()};
    const auto ms{std::chrono::duration_cast<std::chrono::milliseconds>(now - start).count()};
    if (ms <= 0) {
        return 0U;
    }
    if (ms > static_cast<std::int64_t>(UINT32_MAX)) {
        return UINT32_MAX;
    }
    return static_cast<std::uint32_t>(ms);
}

} // namespace

CurlHttpClient::CurlHttpClient(HttpClientConfig config) : config_{std::move(config)} {
    ensureCurlInit();
}

bool CurlHttpClient::get(const HttpRequest& req, HttpResponse& outResp) {
    return execRequest(false, req, {}, outResp);
}

bool CurlHttpClient::post(const HttpRequest& req, std::string_view body, HttpResponse& outResp) {
    return execRequest(true, req, body, outResp);
}

void CurlHttpClient::emitLog(std::string_view method,
                             std::string_view host,
                             std::uint16_t statusCode,
                             std::uint32_t elapsedMs,
                             std::size_t bodyBytes,
                             std::string_view error) const {
    if (!config_.onLog) {
        return;
    }
    HttpLogEvent ev{};
    ev.method = method;
    ev.host = host;
    ev.statusCode = statusCode;
    ev.elapsedMs = elapsedMs;
    ev.bodyBytes = bodyBytes;
    ev.error = error;
    config_.onLog(ev);
}

bool CurlHttpClient::execRequest(bool isPost,
                                 const HttpRequest& req,
                                 std::string_view body,
                                 HttpResponse& outResp) {
    outResp = HttpResponse{};
    const auto start{std::chrono::steady_clock::now()};
    const std::string_view methodLabel{isPost ? std::string_view{"POST"}
                                              : std::string_view{"GET"}};

    std::string currentUrl{req.url};
    std::vector<std::pair<std::string, std::string>> headers{};
    headers.reserve(req.headers.size());
    for (const auto& kv : req.headers) {
        if (!isValidHeaderPair(kv.first, kv.second)) {
            emitLog(methodLabel, {}, 0U, elapsedSinceMs(start), 0U, "invalid_header");
            return false;
        }
        headers.push_back(kv);
    }

    const std::size_t maxBody{std::min(req.maxBodyBytes, config_.hardMaxBodyBytes)};
    const std::uint32_t timeoutMs{clampTimeoutMs(req.timeoutMs, config_.defaultTimeoutMs)};
    const std::uint32_t maxHops{std::min(config_.maxRedirects, 10U)};
    bool curPost{isPost};
    std::string_view curBody{body};
    std::string lastHost{};

    for (std::uint32_t hop{0U}; hop <= maxHops; ++hop) {
        if (validateBaseUrl(currentUrl, config_.allowPrivateTargets) != UrlGuardResult::Ok) {
            emitLog(methodLabel, lastHost, 0U, elapsedSinceMs(start), 0U, "blocked_url");
            return false;
        }
        ParsedHttpUrl parsed{};
        if (!parseHttpUrl(currentUrl, parsed)) {
            emitLog(methodLabel, lastHost, 0U, elapsedSinceMs(start), 0U, "invalid_url");
            return false;
        }
        lastHost = parsed.host;

        std::vector<std::string> ips{};
        if (!resolveAllowedIps(parsed.host, parsed.port, config_.allowPrivateTargets, ips)) {
            emitLog(methodLabel, lastHost, 0U, elapsedSinceMs(start), 0U, "blocked_dns");
            return false;
        }

        CurlPtr curl{::curl_easy_init()};
        if (!curl) {
            emitLog(methodLabel, lastHost, 0U, elapsedSinceMs(start), 0U, "curl_init_failed");
            return false;
        }

        SlistPtr resolveList{};
        const std::string resolveEntry{buildResolveEntry(parsed, ips)};
        resolveList.reset(::curl_slist_append(resolveList.release(), resolveEntry.c_str()));

        SlistPtr headerList{};
        for (const auto& kv : headers) {
            const std::string line{kv.first + ": " + kv.second};
            headerList.reset(::curl_slist_append(headerList.release(), line.c_str()));
        }

        std::string respBody{};
        BodyWriteCtx writeCtx{&respBody, maxBody, false};
        HeaderReadCtx hdrCtx{};

        (void)::curl_easy_setopt(curl.get(), CURLOPT_URL, currentUrl.c_str());
        (void)::curl_easy_setopt(curl.get(), CURLOPT_PROXY, "");
        (void)::curl_easy_setopt(curl.get(), CURLOPT_FOLLOWLOCATION, 0L);
        (void)::curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
        (void)::curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT_MS, static_cast<long>(timeoutMs));
        (void)::curl_easy_setopt(curl.get(),
                                 CURLOPT_CONNECTTIMEOUT_MS,
                                 static_cast<long>(std::min(timeoutMs, 10000U)));
        (void)::curl_easy_setopt(curl.get(), CURLOPT_PROTOCOLS, CURLPROTO_HTTP | CURLPROTO_HTTPS);
        (void)::curl_easy_setopt(curl.get(), CURLOPT_USERAGENT, config_.userAgent.c_str());
        (void)::curl_easy_setopt(curl.get(),
                                 CURLOPT_SSL_VERIFYPEER,
                                 config_.verifyTls ? 1L : 0L);
        (void)::curl_easy_setopt(curl.get(),
                                 CURLOPT_SSL_VERIFYHOST,
                                 config_.verifyTls ? 2L : 0L);
        if (!config_.caBundlePath.empty()) {
            (void)::curl_easy_setopt(curl.get(), CURLOPT_CAINFO, config_.caBundlePath.c_str());
        }
        if (resolveList) {
            (void)::curl_easy_setopt(curl.get(), CURLOPT_RESOLVE, resolveList.get());
        }
        if (headerList) {
            (void)::curl_easy_setopt(curl.get(), CURLOPT_HTTPHEADER, headerList.get());
        }
        if (curPost) {
            (void)::curl_easy_setopt(curl.get(), CURLOPT_POST, 1L);
            (void)::curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDS, curBody.data());
            (void)::curl_easy_setopt(curl.get(),
                                     CURLOPT_POSTFIELDSIZE_LARGE,
                                     static_cast<curl_off_t>(curBody.size()));
        }
        (void)::curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, &writeBodyCb);
        (void)::curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &writeCtx);
        (void)::curl_easy_setopt(curl.get(), CURLOPT_HEADERFUNCTION, &readHeaderCb);
        (void)::curl_easy_setopt(curl.get(), CURLOPT_HEADERDATA, &hdrCtx);

        const CURLcode rc{::curl_easy_perform(curl.get())};
        if (writeCtx.overflowed) {
            emitLog(methodLabel, lastHost, 0U, elapsedSinceMs(start), respBody.size(), "body_too_large");
            return false;
        }
        if (rc != CURLE_OK) {
            emitLog(methodLabel, lastHost, 0U, elapsedSinceMs(start), 0U, "transport_error");
            return false;
        }

        long httpCode{0L};
        (void)::curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &httpCode);
        const auto status{static_cast<std::uint16_t>(
            ((httpCode >= 0L) && (httpCode <= 65535L)) ? httpCode : 0L)};

        if (isRedirectStatus(status) && !hdrCtx.location.empty()) {
            if (hop == maxHops) {
                emitLog(methodLabel, lastHost, status, elapsedSinceMs(start), 0U, "too_many_redirects");
                return false;
            }
            std::string nextUrl{};
            if (!resolveRedirectUrl(parsed, hdrCtx.location, nextUrl)) {
                emitLog(methodLabel, lastHost, status, elapsedSinceMs(start), 0U, "blocked_redirect");
                return false;
            }
            ParsedHttpUrl nextParsed{};
            if (!parseHttpUrl(nextUrl, nextParsed)) {
                emitLog(methodLabel, lastHost, status, elapsedSinceMs(start), 0U, "blocked_redirect");
                return false;
            }
            if (!isSameOrigin(parsed, nextParsed)) {
                stripSensitiveHeaders(headers);
            }
            if (status == 303U) {
                curPost = false;
                curBody = {};
            }
            currentUrl = std::move(nextUrl);
            continue;
        }

        outResp.statusCode = status;
        outResp.retryAfterSec = hdrCtx.retryAfterSec;
        outResp.body = std::move(respBody);
        emitLog(methodLabel, lastHost, status, elapsedSinceMs(start), outResp.body.size(), {});
        return true;
    }

    emitLog(methodLabel, lastHost, 0U, elapsedSinceMs(start), 0U, "too_many_redirects");
    return false;
}

} // namespace tfm::scraper
