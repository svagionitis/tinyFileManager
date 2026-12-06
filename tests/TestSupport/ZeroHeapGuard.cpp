/// @file ZeroHeapGuard.cpp
/// @brief Implementation of ZeroHeapGuard for CERT ERR55-CPP fast-path verification.
#include "ZeroHeapGuard.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include <new>

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define TFM_SANITIZER_ACTIVE 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define TFM_SANITIZER_ACTIVE 1
#else
#define TFM_SANITIZER_ACTIVE 0
#endif
#else
#define TFM_SANITIZER_ACTIVE 0
#endif

namespace {

thread_local bool gTrackingActive{false};
thread_local std::uint64_t gAllocCounter{0U};

} // namespace

#if !TFM_SANITIZER_ACTIVE

void* operator new(std::size_t size) {
    if (gTrackingActive) {
        ++gAllocCounter;
    }
    const std::size_t allocSize{(size == 0U) ? 1U : size};
    void* const ptr{std::malloc(allocSize)};
    if (ptr == nullptr) {
        throw std::bad_alloc();
    }
    return ptr;
}

void operator delete(void* ptr) noexcept {
    std::free(ptr);
}

void operator delete(void* ptr, std::size_t) noexcept {
    std::free(ptr);
}

#endif

namespace tfm::test {

ZeroHeapGuard::ZeroHeapGuard() noexcept
    : startCount_{gAllocCounter}
    , prevActive_{gTrackingActive} {
    gTrackingActive = true;
}

ZeroHeapGuard::~ZeroHeapGuard() noexcept {
    gTrackingActive = prevActive_;
}

bool ZeroHeapGuard::isSupported() noexcept {
#if TFM_SANITIZER_ACTIVE
    return false;
#else
    return true;
#endif
}

std::uint64_t ZeroHeapGuard::allocCount() const noexcept {
    return gAllocCounter - startCount_;
}

} // namespace tfm::test
