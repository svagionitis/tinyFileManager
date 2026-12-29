/// @file TextureCache.h
/// @brief Bounded LRU OpenGL texture cache for optional image previews (TFM_HAS_IMGUI_IMAGES).
#pragma once

#include <cstddef>
#include <cstdint>

#include <functional>
#include <list>
#include <map>
#include <string>
#include <string_view>

namespace tfm::scraperui {

/// @struct TextureEntry
/// @brief Lightweight handle returned by TextureCache::find().
struct TextureEntry final {
    std::uint32_t textureId{0U};
    std::uint32_t width{0U};
    std::uint32_t height{0U};

    [[nodiscard]] bool valid() const noexcept { return textureId != 0U; }
};

/// @class TextureCache
/// @brief Bounded LRU cache owning OpenGL 2D textures with RAII cleanup.
class TextureCache final {
public:
    /// @brief Construct cache with maximum retained texture count (clamped >= 1).
    explicit TextureCache(std::size_t maxEntries = 32U) noexcept;

    /// @brief Destructor releasing all OpenGL textures via clear().
    ~TextureCache();

    TextureCache(const TextureCache&) = delete;
    TextureCache& operator=(const TextureCache&) = delete;

    /// @brief Upload validated RGBA pixels (1..4096 per axis, exact byte count).
    [[nodiscard]] bool uploadRgba(const std::string& key,
                                  std::uint32_t width,
                                  std::uint32_t height,
                                  const std::uint8_t* rgba,
                                  std::size_t byteCount);

    /// @brief Look up a cached texture and promote it to most-recently-used.
    [[nodiscard]] TextureEntry find(std::string_view key);

    /// @brief Delete all OpenGL textures while context is current.
    void clear() noexcept;

    /// @brief Return current cached texture count.
    [[nodiscard]] std::size_t size() const noexcept { return index_.size(); }

private:
    struct Node final {
        std::string key{};
        std::uint32_t textureId{0U};
        std::uint32_t width{0U};
        std::uint32_t height{0U};
    };

    using LruList = std::list<Node>;

    void evictOne() noexcept;

    std::size_t maxEntries_{32U};
    LruList lru_{};
    std::map<std::string, LruList::iterator, std::less<>> index_{};
};

} // namespace tfm::scraperui
