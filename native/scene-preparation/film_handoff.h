#pragma once

// Check-only boundary between a project-owned review package and the film
// assembler. Curated requirements are not rendered takes or an edit approval.
#include "scene_preparation.h"
#include "prepared_shot_schedule.h"

namespace oddtake::scene_preparation::film {
constexpr int no_visual_sources = 3;
constexpr U64 canonical_fps = 24;
constexpr U64 samples_per_frame = sample_rate / canonical_fps;

inline std::string hash(const JsonObject& doc, const wchar_t* key, const char* error) {
    auto value = winrt::to_string(doc.GetNamedString(key, L""));
    if (!a::valid_hash(value)) a::fail(error);
    return value;
}
inline JsonObject checked_json(const a::Handle& file, U64 limit, const char* error) {
    const auto text = winrt::to_string(winrt::hstring(a::text(file, limit)));
    // Bound nesting before invoking the recursive strict JSON parser.
    unsigned depth = 0;
    bool quoted = false, escaped = false;
    for (const char c : text) {
        if (quoted) {
            if (escaped) escaped = false;
            else if (c == '\\') escaped = true;
            else if (c == '"') quoted = false;
        } else if (c == '"') quoted = true;
        else if (c == '{' || c == '[') {
            if (++depth > 32) a::fail(error);
        } else if (c == '}' || c == ']') {
            if (!depth) a::fail(error);
            --depth;
        }
    }
    try {
        (void)oddtake::JsonReader(text, true).parse();
        return JsonObject::Parse(winrt::to_hstring(text));
    } catch (const std::exception&) {
        a::fail(error);
    }
}
inline oddtake::Json strict(const JsonObject& doc) {
    return oddtake::JsonReader(winrt::to_string(doc.Stringify()), true).parse();
}
inline std::string canonical(const JsonObject& doc) { return oddtake::dump(strict(doc)); }

// A style is an immutable authored choice from this package, not a render
// option and not a reference to a currently editable style library.
inline JsonObject verified_style(const JsonObject& receipt, const JsonObject& scene) {
    if (receipt.HasKey(L"style") != scene.HasKey(L"style"))
        a::fail("Prepared scene style is missing from either the plan or provenance");
    if (!receipt.HasKey(L"style")) return JsonObject{nullptr};
    const auto recorded = receipt.GetNamedObject(L"style");
    const auto planned = scene.GetNamedObject(L"style");
    if (canonical(recorded) != canonical(planned))
        a::fail("Prepared scene style snapshot does not match provenance");
    const auto parsed = strict(recorded);
    oddtake::render_settings::Settings choice{};
    oddtake::render_settings::read_style(choice, parsed);
    oddtake::render_settings::validate_styles(choice);
    if (!choice.shot_styles.empty())
        a::fail("This preparation version supports a scene style only, not prepared per-shot overrides");
    if (oddtake::dump(oddtake::render_settings::snapshot_style(choice)) != canonical(recorded))
        a::fail("Prepared scene style is not an exact supported snapshot");
    return recorded;
}
inline Selection freeze(const JsonObject& input) {
    if (input.Size() != 3) a::fail("A prepared scene receipt must name exactly its worksheet, script and cast WAVs");
    Selection selected{
        hash(input.GetNamedObject(L"worksheet"), L"sha256", "Invalid prepared worksheet asset ID"),
        hash(input.GetNamedObject(L"script"), L"sha256", "Invalid prepared script asset ID"), {}};
    const auto tracks = input.GetNamedObject(L"cast_wavs");
    if (!tracks.Size() || tracks.Size() > 12) a::fail("A prepared receipt needs 1 to 12 cast WAV bindings");
    for (const auto& track : tracks)
        selected.voices.emplace(std::wstring(track.Key()),
            hash(track.Value().GetObject(), L"sha256", "Invalid prepared cast WAV asset ID"));
    return selected;
}
inline JsonArray interval(U64 begin, U64 end) {
    JsonArray out;
    out.Append(JsonValue::CreateNumberValue(static_cast<double>(begin)));
    out.Append(JsonValue::CreateNumberValue(static_cast<double>(end)));
    return out;
}
inline void code(JsonArray& list, const char* label, const char* message, const std::wstring& shot = {}) {
    JsonObject issue;
    set_text(issue, L"code", label);
    set_text(issue, L"detail", message);
    if (!shot.empty()) a::json_string(issue, L"shot_id", shot);
    list.Append(issue);
}
inline Range cue_frames(const Cue& c, U64 fps) {
    return {c.samples.begin * fps / sample_rate, (c.samples.end * fps + sample_rate - 1) / sample_rate};
}

struct Evidence {
    std::wstring prop;
    std::vector<std::wstring> lines;
    std::optional<size_t> shot;
};

inline Evidence evidence(const Prepared& source, const JsonArray& shots, JsonArray& problems) {
    const auto scene = source.authored.GetNamedObject(L"scene");
    if (!scene.HasKey(L"visual_reveal")) return {};
    const auto visual = scene.GetNamedObject(L"visual_reveal");
    Evidence spec;
    spec.prop = field(visual, L"prop", 500, "A visual reveal needs a specific prop");
    const auto lines = visual.GetNamedArray(L"legible_lines");
    if (!lines.Size() || lines.Size() > 8) a::fail("A visual reveal needs 1 to 8 exact legible lines");
    for (const auto& line : lines) {
        const auto text = std::wstring(line.GetString());
        if (!a::clean_name(text, 160) || spoken_text(text).empty())
            a::fail("Invalid legible text in the prepared visual reveal");
        spec.lines.push_back(text);
    }
    std::vector<size_t> matches;
    for (uint32_t i = 0; i < shots.Size(); ++i) {
        const auto& shot = source.shots.at(i);
        if (std::any_of(source.cues.begin(), source.cues.end(), [&](const Cue& c){ return c.camera == shot.id; }))
            continue;
        const auto action = spoken_text(std::wstring(shots.GetObjectAt(i).GetNamedString(L"action")));
        size_t after = 0;
        bool all = true;
        for (const auto& word : spec.lines) {
            const auto part = spoken_text(word);
            const auto pos = action.find(part, after);
            if (pos == std::wstring::npos) { all = false; break; }
            after = pos + part.size();
        }
        if (all) matches.push_back(i);
    }
    if (matches.size() != 1) {
        code(problems, "visual_evidence_slot_unresolved",
             "Map the exact legible reveal text, in order, to one silent shot. No visual take was inferred.");
        return spec;
    }
    spec.shot = matches.front();
    const auto& shot = source.shots.at(*spec.shot);
    const auto before = std::any_of(source.cues.begin(), source.cues.end(),
        [&](const Cue& c){ return c.samples.end * source.fps <= shot.frames.begin * sample_rate; });
    const auto after = std::any_of(source.cues.begin(), source.cues.end(),
        [&](const Cue& c){ return c.samples.begin * source.fps >= shot.frames.end * sample_rate; });
    if (!before || !after)
        code(problems, "visual_evidence_not_between_spoken_beats",
             "The evidence wording maps to a silent shot, but it does not fall between two authored lines.", shot.id);
    return spec;
}

inline JsonObject plan(const Prepared& prepared, const std::wstring& id, const std::string& receiptHash,
                       const std::string& sceneHash, const std::string& wavHash, bool anchored) {
    JsonObject result;
    set_text(result, L"schema", "oddtake-prepared-film-handoff");
    set_number(result, L"version", 1);
    set_text(result, L"status", "blocked");
    set_text(result, L"mode", "dry-run");
    result.SetNamedValue(L"render_started", JsonValue::CreateBooleanValue(false));
    result.SetNamedValue(L"package_verified", JsonValue::CreateBooleanValue(true));
    result.SetNamedValue(L"visual_media_qualified", JsonValue::CreateBooleanValue(false));
    result.SetNamedValue(L"ready_to_assemble", JsonValue::CreateBooleanValue(false));
    a::json_string(result, L"project_id", prepared.project);
    a::json_string(result, L"package_id", id);
    a::json_string(result, L"title", prepared.title);
    set_text(result, L"provenance_sha256", receiptHash);
    set_text(result, L"scene_plan_sha256", sceneHash);
    set_text(result, L"integrity", anchored ? "receipt pin and project assets verified" : "re-derived from current project assets; no independent receipt pin");
    JsonObject audio;
    a::json_string(audio, L"project_path", (fs::path(output_dir) / id / L"review.wav").generic_wstring());
    set_text(audio, L"sha256", wavHash);
    set_number(audio, L"sample_rate_hz", sample_rate);
    set_number(audio, L"sample_count", prepared.samples);
    set_number(audio, L"pcm_peak", prepared.peak);
    result.SetNamedValue(L"review_audio", audio);

    JsonArray blockers;
    if (prepared.fps != canonical_fps)
        code(blockers, "frame_rate_not_qualified",
            "The prepared timeline is valid, but this film handoff supports 24 fps only. No timing was resampled.");
    if (prepared.shots.size() > 32)
        code(blockers, "too_many_assembly_slots", "The installed dialogue assembler supports at most 32 slots.");
    code(blockers, "output_settings_not_bound",
         "This worksheet did not choose reviewed production output settings. No resolution, backend or motion setting was inferred.");

    const auto shots = prepared.authored.GetNamedArray(L"shots");
    const auto reveal = evidence(prepared, shots, blockers);
    JsonObject timeline;
    set_number(timeline, L"frame_rate", prepared.fps);
    set_number(timeline, L"frame_count", prepared.frames);
    set_text(timeline, L"ranges", "start inclusive, end exclusive");
    const auto assemblyCues = JsonArray();
    const auto montage = JsonArray();
    std::map<std::wstring, std::wstring> cast;
    for (const auto& entry : prepared.authored.GetNamedArray(L"cast")) {
        const auto row = entry.GetObject();
        cast.emplace(token(row, L"id"), std::wstring(row.GetNamedString(L"display_name")));
    }
    for (const auto& cue : prepared.cues) {
        JsonObject row;
        a::json_string(row, L"id", cue.id);
        a::json_string(row, L"speaker_id", cue.speaker);
        a::json_string(row, L"speaker", cast.at(cue.speaker));
        a::json_string(row, L"say", cue.words);
        a::json_string(row, L"shot_id", cue.camera);
        row.SetNamedValue(L"start", JsonValue::CreateNumberValue(static_cast<double>(cue.samples.begin) / sample_rate));
        row.SetNamedValue(L"end", JsonValue::CreateNumberValue(static_cast<double>(cue.samples.end) / sample_rate));
        row.SetNamedValue(L"samples", interval(cue.samples.begin, cue.samples.end));
        const auto frames = cue_frames(cue, prepared.fps);
        row.SetNamedValue(L"cover_frames", interval(frames.begin, frames.end));
        assemblyCues.Append(row);
    }
    for (uint32_t shotIndex = 0; shotIndex < shots.Size(); ++shotIndex) {
        const auto& shot = prepared.shots.at(shotIndex);
        const auto raw = shots.GetObjectAt(shotIndex);
        const auto count = shot.frames.end - shot.frames.begin;
        JsonObject slot;
        a::json_string(slot, L"id", shot.id);
        slot.SetNamedValue(L"frame_range", interval(shot.frames.begin, shot.frames.end));
        set_number(slot, L"frames", count);
        slot.SetNamedValue(L"source", JsonValue::CreateNullValue());
        slot.SetNamedValue(L"source_start_frame", JsonValue::CreateNullValue());
        set_number(slot, L"minimum_selected_source_frames", count);
        slot.SetNamedValue(L"authored_camera", raw.GetNamedValue(L"camera"));
        slot.SetNamedValue(L"authored_action", raw.GetNamedValue(L"action"));
        JsonArray cueIndices;
        JsonArray requiredMarkers;
        std::set<std::wstring> speakers;
        for (size_t i = 0; i < prepared.cues.size(); ++i) {
            const auto& cue = prepared.cues[i];
            const auto visible = cue_frames(cue, prepared.fps);
            const bool overlaps = visible.begin < shot.frames.end && visible.end > shot.frames.begin;
            if (overlaps != (cue.camera == shot.id))
                a::fail("A spoken cue would extend into an unrelated visible shot after frame rounding");
            if (!overlaps) continue;
            cueIndices.Append(JsonValue::CreateNumberValue(static_cast<double>(i)));
            speakers.insert(cue.speaker);
            if (prepared.fps == canonical_fps) {
                JsonObject marker;
                set_number(marker, L"cue", i);
                const auto shotSample = shot.frames.begin * samples_per_frame;
                marker.SetNamedValue(L"relative_samples", interval(cue.samples.begin - shotSample, cue.samples.end - shotSample));
                requiredMarkers.Append(marker);
            }
        }
        if (count < 2)
            code(blockers, "slot_too_short", "The selected assembler requires at least two frames per slot.", shot.id);
        if (!speakers.empty()) {
            set_text(slot, L"kind", "dialogue");
            if (speakers.size() == 1) {
                a::json_string(slot, L"actor_id", *speakers.begin());
                a::json_string(slot, L"actor", cast.at(*speakers.begin()));
                code(blockers, "speaker_take_missing",
                     "Bind a moving shot of this speaker with measured source-cue alignment to the imported dry dialogue.", shot.id);
            } else {
                code(blockers, "multiple_visible_speakers_unmapped",
                     "The installed assembler requires one visible speaker per dialogue slot. Split the shot before binding a take.", shot.id);
            }
        } else if (reveal.shot == shotIndex) {
            set_text(slot, L"kind", "insert");
            JsonArray lines;
            for (const auto& line : reveal.lines) lines.Append(JsonValue::CreateStringValue(winrt::hstring(line)));
            a::json_string(slot, L"evidence_prop", reveal.prop);
            slot.SetNamedValue(L"required_legible_lines", lines);
            code(blockers, "evidence_take_missing",
                 "Bind and visually review a readable proof take. The current assembler rejects static sources; a photo hold cannot be used as a fallback.", shot.id);
        } else if (shotIndex == 0) {
            set_text(slot, L"kind", "intro");
            code(blockers, "opening_take_missing",
                 "Bind an approved coherent whole-frame opening, with actor regions and two set anchors for the strict opening check.", shot.id);
        } else {
            set_text(slot, L"kind", "reaction");
            code(blockers, "reaction_take_missing",
                 "Bind a reviewed moving silent take for this slot; no actor or motion was inferred from prose.", shot.id);
        }
        slot.SetNamedValue(L"cue_indices", cueIndices);
        slot.SetNamedValue(L"required_source_cues_relative_samples", requiredMarkers);
        montage.Append(slot);
    }
    timeline.SetNamedValue(L"cues", assemblyCues);
    timeline.SetNamedValue(L"slots", montage);
    result.SetNamedValue(L"timeline", timeline);
    result.SetNamedValue(L"blockers", blockers);
    return result;
}

inline JsonObject qualify(const a::Project& project, std::wstring_view package,
                          const std::optional<std::string>& expectedReceipt,
                          const std::optional<JsonObject>& generationSettings = {}) {
    if (!a::guid(package)) a::fail("Choose the exact prepared scene package GUID, not a path or a latest selection");
    if (expectedReceipt && !a::valid_hash(*expectedReceipt))
        a::fail("Expected provenance SHA-256 must be 64 lowercase hex characters");
    auto directory = project.root / output_dir;
    const auto parentPin = a::pin_directory(directory);
    directory /= std::wstring(package);
    const auto packagePin = a::pin_directory(directory);
    const auto receiptFile = a::read_file(directory / L"provenance.json", true);
    const auto receiptBytes = a::length(receiptFile);
    if (receiptBytes > 64 * 1024) a::fail("Prepared scene receipt is oversized");
    const auto receiptHash = a::digest(receiptFile, receiptBytes);
    if (expectedReceipt && receiptHash != *expectedReceipt) a::fail("Prepared scene receipt does not match the pinned SHA-256");
    const auto receipt = checked_json(receiptFile, 64 * 1024, "Prepared scene provenance JSON is malformed or has duplicate keys");
    const auto id = std::wstring(receipt.GetNamedString(L"package_id", L""));
    if (receipt.GetNamedString(L"schema", L"") != L"oddtake-scene-provenance" ||
        receipt.GetNamedNumber(L"version", 0) != 1 || !a::guid(id) || !a::equal(id, package) ||
        receipt.GetNamedString(L"project_id", L"") != project.id)
        a::fail("Prepared scene receipt does not belong to this package and project");
    const auto inputs = receipt.GetNamedObject(L"inputs");
    const auto outputs = receipt.GetNamedObject(L"output_sha256");
    if (outputs.Size() != 2) a::fail("A prepared scene receipt must bind exactly scene-plan.json and review.wav");
    const auto sceneHash = hash(outputs, L"scene-plan.json", "Prepared scene plan is missing a valid receipt checksum");
    const auto wavHash = hash(outputs, L"review.wav", "Prepared review WAV is missing a valid receipt checksum");
    const auto planFile = a::read_file(directory / L"scene-plan.json", true);
    const auto wavFile = a::read_file(directory / L"review.wav", true);
    const auto planBytes = a::length(planFile), wavBytes = a::length(wavFile);
    if (planBytes == 0 || planBytes > 512 * 1024 || wavBytes <= 44 || wavBytes > 44 + 2 * max_seconds * sample_rate)
        a::fail("Invalid prepared scene plan or dry review audio length");
    if (a::digest(planFile, planBytes) != sceneHash) a::fail("Prepared scene plan does not match its receipt SHA-256");
    if (a::digest(wavFile, wavBytes) != wavHash) a::fail("Prepared review WAV does not match its receipt SHA-256");

    const auto selected = inspect(project, freeze(inputs));
    if (canonical(input_manifest(selected)) != canonical(inputs))
        a::fail("Prepared receipt inputs no longer match their project asset records");
    auto audio = wav(selected);
    if (audio.size() != wavBytes || digest(audio) != wavHash)
        a::fail("Prepared review WAV does not reproduce the exact selected dry stems");
    const auto recordedScene = checked_json(planFile, 512 * 1024, "Prepared scene plan is malformed or has duplicate keys");
    const auto style = verified_style(receipt, recordedScene);
    auto reproduced = packaged(selected, wavHash);
    if (style) {
        // Recreate everything from the frozen source assets. The selected
        // look is checked against the provenance, not today's style library.
        reproduced.SetNamedValue(L"style", style);
    } else {
        // Historical packages predate visual style selection. In particular
        // do not reinterpret a legacy package as the new-scene default.
        reproduced.Remove(L"style");
        set_text(reproduced, L"scope",
            "Verified dry audio and authored worksheet only. Not a render, graph, or quality approval.");
    }
    if (canonical(reproduced) != canonical(recordedScene))
        a::fail("Prepared scene plan does not reproduce the exact selected worksheet and timing");
    auto result = plan(selected, id, receiptHash, sceneHash, wavHash, expectedReceipt.has_value());
    if (style) result.SetNamedValue(L"style", style);
    if (generationSettings) {
        namespace settings = oddtake::render_settings;
        const auto request = strict(*generationSettings);
        const auto prepared = strict(recordedScene);
        const auto locked = settings::bind_prepared_style(settings::parse(request), prepared, request.has("style"));
        const auto technical = settings::plan(locked, settings::from_prepared(prepared));
        result.SetNamedValue(L"generation_settings", JsonObject::Parse(winrt::to_hstring(oddtake::dump(technical))));
        result.SetNamedValue(L"shot_schedule", schedule::schedule(result, locked));
    }
    return result;
}
} // namespace oddtake::scene_preparation::film
