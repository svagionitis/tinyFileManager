/// @file NativeTerminal.cpp
/// @brief Cross-platform Win32 Console and POSIX termios terminal driver.
#include "NativeTerminal.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include <iostream>
#include <string_view>

#include "AsciiUtils.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace tfm::tui {

#if !defined(_WIN32)
namespace {
termios gSavedTermios{};
} // namespace
#endif

NativeTerminal::NativeTerminal() noexcept = default;

NativeTerminal::~NativeTerminal() noexcept {
    leaveRawMode();
}

bool NativeTerminal::enterRawMode() noexcept {
    if (rawActive_) {
        return true;
    }

#if defined(_WIN32)
    const HANDLE hIn{GetStdHandle(STD_INPUT_HANDLE)};
    const HANDLE hOut{GetStdHandle(STD_OUTPUT_HANDLE)};
    if ((hIn == INVALID_HANDLE_VALUE) || (hOut == INVALID_HANDLE_VALUE)) {
        return false;
    }

    DWORD inMode{0U};
    DWORD outMode{0U};
    if ((GetConsoleMode(hIn, &inMode) == 0) || (GetConsoleMode(hOut, &outMode) == 0)) {
        return false;
    }
    savedInMode_ = static_cast<std::uint32_t>(inMode);
    savedOutMode_ = static_cast<std::uint32_t>(outMode);
    savedInCp_ = static_cast<std::uint32_t>(GetConsoleCP());
    savedOutCp_ = static_cast<std::uint32_t>(GetConsoleOutputCP());

    const DWORD newIn{static_cast<DWORD>(inMode & ~(ENABLE_ECHO_INPUT | ENABLE_LINE_INPUT))};
    const DWORD newOut{static_cast<DWORD>(outMode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)};
    static_cast<void>(SetConsoleMode(hIn, newIn));
    static_cast<void>(SetConsoleMode(hOut, newOut));
    static_cast<void>(SetConsoleCP(CP_UTF8));
    static_cast<void>(SetConsoleOutputCP(CP_UTF8));
    rawActive_ = true;
    return true;
#else
    if (tcgetattr(STDIN_FILENO, &gSavedTermios) != 0) {
        return false;
    }
    termios raw{gSavedTermios};
    raw.c_lflag &= static_cast<tcflag_t>(~(ECHO | ICANON));
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 0;
    if (tcsetattr(STDIN_FILENO, TCSANOW, &raw) != 0) {
        return false;
    }
    rawActive_ = true;
    return true;
#endif
}

void NativeTerminal::leaveRawMode() noexcept {
    if (!rawActive_) {
        return;
    }

#if defined(_WIN32)
    const HANDLE hIn{GetStdHandle(STD_INPUT_HANDLE)};
    const HANDLE hOut{GetStdHandle(STD_OUTPUT_HANDLE)};
    if (hIn != INVALID_HANDLE_VALUE) {
        static_cast<void>(SetConsoleMode(hIn, static_cast<DWORD>(savedInMode_)));
    }
    if (hOut != INVALID_HANDLE_VALUE) {
        static_cast<void>(SetConsoleMode(hOut, static_cast<DWORD>(savedOutMode_)));
    }
    if (savedInCp_ != 0U) {
        static_cast<void>(SetConsoleCP(static_cast<UINT>(savedInCp_)));
    }
    if (savedOutCp_ != 0U) {
        static_cast<void>(SetConsoleOutputCP(static_cast<UINT>(savedOutCp_)));
    }
#else
    static_cast<void>(tcsetattr(STDIN_FILENO, TCSANOW, &gSavedTermios));
#endif
    rawActive_ = false;
}

