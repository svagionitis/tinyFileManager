/// @file SqliteCatalogHelpers.h
/// @brief Private RAII SQLite helpers shared across SqliteCatalogStore TUs.
#pragma once

#if defined(TFM_HAS_SQLITE3)

#include <cstddef>
#include <cstdint>

#include <string>

#include <sqlite3.h>

namespace tfm::media {

class StmtGuard final {
public:
    explicit StmtGuard(sqlite3_stmt* stmt = nullptr) noexcept : stmt_{stmt} {}
    ~StmtGuard() {
        if (stmt_ != nullptr) {
            sqlite3_finalize(stmt_);
        }
    }
    StmtGuard(const StmtGuard&) = delete;
    StmtGuard& operator=(const StmtGuard&) = delete;
    [[nodiscard]] sqlite3_stmt* get() const noexcept { return stmt_; }
private:
    sqlite3_stmt* stmt_{nullptr};
};

constexpr std::size_t kMaxFingerprintBlobBytes{65536U};

inline std::string colText(sqlite3_stmt* stmt, int col) {
    const unsigned char* const ptr{sqlite3_column_text(stmt, col)};
    return (ptr != nullptr) ? std::string{reinterpret_cast<const char*>(ptr)} : std::string{};
}

} // namespace tfm::media

#endif // defined(TFM_HAS_SQLITE3)
