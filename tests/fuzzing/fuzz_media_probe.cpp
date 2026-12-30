/// @file fuzz_media_probe.cpp
/// @brief libFuzzer harness for BuiltinMediaProbe binary container header parser.
#include <cstddef>
#include <cstdint>

#include "BuiltinMediaProbe.h"
#include "MediaEntities.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if ((data == nullptr) || (size > tfm::media::BuiltinMediaProbe::kMaxProbeBytes)) {
        return 0;
    }
    tfm::media::TechInfo tech{};
    (void)tfm::media::BuiltinMediaProbe::probeBytes(data, size, tech);
    return 0;
}