bool NativeTerminal::size(std::uint16_t& outCols, std::uint16_t& outRows) const noexcept {
    outCols = 80U;
    outRows = 24U;

#if defined(_WIN32)
    const HANDLE hOut{GetStdHandle(STD_OUTPUT_HANDLE)};
    CONSOLE_SCREEN_BUFFER_INFO csbi{};
    if ((hOut == INVALID_HANDLE_VALUE) || (GetConsoleScreenBufferInfo(hOut, &csbi) == 0)) {
        return false;
    }
    const int cols{static_cast<int>(csbi.srWindow.Right) - static_cast<int>(csbi.srWindow.Left) + 1};
    const int rows{static_cast<int>(csbi.srWindow.Bottom) - static_cast<int>(csbi.srWindow.Top) + 1};
    if ((cols > 0) && (rows > 0)) {
        outCols = static_cast<std::uint16_t>(cols);
        outRows = static_cast<std::uint16_t>(rows);
        return true;
    }
    return false;
#else
    winsize ws{};
    if ((ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0) && (ws.ws_col > 0U) && (ws.ws_row > 0U)) {
        outCols = static_cast<std::uint16_t>(ws.ws_col);
        outRows = static_cast<std::uint16_t>(ws.ws_row);
        return true;
    }
    return false;
#endif
}

bool NativeTerminal::pollKey(std::uint32_t timeoutMs, KeyEvent& outEvent) noexcept {
    outEvent = KeyEvent{};

#if defined(_WIN32)
    const HANDLE hIn{GetStdHandle(STD_INPUT_HANDLE)};
    if (hIn == INVALID_HANDLE_VALUE) {
        return false;
    }
    if (WaitForSingleObject(hIn, static_cast<DWORD>(timeoutMs)) != WAIT_OBJECT_0) {
        return true;
    }
    INPUT_RECORD rec{};
    DWORD readCount{0U};
    if ((ReadConsoleInputA(hIn, &rec, 1U, &readCount) == 0) || (readCount == 0U)) {
        return false;
    }
    if (rec.EventType == WINDOW_BUFFER_SIZE_EVENT) {
        outEvent.kind = KeyKind::Resize;
        return true;
    }
    if ((rec.EventType != KEY_EVENT) || (rec.Event.KeyEvent.bKeyDown == 0)) {
        return true;
    }
    switch (rec.Event.KeyEvent.wVirtualKeyCode) {
        case VK_UP:
            outEvent.kind = KeyKind::Up;
            return true;
        case VK_DOWN:
            outEvent.kind = KeyKind::Down;
            return true;
        case VK_LEFT:
            outEvent.kind = KeyKind::Left;
            return true;
        case VK_RIGHT:
            outEvent.kind = KeyKind::Right;
            return true;
        case VK_TAB:
            outEvent.kind = KeyKind::Tab;
            return true;
        case VK_RETURN:
            outEvent.kind = KeyKind::Enter;
            return true;
        case VK_ESCAPE:
            outEvent.kind = KeyKind::Escape;
            return true;
        case VK_BACK:
            outEvent.kind = KeyKind::Backspace;
            return true;
        default: {
            const char ch{rec.Event.KeyEvent.uChar.AsciiChar};
            if (ch != '\0') {
                outEvent.kind = KeyKind::Char;
                outEvent.ch = ch;
            }
            return true;
        }
    }
#else
    pollfd pfd{};
    pfd.fd = STDIN_FILENO;
    pfd.events = POLLIN;
    const int ready{::poll(&pfd, 1U, static_cast<int>(timeoutMs))};
    if (ready <= 0) {
        return true;
    }
    char buf[8U]{};
    const ssize_t n0{::read(STDIN_FILENO, &buf[0U], 1U)};
    if (n0 <= 0) {
        return false;
    }
    std::size_t totalBytes{1U};
    if (buf[0U] == '\x1B') {
        pollfd escFd{};
        escFd.fd = STDIN_FILENO;
        escFd.events = POLLIN;
        if (::poll(&escFd, 1U, 5) > 0) {
            const ssize_t n1{::read(STDIN_FILENO, &buf[1U], sizeof(buf) - 1U)};
            if (n1 > 0) {
                totalBytes += static_cast<std::size_t>(n1);
            }
        }
    }
    std::size_t consumed{0U};
    static_cast<void>(decodePosixBytes(std::string_view{buf, totalBytes}, consumed, outEvent));
    return true;
#endif
}

