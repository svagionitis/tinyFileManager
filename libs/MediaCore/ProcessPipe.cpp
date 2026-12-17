/// @file ProcessPipe.cpp
/// @brief Cross-platform POSIX and Win32 subprocess pipe runner (zero shell invocation).
#include "ProcessPipe.h"

#include <cstddef>
#include <cstdint>

#include <chrono>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "CancelToken.h"
#include "IMediaDecoder.h"

namespace tfm::media {

namespace {

bool hasNulByte(std::string_view s) noexcept {
    return s.find('\0') != std::string_view::npos;
}

#if defined(_WIN32)

class WinHandleGuard final {
public:
    explicit WinHandleGuard(HANDLE h = nullptr) noexcept : h_{h} {}
    ~WinHandleGuard() { reset(); }
    WinHandleGuard(const WinHandleGuard&) = delete;
    WinHandleGuard& operator=(const WinHandleGuard&) = delete;

    void reset(HANDLE h = nullptr) noexcept {
        if ((h_ != nullptr) && (h_ != INVALID_HANDLE_VALUE)) {
            (void)::CloseHandle(h_);
        }
        h_ = h;
    }

    [[nodiscard]] HANDLE get() const noexcept { return h_; }

private:
    HANDLE h_{nullptr};
};

std::wstring utf8ToWide(std::string_view utf8) {
    if (utf8.empty()) {
        return std::wstring{};
    }
    const int needed{::MultiByteToWideChar(
        CP_UTF8, 0U, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0)};
    if (needed <= 0) {
        return std::wstring{};
    }
    std::wstring out(static_cast<std::size_t>(needed), L'\0');
    (void)::MultiByteToWideChar(
        CP_UTF8, 0U, utf8.data(), static_cast<int>(utf8.size()), out.data(), needed);
    return out;
}

std::string wideToUtf8(const wchar_t* wstr) {
    if ((wstr == nullptr) || (wstr[0] == L'\0')) {
        return std::string{};
    }
    const int needed{::WideCharToMultiByte(CP_UTF8, 0U, wstr, -1, nullptr, 0, nullptr, nullptr)};
    if (needed <= 1) {
        return std::string{};
    }
    std::string out(static_cast<std::size_t>(needed - 1), '\0');
    (void)::WideCharToMultiByte(CP_UTF8, 0U, wstr, -1, out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring quoteWinArg(const std::wstring& arg) {
    if (!arg.empty() && (arg.find_first_of(L" \t\n\v\"") == std::wstring::npos)) {
        return arg;
    }
    std::wstring out{L"\""};
    for (std::size_t i{0U}; i < arg.size(); ++i) {
        std::size_t bsCount{0U};
        while ((i < arg.size()) && (arg[i] == L'\\')) {
            ++bsCount;
            ++i;
        }
        if (i == arg.size()) {
            out.append(bsCount * 2U, L'\\');
            break;
        }
        if (arg[i] == L'"') {
            out.append((bsCount * 2U) + 1U, L'\\');
            out.push_back(L'"');
        } else {
            out.append(bsCount, L'\\');
            out.push_back(arg[i]);
        }
    }
    out.push_back(L'"');
    return out;
}

#else

class PosixFdGuard final {
public:
    explicit PosixFdGuard(int fd = -1) noexcept : fd_{fd} {}
    ~PosixFdGuard() { reset(); }
    PosixFdGuard(const PosixFdGuard&) = delete;
    PosixFdGuard& operator=(const PosixFdGuard&) = delete;

    void reset(int fd = -1) noexcept {
        if (fd_ >= 0) {
            (void)::close(fd_);
        }
        fd_ = fd;
    }

    [[nodiscard]] int get() const noexcept { return fd_; }

private:
    int fd_{-1};
};

void killAndReap(pid_t pid) noexcept {
    if (pid <= 0) {
        return;
    }
    (void)::kill(pid, SIGKILL);
    int status{0};
    while (::waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            break;
        }
    }
}

#endif

} // namespace

bool findExecutableInPath(std::string_view exeName, std::string& outPath) {
    outPath.clear();
    if (exeName.empty() || hasNulByte(exeName)) {
        return false;
    }

#if defined(_WIN32)
    const std::wstring wExe{utf8ToWide(exeName)};
    std::wstring buf(MAX_PATH, L'\0');
    const DWORD len{::SearchPathW(nullptr, wExe.c_str(), L".exe",
                                  static_cast<DWORD>(buf.size()), buf.data(), nullptr)};
    if ((len == 0U) || (len >= buf.size())) {
        return false;
    }
    outPath = wideToUtf8(buf.c_str());
    return !outPath.empty();
#else
    if (exeName.find('/') != std::string_view::npos) {
        const std::string candidate{exeName};
        if (::access(candidate.c_str(), X_OK) == 0) {
            outPath = candidate;
            return true;
        }
        return false;
    }

    const char* const envPath{std::getenv("PATH")};
    if (envPath == nullptr) {
        return false;
    }
    const std::string_view pathView{envPath};
    std::size_t pos{0U};
    while (pos <= pathView.size()) {
        const std::size_t colon{pathView.find(':', pos)};
        const std::size_t end{(colon == std::string_view::npos) ? pathView.size() : colon};
        const std::string_view dir{pathView.substr(pos, end - pos)};
        if (!dir.empty()) {
            std::string candidate{dir};
            if (candidate.back() != '/') {
                candidate.push_back('/');
            }
            candidate.append(exeName);
            if (::access(candidate.c_str(), X_OK) == 0) {
                outPath = std::move(candidate);
                return true;
            }
        }
        if (colon == std::string_view::npos) {
            break;
        }
        pos = colon + 1U;
    }
    return false;
#endif
}

DecodeError runProcessPipe(const std::vector<std::string>& argv,
                           const ProcessPipeOpts& opts,
                           const tfm::file::CancelToken& cancel,
                           std::vector<std::uint8_t>& outStdout) {
    outStdout.clear();
    if (argv.empty() || argv[0U].empty()) {
        return DecodeError::IoError;
    }
    for (const std::string& arg : argv) {
        if (hasNulByte(arg)) {
            return DecodeError::IoError;
        }
    }
    if (cancel.isCanceled()) {
        return DecodeError::Canceled;
    }

    std::string resolvedExe{};
    if (!findExecutableInPath(argv[0U], resolvedExe)) {
        return DecodeError::Unavailable;
    }

    const auto deadline{
        std::chrono::steady_clock::now() + std::chrono::milliseconds(opts.timeoutMs)};

#if defined(_WIN32)
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = static_cast<DWORD>(sizeof(sa));
    sa.bInheritHandle = TRUE;

    HANDLE rawRead{nullptr};
    HANDLE rawWrite{nullptr};
    if (::CreatePipe(&rawRead, &rawWrite, &sa, 0U) == 0) {
        return DecodeError::IoError;
    }
    WinHandleGuard readPipe{rawRead};
    WinHandleGuard writePipe{rawWrite};
    (void)::SetHandleInformation(readPipe.get(), HANDLE_FLAG_INHERIT, 0U);

    WinHandleGuard nulOut{::CreateFileW(
        L"NUL", GENERIC_WRITE, FILE_SHARE_WRITE, &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};

    std::wstring cmdLine{quoteWinArg(utf8ToWide(resolvedExe))};
    for (std::size_t i{1U}; i < argv.size(); ++i) {
        cmdLine.push_back(L' ');
        cmdLine.append(quoteWinArg(utf8ToWide(argv[i])));
    }

    STARTUPINFOW si{};
    si.cb = static_cast<DWORD>(sizeof(si));
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = writePipe.get();
    if (opts.mergeStderr) {
        si.hStdError = writePipe.get();
    } else {
        si.hStdError = (nulOut.get() != INVALID_HANDLE_VALUE) ? nulOut.get() : writePipe.get();
    }
    si.hStdInput = nullptr;

    PROCESS_INFORMATION pi{};
    const BOOL started{::CreateProcessW(
        nullptr, cmdLine.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)};
    writePipe.reset();
    if (started == 0) {
        return DecodeError::IoError;
    }
    WinHandleGuard procGuard{pi.hProcess};
    WinHandleGuard threadGuard{pi.hThread};

    std::vector<std::uint8_t> chunk(16384U, 0U);
    while (true) {
        if (cancel.isCanceled()) {
            (void)::TerminateProcess(procGuard.get(), 1U);
            outStdout.clear();
            return DecodeError::Canceled;
        }
        if (std::chrono::steady_clock::now() > deadline) {
            (void)::TerminateProcess(procGuard.get(), 1U);
            outStdout.clear();
            return DecodeError::Timeout;
        }

        DWORD avail{0U};
        const BOOL peekOk{::PeekNamedPipe(readPipe.get(), nullptr, 0U, nullptr, &avail, nullptr)};
        if (peekOk == 0) {
            break;
        }
        if (avail == 0U) {
            const DWORD waitRes{::WaitForSingleObject(procGuard.get(), 10U)};
            if (waitRes == WAIT_OBJECT_0) {
                DWORD postAvail{0U};
                if ((::PeekNamedPipe(readPipe.get(), nullptr, 0U, nullptr, &postAvail, nullptr) == 0) ||
                    (postAvail == 0U)) {
                    break;
                }
            }
            continue;
        }

        const DWORD toRead{(avail < static_cast<DWORD>(chunk.size()))
                               ? avail
                               : static_cast<DWORD>(chunk.size())};
        DWORD got{0U};
        if ((::ReadFile(readPipe.get(), chunk.data(), toRead, &got, nullptr) == 0) || (got == 0U)) {
            break;
        }
        const std::size_t gotSz{static_cast<std::size_t>(got)};
        if ((outStdout.size() + gotSz) > opts.maxStdoutBytes) {
            if (opts.stopOnCap) {
                const std::size_t take{opts.maxStdoutBytes - outStdout.size()};
                outStdout.insert(outStdout.end(), chunk.begin(),
                                 chunk.begin() + static_cast<std::ptrdiff_t>(take));
                (void)::TerminateProcess(procGuard.get(), 0U);
                return DecodeError::Ok;
            }
            (void)::TerminateProcess(procGuard.get(), 1U);
            outStdout.clear();
            return DecodeError::OutputLimitExceeded;
        }
        outStdout.insert(outStdout.end(), chunk.begin(),
                         chunk.begin() + static_cast<std::ptrdiff_t>(gotSz));
    }

    (void)::WaitForSingleObject(procGuard.get(), 2000U);
    DWORD exitCode{1U};
    if ((::GetExitCodeProcess(procGuard.get(), &exitCode) == 0) || (exitCode != 0U)) {
        return DecodeError::IoError;
    }
    return DecodeError::Ok;
#else
    int pipeFds[2]{-1, -1};
    if (::pipe(pipeFds) != 0) {
        return DecodeError::IoError;
    }
    PosixFdGuard readFd{pipeFds[0]};
    PosixFdGuard writeFd{pipeFds[1]};
    (void)::fcntl(readFd.get(), F_SETFD, FD_CLOEXEC);
    (void)::fcntl(writeFd.get(), F_SETFD, FD_CLOEXEC);

    // Prepare C-string argv array before fork() to stay async-signal-safe in child.
    std::vector<std::string> ownedArgs{argv};
    ownedArgs[0U] = resolvedExe;
    std::vector<char*> cArgv{};
    cArgv.reserve(ownedArgs.size() + 1U);
    for (std::string& s : ownedArgs) {
        cArgv.push_back(s.data());
    }
    cArgv.push_back(nullptr);

    const pid_t pid{::fork()};
    if (pid < 0) {
        return DecodeError::IoError;
    }
    if (pid == 0) {
        (void)::dup2(writeFd.get(), STDOUT_FILENO);
        if (opts.mergeStderr) {
            (void)::dup2(writeFd.get(), STDERR_FILENO);
        }
        const int devNull{::open("/dev/null", O_RDWR)};
        if (devNull >= 0) {
            (void)::dup2(devNull, STDIN_FILENO);
            if (!opts.mergeStderr) {
                (void)::dup2(devNull, STDERR_FILENO);
            }
            if (devNull > STDERR_FILENO) {
                (void)::close(devNull);
            }
        }
        (void)::close(readFd.get());
        (void)::close(writeFd.get());
        ::execv(cArgv[0U], cArgv.data());
        ::_exit(127);
    }

    writeFd.reset();
    const int flags{::fcntl(readFd.get(), F_GETFL, 0)};
    if (flags >= 0) {
        (void)::fcntl(readFd.get(), F_SETFL, flags | O_NONBLOCK);
    }

    std::vector<std::uint8_t> chunk(16384U, 0U);
    while (true) {
        if (cancel.isCanceled()) {
            killAndReap(pid);
            outStdout.clear();
            return DecodeError::Canceled;
        }
        const auto now{std::chrono::steady_clock::now()};
        if (now > deadline) {
            killAndReap(pid);
            outStdout.clear();
            return DecodeError::Timeout;
        }

        const auto remMs{std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count()};
        const int pollMs{(remMs > 25) ? 25 : static_cast<int>((remMs > 1) ? remMs : 1)};
        struct pollfd pfd{};
        pfd.fd = readFd.get();
        pfd.events = POLLIN;
        const int pr{::poll(&pfd, 1U, pollMs)};
        if (pr < 0) {
            if (errno == EINTR) {
                continue;
            }
            killAndReap(pid);
            outStdout.clear();
            return DecodeError::IoError;
        }
        if (pr == 0) {
            continue;
        }

        const ssize_t got{::read(readFd.get(), chunk.data(), chunk.size())};
        if (got < 0) {
            if ((errno == EINTR) || (errno == EAGAIN) || (errno == EWOULDBLOCK)) {
                continue;
            }
            killAndReap(pid);
            outStdout.clear();
            return DecodeError::IoError;
        }
        if (got == 0) {
            break;
        }

        const std::size_t gotSz{static_cast<std::size_t>(got)};
        if ((outStdout.size() + gotSz) > opts.maxStdoutBytes) {
            if (opts.stopOnCap) {
                const std::size_t take{opts.maxStdoutBytes - outStdout.size()};
                outStdout.insert(outStdout.end(), chunk.begin(),
                                 chunk.begin() + static_cast<std::ptrdiff_t>(take));
                killAndReap(pid);
                return DecodeError::Ok;
            }
            killAndReap(pid);
            outStdout.clear();
            return DecodeError::OutputLimitExceeded;
        }
        outStdout.insert(outStdout.end(), chunk.begin(),
                         chunk.begin() + static_cast<std::ptrdiff_t>(gotSz));
    }

    int status{0};
    while (::waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            return DecodeError::IoError;
        }
    }
    if (!WIFEXITED(status) || (WEXITSTATUS(status) != 0)) {
        return DecodeError::IoError;
    }
    return DecodeError::Ok;
#endif
}

} // namespace tfm::media
