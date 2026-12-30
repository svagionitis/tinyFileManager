/// @file fuzz_rename_journal.cpp
/// @brief libFuzzer harness for RenameJournalStore::parse() crash-recovery journal.
#include <cstddef>
#include <cstdint>

#include <cstdlib>
#include <string>
#include <string_view>

#include "RenameJournal.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if ((data == nullptr) || (size > tfm::file::RenameJournal::kMaxJournalBytes)) {
        return 0;
    }
    const std::string_view view{reinterpret_cast<const char*>(data), size};
    tfm::file::RenameJournal journal{};
    if (tfm::file::RenameJournalStore::parse(view, journal)) {
        const std::string reencoded{tfm::file::RenameJournalStore::serialize(journal)};
        tfm::file::RenameJournal roundTrip{};
        if (!tfm::file::RenameJournalStore::parse(reencoded, roundTrip)) {
            std::abort();
        }
    }
    return 0;
}