bool NativeTerminal::decodePosixBytes(std::string_view input,
                                      std::size_t& consumed,
                                      KeyEvent& outEvent) noexcept {
    consumed = 0U;
    outEvent = KeyEvent{};
    if (input.empty()) {
        return false;
    }
    const char first{input[0U]};
    if (first == '\x1B') {
        if ((input.size() >= 3U) && (input[1U] == '[')) {
            if (input[2U] == 'A') {
                outEvent.kind = KeyKind::Up;
                consumed = 3U;
                return true;
            }
            if (input[2U] == 'B') {
                outEvent.kind = KeyKind::Down;
                consumed = 3U;
                return true;
            }
            if (input[2U] == 'C') {
                outEvent.kind = KeyKind::Right;
                consumed = 3U;
                return true;
            }
            if (input[2U] == 'D') {
                outEvent.kind = KeyKind::Left;
                consumed = 3U;
                return true;
            }
            // Drain unrecognized CSI escape sequence (e.g. bracketed paste \x1B[200~).
            std::size_t idx{2U};
            while (idx < input.size()) {
                const unsigned char b{static_cast<unsigned char>(input[idx])};
                ++idx;
                if ((b >= 0x40U) && (b <= 0x7EU)) {
                    break;
                }
            }
            consumed = idx;
            return true;
        }
        outEvent.kind = KeyKind::Escape;
        consumed = 1U;
        return true;
    }

    consumed = 1U;
    if (first == '\t') {
        outEvent.kind = KeyKind::Tab;
    } else if ((first == '\r') || (first == '\n')) {
        outEvent.kind = KeyKind::Enter;
    } else if ((first == 127) || (first == '\b')) {
        outEvent.kind = KeyKind::Backspace;
    } else {
        outEvent.kind = KeyKind::Char;
        outEvent.ch = first;
    }
    return true;
}

bool NativeTerminal::writeAnsi(std::string_view ansi) {
    std::cout.write(ansi.data(), static_cast<std::streamsize>(ansi.size()));
    std::cout.flush();
    return std::cout.good();
}

namespace {

[[nodiscard]] bool containsUtf8Token(std::string_view text) noexcept {
    if (text.size() < 4U) {
        return false;
    }
    for (std::size_t i{0U}; i + 4U <= text.size(); ++i) {
        if ((tfm::file::toLowerAscii(text[i]) == 'u') &&
            (tfm::file::toLowerAscii(text[i + 1U]) == 't') &&
            (tfm::file::toLowerAscii(text[i + 2U]) == 'f')) {
            if (text[i + 3U] == '8') {
                return true;
            }
            if ((text[i + 3U] == '-') && (i + 4U < text.size()) && (text[i + 4U] == '8')) {
                return true;
            }
        }
    }
    return false;
}

#if !defined(_WIN32)
[[nodiscard]] std::string_view safeEnv(const char* name) noexcept {
    const char* const val{std::getenv(name)};
    return (val != nullptr) ? std::string_view{val} : std::string_view{};
}
#endif

} // namespace

bool NativeTerminal::detectUtf8Locale(std::string_view term,
                                      std::string_view lcAll,
                                      std::string_view lcCtype,
                                      std::string_view lang) noexcept {
    if (tfm::file::equalsIgnoreCase(term, "dumb")) {
        return false;
    }
    // POSIX locale precedence: LC_ALL > LC_CTYPE > LANG.
    const std::string_view effective{
        !lcAll.empty() ? lcAll : (!lcCtype.empty() ? lcCtype : lang)};
    return containsUtf8Token(effective);
}

bool NativeTerminal::supportsUtf8() noexcept {
#if defined(_WIN32)
    return true;
#else
    return detectUtf8Locale(safeEnv("TERM"), safeEnv("LC_ALL"), safeEnv("LC_CTYPE"),
                            safeEnv("LANG"));
#endif
}

} // namespace tfm::tui
