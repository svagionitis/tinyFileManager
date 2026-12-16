/// @file LogRedactor.h
/// @brief Zero-regex, zero-heap ASCII secret redactor for log records.
#pragma once

#include "LogTypes.h"

namespace tfm::log {

/// @class LogRedactor
/// @brief Scrubs credentials, API keys, and Bearer tokens from LogRecord messages.
/// @details Uses bounded linear ASCII scanning (no std::regex, zero heap allocations)
///          so it is safe to run on untrusted payloads inside the flusher thread.
class LogRedactor final {
public:
    /// @brief Redact sensitive key/token values in-place within rec.message.
    /// @param[in,out] rec Log record whose message buffer is sanitized in-place.
    /// @return True if one or more sensitive values were redacted; false otherwise.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static bool redactInPlace(LogRecord& rec) noexcept;
};

} // namespace tfm::log
