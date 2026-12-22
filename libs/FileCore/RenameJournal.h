/// @file RenameJournal.h
/// @brief Persistent crash-recovery journal for transactional batch file renames.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "FileTypes.h"
#include "IFileSystem.h"

namespace tfm::file {

/// @enum JournalRecoveryMode
/// @brief Policy applied when recovering an interrupted rename journal on startup.
enum class JournalRecoveryMode : std::uint8_t {
    Rollback = 0U, ///< Reverse completed moves back to original paths.
    Resume         ///< Complete remaining unapplied moves forward.
};

/// @struct RenameJournalEntry
/// @brief Single source-to-destination move persisted in a RenameJournal.
struct RenameJournalEntry final {
    std::string fromPath{};
    std::string toPath{};
};

/// @struct RenameJournal
/// @brief Durable batch-rename journal persisted via writeAtomic before mutating files.
struct RenameJournal final {
    static constexpr std::uint32_t kFormatVersion{1U};
    static constexpr std::size_t kMaxJournalBytes{512U * 1024U};
    static constexpr std::size_t kMaxEntries{4096U};

    std::uint32_t version{kFormatVersion};
    std::uint64_t createdEpochMs{0U};
    std::vector<RenameJournalEntry> moves{};
};

/// @struct RecoveryReport
/// @brief Deterministic summary returned by RenameJournal::recover().
struct RecoveryReport final {
    bool ok{false};
    bool foundJournal{false};
    std::size_t reverted{0U};
    std::size_t resumed{0U};
    std::size_t conflicts{0U};
};

/// @class RenameJournalStore
/// @brief Serializer, validator, and power-cut recovery engine for RenameJournal.
class RenameJournalStore final {
public:
    static constexpr std::string_view kDefaultFileName{"rename_journal.json"};
    static constexpr std::string_view kCaseTmpSuffix{".tfm-case-tmp"};

    /// @brief Build the canonical `<dataDir>/rename_journal.json` path (empty if dataDir empty).
    [[nodiscard]] static std::string defaultPath(std::string_view dataDir);

    /// @brief Serialize a RenameJournal to compact UTF-8 text.
    [[nodiscard]] static std::string serialize(const RenameJournal& journal);

    /// @brief Parse and validate a serialized RenameJournal (rejects traversal, NUL, oversize).
    [[nodiscard]] static bool parse(std::string_view text, RenameJournal& outJournal);

    /// @brief Persist a RenameJournal durably via IFileSystem::writeAtomic().
    [[nodiscard]] static FileError save(IFileSystem& fs,
                                        std::string_view journalPath,
                                        const RenameJournal& journal);

    /// @brief Load and validate a RenameJournal from disk.
    [[nodiscard]] static FileError load(const IFileSystem& fs,
                                        std::string_view journalPath,
                                        RenameJournal& outJournal);

    /// @brief Recover an interrupted rename batch via Rollback or Resume and remove journal if clean.
    [[nodiscard]] static RecoveryReport recover(IFileSystem& fs,
                                                std::string_view journalPath,
                                                JournalRecoveryMode mode);
};

} // namespace tfm::file
