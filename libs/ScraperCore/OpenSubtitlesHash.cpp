/// @file OpenSubtitlesHash.cpp
/// @brief Implementation of OpenSubtitles / VLsub 64-bit file hashing.
#include "OpenSubtitlesHash.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "FileTypes.h"
#include "IFileSystem.h"

namespace tfm::scraper {

std::uint64_t OpenSubtitlesHash::sumLe64Block(const std::uint8_t* data, std::size_t len) noexcept {
    if (data == nullptr || len < 8U) {
        return 0U;
    }
    std::uint64_t sum{0U};
    const std::size_t wordCount{len / 8U};
    for (std::size_t w{0U}; w < wordCount; ++w) {
        const std::size_t base{w * 8U};
        const std::uint64_t word{
            (static_cast<std::uint64_t>(data[base + 0U])) |
            (static_cast<std::uint64_t>(data[base + 1U]) << 8U) |
            (static_cast<std::uint64_t>(data[base + 2U]) << 16U) |
            (static_cast<std::uint64_t>(data[base + 3U]) << 24U) |
            (static_cast<std::uint64_t>(data[base + 4U]) << 32U) |
            (static_cast<std::uint64_t>(data[base + 5U]) << 40U) |
            (static_cast<std::uint64_t>(data[base + 6U]) << 48U) |
            (static_cast<std::uint64_t>(data[base + 7U]) << 56U)};
        sum += word;
    }
    return sum;
}

void OpenSubtitlesHash::formatHex(std::uint64_t hash, char (&outBuf)[kHashHexLen]) noexcept {
    static constexpr char kHex[]{'0', '1', '2', '3', '4', '5', '6', '7',
                                 '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'};
    for (std::size_t i{0U}; i < kHashHexLen; ++i) {
        const std::uint32_t shift{static_cast<std::uint32_t>((kHashHexLen - 1U - i) * 4U)};
        outBuf[i] = kHex[(hash >> shift) & 0x0FULL];
    }
}

std::string OpenSubtitlesHash::toHex(std::uint64_t hash) {
    char buf[kHashHexLen]{};
    formatHex(hash, buf);
    return std::string{buf, kHashHexLen};
}

tfm::file::FileError OpenSubtitlesHash::compute(const tfm::file::IFileSystem& fs,
                                                std::string_view path,
                                                std::uint64_t& outHash,
                                                std::uint64_t& outFileSize) {
    outHash = 0U;
    outFileSize = 0U;

    tfm::file::FileStat st{};
    const tfm::file::FileError statErr{fs.stat(path, st)};
    if (statErr != tfm::file::FileError::Ok) {
        return statErr;
    }
    if (st.isDirectory || st.sizeBytes < kChunkBytes) {
        return tfm::file::FileError::InvalidPath;
    }

    std::vector<std::uint8_t> head{};
    const tfm::file::FileError headErr{
        fs.readRange(path, 0U, static_cast<std::size_t>(kChunkBytes), head)};
    if (headErr != tfm::file::FileError::Ok) {
        return headErr;
    }
    if (head.size() < static_cast<std::size_t>(kChunkBytes)) {
        return tfm::file::FileError::IoError;
    }

    std::vector<std::uint8_t> tail{};
    const std::uint64_t tailOffset{st.sizeBytes - kChunkBytes};
    const tfm::file::FileError tailErr{
        fs.readRange(path, tailOffset, static_cast<std::size_t>(kChunkBytes), tail)};
    if (tailErr != tfm::file::FileError::Ok) {
        return tailErr;
    }
    if (tail.size() < static_cast<std::size_t>(kChunkBytes)) {
        return tfm::file::FileError::IoError;
    }

    std::uint64_t hash{st.sizeBytes};
    hash += sumLe64Block(head.data(), static_cast<std::size_t>(kChunkBytes));
    hash += sumLe64Block(tail.data(), static_cast<std::size_t>(kChunkBytes));

    outHash = hash;
    outFileSize = st.sizeBytes;
    return tfm::file::FileError::Ok;
}

} // namespace tfm::scraper
