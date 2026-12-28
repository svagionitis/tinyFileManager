/// @file ArtworkCache.h
/// @brief Bounded LRU QPixmap cache with off-thread QImageReader scaled decoding.
#pragma once

#include <atomic>
#include <cstddef>

#include <functional>
#include <list>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include <QImage>
#include <QPixmap>
#include <QSize>
#include <QString>

namespace tfm::qt {

/// @brief Callback invoked on the GUI thread when an artwork request completes.
using ArtworkReadyCallback = std::function<void(const std::string&, const QPixmap&)>;

/// @brief Decode and scale an image file on the calling thread via QImageReader.
/// @param[in] filePath Local filesystem path to the image file.
/// @param[in] targetSize Desired bounding box (aspect ratio preserved; clamped to [1, 4096]).
/// @return Decoded QImage, or null QImage on empty path, missing file, or decode failure.
[[nodiscard]] QImage decodeScaledImage(const QString& filePath, QSize targetSize);

/// @class ArtworkCache
/// @brief Bounded in-memory LRU cache of QPixmap thumbnails with deduplicated async disk decode.
class ArtworkCache final {
public:
    /// @brief Construct an ArtworkCache with a maximum entry cap.
    /// @param[in] maxEntries Maximum number of cached QPixmap entries (minimum 1).
    explicit ArtworkCache(std::size_t maxEntries = 128U) noexcept;

    /// @brief Destroy the cache and cancel pending queued completion callbacks.
    ~ArtworkCache();

    ArtworkCache(const ArtworkCache&) = delete;
    ArtworkCache& operator=(const ArtworkCache&) = delete;
    ArtworkCache(ArtworkCache&&) = delete;
    ArtworkCache& operator=(ArtworkCache&&) = delete;

    /// @brief Insert or update a thumbnail under key, evicting least-recently-used if full.
    /// @param[in] key Cache key (e.g. relative artwork path).
    /// @param[in] pixmap Pixmap to store.
    void put(const std::string& key, const QPixmap& pixmap);

    /// @brief Look up a cached thumbnail and promote it to most-recently-used.
    /// @param[in] key Cache key.
    /// @param[out] outPixmap Populated on cache hit.
    /// @return True on hit; false on miss.
    [[nodiscard]] bool get(const std::string& key, QPixmap& outPixmap);

    /// @brief Request a thumbnail asynchronously, decoding off-thread and converting on GUI thread.
    /// @param[in] key Cache key.
    /// @param[in] filePath Local filesystem path to decode on cache miss.
    /// @param[in] targetSize Desired bounding box for QImageReader::setScaledSize().
    /// @param[in] onReady Optional GUI-thread callback invoked on hit or completion.
    /// @return True if satisfied from cache or newly dispatched; false if invalid or already in-flight.
    [[nodiscard]] bool requestFile(const std::string& key,
                                   const QString& filePath,
                                   QSize targetSize,
                                   ArtworkReadyCallback onReady = ArtworkReadyCallback{});

    /// @brief Return current number of cached entries.
    /// @return Active entry count.
    [[nodiscard]] std::size_t size() const noexcept { return index_.size(); }

    /// @brief Return current number of in-flight async decode requests.
    /// @return Pending decode count.
    [[nodiscard]] std::size_t inFlightCount() const noexcept { return inFlight_.size(); }

    /// @brief Clear all cached entries.
    void clear() noexcept;

private:
    struct Entry final {
        std::string key{};
        QPixmap pixmap{};
    };

    std::size_t maxEntries_{128U};
    std::list<Entry> lru_{};
    std::unordered_map<std::string, std::list<Entry>::iterator> index_{};
    std::unordered_set<std::string> inFlight_{};
    std::shared_ptr<std::atomic<bool>> alive_{std::make_shared<std::atomic<bool>>(true)};
};

} // namespace tfm::qt
