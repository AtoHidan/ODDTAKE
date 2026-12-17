#pragma once

// Production time intent, not a render request. Fresh budgets are separate
// from locked worksheet/PCM boundaries and never create or modify assets.
#include "scene_preparation.h"

namespace oddtake::scene_preparation::duration {
namespace settings = oddtake::render_settings;
constexpr U64 fps = settings::ltx_native_fps;
constexpr U64 prepared_scene_seconds = scene_preparation::max_seconds;
constexpr U64 prepared_scene_frames = prepared_scene_seconds * fps;
// WinRT JSON numbers are doubles. Bound the exact integer representation
// at any allowed authored frame rate, not the editorial length of a project.
constexpr U64 protocol_max_seconds = ((U64{1} << 53) - 1) / 120;
constexpr int mismatch_exit = 3;

inline U64 valid_seconds(U64 seconds) {
    if (!seconds) a::fail("Enter at least one whole second, such as 3, 300, or 5:00");
    if (seconds > protocol_max_seconds)
        a::fail("The requested frame budget cannot be represented exactly by the plan format");
    return seconds;
}
inline U64 digits(std::wstring_view part, U64 maximum) {
    if (part.empty() || part.size() > 16) a::fail("Enter a whole duration in seconds or M:SS");
    U64 value = 0;
    for (const auto c : part) {
        if (c < L'0' || c > L'9') a::fail("Enter a whole duration in seconds or M:SS");
        const auto digit = static_cast<U64>(c - L'0');
        if (value > maximum / 10 || (value == maximum / 10 && digit > maximum % 10))
            a::fail("Duration or time field is outside its supported numeric range");
        value = value * 10 + digit;
    }
    return value;
}
inline U64 parse(std::wstring_view text) {
    const auto first = text.find_first_not_of(L" \t");
    if (first == std::wstring_view::npos) return valid_seconds(0);
    text = text.substr(first, text.find_last_not_of(L" \t") - first + 1);
    const auto colon = text.find(L':');
    if (colon == std::wstring_view::npos) return valid_seconds(digits(text, protocol_max_seconds));
    const auto seconds = text.substr(colon + 1);
    if (seconds.size() != 2) a::fail("Use two digits for seconds in M:SS");
    return valid_seconds(digits(text.substr(0, colon), protocol_max_seconds / 60) * 60 + digits(seconds, 59));
}

enum class Scope { single_take, single_scene, multi_scene };
inline std::string scope_name(Scope scope) {
    switch (scope) {
    case Scope::single_take: return "single-take-budget";
    case Scope::single_scene: return "single-scene-budget";
    default: return "multi-scene-budget";
    }
}
inline U64 units(U64 count, U64 limit) {return count / limit + (count % limit != 0 ? 1 : 0);}

struct AuthoredScene {
    std::wstring id;
    U64 seconds = 0;
};
struct Window {
    AuthoredScene scene;
    Range frames;
    U64 minimum_native_takes = 0;
};
struct Planned {
    U64 seconds = 0, target_frames = 0;
    U64 minimum_prepared_scenes = 0, minimum_native_takes = 0;
    Scope scope = Scope::single_take;
    bool needs_scene_boundaries = false, explicit_scene_budgets = false;
    std::vector<Window> scene_budgets;
};

inline Planned plan(U64 seconds, std::span<const AuthoredScene> authored = {}) {
    Planned out;
    out.seconds = valid_seconds(seconds);
    out.target_frames = seconds * fps;
    out.minimum_prepared_scenes = units(out.target_frames, prepared_scene_frames);
    out.minimum_native_takes = units(out.target_frames, settings::ltx_max_take_frames);
    out.explicit_scene_budgets = !authored.empty();
    out.scope = seconds > prepared_scene_seconds || authored.size() > 1 ? Scope::multi_scene
              : out.target_frames > settings::ltx_max_take_frames ? Scope::single_scene : Scope::single_take;
    out.needs_scene_boundaries = out.scope == Scope::multi_scene && authored.empty();
    if (out.needs_scene_boundaries) return out;
    if (authored.empty()) {
        out.scene_budgets.push_back({{L"scene-1", seconds}, {0, out.target_frames}, out.minimum_native_takes});
        return out;
    }
    std::set<std::wstring> ids;
    U64 consumed = 0;
    out.minimum_native_takes = 0;
    for (const auto& scene : authored) {
        if (scene.id.empty() || scene.id.size() > 64 || scene.id.front() == L'-' ||
            !std::all_of(scene.id.begin(), scene.id.end(), [](wchar_t c) {
                return (c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9') || c == L'-' || c == L'_';
            }) || !ids.insert(scene.id).second) a::fail("Each authored scene needs a distinct short lowercase scene ID");
        if (!scene.seconds || scene.seconds > prepared_scene_seconds)
            a::fail("An individual prepared-scene budget must be 1-180 seconds; use distinct authored scenes for a longer project");
        const auto next = scene.seconds * fps;
        if (next > out.target_frames - consumed)
            a::fail("The authored scene durations exceed the project target; no scene was shortened");
        const auto takes = units(next, settings::ltx_max_take_frames);
        out.minimum_native_takes += takes;
        out.scene_budgets.push_back({scene, {consumed, consumed + next}, takes});
        consumed += next;
    }
    if (consumed != out.target_frames)
        a::fail("The authored scene durations do not fill the project target; no scene was padded");
    return out;
}
struct Comparison {
    U64 seconds = 0, locked_frames = 0, locked_fps = 0, target_frames_at_locked_fps = 0;
    bool matches = false;
};
inline Comparison compare(U64 seconds, U64 frames, U64 authored_fps) {
    valid_seconds(seconds);
    if (!frames || authored_fps < 1 || authored_fps > 120 || frames > prepared_scene_seconds * authored_fps)
        a::fail("A locked duration comparison needs a valid native prepared-scene timeline");
    const auto target_frames = seconds * authored_fps;
    return {seconds, frames, authored_fps, target_frames, frames == target_frames};
}

inline JsonObject report_base(std::string kind, U64 seconds) {
    JsonObject result;
    set_text(result, L"schema", "oddtake-production-duration");
    set_number(result, L"version", 1);
    set_text(result, L"kind", kind);
    set_number(result, L"target_seconds", seconds);
    result.SetNamedValue(L"render_started", JsonValue::CreateBooleanValue(false));
    result.SetNamedValue(L"final_published", JsonValue::CreateBooleanValue(false));
    return result;
}
inline JsonObject report(const Planned& p) {
    auto result = report_base("fresh-budget", p.seconds);
    set_text(result, L"status", p.needs_scene_boundaries ? "scene-boundaries-needed" : "budget-planned");
    set_text(result, L"scope", scope_name(p.scope));
    set_number(result, L"target_frames", p.target_frames);
    set_number(result, L"planning_fps", fps);
    set_number(result, L"max_native_take_frames", settings::ltx_max_take_frames);
    set_number(result, L"max_prepared_scene_frames", prepared_scene_frames);
    set_number(result, L"minimum_prepared_scenes", p.minimum_prepared_scenes);
    set_number(result, L"minimum_native_takes", p.minimum_native_takes);
    result.SetNamedValue(L"explicit_scene_budgets", JsonValue::CreateBooleanValue(p.explicit_scene_budgets));
    result.SetNamedValue(L"needs_scene_boundaries", JsonValue::CreateBooleanValue(p.needs_scene_boundaries));
    // These are budgets for new writing, never approved shot or cue ranges.
    set_text(result, L"next_step", p.needs_scene_boundaries
        ? "Supply distinct story-scene budgets; no boundaries or shot lengths were invented."
        : "Author story beats and exact shot and dialogue timing within these budgets before preparation.");
    set_text(result, L"qualification", "Planning only. Local take limits are arithmetic lower bounds, not render readiness or an automatic long-form editor.");
    JsonArray scenes;
    for (const auto& s : p.scene_budgets) {
        JsonObject row;
        a::json_string(row, L"id", s.scene.id);
        set_number(row, L"target_seconds", s.scene.seconds);
        JsonArray range;
        range.Append(JsonValue::CreateNumberValue(static_cast<double>(s.frames.begin)));
        range.Append(JsonValue::CreateNumberValue(static_cast<double>(s.frames.end)));
        row.SetNamedValue(L"project_budget_frame_range", range);
        set_number(row, L"minimum_native_takes", s.minimum_native_takes);
        scenes.Append(row);
    }
    result.SetNamedValue(L"scene_budgets", scenes);
    return result;
}
inline JsonObject report(const Comparison& c, std::string kind) {
    auto result = report_base(std::move(kind), c.seconds);
    set_text(result, L"status", c.matches ? "duration-matched" : "duration-mismatch");
    set_number(result, L"target_frames_at_locked_fps", c.target_frames_at_locked_fps);
    JsonObject locked;
    set_number(locked, L"frame_count", c.locked_frames);
    set_number(locked, L"frame_rate", c.locked_fps);
    // Numerator and denominator above are authoritative; do not round a
    // displayed value to decide whether the target matched.
    locked.SetNamedValue(L"duration_seconds", JsonValue::CreateNumberValue(
        static_cast<double>(c.locked_frames) / static_cast<double>(c.locked_fps)));
    result.SetNamedValue(L"locked_timing", locked);
    result.SetNamedValue(L"matches", JsonValue::CreateBooleanValue(c.matches));
    set_text(result, L"qualification", "Timing check only. The source timeline, picture ranges and audio were not changed.");
    return result;
}
}
