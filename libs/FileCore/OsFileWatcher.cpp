/// @file OsFileWatcher.cpp
/// @brief Cross-platform implementation of OsFileWatcher (Win32 ReadDirectoryChangesW / Linux inotify).
#include "OsFileWatcher.h"

#include <cstddef>
#include <cstdint>

#include <chrono>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "IFileWatcher.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <cerrno>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/inotify.h>
#include <unistd.h>
#else
#include <thread>
#endif

namespace tfm::file {

namespace {

std::int64_t monotonicNowMs() noexcept {
    const auto now{std::chrono::steady_clock::now().time_since_epoch()};
    return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

std::string normalizePath(std::string_view raw) {
    std::string out{raw};
    for (char& ch : out) {
        if (ch == '\\') {
            ch = '/';
        }
    }
    while (out.size() > 1U && out.back() == '/') {
        if (out.size() == 3U && out[1U] == ':') {
            break;
        }
        out.pop_back();
    }
    return out;
}

bool validateDirPath(std::string_view raw, std::filesystem::path& outFsPath) {
    if (raw.empty() || raw.find('\0') != std::string_view::npos) {
        return false;
    }
    std::error_code ec{};
    outFsPath = std::filesystem::u8path(std::string{raw});
    if (!std::filesystem::exists(outFsPath, ec) || ec) {
        return false;
    }
    return std::filesystem::is_directory(outFsPath, ec) && !ec;
}

#if defined(_WIN32)
std::wstring utf8ToWide(std::string_view utf8) {
    if (utf8.empty()) {
        return std::wstring{};
    }
    const int needed{MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0)};
    if (needed <= 0) {
        return std::wstring{};
    }
    std::wstring out(static_cast<std::size_t>(needed), L'\0');
    static_cast<void>(MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), needed));
    return out;
}

std::string wideToUtf8(const wchar_t* wide, std::size_t wlen) {
    if (wide == nullptr || wlen == 0U) {
        return std::string{};
    }
    const int needed{WideCharToMultiByte(
        CP_UTF8, 0, wide, static_cast<int>(wlen), nullptr, 0, nullptr, nullptr)};
    if (needed <= 0) {
        return std::string{};
    }
    std::string out(static_cast<std::size_t>(needed), '\0');
    static_cast<void>(WideCharToMultiByte(
        CP_UTF8, 0, wide, static_cast<int>(wlen), out.data(), needed, nullptr, nullptr));
    return out;
}

WatchEventKind mapWinAction(DWORD action) noexcept {
    switch (action) {
        case FILE_ACTION_ADDED:
            return WatchEventKind::Created;
        case FILE_ACTION_REMOVED:
            return WatchEventKind::Removed;
        case FILE_ACTION_RENAMED_OLD_NAME:
        case FILE_ACTION_RENAMED_NEW_NAME:
            return WatchEventKind::Renamed;
        default:
            return WatchEventKind::Modified;
    }
}
#endif

} // namespace

#if defined(_WIN32)

struct OsFileWatcher::Impl final {
    static constexpr DWORD kNotifyMask{
        FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
        FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE};

    struct WinWatch final {
        std::uint64_t id{0U};
        std::string rootPath{};
        HANDLE dirHandle{INVALID_HANDLE_VALUE};
        HANDLE ioEvent{nullptr};
        OVERLAPPED overlapped{};
        std::vector<std::uint8_t> buffer{};
        bool armed{false};

        ~WinWatch() {
            if (dirHandle != INVALID_HANDLE_VALUE) {
                static_cast<void>(CancelIoEx(dirHandle, &overlapped));
                CloseHandle(dirHandle);
                dirHandle = INVALID_HANDLE_VALUE;
            }
            if (ioEvent != nullptr) {
                CloseHandle(ioEvent);
                ioEvent = nullptr;
            }
        }
    };

    explicit Impl(WatchConfig cfg) : config{cfg} {
        if (config.maxWatches == 0U || config.maxWatches > 60U) {
            // WaitForMultipleObjects supports up to MAXIMUM_WAIT_OBJECTS (64) handles.
            config.maxWatches = 60U;
        }
        wakeEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    }

