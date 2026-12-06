/// @file ZeroHeapGuard.h
/// @brief Scoped heap allocation counter for verifying CERT ERR55-CPP fast paths.
#pragma once

#include <cstdint>

namespace tfm::test {

/// @class ZeroHeapGuard
/// @brief Thread-local RAII scope that counts dynamic operator new calls.
/// @details Used in Test*ZeroHeap.cpp suites to verify that noexcept fast paths
///          perform zero dynamic heap allocations. Automatically disabled under
///          AddressSanitizer or ThreadSanitizer where global operator new is intercepted.
class ZeroHeapGuard final {
public:
    /// @brief Begin counting heap allocations on the current thread.
    ZeroHeapGuard() noexcept;

    /// @brief Stop counting heap allocations on the current thread.
    ~ZeroHeapGuard() noexcept;

    ZeroHeapGuard(const ZeroHeapGuard&) = delete;
    ZeroHeapGuard& operator=(const ZeroHeapGuard&) = delete;
    ZeroHeapGuard(ZeroHeapGuard&&) = delete;
    ZeroHeapGuard& operator=(ZeroHeapGuard&&) = delete;

    /// @brief Check whether heap interception is active in this build configuration.
    /// @return True in standard builds; false under ASan/TSan.
    [[nodiscard]] static bool isSupported() noexcept;

    /// @brief Return the number of operator new calls observed since construction.
    /// @return Count of dynamic heap allocations on this thread.
    [[nodiscard]] std::uint64_t allocCount() const noexcept;

private:
    std::uint64_t startCount_{0U};
    bool prevActive_{false};
};

} // namespace tfm::test
