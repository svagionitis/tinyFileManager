/// @file I18nManager.cpp
/// @brief Implementation of safe Qt6 Linguist I18nManager with English fallback.
#include "I18nManager.h"

#include <cstddef>

#include <memory>
#include <string>
#include <string_view>

#include <QCoreApplication>
#include <QLocale>
#include <QString>
#include <QTranslator>
#include <QVector>

#include "AsciiUtils.h"

namespace tfm::gui {

namespace {

[[nodiscard]] bool isEnglishTag(std::string_view norm) noexcept {
    if (norm == "en") {
        return true;
    }
    if ((norm.size() > 3U) && (norm[0U] == 'e') && (norm[1U] == 'n') &&
        ((norm[2U] == '_') || (norm[2U] == '-'))) {
        return true;
    }
    return false;
}

[[nodiscard]] std::string_view baseSubtag(std::string_view norm) noexcept {
    const std::size_t sep{norm.find_first_of("_-")};
    return (sep == std::string_view::npos) ? norm : norm.substr(0U, sep);
}

} // namespace

bool I18nManager::isValidLocaleTag(std::string_view tag) noexcept {
    if (tag.empty() || (tag.size() > kMaxTagLen)) {
        return false;
    }
    for (const char ch : tag) {
        const bool ok{tfm::file::isAsciiAlpha(ch) || tfm::file::isAsciiDigit(ch) ||
                      (ch == '_') || (ch == '-')};
        if (!ok) {
            return false;
        }
    }
    return true;
}

std::string I18nManager::normalizeLocaleTag(std::string_view tag) {
    if (!isValidLocaleTag(tag)) {
        return {};
    }
    std::string out{};
    out.reserve(tag.size());
    for (const char ch : tag) {
        out.push_back(tfm::file::toLowerAscii(ch));
    }
    if (out == "system") {
        const std::string sysName{QLocale::system().name().toStdString()};
        if (!isValidLocaleTag(sysName)) {
            return "en";
        }
        std::string normSys{};
        normSys.reserve(sysName.size());
        for (const char ch : sysName) {
            normSys.push_back(tfm::file::toLowerAscii(ch));
        }
        return normSys;
    }
    return out;
}

QVector<LocaleOption> I18nManager::availableLanguages() {
    return {
        {QStringLiteral("en"), QStringLiteral("English")},
        {QStringLiteral("system"), QStringLiteral("System Default")},
        {QStringLiteral("de"), QStringLiteral("Deutsch")},
        {QStringLiteral("el"), QStringLiteral("Greek (Ελληνικά)")},
        {QStringLiteral("fr"), QStringLiteral("Français")},
        {QStringLiteral("es"), QStringLiteral("Español")}
    };
}

void I18nManager::removeActive(QCoreApplication& app) {
    if (translator_ != nullptr) {
        (void)app.removeTranslator(translator_.get());
        translator_.reset();
    }
    activeLang_ = "en";
}

bool I18nManager::applyLanguage(QCoreApplication& app, std::string_view tag) {
    removeActive(app);

    const std::string norm{normalizeLocaleTag(tag)};
    if (norm.empty()) {
        return false;
    }
    if (isEnglishTag(norm)) {
        activeLang_ = "en";
        return true;
    }

    auto trObj{std::make_unique<QTranslator>()};
    const QString fullRes{
        QStringLiteral(":/i18n/tfm_%1.qm")
            .arg(QString::fromLatin1(norm.data(), static_cast<qsizetype>(norm.size())))};
    bool loaded{trObj->load(fullRes)};
    std::string chosen{norm};

    if (!loaded) {
        const std::string_view base{baseSubtag(norm)};
        if (base != norm) {
            const QString baseRes{
                QStringLiteral(":/i18n/tfm_%1.qm")
                    .arg(QString::fromLatin1(base.data(), static_cast<qsizetype>(base.size())))};
            loaded = trObj->load(baseRes);
            if (loaded) {
                chosen = std::string{base};
            }
        }
    }

    if (!loaded) {
        return false;
    }

    if (!app.installTranslator(trObj.get())) {
        return false;
    }
    translator_ = std::move(trObj);
    activeLang_ = std::move(chosen);
    return true;
}

} // namespace tfm::gui
