/// @file WinHttpClient.cpp
/// @brief Native WinHTTP TLS backend compiled only on Windows when TFM_ENABLE_WINHTTP=ON.
#include "WinHttpClient.h"

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "HttpClientUtils.h"
#include "ScraperUtils.h"

namespace tfm::scraper {

namespace {

struct HInternetDeleter final {
    void operator()(HINTERNET h) const noexcept {
        if (h != nullptr) {
            (void)::WinHttpCloseHandle(h);
        }
    }
};

using WinHttpHandle = std::unique_ptr<void, HInternetDeleter>;

[[nodiscard]] std::wstring toWide(std::string_view utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int needed{::MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0)};
    if (needed <= 0) {
        return {};
    }
    std::wstring out(static_cast<std::size_t>(needed), L'\0');
    (void)::MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), needed);
    return out;
}

[[nodiscard]] std::string toUtf8(std::wstring_view wide) {
    if (wide.empty()) {
        return {};
    }
    const int needed{::WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr)};
    if (needed <= 0) {
        return {};
    }
    std::string out(static_cast<std::size_t>(needed), '\0');
    (void)::WideCharToMultiByte(CP_UTF8,
                                0,
                                wide.data(),
                                static_cast<int>(wide.size()),
                                out.data(),
                                needed,
                                nullptr,
                                nullptr);
    return out;
}

[[nodiscard]] bool isRedirectStatus(std::uint16_t status) noexcept {
    return (status == 301U) || (status == 302U) || (status == 303U) || (status == 307U) ||
           (status == 308U);
}

