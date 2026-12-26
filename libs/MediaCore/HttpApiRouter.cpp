/// @file HttpApiRouter.cpp
/// @brief Implementation of zero-Qt bounded HTTP/1.1 REST router and constant-time api-key auth.
#include "HttpApiRouter.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <utility>

#include "AsciiUtils.h"
#include "CatalogExporter.h"

namespace tfm::media {

namespace {

[[nodiscard]] std::string_view trimView(std::string_view sv) noexcept {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) {
        sv.remove_prefix(1U);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t')) {
        sv.remove_suffix(1U);
    }
    return sv;
}

[[nodiscard]] bool isSafePath(std::string_view path) noexcept {
    if (path.empty() || path.front() != '/') {
        return false;
    }
    if (path.find('\0') != std::string_view::npos ||
        path.find('\\') != std::string_view::npos) {
        return false;
    }
    if (path.find("..") != std::string_view::npos) {
        return false;
    }
    return true;
}

enum class ContentLenStatus : std::uint8_t {
    Ok = 0U,
    Malformed,
    TooLarge
};

[[nodiscard]] ContentLenStatus parseContentLength(std::string_view val,
                                                  std::size_t& outLen) noexcept {
    const std::string_view t{trimView(val)};
    if (t.empty()) {
        return ContentLenStatus::Malformed;
    }
    for (const char ch : t) {
        if (!tfm::file::isAsciiDigit(ch)) {
            return ContentLenStatus::Malformed;
        }
    }
    std::size_t acc{0U};
    for (const char ch : t) {
        const auto digit{static_cast<std::size_t>(ch - '0')};
        if (acc > (HttpApiRouter::kMaxBodyBytes - digit) / 10U) {
            return ContentLenStatus::TooLarge;
        }
        acc = acc * 10U + digit;
    }
    outLen = acc;
    return ContentLenStatus::Ok;
}

[[nodiscard]] bool constTimeEq(std::string_view a, std::string_view b) noexcept {
    if (a.empty() || b.empty()) {
        return false;
    }
    const std::size_t maxLen{(a.size() > b.size()) ? a.size() : b.size()};
    std::uint8_t diff{static_cast<std::uint8_t>(a.size() != b.size() ? 1U : 0U)};
    for (std::size_t i{0U}; i < maxLen; ++i) {
        const auto ca{static_cast<std::uint8_t>((i < a.size()) ? a[i] : '\0')};
        const auto cb{static_cast<std::uint8_t>((i < b.size()) ? b[i] : '\0')};
        diff = static_cast<std::uint8_t>(diff | static_cast<std::uint8_t>(ca ^ cb));
    }
    return diff == 0U;
}

[[nodiscard]] std::string_view reasonPhrase(std::uint16_t code) noexcept {
    switch (code) {
        case 200U:
            return "OK";
        case 202U:
            return "Accepted";
        case 400U:
            return "Bad Request";
        case 401U:
            return "Unauthorized";
        case 404U:
            return "Not Found";
        case 405U:
            return "Method Not Allowed";
        case 413U:
            return "Payload Too Large";
        case 429U:
            return "Too Many Requests";
        default:
            return "Internal Server Error";
    }
}

[[nodiscard]] bool isReqIdChar(char ch) noexcept {
    return tfm::file::isAsciiAlpha(ch) || tfm::file::isAsciiDigit(ch) ||
           (ch == '.') || (ch == '_') || (ch == '-');
}

[[nodiscard]] bool isJobIdValid(std::string_view id) noexcept {
    if (id.empty() || (id.size() > 64U)) {
        return false;
    }
    for (const char ch : id) {
        if (!tfm::file::isAsciiAlpha(ch) && !tfm::file::isAsciiDigit(ch) &&
            (ch != '_') && (ch != '-')) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] std::string extractRequestId(const ApiRequest& req) {
    for (const auto& h : req.headers) {
        if (!tfm::file::equalsIgnoreCase(h.first, "x-request-id")) {
            continue;
        }
        if (h.second.empty() || (h.second.size() > 64U)) {
            return {};
        }
        for (const char ch : h.second) {
            if (!isReqIdChar(ch)) {
                return {};
            }
        }
        return h.second;
    }
    return {};
}

[[nodiscard]] ApiResponse jsonErr(std::uint16_t status, std::string_view msg) {
    ApiResponse r{};
    r.statusCode = status;
    r.body = std::string{"{\"error\":\""} + CatalogExporter::escapeJson(msg) + "\"}";
    return r;
}

[[nodiscard]] bool matchQueueKind(std::string_view path, ApiJobKind& outKind) noexcept {
    if (path == "/api/v1/queue/scan") {
        outKind = ApiJobKind::Scan;
        return true;
    }
    if (path == "/api/v1/queue/scrape") {
        outKind = ApiJobKind::Scrape;
        return true;
    }
    if (path == "/api/v1/queue/rename") {
        outKind = ApiJobKind::Rename;
        return true;
    }
    if (path == "/api/v1/queue/subs") {
        outKind = ApiJobKind::Subs;
        return true;
    }
    if (path == "/api/v1/queue/export") {
        outKind = ApiJobKind::Export;
        return true;
    }
    if (path == "/api/v1/queue/postproc") {
        outKind = ApiJobKind::PostProcess;
        return true;
    }
    return false;
}

} // namespace

HttpApiRouter::HttpApiRouter(ApiAuthConfig auth, IApiJobSink& sink)
    : auth_{std::move(auth)}
    , sink_{sink} {}

bool HttpApiRouter::parseHttpRequest(std::string_view raw,
                                     ApiRequest& outReq,
                                     std::uint16_t& outStatus) {
    outReq = ApiRequest{};
    outStatus = 400U;

    const std::size_t sep{raw.find("\r\n\r\n")};
    if (sep == std::string_view::npos) {
        if (raw.size() > kMaxHeaderBytes) {
            outStatus = 413U;
        }
        return false;
    }
    if (sep > kMaxHeaderBytes) {
        outStatus = 413U;
        return false;
    }

    const std::string_view head{raw.substr(0U, sep)};
    const std::string_view bodyView{raw.substr(sep + 4U)};
    if (bodyView.size() > kMaxBodyBytes) {
        outStatus = 413U;
        return false;
    }

    const std::size_t lineEnd{head.find("\r\n")};
    const std::string_view reqLine{
        (lineEnd == std::string_view::npos) ? head : head.substr(0U, lineEnd)};
    const std::size_t sp1{reqLine.find(' ')};
    if (sp1 == std::string_view::npos || sp1 == 0U) {
        return false;
    }
    const std::size_t sp2{reqLine.find(' ', sp1 + 1U)};
    if (sp2 == std::string_view::npos || sp2 <= sp1 + 1U) {
        return false;
    }

    const std::string_view method{reqLine.substr(0U, sp1)};
    const std::string_view target{reqLine.substr(sp1 + 1U, sp2 - sp1 - 1U)};
    const std::string_view version{reqLine.substr(sp2 + 1U)};
    if (version != "HTTP/1.1" && version != "HTTP/1.0") {
        return false;
    }

    const std::size_t qPos{target.find('?')};
    const std::string_view path{(qPos == std::string_view::npos) ? target : target.substr(0U, qPos)};
    if (!isSafePath(path)) {
        return false;
    }

    outReq.method = std::string{method};
    outReq.path = std::string{path};

    std::size_t declaredLen{0U};
    bool hasContentLen{false};
    if (lineEnd != std::string_view::npos) {
        std::size_t pos{lineEnd + 2U};
        while (pos < head.size()) {
            if (outReq.headers.size() >= kMaxHeaders) {
                outStatus = 413U;
                return false;
            }
            const std::size_t next{head.find("\r\n", pos)};
            const std::size_t end{(next == std::string_view::npos) ? head.size() : next};
            const std::string_view line{head.substr(pos, end - pos)};
            const std::size_t colon{line.find(':')};
            if (colon == std::string_view::npos || colon == 0U) {
                return false;
            }
            const std::string_view name{trimView(line.substr(0U, colon))};
            const std::string_view val{trimView(line.substr(colon + 1U))};
            if (tfm::file::equalsIgnoreCase(name, "transfer-encoding")) {
                return false;
            }
            if (tfm::file::equalsIgnoreCase(name, "content-length")) {
                const ContentLenStatus clStatus{parseContentLength(val, declaredLen)};
                if (clStatus == ContentLenStatus::Malformed) {
                    outStatus = 400U;
                    return false;
                }
                if (clStatus == ContentLenStatus::TooLarge) {
                    outStatus = 413U;
                    return false;
                }
                hasContentLen = true;
            }
            outReq.headers.emplace_back(std::string{name}, std::string{val});
            if (next == std::string_view::npos) {
                break;
            }
            pos = next + 2U;
        }
    }

    if (hasContentLen) {
        if (declaredLen > kMaxBodyBytes) {
            outStatus = 413U;
            return false;
        }
        if (bodyView.size() < declaredLen) {
            return false;
        }
        outReq.body = std::string{bodyView.substr(0U, declaredLen)};
    } else {
        outReq.body = std::string{bodyView};
    }
    return true;
}

bool HttpApiRouter::verifyApiKey(const ApiRequest& req, std::string_view expectedKey) noexcept {
    if (expectedKey.empty()) {
        return false;
    }
    bool sawAuthHeader{false};
    bool allMatch{true};
    for (const auto& h : req.headers) {
        if (tfm::file::equalsIgnoreCase(h.first, "api-key") ||
            tfm::file::equalsIgnoreCase(h.first, "x-api-key")) {
            sawAuthHeader = true;
            if (!constTimeEq(h.second, expectedKey)) {
                allMatch = false;
            }
        }
    }
    return sawAuthHeader && allMatch;
}

ApiResponse HttpApiRouter::handle(const ApiRequest& req) const {
    const std::string reqId{extractRequestId(req)};
    auto attachId = [&reqId](ApiResponse resp) {
        resp.requestId = reqId;
        return resp;
    };

    if (!isSafePath(req.path)) {
        return attachId(jsonErr(400U, "Invalid path"));
    }

    if (req.path == "/api/v1/health") {
        if (req.method != "GET") {
            return attachId(jsonErr(405U, "Method not allowed"));
        }
        return attachId(ApiResponse{200U, "application/json", "{\"ok\":true}", {}});
    }

    if (!verifyApiKey(req, auth_.apiKey)) {
        return attachId(jsonErr(401U, "Unauthorized"));
    }

    if (req.path == "/api/v1/status") {
        if (req.method != "GET") {
            return attachId(jsonErr(405U, "Method not allowed"));
        }
        const std::string snap{sink_.statusJson()};
        return attachId(ApiResponse{200U, "application/json", snap.empty() ? "{}" : snap, {}});
    }

    constexpr std::string_view kJobsPrefix{"/api/v1/jobs/"};
    if (req.path.rfind(kJobsPrefix, 0U) == 0U) {
        if (req.method != "GET") {
            return attachId(jsonErr(405U, "Method not allowed"));
        }
        const std::string_view jobId{std::string_view{req.path}.substr(kJobsPrefix.size())};
        if (!isJobIdValid(jobId)) {
            return attachId(jsonErr(400U, "Invalid job id"));
        }
        const std::string jobJson{sink_.jobStatusJson(jobId)};
        if (jobJson.empty()) {
            return attachId(jsonErr(404U, "Job not found"));
        }
        return attachId(ApiResponse{200U, "application/json", jobJson, {}});
    }

    ApiJobKind kind{ApiJobKind::Scan};
    if (matchQueueKind(req.path, kind)) {
        if (req.method != "POST") {
            return attachId(jsonErr(405U, "Method not allowed"));
        }
        const ApiQueueResult qr{sink_.enqueue(kind, req.body)};
        if (!qr.accepted) {
            return attachId(jsonErr(429U, qr.message.empty() ? "Queue full" : qr.message));
        }
        ApiResponse r{};
        r.statusCode = 202U;
        r.body = std::string{"{\"queued\":true,\"jobId\":\""} +
                 CatalogExporter::escapeJson(qr.jobId) + "\"}";
        return attachId(std::move(r));
    }

    return attachId(jsonErr(404U, "Not found"));
}

ApiResponse HttpApiRouter::handleRaw(std::string_view raw) const {
    ApiRequest req{};
    std::uint16_t status{400U};
    if (!parseHttpRequest(raw, req, status)) {
        return jsonErr(status, status == 413U ? "Payload too large" : "Malformed HTTP request");
    }
    return handle(req);
}

std::string HttpApiRouter::formatHttpResponse(const ApiResponse& resp) {
    std::string out{"HTTP/1.1 "};
    out.append(std::to_string(resp.statusCode));
    out.push_back(' ');
    out.append(reasonPhrase(resp.statusCode));
    out.append("\r\nContent-Type: ");
    out.append(resp.contentType);
    out.append("\r\nContent-Length: ");
    out.append(std::to_string(resp.body.size()));
    if (!resp.requestId.empty()) {
        out.append("\r\nX-Request-Id: ");
        out.append(resp.requestId);
    }
    out.append("\r\nConnection: close\r\n\r\n");
    out.append(resp.body);
    return out;
}

} // namespace tfm::media
