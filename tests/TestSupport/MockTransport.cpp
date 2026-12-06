/// @file MockTransport.cpp
/// @brief Implementation of MockTransport for fragmented byte-stream tests.
#include "MockTransport.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <vector>

namespace tfm::test {

void MockTransport::feedRx(const std::vector<std::uint8_t>& bytes) {
    for (std::uint8_t byte : bytes) {
        rxQueue_.push_back(byte);
    }
}

void MockTransport::setMaxReadChunk(std::size_t maxChunkBytes) noexcept {
    maxReadChunk_ = maxChunkBytes;
}

void MockTransport::setConnected(bool connected) noexcept {
    connected_ = connected;
}

bool MockTransport::isConnected() const noexcept {
    return connected_;
}

std::size_t MockTransport::read(std::uint8_t* dst, std::size_t maxLen) noexcept {
    if (!connected_ || dst == nullptr || maxLen == 0U || rxQueue_.empty()) {
        return 0U;
    }

    std::size_t limit{std::min(maxLen, rxQueue_.size())};
    if (maxReadChunk_ > 0U) {
        limit = std::min(limit, maxReadChunk_);
    }

    for (std::size_t idx{0U}; idx < limit; ++idx) {
        dst[idx] = rxQueue_.front();
        rxQueue_.pop_front();
    }
    return limit;
}

std::size_t MockTransport::write(const std::uint8_t* src, std::size_t len) {
    if (!connected_ || src == nullptr || len == 0U) {
        return 0U;
    }

    txLog_.insert(txLog_.end(), src, src + len);
    return len;
}

const std::vector<std::uint8_t>& MockTransport::txBytes() const noexcept {
    return txLog_;
}

void MockTransport::clearTx() noexcept {
    txLog_.clear();
}

} // namespace tfm::test
