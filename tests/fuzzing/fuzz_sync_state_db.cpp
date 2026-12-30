/// @file fuzz_sync_state_db.cpp
/// @brief libFuzzer harness for SyncStateDb::parse() untrusted sync manifest input.
#include <cstddef>
#include <cstdint>

#include <cstdlib>
#include <vector>

#include "SyncStateDb.h"
#include "SyncTypes.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if ((data == nullptr) || (size > (512U * 1024U))) {
        return 0;
    }
    const std::vector<std::uint8_t> raw(data, data + size);
    std::vector<tfm::sync::SyncEntry> entries{};
    if (tfm::sync::SyncStateDb::parse(raw, entries) == tfm::sync::SyncError::Ok) {
        const std::vector<std::uint8_t> reencoded{tfm::sync::SyncStateDb::serialize(entries)};
        std::vector<tfm::sync::SyncEntry> roundTrip{};
        if (tfm::sync::SyncStateDb::parse(reencoded, roundTrip) != tfm::sync::SyncError::Ok) {
            std::abort();
        }
    }
    return 0;
}