[[nodiscard]] std::string queryHeaderUtf8(HINTERNET request, DWORD headerId) {
    DWORD byteLen{0U};
    (void)::WinHttpQueryHeaders(request, headerId, WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &byteLen,
                                WINHTTP_NO_HEADER_INDEX);
    if (byteLen == 0U) {
        return {};
    }
    std::wstring buf(static_cast<std::size_t>(byteLen / sizeof(wchar_t)) + 1U, L'\0');
    if (::WinHttpQueryHeaders(request, headerId, WINHTTP_HEADER_NAME_BY_INDEX, buf.data(), &byteLen,
                              WINHTTP_NO_HEADER_INDEX) == FALSE) {
        return {};
    }
    const std::size_t charCount{static_cast<std::size_t>(byteLen / sizeof(wchar_t))};
    return toUtf8(std::wstring_view{buf.data(), charCount});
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

WinHttpClient::WinHttpClient(HttpClientConfig config) : config_{std::move(config)} {}

bool WinHttpClient::get(const HttpRequest& req, HttpResponse& outResp) {
    return execRequest(false, req, {}, outResp);
}

bool WinHttpClient::post(const HttpRequest& req, std::string_view body, HttpResponse& outResp) {
    return execRequest(true, req, body, outResp);
}

void WinHttpClient::emitLog(std::string_view method,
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

bool WinHttpClient::execRequest(bool isPost,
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

    const std::wstring userAgentW{toWide(config_.userAgent)};
    WinHttpHandle session{::WinHttpOpen(userAgentW.c_str(),
                                        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                        WINHTTP_NO_PROXY_NAME,
                                        WINHTTP_NO_PROXY_BYPASS,
                                        0)};
    if (!session) {
        emitLog(methodLabel, lastHost, 0U, elapsedSinceMs(start), 0U, "winhttp_open_failed");
        return false;
    }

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

        const std::wstring hostW{toWide(parsed.host)};
        const std::wstring pathW{toWide(parsed.pathQuery)};
        WinHttpHandle conn{::WinHttpConnect(
            session.get(), hostW.c_str(), static_cast<INTERNET_PORT>(parsed.port), 0)};
        if (!conn) {
            emitLog(methodLabel, lastHost, 0U, elapsedSinceMs(start), 0U, "connect_failed");
            return false;
        }

        const DWORD flags{(parsed.scheme == "https") ? WINHTTP_FLAG_SECURE : 0U};
        const wchar_t* verb{curPost ? L"POST" : L"GET"};
        WinHttpHandle hReq{::WinHttpOpenRequest(conn.get(),
                                                verb,
                                                pathW.c_str(),
                                                nullptr,
                                                WINHTTP_NO_REFERER,
                                                WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                flags)};
        if (!hReq) {
            emitLog(methodLabel, lastHost, 0U, elapsedSinceMs(start), 0U, "open_req_failed");
            return false;
        }

        DWORD redirectPolicy{WINHTTP_OPTION_REDIRECT_POLICY_NEVER};
        (void)::WinHttpSetOption(
            hReq.get(), WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));
        const int toInt{static_cast<int>(timeoutMs)};
        (void)::WinHttpSetTimeouts(hReq.get(), toInt, toInt, toInt, toInt);

        if (!config_.verifyTls && (parsed.scheme == "https")) {
            DWORD secFlags{SECURITY_FLAG_IGNORE_UNKNOWN_CA | SECURITY_FLAG_IGNORE_CERT_CN_INVALID |
                           SECURITY_FLAG_IGNORE_CERT_DATE_INVALID};
            (void)::WinHttpSetOption(
                hReq.get(), WINHTTP_OPTION_SECURITY_FLAGS, &secFlags, sizeof(secFlags));
        }

        std::string hdrBlock{};
        for (const auto& kv : headers) {
            hdrBlock += kv.first;
            hdrBlock += ": ";
            hdrBlock += kv.second;
            hdrBlock += "\r\n";
        }
        const std::wstring hdrW{toWide(hdrBlock)};
        LPVOID bodyPtr{curPost && !curBody.empty()
                           ? const_cast<char*>(curBody.data())
                           : WINHTTP_NO_REQUEST_DATA};
        const DWORD bodyLen{curPost ? static_cast<DWORD>(curBody.size()) : 0U};
        if (::WinHttpSendRequest(hReq.get(),
                                 hdrW.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : hdrW.c_str(),
                                 hdrW.empty() ? 0U : static_cast<DWORD>(hdrW.size()),
                                 bodyPtr,
                                 bodyLen,
                                 bodyLen,
                                 0) == FALSE ||
            ::WinHttpReceiveResponse(hReq.get(), nullptr) == FALSE) {
            emitLog(methodLabel, lastHost, 0U, elapsedSinceMs(start), 0U, "transport_error");
            return false;
        }

        DWORD statusCode{0U};
        DWORD statusLen{sizeof(statusCode)};
        if (::WinHttpQueryHeaders(hReq.get(),
                                  WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                  WINHTTP_HEADER_NAME_BY_INDEX,
                                  &statusCode,
                                  &statusLen,
                                  WINHTTP_NO_HEADER_INDEX) == FALSE) {
            emitLog(methodLabel, lastHost, 0U, elapsedSinceMs(start), 0U, "status_read_failed");
            return false;
        }
        const auto status{static_cast<std::uint16_t>(std::min<DWORD>(statusCode, 65535U))};

        if (isRedirectStatus(status)) {
            const std::string loc{queryHeaderUtf8(hReq.get(), WINHTTP_QUERY_LOCATION)};
            if (!loc.empty()) {
                if (hop == maxHops) {
                    emitLog(methodLabel, lastHost, status, elapsedSinceMs(start), 0U, "too_many_redirects");
                    return false;
                }
                std::string nextUrl{};
                if (!resolveRedirectUrl(parsed, loc, nextUrl)) {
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
        }

        std::uint32_t retryAfterSec{0U};
        const std::string raVal{queryHeaderUtf8(hReq.get(), WINHTTP_QUERY_RETRY_AFTER)};
        if (!raVal.empty()) {
            const std::uint32_t ms{parseRetryAfterMs(raVal, 0U)};
            if (ms > 0U) {
                retryAfterSec = ms / 1000U;
            }
        }

        std::string respBody{};
        for (;;) {
            DWORD avail{0U};
            if (::WinHttpQueryDataAvailable(hReq.get(), &avail) == FALSE) {
                emitLog(methodLabel, lastHost, 0U, elapsedSinceMs(start), respBody.size(), "read_error");
                return false;
            }
            if (avail == 0U) {
                break;
            }
            if (avail > (maxBody - respBody.size())) {
                emitLog(methodLabel, lastHost, 0U, elapsedSinceMs(start), respBody.size(), "body_too_large");
                return false;
            }
            const std::size_t prevSize{respBody.size()};
            respBody.resize(prevSize + avail);
            DWORD readBytes{0U};
            if (::WinHttpReadData(hReq.get(), respBody.data() + prevSize, avail, &readBytes) ==
                FALSE) {
                emitLog(methodLabel, lastHost, 0U, elapsedSinceMs(start), prevSize, "read_error");
                return false;
            }
            respBody.resize(prevSize + readBytes);
        }

        outResp.statusCode = status;
        outResp.retryAfterSec = retryAfterSec;
        outResp.body = std::move(respBody);
        emitLog(methodLabel, lastHost, status, elapsedSinceMs(start), outResp.body.size(), {});
        return true;
    }

    emitLog(methodLabel, lastHost, 0U, elapsedSinceMs(start), 0U, "too_many_redirects");
    return false;
}

} // namespace tfm::scraper

#endif // _WIN32
