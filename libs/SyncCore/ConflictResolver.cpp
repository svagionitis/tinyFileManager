/// @file ConflictResolver.cpp
/// @brief Implementation of deterministic ConflictResolver policies.
#include "ConflictResolver.h"

#include <cstddef>
#include <cstdint>

#include <optional>
#include <string>
#include <string_view>

namespace tfm::sync {

ConflictDecision ConflictResolver::resolve(const SyncAction& action,
                                           ConflictPolicy policy) noexcept {
    switch (policy) {
        case ConflictPolicy::ManualQueue:
            return ConflictDecision::QueueManual;
        case ConflictPolicy::KeepBoth:
            return ConflictDecision::KeepBoth;
        case ConflictPolicy::LocalWins:
            return ConflictDecision::UseLocal;
        case ConflictPolicy::RemoteWins:
            return ConflictDecision::UseRemote;
        case ConflictPolicy::NewestMtime: {
            if (!action.localEntry.has_value() || !action.remoteEntry.has_value()) {
                return ConflictDecision::KeepBoth;
            }
            const std::int64_t locMs{action.localEntry->mtime.value()};
            const std::int64_t remMs{action.remoteEntry->mtime.value()};
            if (locMs > remMs) {
                return ConflictDecision::UseLocal;
            }
            if (remMs > locMs) {
                return ConflictDecision::UseRemote;
            }
            return ConflictDecision::KeepBoth;
        }
    }
    return ConflictDecision::QueueManual;
}

std::optional<tfm::file::RelativePath> ConflictResolver::makeConflictPath(
    const tfm::file::RelativePath& original,
    std::string_view nodeSlug,
    std::int64_t epochMs) {
    if (nodeSlug.empty()) {
        return std::nullopt;
    }

    const std::string_view parent{original.parentView()};
    const std::string_view name{original.fileName()};
    const std::size_t dot{name.rfind('.')};

    std::string built{};
    if (!parent.empty()) {
        built.append(parent);
        built.push_back('/');
    }

    if ((dot != std::string_view::npos) && (dot > 0U)) {
        built.append(name.substr(0U, dot));
        built.append(".conflict-");
        built.append(nodeSlug);
        built.push_back('-');
        built.append(std::to_string(epochMs));
        built.append(name.substr(dot));
    } else {
        built.append(name);
        built.append(".conflict-");
        built.append(nodeSlug);
        built.push_back('-');
        built.append(std::to_string(epochMs));
    }

    return tfm::file::RelativePath::create(built);
}

} // namespace tfm::sync
