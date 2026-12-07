/// @file CancelToken.cpp
/// @brief Implementation of CancelToken and CancelSource.
#include "CancelToken.h"

#include <atomic>
#include <memory>
#include <utility>

namespace tfm::file {

CancelToken::CancelToken(std::shared_ptr<std::atomic<bool>> flag) noexcept
    : flag_{std::move(flag)} {}

bool CancelToken::isCanceled() const noexcept {
    if (!flag_) {
        return false;
    }
    return flag_->load(std::memory_order_acquire);
}

CancelSource::CancelSource()
    : flag_{std::make_shared<std::atomic<bool>>(false)} {}

void CancelSource::cancel() noexcept {
    if (flag_) {
        flag_->store(true, std::memory_order_release);
    }
}

bool CancelSource::isCanceled() const noexcept {
    if (!flag_) {
        return false;
    }
    return flag_->load(std::memory_order_acquire);
}

CancelToken CancelSource::token() const noexcept {
    return CancelToken{flag_};
}

} // namespace tfm::file
