/// @file HttpSyncChannel.h
/// @brief Minimal HTTP/1.1 REST & WebDAV-compatible ISyncChannel over ITransport.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "ISyncChannel.h"
#include "ITransport.h"

namespace tfm::sync {

/// @struct HttpChannelConfig
/// @brief Endpoint, auth, and response size bounds for HttpSyncChannel.
struct HttpChannelConfig final {
    std::string host{"127.0.0.1"};
    std::uint16_t port{8080U};
    std::string basePath{"/tfm"};
    std::string authHeader{}; ///< Optional "Bearer <token>" or "Basic <b64>" (never logged).
    std::uint32_t timeoutMs{3000U};
    std::size_t maxHeaderBytes{16U * 1024U};
    std::size_t maxBodyBytes{64U * 1024U * 1024U};
};

/// @class HttpSyncChannel
/// @brief Firewall-friendly HTTP/1.1 REST / WebDAV sync channel over ITransport.
class HttpSyncChannel final : public ISyncChannel {
public:
    /// @brief Construct an HttpSyncChannel bound to an ITransport seam.
    /// @param[in] transport Non-owning reference to transport.
    /// @param[in] config Endpoint and security-limit configuration.
    HttpSyncChannel(ITransport& transport, HttpChannelConfig config);

    /// @copydoc ISyncChannel::channelKind
    [[nodiscard]] SyncChannelKind channelKind() const noexcept override {
        return SyncChannelKind::HttpRest;
    }

    /// @copydoc ISyncChannel::connect
    [[nodiscard]] SyncError connect() override;

    /// @copydoc ISyncChannel::disconnect
    void disconnect() noexcept override;

    /// @copydoc ISyncChannel::isConnected
    [[nodiscard]] bool isConnected() const noexcept override {
        return connected_ && transport_.isConnected();
    }

    /// @copydoc ISyncChannel::fetchManifest
    [[nodiscard]] SyncError fetchManifest(std::vector<SyncEntry>& outEntries) override;

    /// @copydoc ISyncChannel::publishManifest
    [[nodiscard]] SyncError publishManifest(const std::vector<SyncEntry>& entries) override;

    /// @copydoc ISyncChannel::pullFile
    [[nodiscard]] SyncError pullFile(const tfm::file::RelativePath& relPath,
                                     std::vector<std::uint8_t>& outBytes) override;

    /// @copydoc ISyncChannel::pushFile
    [[nodiscard]] SyncError pushFile(const tfm::file::RelativePath& relPath,
                                     const tfm::file::ContentHash& hash,
                                     const std::vector<std::uint8_t>& data) override;

    /// @copydoc ISyncChannel::moveRemote
    [[nodiscard]] SyncError moveRemote(const tfm::file::RelativePath& fromPath,
                                       const tfm::file::RelativePath& toPath) override;

    /// @copydoc ISyncChannel::deleteRemote
    [[nodiscard]] SyncError deleteRemote(const tfm::file::RelativePath& relPath) override;

private:
    [[nodiscard]] SyncError executeRequest(std::string_view method,
                                           std::string_view targetPath,
                                           std::string_view extraHeaders,
                                           const std::vector<std::uint8_t>& reqBody,
                                           std::uint16_t& outStatus,
                                           std::vector<std::uint8_t>& outBody);
    [[nodiscard]] std::string buildUrlPath(std::string_view rel) const;

    ITransport& transport_;
    HttpChannelConfig config_{};
    bool connected_{false};
};

} // namespace tfm::sync
