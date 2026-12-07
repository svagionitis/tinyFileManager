/// @file TrafficInspectorWidget.cpp
/// @brief Implementation of bounded, secret-redacting TrafficInspectorWidget.
#include "TrafficInspectorWidget.h"

#include <cstddef>

#include <array>
#include <memory>
#include <string>
#include <string_view>

#include <QVBoxLayout>

#include "AsciiUtils.h"

namespace tfm::gui {

namespace {

[[nodiscard]] std::size_t findIgnoreCase(std::string_view haystack,
                                         std::string_view needle,
                                         std::size_t startPos) noexcept {
    if (needle.empty() || (startPos >= haystack.size()) || (needle.size() > haystack.size())) {
        return std::string_view::npos;
    }
    for (std::size_t i{startPos}; i + needle.size() <= haystack.size(); ++i) {
        bool ok{true};
        for (std::size_t j{0U}; j < needle.size(); ++j) {
            if (tfm::file::toLowerAscii(haystack[i + j]) !=
                tfm::file::toLowerAscii(needle[j])) {
                ok = false;
                break;
            }
        }
        if (ok) {
            return i;
        }
    }
    return std::string_view::npos;
}

[[nodiscard]] bool isSecretDelimiter(char ch) noexcept {
    return (ch == '&') || (ch == '\r') || (ch == '\n') || (ch == '"') || (ch == '\'');
}

} // namespace

TrafficInspectorWidget::TrafficInspectorWidget(std::size_t maxEntries, QWidget* parent)
    : QWidget{parent}, maxEntries_{(maxEntries == 0U) ? 1U : maxEntries} {
    auto layoutOwner{std::make_unique<QVBoxLayout>(this)};
    QVBoxLayout* layout{layoutOwner.release()};
    layout->setContentsMargins(0, 0, 0, 0);

    auto viewOwner{std::make_unique<QPlainTextEdit>(this)};
    view_ = viewOwner.release();
    view_->setReadOnly(true);
    view_->setMaximumBlockCount(static_cast<int>(maxEntries_));
    layout->addWidget(view_);
}

std::string TrafficInspectorWidget::redactSecrets(std::string_view raw) {
    static constexpr std::array<std::string_view, 5U> kKeys{
        "authorization:",
        "api_key=",
        "apikey=",
        "password=",
        "token="};

    std::string out{raw};
    for (const std::string_view key : kKeys) {
        std::size_t pos{0U};
        while (pos < out.size()) {
            const std::size_t hit{findIgnoreCase(out, key, pos)};
            if (hit == std::string_view::npos) {
                break;
            }
            const std::size_t valStart{hit + key.size()};
            std::size_t valEnd{valStart};
            while ((valEnd < out.size()) && !isSecretDelimiter(out[valEnd])) {
                ++valEnd;
            }
            out.replace(valStart, valEnd - valStart, "[REDACTED]");
            pos = valStart + 10U;
        }
    }
    return out;
}

void TrafficInspectorWidget::appendEvent(std::string_view source, std::string_view message) {
    const std::string line{
        "[" + std::string{source} + "] " + redactSecrets(message)};
    if (entries_.size() >= maxEntries_) {
        entries_.pop_front();
    }
    entries_.push_back(line);
    if (view_ != nullptr) {
        view_->appendPlainText(QString::fromUtf8(line.c_str(), static_cast<qsizetype>(line.size())));
    }
}

void TrafficInspectorWidget::clearLog() {
    entries_.clear();
    if (view_ != nullptr) {
        view_->clear();
    }
}

std::string TrafficInspectorWidget::latestEntry() const {
    return entries_.empty() ? std::string{} : entries_.back();
}

} // namespace tfm::gui
