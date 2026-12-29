/// @file SchemaWidgets.h
/// @brief Dear ImGui widget renderer for SchemaFormModel (all 7 ScraperOptionType variants).
#pragma once

#include <cstddef>

#include <array>
#include <map>
#include <string>

#include "SchemaFormModel.h"

namespace tfm::scraperui {

/// @class SchemaWidgetState
/// @brief Holds per-option edit buffers and securely zeroes Secret entries on clear/destroy.
class SchemaWidgetState final {
public:
    SchemaWidgetState() = default;
    ~SchemaWidgetState() noexcept;

    SchemaWidgetState(const SchemaWidgetState&) = delete;
    SchemaWidgetState& operator=(const SchemaWidgetState&) = delete;

    /// @brief Synchronize Text and Secret edit buffers from form rows (zeroes prior Secrets).
    void syncFromModel(const SchemaFormModel& form);

    /// @brief Securely zeroize all Secret edit buffers.
    void clearSecrets() noexcept;

    /// @brief Access mutable 512-byte edit buffer for an option key.
    [[nodiscard]] std::array<char, 512U>& bufferFor(const std::string& key, bool isSecret);

private:
    std::map<std::string, std::array<char, 512U>, std::less<>> textBufs_{};
    std::map<std::string, std::array<char, 512U>, std::less<>> secretBufs_{};
};

/// @brief Render interactive Dear ImGui widgets for every visible row in form.
void drawSchemaForm(SchemaFormModel& form, SchemaWidgetState& state);

} // namespace tfm::scraperui
