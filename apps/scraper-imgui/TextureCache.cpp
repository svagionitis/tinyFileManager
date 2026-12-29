/// @file TextureCache.cpp
/// @brief Implementation of bounded LRU OpenGL texture cache with overflow/dimension guards.
#include "TextureCache.h"

#include <cstddef>
#include <cstdint>

#include <list>
#include <map>
#include <string>
#include <string_view>
#include <utility>

#include <SDL_opengl.h>

#include "ThemeImagePolicy.h"

namespace tfm::scraperui {

TextureCache::TextureCache(std::size_t maxEntries) noexcept
    : maxEntries_{(maxEntries == 0U) ? 1U : maxEntries} {}

TextureCache::~TextureCache() {
    clear();
}

void TextureCache::evictOne() noexcept {
    if (lru_.empty()) {
        return;
    }
    const Node& oldest{lru_.back()};
    if (oldest.textureId != 0U) {
        const GLuint id{static_cast<GLuint>(oldest.textureId)};
        ::glDeleteTextures(1, &id);
    }
    index_.erase(oldest.key);
    lru_.pop_back();
}

bool TextureCache::uploadRgba(const std::string& key,
                              std::uint32_t width,
                              std::uint32_t height,
                              const std::uint8_t* rgba,
                              std::size_t byteCount) {
    if (key.empty() || (rgba == nullptr) || !validateRgbaBuffer(width, height, byteCount)) {
        return false;
    }

    const auto existing{index_.find(key)};
    if (existing != index_.end()) {
        if (existing->second->textureId != 0U) {
            const GLuint oldId{static_cast<GLuint>(existing->second->textureId)};
            ::glDeleteTextures(1, &oldId);
        }
        lru_.erase(existing->second);
        index_.erase(existing);
    }
    while (index_.size() >= maxEntries_) {
        evictOne();
    }

    GLuint texId{0U};
    ::glGenTextures(1, &texId);
    if (texId == 0U) {
        return false;
    }
    ::glBindTexture(GL_TEXTURE_2D, texId);
    ::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    ::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    ::glTexImage2D(GL_TEXTURE_2D,
                   0,
                   GL_RGBA,
                   static_cast<GLsizei>(width),
                   static_cast<GLsizei>(height),
                   0,
                   GL_RGBA,
                   GL_UNSIGNED_BYTE,
                   rgba);
    ::glBindTexture(GL_TEXTURE_2D, 0);

    Node node{key, static_cast<std::uint32_t>(texId), width, height};
    lru_.push_front(std::move(node));
    index_.emplace(lru_.front().key, lru_.begin());
    return true;
}

TextureEntry TextureCache::find(std::string_view key) {
    const auto it{index_.find(key)};
    if (it == index_.end()) {
        return {};
    }
    lru_.splice(lru_.begin(), lru_, it->second);
    return TextureEntry{it->second->textureId, it->second->width, it->second->height};
}

void TextureCache::clear() noexcept {
    for (const Node& node : lru_) {
        if (node.textureId != 0U) {
            const GLuint id{static_cast<GLuint>(node.textureId)};
            ::glDeleteTextures(1, &id);
        }
    }
    index_.clear();
    lru_.clear();
}

} // namespace tfm::scraperui
