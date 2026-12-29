/// @file HttpClientUtils.cpp
/// @brief Shared URL parsing, header sanitization, DNS/IP SSRF guards, and redirect helpers.
#include "HttpClientUtils.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/types.h>
#endif

#include "AsciiUtils.h"
#include "ScraperUtils.h"

namespace tfm::scraper {

namespace {

[[nodiscard]] bool parsePortStrict(std::string_view raw, std::uint16_t& outPort) noexcept {
    if (raw.empty() || (raw.size() > 5U)) {
        return false;
    }
    std::uint32_t acc{0U};
    for (const char ch : raw) {
        if (!tfm::file::isAsciiDigit(ch)) {
            return false;
        }
        acc = (acc * 10U) + static_cast<std::uint32_t>(ch - '0');
        if (acc > 65535U) {
            return false;
        }
    }
    if (acc < 1U) {
        return false;
    }
    outPort = static_cast<std::uint16_t>(acc);
    return true;
}

[[nodiscard]] std::string_view trimAsciiWs(std::string_view s) noexcept {
    while (!s.empty() && ((s.front() == ' ') || (s.front() == '\t'))) {
        s.remove_prefix(1U);
    }
    while (!s.empty() &&
           ((s.back() == ' ') || (s.back() == '\t') || (s.back() == '\r') || (s.back() == '\n'))) {
        s.remove_suffix(1U);
    }
    return s;
}

[[nodiscard]] std::string toLowerAsciiString(std::string_view s) {
    std::string out{};
    out.reserve(s.size());
    for (const char ch : s) {
        out.push_back(tfm::file::toLowerAscii(ch));
    }
    return out;
}

[[nodiscard]] std::string formatAuthority(const ParsedHttpUrl& base) {
    std::string out{};
    if (base.isIpv6) {
        out.push_back('[');
        out += base.host;
        out.push_back(']');
    } else {
        out += base.host;
    }
    const std::uint16_t defaultPort{(base.scheme == "https") ? std::uint16_t{443U}
                                                             : std::uint16_t{80U}};
    if (base.port != defaultPort) {
        out.push_back(':');
        out += std::to_string(base.port);
    }
    return out;
}

[[nodiscard]] bool isBlockedSockAddr(const struct sockaddr* addr) noexcept {
    if (addr == nullptr) {
        return true;
    }
    if (addr->sa_family == AF_INET) {
        struct sockaddr_in sin{};
        std::memcpy(&sin, addr, sizeof(sin));
        std::uint8_t bytes[4]{};
        std::memcpy(bytes, &sin.sin_addr, sizeof(bytes));
        return isBlockedIpv4Bytes(bytes);
    }
    if (addr->sa_family == AF_INET6) {
        struct sockaddr_in6 sin6{};
        std::memcpy(&sin6, addr, sizeof(sin6));
        std::uint8_t bytes[16]{};
        std::memcpy(bytes, &sin6.sin6_addr, sizeof(bytes));
        return isBlockedIpv6Bytes(bytes);
    }
    return true;
}

[[nodiscard]] bool formatNumericIp(const struct sockaddr* addr, std::string& outIp) {
    char buf[INET6_ADDRSTRLEN]{};
    if (addr->sa_family == AF_INET) {
        struct sockaddr_in sin{};
        std::memcpy(&sin, addr, sizeof(sin));
        if (::inet_ntop(AF_INET, &sin.sin_addr, buf, sizeof(buf)) == nullptr) {
            return false;
        }
        outIp.assign(buf);
        return true;
    }
    if (addr->sa_family == AF_INET6) {
        struct sockaddr_in6 sin6{};
        std::memcpy(&sin6, addr, sizeof(sin6));
        if (::inet_ntop(AF_INET6, &sin6.sin6_addr, buf, sizeof(buf)) == nullptr) {
            return false;
        }
        outIp.assign(buf);
        return true;
    }
    return false;
}

} // namespace

bool hasCrlfOrNul(std::string_view text) noexcept {
    for (const char ch : text) {
        if ((ch == '\r') || (ch == '\n') || (ch == '\0')) {
            return true;
        }
    }
    return false;
}

bool isValidHeaderPair(std::string_view name, std::string_view value) noexcept {
    if (name.empty() || hasCrlfOrNul(name) || hasCrlfOrNul(value)) {
        return false;
    }
    for (const char ch : name) {
        const auto byte{static_cast<std::uint8_t>(ch)};
        if ((byte < 0x21U) || (byte > 0x7EU) || (ch == ':')) {
            return false;
        }
    }
    return true;
}

bool isSensitiveHeader(std::string_view name) noexcept {
    return tfm::file::equalsIgnoreCase(name, "authorization") ||
           tfm::file::equalsIgnoreCase(name, "proxy-authorization") ||
           tfm::file::equalsIgnoreCase(name, "x-api-key") ||
           tfm::file::equalsIgnoreCase(name, "api-key") ||
           tfm::file::equalsIgnoreCase(name, "cookie") ||
           tfm::file::equalsIgnoreCase(name, "trakt-api-key");
}

void stripSensitiveHeaders(std::vector<std::pair<std::string, std::string>>& headers) {
    headers.erase(std::remove_if(headers.begin(),
                                 headers.end(),
                                 [](const std::pair<std::string, std::string>& kv) noexcept {
                                     return isSensitiveHeader(kv.first);
                                 }),
                  headers.end());
}

std::uint32_t clampTimeoutMs(std::uint32_t timeoutMs, std::uint32_t fallbackMs) noexcept {
    const std::uint32_t raw{(timeoutMs == 0U) ? fallbackMs : timeoutMs};
    constexpr std::uint32_t kMinMs{500U};
    constexpr std::uint32_t kMaxMs{120000U};
    if (raw < kMinMs) {
        return kMinMs;
    }
    if (raw > kMaxMs) {
        return kMaxMs;
    }
    return raw;
}

bool parseHttpUrl(std::string_view url, ParsedHttpUrl& out) {
    out = ParsedHttpUrl{};
    if (url.empty()) {
        return false;
    }
    for (const char ch : url) {
        const auto byte{static_cast<std::uint8_t>(ch)};
        if ((byte < 0x21U) || (byte == 0x7FU)) {
            return false;
        }
    }

    std::string_view rest{};
    if ((url.size() >= 7U) && tfm::file::equalsIgnoreCase(url.substr(0U, 7U), "http://")) {
        out.scheme = "http";
        out.port = 80U;
        rest = url.substr(7U);
    } else if ((url.size() >= 8U) && tfm::file::equalsIgnoreCase(url.substr(0U, 8U), "https://")) {
        out.scheme = "https";
        out.port = 443U;
        rest = url.substr(8U);
    } else {
        return false;
    }

    const std::size_t fragPos{rest.find('#')};
    if (fragPos != std::string_view::npos) {
        rest = rest.substr(0U, fragPos);
    }

    std::size_t authEnd{rest.size()};
    for (std::size_t i{0U}; i < rest.size(); ++i) {
        if ((rest[i] == '/') || (rest[i] == '?')) {
            authEnd = i;
            break;
        }
    }
    const std::string_view authority{rest.substr(0U, authEnd)};
    if (authority.empty() || (authority.find('@') != std::string_view::npos)) {
        return false;
    }

    std::string_view hostView{};
    if (authority.front() == '[') {
        const std::size_t closePos{authority.find(']')};
        if ((closePos == std::string_view::npos) || (closePos <= 1U)) {
            return false;
        }
        hostView = authority.substr(1U, closePos - 1U);
        out.isIpv6 = true;
        if (closePos + 1U < authority.size()) {
            if (authority[closePos + 1U] != ':') {
                return false;
            }
            if (!parsePortStrict(authority.substr(closePos + 2U), out.port)) {
                return false;
            }
        }
    } else {
        const std::size_t colonPos{authority.find(':')};
        if (colonPos == std::string_view::npos) {
            hostView = authority;
        } else {
            hostView = authority.substr(0U, colonPos);
            if (!parsePortStrict(authority.substr(colonPos + 1U), out.port)) {
                return false;
            }
        }
    }

    if (hostView.empty()) {
        return false;
    }
    out.host = toLowerAsciiString(hostView);

    const std::string_view tail{rest.substr(authEnd)};
    if (tail.empty()) {
        out.pathQuery = "/";
    } else if (tail.front() == '?') {
        out.pathQuery = "/";
        out.pathQuery.append(tail);
    } else {
        out.pathQuery.assign(tail);
    }
    return true;
}

bool isSameOrigin(const ParsedHttpUrl& a, const ParsedHttpUrl& b) noexcept {
    return tfm::file::equalsIgnoreCase(a.scheme, b.scheme) &&
           tfm::file::equalsIgnoreCase(a.host, b.host) && (a.port == b.port);
}

bool resolveRedirectUrl(const ParsedHttpUrl& base,
                        std::string_view location,
                        std::string& outUrl) {
    outUrl.clear();
    const std::string_view loc{trimAsciiWs(location)};
    if (loc.empty() || hasCrlfOrNul(loc)) {
        return false;
    }

    std::string candidate{};
    if ((loc.size() >= 7U) && tfm::file::equalsIgnoreCase(loc.substr(0U, 7U), "http://")) {
        candidate.assign(loc);
    } else if ((loc.size() >= 8U) && tfm::file::equalsIgnoreCase(loc.substr(0U, 8U), "https://")) {
        candidate.assign(loc);
    } else if ((loc.size() >= 2U) && (loc[0U] == '/') && (loc[1U] == '/')) {
        candidate = base.scheme;
        candidate.push_back(':');
        candidate.append(loc);
    } else if (loc.front() == '/') {
        candidate = base.scheme;
        candidate += "://";
        candidate += formatAuthority(base);
        candidate.append(loc);
    } else {
        if (loc.find(':') != std::string_view::npos) {
            const std::size_t colon{loc.find(':')};
            const std::size_t slash{loc.find('/')};
            if ((slash == std::string_view::npos) || (colon < slash)) {
                return false;
            }
        }
        std::string_view basePath{base.pathQuery};
        const std::size_t qPos{basePath.find('?')};
        if (qPos != std::string_view::npos) {
            basePath = basePath.substr(0U, qPos);
        }
        const std::size_t lastSlash{basePath.rfind('/')};
        const std::string_view dir{(lastSlash == std::string_view::npos)
                                       ? std::string_view{"/"}
                                       : basePath.substr(0U, lastSlash + 1U)};
        candidate = base.scheme;
        candidate += "://";
        candidate += formatAuthority(base);
        candidate.append(dir);
        candidate.append(loc);
    }

    ParsedHttpUrl parsed{};
    if (!parseHttpUrl(candidate, parsed)) {
        return false;
    }
    if ((base.scheme == "https") && (parsed.scheme == "http")) {
        return false;
    }
    outUrl = std::move(candidate);
    return true;
}

bool isBlockedIpv4Bytes(const std::uint8_t ip[4]) noexcept {
    const std::uint8_t a{ip[0]};
    const std::uint8_t b{ip[1]};
    if ((a == 0U) || (a == 10U) || (a == 127U)) {
        return true;
    }
    if ((a == 100U) && (b >= 64U) && (b <= 127U)) {
        return true;
    }
    if ((a == 169U) && (b == 254U)) {
        return true;
    }
    if ((a == 172U) && (b >= 16U) && (b <= 31U)) {
        return true;
    }
    if ((a == 192U) && (b == 168U)) {
        return true;
    }
    if (a >= 224U) {
        return true;
    }
    return false;
}

bool isBlockedIpv6Bytes(const std::uint8_t ip[16]) noexcept {
    bool allZero{true};
    bool isLoopback{true};
    for (std::size_t i{0U}; i < 15U; ++i) {
        if (ip[i] != 0U) {
            allZero = false;
            isLoopback = false;
            break;
        }
    }
    if (allZero && (ip[15] == 0U)) {
        return true;
    }
    if (isLoopback && (ip[15] == 1U)) {
        return true;
    }
    // Unique local (fc00::/7), link-local (fe80::/10), multicast (ff00::/8).
    if (((ip[0] & 0xFEU) == 0xFCU) ||
        ((ip[0] == 0xFEU) && ((ip[1] & 0xC0U) == 0x80U)) ||
        (ip[0] == 0xFFU)) {
        return true;
    }
    // IPv4-mapped IPv6 (::ffff:a.b.c.d).
    bool v4Mapped{true};
    for (std::size_t i{0U}; i < 10U; ++i) {
        if (ip[i] != 0U) {
            v4Mapped = false;
            break;
        }
    }
    if (v4Mapped && (ip[10] == 0xFFU) && (ip[11] == 0xFFU)) {
        const std::uint8_t v4[4]{ip[12], ip[13], ip[14], ip[15]};
        return isBlockedIpv4Bytes(v4);
    }
    return false;
}

bool isBlockedIpLiteral(std::string_view ipText) noexcept {
    if (ipText.empty() || (ipText.size() >= INET6_ADDRSTRLEN) || hasCrlfOrNul(ipText)) {
        return false;
    }
    char zBuf[INET6_ADDRSTRLEN]{};
    std::memcpy(zBuf, ipText.data(), ipText.size());
    zBuf[ipText.size()] = '\0';

    std::uint8_t v4[4]{};
    if (::inet_pton(AF_INET, zBuf, v4) == 1) {
        return isBlockedIpv4Bytes(v4);
    }
    std::uint8_t v6[16]{};
    if (::inet_pton(AF_INET6, zBuf, v6) == 1) {
        return isBlockedIpv6Bytes(v6);
    }
    return false;
}

bool resolveAllowedIps(std::string_view host,
                       std::uint16_t port,
                       bool allowPrivate,
                       std::vector<std::string>& outIps) {
    outIps.clear();
    if (host.empty() || hasCrlfOrNul(host) || (port == 0U)) {
        return false;
    }

    const std::string hostStr{host};
    const std::string portStr{std::to_string(port)};

    struct addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    struct addrinfo* res{nullptr};
    if (::getaddrinfo(hostStr.c_str(), portStr.c_str(), &hints, &res) != 0) {
        return false;
    }

    bool anyBlocked{false};
    for (struct addrinfo* cur{res}; cur != nullptr; cur = cur->ai_next) {
        if (!allowPrivate && isBlockedSockAddr(cur->ai_addr)) {
            anyBlocked = true;
            break;
        }
        std::string numeric{};
        if (formatNumericIp(cur->ai_addr, numeric)) {
            outIps.push_back(std::move(numeric));
        }
    }
    ::freeaddrinfo(res);

    if (anyBlocked || outIps.empty()) {
        outIps.clear();
        return false;
    }
    return true;
}

bool parseRetryAfterLine(std::string_view headerLine, std::uint32_t& outSec) noexcept {
    constexpr std::string_view kPrefix{"retry-after:"};
    const std::string_view line{trimAsciiWs(headerLine)};
    if ((line.size() <= kPrefix.size()) ||
        !tfm::file::equalsIgnoreCase(line.substr(0U, kPrefix.size()), kPrefix)) {
        return false;
    }
    const std::string_view val{trimAsciiWs(line.substr(kPrefix.size()))};
    if (val.empty()) {
        return false;
    }
    for (const char ch : val) {
        if (!tfm::file::isAsciiDigit(ch)) {
            return false;
        }
    }
    const std::uint32_t ms{parseRetryAfterMs(val, 0U)};
    if (ms == 0U) {
        return false;
    }
    outSec = ms / 1000U;
    return true;
}

} // namespace tfm::scraper
