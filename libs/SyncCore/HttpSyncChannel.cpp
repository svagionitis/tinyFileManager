/// @file HttpSyncChannel.cpp
/// @brief Implementation of minimal HTTP/1.1 REST / WebDAV sync channel over ITransport.
#include "HttpSyncChannel.h"

#include <cstddef>
#include <cstdint>

#include <array>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "SyncStateDb.h"

namespace tfm::sync {

namespace {

constexpr std::size_t kScratchBytes{4096U};
constexpr std::size_t kMaxHttpReads{4096U};

[[nodiscard]] bool parseContentLength(std::string_view headers, std::size_t& outLen) noexcept {
    outLen = 0U;
    std::size_t pos{0U};
    while (pos < headers.size()) {
        const std::size_t end{headers.find("\r\n", pos)};
        const std::string_view line{
            (end == std::string_view::npos)
                ? headers.substr(pos)
                : headers.substr(pos, end - pos)};
        const std::size_t colon{line.find(':')};
        if (colon != std::string_view::npos) {
            const std::string_view key{line.substr(0U, colon)};
            if (tfm::file::equalsIgnoreCase(key, "Content-Length")) {
                std::size_t valStart{colon + 1U};
                while ((valStart < line.size()) && (line[valStart] == ' ')) {
                    ++valStart;
                }
                const std::string_view valView{line.substr(valStart)};
                if (valView.empty()) {
                    return false;
                }
                std::size_t parsed{0U};
                for (const char ch : valView) {
                    if (!tfm::file::isAsciiDigit(ch)) {
                        return false;
                    }
                    const std::size_t digit{static_cast<std::size_t>(ch - '0')};
                    if (parsed > (std::numeric_limits<std::size_t>::max() - digit) / 10U) {
                        return false;
                    }
                    parsed = (parsed * 10U) + digit;
                }
                outLen = parsed;
                return true;
            }
        }
        if (end == std::string_view::npos) {
            break;
        }
        pos = end + 2U;
    }
    return true;
}

[[nodiscard]] bool parseStatusCode(std::string_view statusLine, std::uint16_t& outCode) noexcept {
    // Expected: "HTTP/1.1 200 OK"
    const std::size_t sp{statusLine.find(' ')};
    if ((sp == std::string_view::npos) || (sp + 4U > statusLine.size())) {
        return false;
    }
    std::uint16_t code{0U};
    for (std::size_t i{0U}; i < 3U; ++i) {
        const char ch{statusLine[sp + 1U + i]};
        if (!tfm::file::isAsciiDigit(ch)) {
            return false;
        }
        code = static_cast<std::uint16_t>((code * 10U) + static_cast<std::uint16_t>(ch - '0'));
    }
    outCode = code;
    return true;
}

[[nodiscard]] std::string encodePathSegment(std::string_view rel) {
    static constexpr char kHex[]{"0123456789ABCDEF"};
    std::string out{};
    out.reserve(rel.size());
    for (const char ch : rel) {
        const bool safe{
            tfm::file::isAsciiAlpha(ch) ||
            tfm::file::isAsciiDigit(ch) ||
            (ch == '/') || (ch == '-') || (ch == '_') || (ch == '.')};
        if (safe) {
            out.push_back(ch);
        } else {
            const std::uint8_t byte{static_cast<std::uint8_t>(static_cast<unsigned char>(ch))};
            out.push_back('%');
            out.push_back(kHex[(byte >> 4U) & 0x0FU]);
            out.push_back(kHex[byte & 0x0FU]);
        }
    }
    return out;
}

} // namespace

HttpSyncChannel::HttpSyncChannel(ITransport& transport, HttpChannelConfig config)
    : transport_{transport}, config_{std::move(config)} {}

std::string HttpSyncChannel::buildUrlPath(std::string_view rel) const {
    std::string base{config_.basePath};
    if (base.empty() || base.front() != '/') {
        base.insert(base.begin(), '/');
    }
    if (base.back() == '/') {
        base.pop_back();
    }
    return base + "/" + encodePathSegment(rel);
}

SyncError HttpSyncChannel::connect() {
    if (config_.host.empty() || (config_.port == 0U)) {
        return SyncError::InvalidArg;
    }
    if (!transport_.isConnected()) {
        if (!transport_.connect(config_.host, config_.port, config_.timeoutMs)) {
            return SyncError::Disconnected;
        }
    }
    connected_ = true;
    return SyncError::Ok;
}

void HttpSyncChannel::disconnect() noexcept {
    connected_ = false;
    transport_.disconnect();
}

SyncError HttpSyncChannel::executeRequest(std::string_view method,
                                          std::string_view targetPath,
                                          std::string_view extraHeaders,
                                          const std::vector<std::uint8_t>& reqBody,
                                          std::uint16_t& outStatus,
                                          std::vector<std::uint8_t>& outBody) {
    outStatus = 0U;
    outBody.clear();

    if (!isConnected()) {
        return SyncError::Disconnected;
    }

    std::string req{};
    req.reserve(256U + extraHeaders.size());
    req.append(method);
    req.push_back(' ');
    req.append(targetPath);
    req.append(" HTTP/1.1\r\nHost: ");
    req.append(config_.host);
    req.append("\r\nContent-Length: ");
    req.append(std::to_string(reqBody.size()));
    req.append("\r\n");
    if (!config_.authHeader.empty()) {
        req.append("Authorization: ");
        req.append(config_.authHeader);
        req.append("\r\n");
    }
    if (!extraHeaders.empty()) {
        req.append(extraHeaders);
    }
    req.append("\r\n");

    std::vector<std::uint8_t> wire{};
    wire.reserve(req.size() + reqBody.size());
    for (const char ch : req) {
        wire.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    wire.insert(wire.end(), reqBody.begin(), reqBody.end());

    std::size_t sent{0U};
    while (sent < wire.size()) {
        const std::size_t n{transport_.write(wire.data() + sent, wire.size() - sent)};
        if (n == 0U) {
            connected_ = false;
            return SyncError::Disconnected;
        }
        sent += n;
    }

    std::vector<std::uint8_t> rx{};
    std::array<std::uint8_t, kScratchBytes> scratch{};
    std::size_t headerEnd{std::string::npos};
    std::size_t contentLen{0U};

    for (std::size_t step{0U}; step < kMaxHttpReads; ++step) {
        if (headerEnd == std::string::npos) {
            if (rx.size() >= 4U) {
                for (std::size_t i{0U}; i + 3U < rx.size(); ++i) {
                    if ((rx[i] == '\r') && (rx[i + 1U] == '\n') &&
                        (rx[i + 2U] == '\r') && (rx[i + 3U] == '\n')) {
                        headerEnd = i + 4U;
                        break;
                    }
                }
            }
            if ((headerEnd == std::string::npos) && (rx.size() > config_.maxHeaderBytes)) {
                disconnect();
                return SyncError::SizeExceeded;
            }
            if (headerEnd != std::string::npos) {
                if (headerEnd > config_.maxHeaderBytes) {
                    disconnect();
                    return SyncError::SizeExceeded;
                }
                std::string hdrText{};
                hdrText.reserve(headerEnd);
                for (std::size_t i{0U}; i < headerEnd; ++i) {
                    hdrText.push_back(static_cast<char>(rx[i]));
                }
                const std::size_t firstCrlf{hdrText.find("\r\n")};
                if ((firstCrlf == std::string::npos) ||
                    !parseStatusCode(std::string_view{hdrText.data(), firstCrlf}, outStatus)) {
                    disconnect();
                    return SyncError::ProtocolError;
                }
                if (!parseContentLength(hdrText, contentLen)) {
                    disconnect();
                    return SyncError::ProtocolError;
                }
                if (contentLen > config_.maxBodyBytes) {
                    disconnect();
                    return SyncError::SizeExceeded;
                }
            }
        }

        if ((headerEnd != std::string::npos) && (rx.size() >= headerEnd + contentLen)) {
            outBody.assign(rx.begin() + static_cast<std::ptrdiff_t>(headerEnd),
                           rx.begin() + static_cast<std::ptrdiff_t>(headerEnd + contentLen));
            return SyncError::Ok;
        }

        const std::size_t got{transport_.read(scratch.data(), scratch.size(), config_.timeoutMs)};
        if (got == 0U) {
            return SyncError::Disconnected;
        }
        if (rx.size() + got > config_.maxHeaderBytes + config_.maxBodyBytes) {
            disconnect();
            return SyncError::SizeExceeded;
        }
        rx.insert(rx.end(), scratch.begin(), scratch.begin() + static_cast<std::ptrdiff_t>(got));
    }

    return SyncError::Disconnected;
}

SyncError HttpSyncChannel::fetchManifest(std::vector<SyncEntry>& outEntries) {
    outEntries.clear();
    std::uint16_t status{0U};
    std::vector<std::uint8_t> body{};
    const SyncError err{executeRequest(
        "GET", buildUrlPath(".tfm-sync/manifest.db"), "", {}, status, body)};
    if (err != SyncError::Ok) {
        return err;
    }
    if (status == 404U) {
        return SyncError::Ok;
    }
    if ((status == 401U) || (status == 403U)) {
        return SyncError::AuthError;
    }
    if (status != 200U) {
        return SyncError::ProtocolError;
    }
    return SyncStateDb::parse(body, outEntries);
}

SyncError HttpSyncChannel::publishManifest(const std::vector<SyncEntry>& entries) {
    const std::vector<std::uint8_t> payload{SyncStateDb::serialize(entries)};
    std::uint16_t status{0U};
    std::vector<std::uint8_t> body{};
    const SyncError err{executeRequest(
        "PUT",
        buildUrlPath(".tfm-sync/manifest.db"),
        "Content-Type: text/plain\r\n",
        payload,
        status,
        body)};
    if (err != SyncError::Ok) {
        return err;
    }
    if ((status == 401U) || (status == 403U)) {
        return SyncError::AuthError;
    }
    return ((status == 200U) || (status == 201U) || (status == 204U))
        ? SyncError::Ok
        : SyncError::ProtocolError;
}

SyncError HttpSyncChannel::pullFile(const tfm::file::RelativePath& relPath,
                                    std::vector<std::uint8_t>& outBytes) {
    std::uint16_t status{0U};
    const SyncError err{executeRequest(
        "GET", buildUrlPath(relPath.view()), "", {}, status, outBytes)};
    if (err != SyncError::Ok) {
        return err;
    }
    if (status == 404U) {
        return SyncError::NotFound;
    }
    if ((status == 401U) || (status == 403U)) {
        return SyncError::AuthError;
    }
    return (status == 200U) ? SyncError::Ok : SyncError::ProtocolError;
}

SyncError HttpSyncChannel::pushFile(const tfm::file::RelativePath& relPath,
                                    const tfm::file::ContentHash& hash,
                                    const std::vector<std::uint8_t>& data) {
    const std::string extra{
        "Content-Type: application/octet-stream\r\nX-TFM-SHA256: " +
        hash.toHexString() + "\r\n"};
    std::uint16_t status{0U};
    std::vector<std::uint8_t> respBody{};
    const SyncError err{executeRequest(
        "PUT", buildUrlPath(relPath.view()), extra, data, status, respBody)};
    if (err != SyncError::Ok) {
        return err;
    }
    if ((status == 401U) || (status == 403U)) {
        return SyncError::AuthError;
    }
    return ((status == 200U) || (status == 201U) || (status == 204U))
        ? SyncError::Ok
        : SyncError::ProtocolError;
}

SyncError HttpSyncChannel::moveRemote(const tfm::file::RelativePath& fromPath,
                                      const tfm::file::RelativePath& toPath) {
    const std::string extra{"Destination: " + buildUrlPath(toPath.view()) + "\r\n"};
    std::uint16_t status{0U};
    std::vector<std::uint8_t> respBody{};
    const SyncError err{executeRequest(
        "MOVE", buildUrlPath(fromPath.view()), extra, {}, status, respBody)};
    if (err != SyncError::Ok) {
        return err;
    }
    if ((status == 401U) || (status == 403U)) {
        return SyncError::AuthError;
    }
    return ((status == 200U) || (status == 201U) || (status == 204U))
        ? SyncError::Ok
        : SyncError::ProtocolError;
}

SyncError HttpSyncChannel::deleteRemote(const tfm::file::RelativePath& relPath) {
    std::uint16_t status{0U};
    std::vector<std::uint8_t> respBody{};
    const SyncError err{executeRequest(
        "DELETE", buildUrlPath(relPath.view()), "", {}, status, respBody)};
    if (err != SyncError::Ok) {
        return err;
    }
    if ((status == 401U) || (status == 403U)) {
        return SyncError::AuthError;
    }
    return ((status == 200U) || (status == 204U) || (status == 404U))
        ? SyncError::Ok
        : SyncError::ProtocolError;
}

} // namespace tfm::sync
