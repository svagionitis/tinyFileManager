/// @file I18nManager.h
/// @brief Safe Qt6 Linguist QTranslator manager with strict locale validation and English fallback.
#pragma once

#include <cstddef>

#include <memory>
#include <string>
#include <string_view>

#include <QString>
#include <QTranslator>
#include <QVector>

class QCoreApplication;

namespace tfm::gui {

/// @struct LocaleOption
/// @brief Display label and BCP-47/tag pair for UI language selectors.
struct LocaleOption final {
    QString code{};  ///< Persisted AppConfig::language tag (e.g. "en", "el", "system").
    QString label{}; ///< Human-readable selector label.
};

/// @class I18nManager
/// @brief Validates locale tags, loads embedded :/i18n/tfm_<lang>.qm catalogs, and manages QTranslator lifecycle.
class I18nManager final {
public:
    static constexpr std::size_t kMaxTagLen{16U};

    /// @brief Validate that tag contains only ASCII [A-Za-z0-9_-] and is 1..kMaxTagLen chars.
    /// @param[in] tag Candidate locale tag from config.json or UI.
    /// @return True if safe; false on empty, oversized, NUL, or traversal characters.
    [[nodiscard]] static bool isValidLocaleTag(std::string_view tag) noexcept;

    /// @brief Normalize a validated locale tag to lowercase ASCII and resolve "system".
    /// @param[in] tag Input locale tag.
    /// @return Lowercase tag (e.g. "de_de", "en"); empty string if invalid.
    [[nodiscard]] static std::string normalizeLocaleTag(std::string_view tag);

    /// @brief Return built-in language choices for UI selectors.
    [[nodiscard]] static QVector<LocaleOption> availableLanguages();

    /// @brief Apply a language tag to QCoreApplication, removing any prior translator first.
    /// @details "en" (or "en_*") uses source strings directly and returns true.
    ///          Missing .qm catalogs fall back cleanly to English and return false.
    /// @param[in,out] app Target QCoreApplication instance.
    /// @param[in] tag Requested locale tag (e.g. "en", "system", "el", "de_DE").
    /// @return True if English or a matching .qm catalog was installed; false on invalid/missing catalog.
    [[nodiscard]] bool applyLanguage(QCoreApplication& app, std::string_view tag);

    /// @brief Return the currently active normalized language tag ("en" when untranslated).
    [[nodiscard]] const std::string& activeLanguage() const noexcept { return activeLang_; }

    /// @brief Return true when a non-English QTranslator is currently installed.
    [[nodiscard]] bool hasTranslator() const noexcept { return translator_ != nullptr; }

private:
    void removeActive(QCoreApplication& app);

    std::unique_ptr<QTranslator> translator_{};
    std::string activeLang_{"en"};
};

} // namespace tfm::gui
