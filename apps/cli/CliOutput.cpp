/// @file CliOutput.cpp
/// @brief Implementation of CliOutput JSON escaper, TinyFM banner, and status helpers.
#include "CliOutput.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include <array>
#include <string>
#include <string_view>

#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

#include "AsciiUtils.h"

namespace tfm::cli {
namespace {

struct BannerRow final {
    std::string_view left{};
    std::string_view right{};
    std::string_view note{};
    std::string_view trueColorLeft{};
};

constexpr std::array<BannerRow, 6U> kBannerRows{{
    {"  ______ _            ", " ______ __  __ ", "", "\x1B[38;2;56;189;248m"},
    {" /_  __/(_)___  __  __", "/ ____//  |/  /", "", "\x1B[38;2;53;194;237m"},
    {"  / /  / / __ \\/ / / ", "/ /_   / /|_/ / ", "  tinyFileManager CLI 0.1.0", "\x1B[38;2;50;199;225m"},
    {" / /  / / / / / /_/ /", " __/  / /  / /  ", "  Files | Media | Scrapers | Sync", "\x1B[38;2;48;204;214m"},
    {"/_/  /_/_/ /_/\\__, /", "/_/    /_/  /_/   ", "", "\x1B[38;2;46;208;202m"},
    {"             /____/   ", "", "", "\x1B[38;2;45;212;191m"}
}};

[[nodiscard]] bool readEnv(const char* name, std::array<char, 64U>& buf, std::string_view& out) noexcept {
    out = std::string_view{};
#ifdef _WIN32
    std::size_t required{0U};
    if ((getenv_s(&required, buf.data(), buf.size(), name) != 0) || (required <= 1U)) {
        return false;
    }
    const std::size_t len{required - 1U};
    out = std::string_view{buf.data(), (len < buf.size()) ? len : (buf.size() - 1U)};
    return true;
#else
    (void)buf;
    const char* val{std::getenv(name)};
    if ((val == nullptr) || (*val == '\0')) {
        return false;
    }
    out = std::string_view{val};
    return true;
#endif
}

} // namespace

std::string CliOutput::escapeJson(std::string_view raw) {
    static constexpr char kHex[]{"0123456789abcdef"};
    std::string out{};
    out.reserve(raw.size() + 8U);

    for (const char ch : raw) {
        switch (ch) {
            case '"':
                out.append("\\\"");
                break;
            case '\\':
                out.append("\\\\");
                break;
            case '\b':
                out.append("\\b");
                break;
            case '\f':
                out.append("\\f");
                break;
            case '\n':
                out.append("\\n");
                break;
            case '\r':
                out.append("\\r");
                break;
            case '\t':
                out.append("\\t");
                break;
            default: {
                const std::uint8_t byte{static_cast<std::uint8_t>(static_cast<unsigned char>(ch))};
                if (byte < 0x20U) {
                    out.append("\\u00");
                    out.push_back(kHex[(byte >> 4U) & 0x0FU]);
                    out.push_back(kHex[byte & 0x0FU]);
                } else {
                    out.push_back(ch);
                }
                break;
            }
        }
    }
    return out;
}

bool CliOutput::isInteractiveTty() noexcept {
#if defined(_WIN32)
    return _isatty(_fileno(stdout)) != 0;
#else
    return isatty(STDOUT_FILENO) != 0;
#endif
}

bool CliOutput::shouldUseColor() noexcept {
    if (!isInteractiveTty()) {
        return false;
    }
    std::array<char, 64U> buf{};
    std::string_view val{};
    if (readEnv("NO_COLOR", buf, val)) {
        return false;
    }
    if (readEnv("TERM", buf, val) && tfm::file::equalsIgnoreCase(val, "dumb")) {
        return false;
    }
    return true;
}

bool CliOutput::supportsTrueColor() noexcept {
    std::array<char, 64U> buf{};
    std::string_view ct{};
    if (!readEnv("COLORTERM", buf, ct)) {
        return false;
    }
    return tfm::file::equalsIgnoreCase(ct, "truecolor") ||
           tfm::file::equalsIgnoreCase(ct, "24bit");
}

std::string CliOutput::formatHeader(bool useColor, bool useTrueColor) {
    std::string out{};
    out.reserve(512U);

    for (const BannerRow& row : kBannerRows) {
        if (useColor) {
            out.append(useTrueColor ? row.trueColorLeft : std::string_view{"\x1B[96m"});
            out.append(row.left);
            if (!row.right.empty()) {
                out.append(useTrueColor ? std::string_view{"\x1B[1;38;2;245;158;11m"}
                                        : std::string_view{"\x1B[1;33m"});
                out.append(row.right);
            }
            if (!row.note.empty()) {
                out.append(useTrueColor ? std::string_view{"\x1B[0;38;2;148;163;184m"}
                                        : std::string_view{"\x1B[0;90m"});
                out.append(row.note);
            }
            out.append("\x1B[0m\n");
        } else {
            out.append(row.left);
            out.append(row.right);
            out.append(row.note);
            out.push_back('\n');
        }
    }
    return out;
}

std::string CliOutput::formatStatus(CliStatusKind kind,
                                    std::string_view msg,
                                    bool useColor) {
    std::string_view tag{"[OK]"};
    std::string_view ansi{"\x1B[36m"};
    switch (kind) {
        case CliStatusKind::Ok:
            tag = "[OK]";
            ansi = "\x1B[36m";
            break;
        case CliStatusKind::DryRun:
            tag = "[DRY]";
            ansi = "\x1B[96m";
            break;
        case CliStatusKind::Warn:
            tag = "[WARN]";
            ansi = "\x1B[33m";
            break;
        case CliStatusKind::Error:
            tag = "[ERR]";
            ansi = "\x1B[31m";
            break;
    }

    std::string out{};
    out.reserve(tag.size() + msg.size() + 16U);
    if (useColor) {
        out.append(ansi);
        out.append(tag);
        out.append("\x1B[0m");
    } else {
        out.append(tag);
    }
    if (!msg.empty()) {
        out.push_back(' ');
        out.append(msg);
    }
    return out;
}

} // namespace tfm::cli
