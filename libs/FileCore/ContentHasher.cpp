/// @file ContentHasher.cpp
/// @brief Pure C++17 FIPS 180-4 SHA-256 implementation.
#include "ContentHasher.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

#include <array>
#include <string_view>
#include <vector>

#include "CancelToken.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "IFileSystem.h"

namespace tfm::file {

namespace {

constexpr std::array<std::uint32_t, 64U> kRoundConst{
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U,
    0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U,
    0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU,
    0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U,
    0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U,
    0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U,
    0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U,
    0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U,
    0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U
};

constexpr std::uint32_t rotr32(std::uint32_t x, std::uint32_t n) noexcept {
    return (x >> n) | (x << (32U - n));
}

constexpr std::uint32_t loadBe32(const std::uint8_t* p) noexcept {
    return (static_cast<std::uint32_t>(p[0]) << 24U) |
           (static_cast<std::uint32_t>(p[1]) << 16U) |
           (static_cast<std::uint32_t>(p[2]) << 8U) |
           static_cast<std::uint32_t>(p[3]);
}

void storeBe32(std::uint8_t* p, std::uint32_t val) noexcept {
    p[0] = static_cast<std::uint8_t>((val >> 24U) & 0xFFU);
    p[1] = static_cast<std::uint8_t>((val >> 16U) & 0xFFU);
    p[2] = static_cast<std::uint8_t>((val >> 8U) & 0xFFU);
    p[3] = static_cast<std::uint8_t>(val & 0xFFU);
}

} // namespace

ContentHasher::ContentHasher() noexcept {
    reset();
}

void ContentHasher::reset() noexcept {
    state_[0] = 0x6a09e667U;
    state_[1] = 0xbb67ae85U;
    state_[2] = 0x3c6ef372U;
    state_[3] = 0xa54ff53aU;
    state_[4] = 0x510e527fU;
    state_[5] = 0x9b05688cU;
    state_[6] = 0x1f83d9abU;
    state_[7] = 0x5be0cd19U;
    totalBits_ = 0U;
    bufferLen_ = 0U;
}

void ContentHasher::compressBlock(const std::uint8_t block[64]) noexcept {
    std::array<std::uint32_t, 64U> w{};
    for (std::size_t idx{0U}; idx < 16U; ++idx) {
        w[idx] = loadBe32(block + (idx * 4U));
    }
    for (std::size_t idx{16U}; idx < 64U; ++idx) {
        const std::uint32_t s0{rotr32(w[idx - 15U], 7U) ^ rotr32(w[idx - 15U], 18U) ^ (w[idx - 15U] >> 3U)};
        const std::uint32_t s1{rotr32(w[idx - 2U], 17U) ^ rotr32(w[idx - 2U], 19U) ^ (w[idx - 2U] >> 10U)};
        w[idx] = w[idx - 16U] + s0 + w[idx - 7U] + s1;
    }

    std::uint32_t a{state_[0]};
    std::uint32_t b{state_[1]};
    std::uint32_t c{state_[2]};
    std::uint32_t d{state_[3]};
    std::uint32_t e{state_[4]};
    std::uint32_t f{state_[5]};
    std::uint32_t g{state_[6]};
    std::uint32_t h{state_[7]};

    for (std::size_t idx{0U}; idx < 64U; ++idx) {
        const std::uint32_t S1{rotr32(e, 6U) ^ rotr32(e, 11U) ^ rotr32(e, 25U)};
        const std::uint32_t ch{(e & f) ^ ((~e) & g)};
        const std::uint32_t temp1{h + S1 + ch + kRoundConst[idx] + w[idx]};
        const std::uint32_t S0{rotr32(a, 2U) ^ rotr32(a, 13U) ^ rotr32(a, 22U)};
        const std::uint32_t maj{(a & b) ^ (a & c) ^ (b & c)};
        const std::uint32_t temp2{S0 + maj};

        h = g;
        g = f;
        f = e;
        e = d + temp1;
        d = c;
        c = b;
        b = a;
        a = temp1 + temp2;
    }

    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
    state_[4] += e;
    state_[5] += f;
    state_[6] += g;
    state_[7] += h;
}

void ContentHasher::update(const std::uint8_t* data, std::size_t len) noexcept {
    if (data == nullptr || len == 0U) {
        return;
    }

    totalBits_ += static_cast<std::uint64_t>(len) * 8U;
    std::size_t offset{0U};

    if (bufferLen_ > 0U) {
        const std::size_t space{64U - bufferLen_};
        const std::size_t take{(len < space) ? len : space};
        std::memcpy(buffer_.data() + bufferLen_, data, take);
        bufferLen_ += take;
        offset += take;
        if (bufferLen_ == 64U) {
            compressBlock(buffer_.data());
            bufferLen_ = 0U;
        }
    }

    while ((len - offset) >= 64U) {
        compressBlock(data + offset);
        offset += 64U;
    }

    const std::size_t rem{len - offset};
    if (rem > 0U) {
        std::memcpy(buffer_.data(), data + offset, rem);
        bufferLen_ = rem;
    }
}

ContentHash ContentHasher::finalize() noexcept {
    const std::uint64_t bitLen{totalBits_};
    buffer_[bufferLen_] = 0x80U;
    ++bufferLen_;

    if (bufferLen_ > 56U) {
        std::memset(buffer_.data() + bufferLen_, 0, 64U - bufferLen_);
        compressBlock(buffer_.data());
        bufferLen_ = 0U;
    }

    std::memset(buffer_.data() + bufferLen_, 0, 56U - bufferLen_);
    for (std::size_t idx{0U}; idx < 8U; ++idx) {
        const std::uint32_t shift{static_cast<std::uint32_t>((7U - idx) * 8U)};
        buffer_[56U + idx] = static_cast<std::uint8_t>((bitLen >> shift) & 0xFFU);
    }
    compressBlock(buffer_.data());

    ContentHash::DigestArray out{};
    for (std::size_t idx{0U}; idx < 8U; ++idx) {
        storeBe32(out.data() + (idx * 4U), state_[idx]);
    }
    reset();
    return ContentHash{out};
}

FileError ContentHasher::hashFile(const IFileSystem& fs,
                                  std::string_view path,
                                  const CancelToken& cancel,
                                  ContentHash& outHash) {
    if (cancel.isCanceled()) {
        return FileError::IoError;
    }

    ContentHasher hasher{};
    constexpr std::size_t kChunkBytes{64U * 1024U};
    std::vector<std::uint8_t> chunk{};
    std::uint64_t offset{0U};

    while (true) {
        if (cancel.isCanceled()) {
            return FileError::IoError;
        }
        const FileError err{fs.readRange(path, offset, kChunkBytes, chunk)};
        if (err != FileError::Ok) {
            return err;
        }
        if (chunk.empty()) {
            break;
        }
        hasher.update(chunk.data(), chunk.size());
        offset += static_cast<std::uint64_t>(chunk.size());
        if (chunk.size() < kChunkBytes) {
            break;
        }
    }

    outHash = hasher.finalize();
    return FileError::Ok;
}

} // namespace tfm::file
