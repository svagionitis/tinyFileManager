/// @file TrafficInspectorWidget.h
/// @brief Bounded, secret-redacting Sync and Scraper protocol traffic log widget.
#pragma once

#include <cstddef>

#include <deque>
#include <string>
#include <string_view>

#include <QPlainTextEdit>
#include <QString>
#include <QWidget>

namespace tfm::gui {

/// @class TrafficInspectorWidget
/// @brief Displays redacted Sync and Scraper protocol events in a bounded ring buffer.
class TrafficInspectorWidget final : public QWidget {
    Q_OBJECT

public:
    /// @brief Construct a TrafficInspectorWidget with a maximum retained entry cap.
    /// @param[in] maxEntries Maximum log lines kept in memory (minimum 1).
    /// @param[in] parent Optional parent widget.
    explicit TrafficInspectorWidget(std::size_t maxEntries = 256U, QWidget* parent = nullptr);

    /// @brief Redact sensitive credentials (Authorization, api_key, password, token) from text.
    /// @param[in] raw Untrusted protocol/request line.
    /// @return Redacted string safe for UI display.
    [[nodiscard]] static std::string redactSecrets(std::string_view raw);

    /// @brief Append a protocol event (automatically redacts secrets and enforces cap).
    /// @param[in] source Source label (e.g. "MQTT", "HTTP", "Scraper").
    /// @param[in] message Raw event line.
    void appendEvent(std::string_view source, std::string_view message);

    /// @brief Clear all retained log entries.
    void clearLog();

    /// @brief Return number of currently retained log entries.
    [[nodiscard]] std::size_t entryCount() const noexcept { return entries_.size(); }

    /// @brief Return the latest formatted log entry (empty if none).
    [[nodiscard]] std::string latestEntry() const;

private:
    std::size_t maxEntries_{256U};
    std::deque<std::string> entries_{};
    QPlainTextEdit* view_{nullptr};
};

} // namespace tfm::gui
