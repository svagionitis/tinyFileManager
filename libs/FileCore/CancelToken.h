/// @file CancelToken.h
/// @brief Lock-free cooperative cancellation primitives for background FileCore operations.
#pragma once

#include <atomic>
#include <memory>

namespace tfm::file {

/// @class CancelToken
/// @brief Read-only, copyable handle checked by background tasks for cooperative cancellation.
class CancelToken final {
public:
    /// @brief Construct a non-cancelable token (always returns false).
    CancelToken() noexcept = default;

    /// @brief Check whether cancellation has been requested.
    /// @return True if the associated CancelSource was canceled.
    /// @note Exception Safety: noexcept; lock-free atomic load.
    [[nodiscard]] bool isCanceled() const noexcept;

private:
    friend class CancelSource;

    explicit CancelToken(std::shared_ptr<std::atomic<bool>> flag) noexcept;

    std::shared_ptr<std::atomic<bool>> flag_{};
};

/// @class CancelSource
/// @brief Owner of a cancellation flag that produces linked CancelToken handles.
class CancelSource final {
public:
    /// @brief Construct a fresh active CancelSource.
    CancelSource();

    /// @brief Signal cancellation to all linked CancelToken handles.
    void cancel() noexcept;

    /// @brief Check whether cancel() has been called on this source.
    /// @return True if canceled.
    [[nodiscard]] bool isCanceled() const noexcept;

    /// @brief Obtain a lightweight CancelToken linked to this source.
    /// @return CancelToken sharing this source's atomic flag.
    [[nodiscard]] CancelToken token() const noexcept;

private:
    std::shared_ptr<std::atomic<bool>> flag_{};
};

} // namespace tfm::file