    ~Impl() {
        clear();
        if (wakeEvent != nullptr) {
            CloseHandle(wakeEvent);
            wakeEvent = nullptr;
        }
    }

    bool armWatch(WinWatch& w) {
        w.overlapped = OVERLAPPED{};
        w.overlapped.hEvent = w.ioEvent;
        static_cast<void>(ResetEvent(w.ioEvent));
        DWORD bytesRet{0U};
        const BOOL ok{ReadDirectoryChangesW(
            w.dirHandle,
            w.buffer.data(),
            static_cast<DWORD>(w.buffer.size()),
            config.recursive ? TRUE : FALSE,
            kNotifyMask,
            &bytesRet,
            &w.overlapped,
            nullptr)};
        w.armed = (ok != FALSE);
        return w.armed;
    }

    void clear() {
        std::lock_guard<std::mutex> lock{mutex};
        watches.clear();
    }

    WatchConfig config{};
    std::mutex mutex{};
    std::uint64_t nextId{1U};
    HANDLE wakeEvent{nullptr};
    std::map<std::uint64_t, std::unique_ptr<WinWatch>> watches{};
};

OsFileWatcher::OsFileWatcher(WatchConfig config)
    : impl_{std::make_unique<Impl>(config)} {}

OsFileWatcher::~OsFileWatcher() = default;

