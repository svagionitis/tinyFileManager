/// @file fuzz_peer_frame.cpp
/// @brief libFuzzer harness for SyncCore PeerFrameCodec header decode and CRC32.
#include <cstddef>
#include <cstdint>

#include "PeerFrameCodec.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if ((data == nullptr) || (size == 0U)) {
        return 0;
    }

    tfm::sync::PeerFrameHeader hdr{};
    static_cast<void>(tfm::sync::PeerFrameCodec::decodeHeader(data, size, hdr));
    static_cast<void>(tfm::sync::PeerFrameCodec::computeCrc32(data, size));
    return 0;
}
