#pragma once

// A workspace may present one primary next click (plus secondary tools).
// Pure view state: resolve against the active project and item. Only dispatch on
// explicit keyboard or mouse activation, and recheck facts before dispatching.
namespace workspace_navigation {
template<class Command>
struct NextAction {
    Command action{};  // Default command is the workspace's no-action state.
    const wchar_t* title{};
    const wchar_t* help{};  // Why this step, what's missing, or what will happen.
    constexpr bool available()const noexcept{return action!=Command{};}
};
} // namespace workspace_navigation