WatchError OsFileWatcher::addWatch(std::string_view rootPath, std::uint64_t& outWatchId) {
    outWatchId = 0U;
    std::filesystem::path fsPath{};
    if (!validateDirPath(rootPath, fsPath)) {
        return WatchError::InvalidPath;
    }
    const std::string norm{normalizePath(rootPath)};

    std::lock_guard<std::mutex> lock{impl_->mutex};
    if (impl_->watches.size() >= impl_->config.maxWatches) {
        return WatchError::LimitReached;
    }
    for (const auto& kv : impl_->watches) {
        if (kv.second->rootPath == norm) {
            return WatchError::AlreadyWatching;
        }
    }

    const std::wstring widePath{utf8ToWide(norm)};
    HANDLE hDir{CreateFileW(
        widePath.c_str(),
        FILE_LIST_DIRECTORY,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED,
        nullptr)};
    if (hDir == INVALID_HANDLE_VALUE) {
        return WatchError::OsError;
    }

    HANDLE hEvt{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    if (hEvt == nullptr) {
        CloseHandle(hDir);
        return WatchError::OsError;
    }

    auto w{std::make_unique<Impl::WinWatch>()};
    w->id = impl_->nextId++;
    w->rootPath = norm;
    w->dirHandle = hDir;
    w->ioEvent = hEvt;
    w->buffer.resize(64U * 1024U, 0U);

    if (!impl_->armWatch(*w)) {
        return WatchError::OsError;
    }

    outWatchId = w->id;
    impl_->watches.emplace(outWatchId, std::move(w));
    if (impl_->wakeEvent != nullptr) {
        static_cast<void>(SetEvent(impl_->wakeEvent));
    }
    return WatchError::Ok;
}

WatchError OsFileWatcher::removeWatch(std::uint64_t watchId) {
    std::lock_guard<std::mutex> lock{impl_->mutex};
    const auto it{impl_->watches.find(watchId)};
    if (it == impl_->watches.end()) {
        return WatchError::NotWatching;
    }
    impl_->watches.erase(it);
    if (impl_->wakeEvent != nullptr) {
        static_cast<void>(SetEvent(impl_->wakeEvent));
    }
    return WatchError::Ok;
}

void OsFileWatcher::clearWatches() {
    impl_->clear();
    if (impl_->wakeEvent != nullptr) {
        static_cast<void>(SetEvent(impl_->wakeEvent));
    }
}

bool OsFileWatcher::pollEvents(std::uint32_t timeoutMs, std::vector<WatchEvent>& outEvents) {
    std::vector<HANDLE> waitHandles{};
    std::vector<std::uint64_t> watchIds{};
    {
        std::lock_guard<std::mutex> lock{impl_->mutex};
        if (impl_->wakeEvent != nullptr) {
            static_cast<void>(ResetEvent(impl_->wakeEvent));
            waitHandles.push_back(impl_->wakeEvent);
        }
        for (const auto& kv : impl_->watches) {
            waitHandles.push_back(kv.second->ioEvent);
            watchIds.push_back(kv.first);
        }
    }

    if (waitHandles.empty()) {
        return false;
    }

    const DWORD res{WaitForMultipleObjects(
        static_cast<DWORD>(waitHandles.size()),
        waitHandles.data(),
        FALSE,
        static_cast<DWORD>(timeoutMs))};
    if (res == WAIT_TIMEOUT || res == WAIT_FAILED) {
        return false;
    }

    const std::size_t beforeCount{outEvents.size()};
    const std::int64_t nowMs{monotonicNowMs()};

    std::lock_guard<std::mutex> lock{impl_->mutex};
    for (const std::uint64_t wid : watchIds) {
        const auto it{impl_->watches.find(wid)};
        if (it == impl_->watches.end()) {
            continue;
        }
        Impl::WinWatch& w{*it->second};
        if (WaitForSingleObject(w.ioEvent, 0U) != WAIT_OBJECT_0) {
            continue;
        }

        DWORD bytesXfer{0U};
        const BOOL ok{GetOverlappedResult(w.dirHandle, &w.overlapped, &bytesXfer, FALSE)};
        if (ok == FALSE || bytesXfer == 0U) {
            WatchEvent ov{};
            ov.watchId = w.id;
            ov.rootPath = w.rootPath;
            ov.kind = WatchEventKind::Overflow;
            ov.timestampMs = nowMs;
            outEvents.push_back(std::move(ov));
        } else {
            std::size_t offset{0U};
            while ((offset + sizeof(FILE_NOTIFY_INFORMATION) <= static_cast<std::size_t>(bytesXfer)) &&
                   (outEvents.size() - beforeCount < impl_->config.maxPendingEvents)) {
                const auto* info{
                    reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(w.buffer.data() + offset)};
                const std::size_t wchars{static_cast<std::size_t>(info->FileNameLength) / sizeof(wchar_t)};
                WatchEvent ev{};
                ev.watchId = w.id;
                ev.rootPath = w.rootPath;
                ev.relativePath = normalizePath(wideToUtf8(info->FileName, wchars));
                ev.kind = mapWinAction(info->Action);
                ev.timestampMs = nowMs;
                outEvents.push_back(std::move(ev));
                if (info->NextEntryOffset == 0U) {
                    break;
                }
                offset += static_cast<std::size_t>(info->NextEntryOffset);
            }
        }
        static_cast<void>(impl_->armWatch(w));
    }

    return outEvents.size() > beforeCount;
}

void OsFileWatcher::wakeUp() noexcept {
    if (impl_ && impl_->wakeEvent != nullptr) {
        static_cast<void>(SetEvent(impl_->wakeEvent));
    }
}

#elif defined(__linux__)

struct OsFileWatcher::Impl final {
    static constexpr std::uint32_t kMask{
        IN_CREATE | IN_DELETE | IN_CLOSE_WRITE | IN_MOVED_FROM | IN_MOVED_TO | IN_DELETE_SELF};

    struct RootWatch final {
        std::uint64_t id{0U};
        std::string rootPath{};
        std::vector<int> wds{};
    };

    explicit Impl(WatchConfig cfg) : config{cfg} {
        inotifyFd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
        wakeFd = eventfd(0U, EFD_NONBLOCK | EFD_CLOEXEC);
    }

    ~Impl() {
        clear();
        if (inotifyFd >= 0) {
            close(inotifyFd);
        }
        if (wakeFd >= 0) {
            close(wakeFd);
        }
    }

    void clear() {
        std::lock_guard<std::mutex> lock{mutex};
        for (const auto& kv : wdToInfo) {
            if (inotifyFd >= 0) {
                static_cast<void>(inotify_rm_watch(inotifyFd, kv.first));
            }
        }
        wdToInfo.clear();
        roots.clear();
    }

    struct WdInfo final {
        std::uint64_t watchId{0U};
        std::string rootPath{};
        std::string relPrefix{};
    };

    WatchConfig config{};
    std::mutex mutex{};
    int inotifyFd{-1};
    int wakeFd{-1};
    std::uint64_t nextId{1U};
    std::map<std::uint64_t, RootWatch> roots{};
    std::map<int, WdInfo> wdToInfo{};
};

OsFileWatcher::OsFileWatcher(WatchConfig config)
    : impl_{std::make_unique<Impl>(config)} {}

OsFileWatcher::~OsFileWatcher() = default;

WatchError OsFileWatcher::addWatch(std::string_view rootPath, std::uint64_t& outWatchId) {
    outWatchId = 0U;
    if (impl_->inotifyFd < 0) {
        return WatchError::OsError;
    }
    std::filesystem::path fsPath{};
    if (!validateDirPath(rootPath, fsPath)) {
        return WatchError::InvalidPath;
    }
    const std::string norm{normalizePath(rootPath)};

    std::lock_guard<std::mutex> lock{impl_->mutex};
    if (impl_->roots.size() >= impl_->config.maxWatches) {
        return WatchError::LimitReached;
    }
    for (const auto& kv : impl_->roots) {
        if (kv.second.rootPath == norm) {
            return WatchError::AlreadyWatching;
        }
    }

    const int rootWd{inotify_add_watch(impl_->inotifyFd, norm.c_str(), Impl::kMask)};
    if (rootWd < 0) {
        return WatchError::OsError;
    }

    Impl::RootWatch rw{};
    rw.id = impl_->nextId++;
    rw.rootPath = norm;
    rw.wds.push_back(rootWd);
    impl_->wdToInfo[rootWd] = Impl::WdInfo{rw.id, norm, ""};

    if (impl_->config.recursive) {
        std::error_code ec{};
        for (auto it{std::filesystem::recursive_directory_iterator(fsPath, ec)};
             !ec && it != std::filesystem::recursive_directory_iterator();
             it.increment(ec)) {
            if (impl_->wdToInfo.size() >= impl_->config.maxWatches * 8U) {
                break;
            }
            if (it->is_directory(ec) && !ec) {
                const std::string subAbs{normalizePath(it->path().u8string())};
                const int wd{inotify_add_watch(impl_->inotifyFd, subAbs.c_str(), Impl::kMask)};
                if (wd >= 0) {
                    std::string rel{normalizePath(std::filesystem::relative(it->path(), fsPath, ec).u8string())};
                    rw.wds.push_back(wd);
                    impl_->wdToInfo[wd] = Impl::WdInfo{rw.id, norm, std::move(rel)};
                }
            }
        }
    }

    outWatchId = rw.id;
    impl_->roots.emplace(outWatchId, std::move(rw));
    return WatchError::Ok;
}

WatchError OsFileWatcher::removeWatch(std::uint64_t watchId) {
    std::lock_guard<std::mutex> lock{impl_->mutex};
    const auto it{impl_->roots.find(watchId)};
    if (it == impl_->roots.end()) {
        return WatchError::NotWatching;
    }
    for (int wd : it->second.wds) {
        static_cast<void>(inotify_rm_watch(impl_->inotifyFd, wd));
        impl_->wdToInfo.erase(wd);
    }
    impl_->roots.erase(it);
    return WatchError::Ok;
}

void OsFileWatcher::clearWatches() {
    impl_->clear();
}

bool OsFileWatcher::pollEvents(std::uint32_t timeoutMs, std::vector<WatchEvent>& outEvents) {
    if (impl_->inotifyFd < 0 || impl_->wakeFd < 0) {
        return false;
    }

    struct pollfd fds[2]{};
    fds[0].fd = impl_->inotifyFd;
    fds[0].events = POLLIN;
    fds[1].fd = impl_->wakeFd;
    fds[1].events = POLLIN;

    const int pr{poll(fds, 2U, static_cast<int>(timeoutMs))};
    if (pr <= 0) {
        return false;
    }
    if ((fds[1].revents & POLLIN) != 0) {
        std::uint64_t val{0U};
        static_cast<void>(read(impl_->wakeFd, &val, sizeof(val)));
    }
    if ((fds[0].revents & POLLIN) == 0) {
        return false;
    }

    alignas(struct inotify_event) char buf[16384]{};
    const ssize_t n{read(impl_->inotifyFd, buf, sizeof(buf))};
    if (n <= 0) {
        return false;
    }

    const std::size_t beforeCount{outEvents.size()};
    const std::int64_t nowMs{monotonicNowMs()};
    std::lock_guard<std::mutex> lock{impl_->mutex};

    std::size_t off{0U};
    while (off + sizeof(struct inotify_event) <= static_cast<std::size_t>(n)) {
        const auto* ev{reinterpret_cast<const struct inotify_event*>(buf + off)};
        off += sizeof(struct inotify_event) + static_cast<std::size_t>(ev->len);

        if ((ev->mask & IN_Q_OVERFLOW) != 0U) {
            for (const auto& kv : impl_->roots) {
                outEvents.push_back(WatchEvent{
                    kv.first, kv.second.rootPath, "", WatchEventKind::Overflow, nowMs});
            }
            continue;
        }
        const auto infoIt{impl_->wdToInfo.find(ev->wd)};
        if (infoIt == impl_->wdToInfo.end()) {
            continue;
        }
        std::string rel{infoIt->second.relPrefix};
        if (ev->len > 0U && ev->name[0] != '\0') {
            if (!rel.empty()) {
                rel.push_back('/');
            }
            rel.append(ev->name);
        }
        WatchEventKind kind{WatchEventKind::Modified};
        if ((ev->mask & IN_CREATE) != 0U) {
            kind = WatchEventKind::Created;
        } else if ((ev->mask & IN_DELETE) != 0U) {
            kind = WatchEventKind::Removed;
        } else if ((ev->mask & (IN_MOVED_FROM | IN_MOVED_TO)) != 0U) {
            kind = WatchEventKind::Renamed;
        }
        outEvents.push_back(WatchEvent{
            infoIt->second.watchId, infoIt->second.rootPath, std::move(rel), kind, nowMs});
    }
    return outEvents.size() > beforeCount;
}

void OsFileWatcher::wakeUp() noexcept {
    if (impl_ && impl_->wakeFd >= 0) {
        const std::uint64_t one{1U};
        static_cast<void>(write(impl_->wakeFd, &one, sizeof(one)));
    }
}

#else

struct OsFileWatcher::Impl final {
    WatchConfig config{};
    std::mutex mutex{};
    std::uint64_t nextId{1U};
    std::map<std::uint64_t, std::string> roots{};
};

OsFileWatcher::OsFileWatcher(WatchConfig config)
    : impl_{std::make_unique<Impl>()} {
    impl_->config = config;
}

OsFileWatcher::~OsFileWatcher() = default;

WatchError OsFileWatcher::addWatch(std::string_view rootPath, std::uint64_t& outWatchId) {
    outWatchId = 0U;
    std::filesystem::path fsPath{};
    if (!validateDirPath(rootPath, fsPath)) {
        return WatchError::InvalidPath;
    }
    const std::string norm{normalizePath(rootPath)};
    std::lock_guard<std::mutex> lock{impl_->mutex};
    if (impl_->roots.size() >= impl_->config.maxWatches) {
        return WatchError::LimitReached;
    }
    outWatchId = impl_->nextId++;
    impl_->roots.emplace(outWatchId, norm);
    return WatchError::Ok;
}

WatchError OsFileWatcher::removeWatch(std::uint64_t watchId) {
    std::lock_guard<std::mutex> lock{impl_->mutex};
    return (impl_->roots.erase(watchId) > 0U) ? WatchError::Ok : WatchError::NotWatching;
}

void OsFileWatcher::clearWatches() {
    std::lock_guard<std::mutex> lock{impl_->mutex};
    impl_->roots.clear();
}

bool OsFileWatcher::pollEvents(std::uint32_t timeoutMs, std::vector<WatchEvent>& outEvents) {
    (void)outEvents;
    if (timeoutMs > 0U) {
        std::this_thread::sleep_for(std::chrono::milliseconds(timeoutMs));
    }
    return false;
}

void OsFileWatcher::wakeUp() noexcept {}

#endif

} // namespace tfm::file
