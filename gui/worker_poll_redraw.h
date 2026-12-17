#pragma once
#include <utility>

namespace oddtake::ui {
// Completion-only workers expose no user-visible intermediate result.
// Polling is still frequent; a complete result requests exactly one repaint.
template<class Poll, class Complete>
bool apply_completed_worker(Poll&& poll, Complete&& complete) {
    auto result = std::forward<Poll>(poll)();
    if (!result) return false;
    std::forward<Complete>(complete)(std::move(result));
    return true;
}
}

