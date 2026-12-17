#pragma once

// A saved writing-only result is not a production worksheet. Carry editable
// material into a named project without inventing timecode, voices or approval.
#include "named_dialogue_scope.h"

namespace oddtake::scene_preparation::draft {
inline constexpr wchar_t directory[] = L"production-drafts";
inline constexpr wchar_t dialogue_name[] = L"dialogue.txt";
inline constexpr wchar_t visual_name[] = L"visual-notes.json";
inline constexpr wchar_t draft_name[] = L"draft.json";
inline constexpr U64 timing_limit_ms = 24 * 60 * 60 * 1000;

inline bool clean_line(std::wstring_view text, size_t max, bool multiline = false) {
    return !text.empty() && text.size() <= max &&
           text.find_first_not_of(L" \t\r\n\u00a0\u2028\u2029") != std::wstring_view::npos &&
           std::none_of(text.begin(), text.end(), [multiline](wchar_t c) {
               return (c < 32 && !(multiline && (c == L'\t' || c == L'\r' || c == L'\n'))) ||
                      c == 127 || (!multiline && (c == 0x85 || c == 0x2028 || c == 0x2029));
           });
}
inline bool supported_cast(std::wstring_view who) {
    return who == L"Leon" || who == L"Mara";
}
inline bool known_fields(const JsonObject& obj, std::initializer_list<std::wstring_view> allowed) {
    for (const auto& member : obj) {
        const auto name = member.Key();
        const auto key = std::wstring_view(name);
        if (std::find(allowed.begin(), allowed.end(), key) == allowed.end()) return false;
    }
    return true;
}
// Requested placement on the program clock. Not a recording measurement,
// frame offset or an estimate. End is determined by the unmodified WAV.
struct VoiceCue {
    std::optional<int> start_ms;
    std::wstring coverage;
    bool operator==(const VoiceCue&) const = default;
};
using VoiceCues = std::vector<VoiceCue>;
inline constexpr std::wstring_view coverage_keys[] = {
    L"", L"visible", L"back", L"over_shoulder", L"reaction", L"offscreen", L"uncertain", L"insert"
};
inline VoiceCues voice_cues(const JsonObject& doc, const JsonArray& bindings) {
    if (!doc.HasKey(L"voice_cues")) return {};
    constexpr auto invalid = "Voice times must match the saved lines and speakers. Check each start time.";
    const auto plan = doc.GetNamedObject(L"voice_cues");
    const auto turns = plan.GetNamedArray(L"turns");
    if (plan.GetNamedNumber(L"version") != 1 || plan.Size() != 2 || !turns.Size() ||
        turns.Size() > 128 || turns.Size() != bindings.Size()) a::fail(invalid);
    VoiceCues cues;
    int last = -1;
    for (uint32_t i = 0; i < turns.Size(); ++i) {
        const auto row = turns.GetObjectAt(i), bound = bindings.GetObjectAt(i);
        if (!known_fields(row, {L"turn_index", L"speaker_id", L"start_ms", L"coverage"}) ||
            row.GetNamedNumber(L"turn_index") != i + 1 || bound.GetNamedNumber(L"turn_index") != i + 1 ||
            row.GetNamedString(L"speaker_id") != bound.GetNamedString(L"speaker_id")) a::fail(invalid);
        VoiceCue cue;
        if (row.GetNamedValue(L"start_ms").ValueType() != JsonValueType::Null) {
            cue.start_ms = int(integer(row.GetNamedNumber(L"start_ms"), 0, timing_limit_ms - 1, invalid));
            if (*cue.start_ms <= last) a::fail("Voice starts must follow the script. Move the later line or use Auto.");
            last = *cue.start_ms;
        }
        if (row.HasKey(L"coverage")) {
            cue.coverage = row.GetNamedString(L"coverage");
            if (cue.coverage.empty() || std::find(std::begin(coverage_keys), std::end(coverage_keys),
                cue.coverage) == std::end(coverage_keys)) a::fail(invalid);
        }
        cues.push_back(std::move(cue));
    }
    return cues;
}
inline bool needs_frame(std::wstring_view key){
    return key==L"back"||key==L"over_shoulder"||key==L"offscreen"||key==L"insert";
}
inline bool directed_listener(const VoiceCues& cues) {
    return std::any_of(cues.begin(), cues.end(), [](const auto& cue){return !cue.coverage.empty();});
}
inline JsonArray visual_notes(const JsonArray& raw, size_t turns, const NamedCast* named = nullptr) {
    JsonArray out;
    if (raw.Size() > 128) a::fail("A saved dialogue draft has too many visual notes");
    for (const auto& entry : raw) {
        const auto note = entry.GetObject();
        constexpr auto invalid = "Invalid saved visual note; it must reference an existing dialogue line";
        if (!known_fields(note, {L"framing", L"action", L"subjects", L"before_turn", L"at_turn",
                                 L"after_turn", L"hold_seconds", L"subject_ids"}) || (!named && note.HasKey(L"subject_ids")))
            a::fail(invalid);
        const auto framing = std::wstring(note.GetNamedString(L"framing"));
        if (!clean_line(framing, 100)) a::fail(invalid);
        unsigned positions = 0;
        for (const auto* key : {L"before_turn", L"at_turn", L"after_turn"})
            if (note.HasKey(key)) {
                (void)integer(note.GetNamedNumber(key), 1, turns, invalid);
                ++positions;
            }
        if (positions != 1) a::fail(invalid);
        if (note.HasKey(L"action") && !clean_line(note.GetNamedString(L"action"), 4000, true)) a::fail(invalid);
        if (named && note.HasKey(L"subjects")) {
            const auto subjects = note.GetNamedArray(L"subjects");
            const auto ids = note.GetNamedArray(L"subject_ids");
            if (!subjects.Size() || subjects.Size() != ids.Size() || subjects.Size() > named->selected.size())
                a::fail(invalid);
            std::set<size_t> seen;
            for (uint32_t i = 0; i < subjects.Size(); ++i)
                if (!seen.insert(named->index(ids.GetStringAt(i), subjects.GetStringAt(i))).second) a::fail(invalid);
        } else if (note.HasKey(L"subjects")) {
            const auto subjects = note.GetNamedArray(L"subjects");
            if (subjects.Size() > 2) a::fail(invalid);
            for (const auto& who : subjects)
                if (!supported_cast(who.GetString())) a::fail(invalid);
        } else if (note.HasKey(L"subject_ids")) {
            a::fail(invalid);
        }
        if (note.HasKey(L"hold_seconds")) {
            const auto hold = note.GetNamedNumber(L"hold_seconds");
            if (!std::isfinite(hold) || hold < 0 || hold > 60) a::fail(invalid);
        }
        out.Append(entry);
    }
    return out;
}

inline std::wstring named_framing(size_t count) {
    return count == 1 ? L"single" : count == 2 ? L"two_shot" : L"group_shot";
}
inline std::wstring reaction_framing(size_t count) {
    return count == 1 ? L"solo_reaction" : L"listener_reaction";
}

inline void validate_named_anchors(const JsonArray& notes, const NamedCast& cast, size_t turns,
                                   std::wstring_view last_speaker_id) {
    constexpr auto invalid = "Named draft shots must preserve opening, reveal, return and final reaction";
    if (notes.Size() != 4) a::fail(invalid);
    const auto opening = notes.GetObjectAt(0), insert = notes.GetObjectAt(1),
               return_shot = notes.GetObjectAt(2), reaction = notes.GetObjectAt(3);
    const auto open_frame = named_framing(cast.selected.size());
    const auto reaction_frame = reaction_framing(cast.selected.size());
    const auto reveal = integer(insert.GetNamedNumber(L"before_turn", 0), 3, turns, invalid);
    if (opening.GetNamedString(L"framing") != open_frame || opening.GetNamedNumber(L"before_turn", 0) != 1 ||
        insert.GetNamedString(L"framing") != L"evidence_insert" || insert.HasKey(L"subjects") ||
        return_shot.GetNamedString(L"framing") != L"return_to_" + open_frame ||
        return_shot.GetNamedNumber(L"at_turn", 0) != static_cast<double>(reveal) ||
        reaction.GetNamedString(L"framing") != reaction_frame ||
        reaction.GetNamedNumber(L"after_turn", 0) != static_cast<double>(turns) ||
        !opening.HasKey(L"action") || !insert.HasKey(L"action") || !reaction.HasKey(L"action"))
        a::fail(invalid);
    for (const auto& row : {opening, return_shot}) {
        const auto ids = row.GetNamedArray(L"subject_ids");
        if (ids.Size() != cast.selected.size()) a::fail(invalid);
        for (uint32_t i = 0; i < ids.Size(); ++i)
            if (ids.GetStringAt(i) != cast.selected[i].id) a::fail(invalid);
    }
    const auto listener = reaction.GetNamedArray(L"subject_ids");
    if (listener.Size() != 1 || (cast.selected.size() > 1 && listener.GetStringAt(0) == last_speaker_id))
        a::fail(invalid);
}

inline void validate_timing(const JsonObject& timing, double seconds, size_t turn_count, const JsonArray& anchors,
                            size_t named_count = 0) {
    constexpr auto invalid = "Saved dialogue estimates must match the text-only turn order and visual holds";
    const auto ms = [&](const JsonObject& row, const wchar_t* key) {
        return integer(row.GetNamedNumber(key), 0, timing_limit_ms, invalid);
    };
    if (timing.GetNamedNumber(L"version") != 1 || timing.GetNamedString(L"basis") != L"text-only" ||
        !known_fields(timing, {L"version", L"basis", L"estimated_duration_ms", L"estimated_trailing_hold_ms", L"turns"}))
        a::fail(invalid);
    const auto rows = timing.GetNamedArray(L"turns");
    const auto duration = ms(timing, L"estimated_duration_ms"), tail = ms(timing, L"estimated_trailing_hold_ms");
    if (rows.Size() != turn_count || std::abs(static_cast<double>(duration) / 1000 - seconds) > 0.005001) a::fail(invalid);
    U64 prior_end = 0, evidence_turn = 0, evidence_ms = 0, opening_ms = 0;
    bool final_hold = false;
    const auto opening_frame = named_count ? named_framing(named_count) : L"two_shot";
    const auto reaction_frame = reaction_framing(named_count);
    for (const auto& value : anchors) {
        const auto note = value.GetObject();
        const auto frame = note.GetNamedString(L"framing");
        if (frame == L"evidence_insert") {
            if (evidence_turn) a::fail(invalid);
            evidence_turn = integer(note.GetNamedNumber(L"before_turn"), 1, turn_count, invalid);
            evidence_ms = static_cast<U64>(std::llround(note.GetNamedNumber(L"hold_seconds") * 1000));
        } else if (frame == reaction_frame) {
            if (final_hold || note.GetNamedNumber(L"after_turn") != static_cast<double>(turn_count) ||
                std::llround(note.GetNamedNumber(L"hold_seconds") * 1000) != static_cast<long long>(tail)) a::fail(invalid);
            final_hold = true;
        } else if (frame == opening_frame && note.GetNamedNumber(L"before_turn", 0) == 1) {
            if (opening_ms) a::fail(invalid);
            opening_ms = static_cast<U64>(std::llround(note.GetNamedNumber(L"hold_seconds") * 1000));
        }
    }
    if (!final_hold || !evidence_turn || !evidence_ms || !opening_ms) a::fail(invalid);
    for (uint32_t i = 0; i < rows.Size(); ++i) {
        const auto row = rows.GetObjectAt(i);
        if (!known_fields(row, {L"turn_index", L"estimated_start_ms", L"estimated_end_ms",
                               L"estimated_pause_before_ms", L"pause_reasons"}) ||
            integer(row.GetNamedNumber(L"turn_index"), 1, turn_count, invalid) != U64{i} + 1) a::fail(invalid);
        const auto start = ms(row, L"estimated_start_ms"), end = ms(row, L"estimated_end_ms");
        const auto pause = ms(row, L"estimated_pause_before_ms");
        if (start < prior_end || start >= end || end > duration || start - prior_end != pause) a::fail(invalid);
        const auto reasons = row.GetNamedArray(L"pause_reasons");
        bool reveal = U64{i} + 1 == evidence_turn;
        if (reasons.Size() != (reveal ? 2u : 1u)) a::fail(invalid);
        const auto first = reasons.GetStringAt(0);
        if ((i == 0 && (first != L"opening" || pause != opening_ms + (reveal ? evidence_ms : 0))) ||
            (i > 0 && first != L"thought" && first != L"continuation" && first != L"quick-reply" &&
             first != L"answer-beat" && first != L"turn") ||
            (reveal && (reasons.GetStringAt(1) != L"evidence-insert" || pause < evidence_ms))) a::fail(invalid);
        prior_end = end;
    }
    if (prior_end + tail != duration) a::fail(invalid);
}

struct Staging {
    fs::path path;
    bool published = false;
    explicit Staging(const fs::path& parent) : path(parent / (L".pending-" + a::token())) {
        if (!CreateDirectoryW(a::native(path).c_str(), nullptr)) a::fail("Could not reserve draft storage");
    }
    Staging(const Staging&) = delete;
    Staging& operator=(const Staging&) = delete;
    ~Staging() {
        if (!published) {
            for (const auto* leaf : {dialogue_name, visual_name, draft_name})
                DeleteFileW(a::native(path / leaf).c_str());
            RemoveDirectoryW(a::native(path).c_str());
        }
    }
    void commit(const fs::path& target) {
        if (!MoveFileExW(a::native(path).c_str(), a::native(target).c_str(), MOVEFILE_WRITE_THROUGH))
            a::fail("Could not publish a fresh Production draft; nothing was replaced");
        published = true;
    }
};

inline JsonObject stage(const a::Project& project, const fs::path& source) {
    const auto input = a::local_path(source, false);
    if (!a::equal(input.extension().native(), L".json")) a::fail("Choose the saved Dialogue draft JSON");
    const auto sourceParents = a::pin_chain(input.parent_path());
    const auto file = a::read_file(input, true);
    const auto doc = film::checked_json(file, 1024 * 1024, "Not a saved Dialogue draft JSON");
    const auto version = doc.GetNamedNumber(L"version", 0);
    const bool manual = doc.GetNamedString(L"schema", L"") == L"oddtake-authored-dialogue";
    if (manual) {
        if (version != 1 || !known_fields(doc, {L"schema", L"version", L"title", L"turns", L"project_id", L"cast", L"voice_cues"}))
            a::fail("Choose authored dialogue with an exact project Cast and ordered turns, without shot notes or approval");
    } else if ((version != 1 && version != 2) || doc.GetNamedString(L"status", L"") != L"draft" ||
        !doc.HasKey(L"approved") || doc.GetNamedBoolean(L"approved") ||
        doc.GetNamedArray(L"issues").Size() ||
        !known_fields(doc, {L"version", L"status", L"approved", L"title", L"turns", L"issues", L"estimated_seconds",
                            L"words", L"shots", L"run_id", L"requested_seconds", L"estimated_timing",
                            L"project_id", L"cast", L"scene_brief", L"voice_cues"}) ||
        (version == 1 && (doc.HasKey(L"project_id") || doc.HasKey(L"cast"))) ||
        (version == 2 && (!doc.HasKey(L"project_id") || !doc.HasKey(L"cast") || !doc.HasKey(L"estimated_timing"))))
        a::fail("Choose an unapproved, reviewable Dialogue v1 or named v2 draft, not a worksheet or prepared scene");
    std::optional<NamedCast> named;
    if (manual || version == 2) named.emplace(project, doc);
    const auto title = std::wstring(doc.GetNamedString(L"title"));
    const auto turns = doc.GetNamedArray(L"turns");
    const auto estimated = manual ? 0.0 : doc.GetNamedNumber(L"estimated_seconds");
    if (!clean_line(title, manual ? 100 : 240) || turns.Size() < (manual ? 1 : named ? named->selected.size() : 2) ||
        turns.Size() > (manual ? 24u : 128u) || (!manual &&
        (!std::isfinite(estimated) || estimated <= 0 || estimated > static_cast<double>(timing_limit_ms) / 1000)))
        a::fail("Saved Dialogue draft title, turns or text estimate is invalid");
    std::wstring script;
    bool leon = false, mara = false;
    JsonArray speaker_bindings;
    std::set<size_t> seen;
    std::wstring last_speaker_id;
    for (const auto& value : turns) {
        const auto turn = value.GetObject();
        const auto speaker = std::wstring(turn.GetNamedString(L"speaker"));
        const auto line = std::wstring(turn.GetNamedString(L"say"));
        if (named) {
            if (!known_fields(turn, {L"speaker", L"speaker_id", L"say"}) || !clean_line(line, manual ? 500 : 4000))
                a::fail("Named Dialogue draft needs single-line spoken text from the selected project Cast");
            last_speaker_id = std::wstring(turn.GetNamedString(L"speaker_id"));
            seen.insert(named->index(last_speaker_id, speaker));
            JsonObject binding;
            set_number(binding, L"turn_index", U64{speaker_bindings.Size()} + 1);
            a::json_string(binding, L"speaker_id", last_speaker_id);
            speaker_bindings.Append(binding);
        } else {
            if (!known_fields(turn, {L"speaker", L"say"}) || !supported_cast(speaker) || !clean_line(line, 4000))
                a::fail("Saved Dialogue draft needs single-line spoken text from Leon or Mara");
            leon |= speaker == L"Leon"; mara |= speaker == L"Mara";
        }
        script += speaker + L": " + line + L"\n";
    }
    bool listener = false;
    if (doc.HasKey(L"voice_cues")) {
        if (!named) a::fail("Use a named project to save voice timing.");
        const auto cues = voice_cues(doc, speaker_bindings);
        listener = manual && named->selected.size() == 2 && seen.size() == 1 && directed_listener(cues);
    }
    if (named ? seen.size() != named->selected.size() && !listener : !leon || !mara)
        a::fail("The saved Dialogue draft needs every established speaker");
    const auto notes = manual ? JsonArray{} : visual_notes(doc.GetNamedArray(L"shots"), turns.Size(), named ? &*named : nullptr);
    if (named && !manual) validate_named_anchors(notes, *named, turns.Size(), last_speaker_id);
    const auto utf8 = winrt::to_string(winrt::hstring(script));
    if (utf8.size() > 256 * 1024) a::fail("Staged Script TXT is too large for Prepare scene");
    const auto id = a::token();
    const auto relative = fs::path(directory) / id;
    JsonObject result, separate;
    set_text(result, L"schema", "oddtake-production-draft");
    set_number(result, L"version", 1);
    set_text(result, L"status", "draft-staged");
    result.SetNamedValue(L"approved", JsonValue::CreateBooleanValue(false));
    result.SetNamedValue(L"ready", JsonValue::CreateBooleanValue(false));
    set_text(result, L"scope", "Editable planning only. No audio, measured timings, verified cast voice binding or approved cut.");
    a::json_string(result, L"project_id", project.id);
    a::json_string(result, L"draft_id", id);
    a::json_string(result, L"draft_path", relative.generic_wstring());
    a::json_string(result, L"title", title);
    a::json_string(result, L"script_path", (relative / dialogue_name).generic_wstring());
    a::json_string(result, L"visual_notes_path", (relative / visual_name).generic_wstring());
    a::json_string(result, L"metadata_path", (relative / draft_name).generic_wstring());
    set_text(result, L"source_sha256", a::digest(file, a::length(file)));
    set_number(result, L"turn_count", turns.Size());
    set_number(result, L"visual_note_count", notes.Size());
    if (manual) set_text(result, L"source_kind", "authored-dialogue");
    else result.SetNamedValue(L"estimated_seconds", JsonValue::CreateNumberValue(estimated));
    if (doc.HasKey(L"requested_seconds")) {
        const auto requested = integer(doc.GetNamedNumber(L"requested_seconds"), 1, timing_limit_ms / 1000,
                                       "Invalid requested duration in saved Dialogue draft");
        set_number(result, L"requested_seconds", requested);
    }
    if (doc.HasKey(L"estimated_timing")) {
        const auto timing = doc.GetNamedObject(L"estimated_timing");
        validate_timing(timing, estimated, turns.Size(), notes, named ? named->selected.size() : 0);
        result.SetNamedValue(L"estimated_timing", timing);
    }
    if (!manual && doc.HasKey(L"scene_brief")) {
        const auto brief = doc.GetNamedObject(L"scene_brief");
        const auto mode = brief.GetNamedString(L"mode", L"");
        if (version != 2 || brief.Size() != 12 || brief.GetNamedString(L"schema", L"") != L"oddtake-scene-brief" ||
            brief.GetNamedNumber(L"version", 0) != 1 || (mode != L"authored" && mode != L"automatic") ||
            !known_fields(brief, {L"schema", L"version", L"mode", L"premise", L"direction", L"scene_types",
                                  L"location", L"situation", L"action", L"background", L"inherited", L"warning"}))
            a::fail("Invalid scene brief in the saved Dialogue draft");
        const auto sceneText = [&](const wchar_t* key, size_t limit, bool multi = false) {
            const auto v = std::wstring(brief.GetNamedString(key));
            if (!v.empty() && !clean_line(v, limit, multi))
                a::fail("Invalid scene text in the saved Dialogue draft");
            return !v.empty();
        };
        const bool premise = sceneText(L"premise", 4000, true);
        sceneText(L"direction", 3200, true);
        const bool location = sceneText(L"location", 480), situation = sceneText(L"situation", 480);
        const bool action = sceneText(L"action", 480), background = sceneText(L"background", 480);
        if (!brief.GetNamedString(L"inherited").empty() || !brief.GetNamedString(L"warning").empty() ||
            (mode == L"automatic" ? premise || !location || !situation || !action || !background :
                                    !premise || location || situation || action || background))
            a::fail("The scene brief does not match the saved Dialogue draft's origin");
        const auto types = brief.GetNamedArray(L"scene_types");
        static constexpr std::wstring_view options[] = {L"dialogue", L"action", L"cinematic", L"montage", L"custom"};
        size_t cursor = 0;
        for (const auto& typed : types) {
            const auto kind = typed.GetString();
            while (cursor < std::size(options) && options[cursor] != std::wstring_view(kind)) ++cursor;
            if (cursor >= std::size(options)) a::fail("Invalid selected types in the saved scene brief");
            ++cursor;
        }
        // draft.json is pinned alongside the exact dialogue and Cast. Keep
        // this metadata scoped to that receipt, never inject it into spoken lines.
        result.SetNamedValue(L"scene_brief", brief);
    }
    if (doc.HasKey(L"voice_cues")) result.SetNamedValue(L"voice_cues", doc.GetNamedObject(L"voice_cues"));
    JsonArray blockers, cast;
    if (named) {
        // This is the v1 Production container, with v2 source identity as
        // extra metadata. The existing desk can still read the editable TXT.
        set_number(result, L"source_version", 2);
        result.SetNamedValue(L"cast", named->identities);
        result.SetNamedValue(L"initial_turn_bindings", speaker_bindings);
        for (const auto& actor : named->selected)
            cast.Append(JsonValue::CreateStringValue(winrt::hstring(actor.name)));
    } else {
        for (const auto* name : {L"Leon", L"Mara"}) cast.Append(JsonValue::CreateStringValue(name));
    }
    result.SetNamedValue(L"unbound_speakers", cast);
    for (const auto* code : {L"review-dialogue", L"bind-actual-cast-recordings", L"author-measured-cues-and-worksheet"})
        blockers.Append(JsonValue::CreateStringValue(code));
    result.SetNamedValue(L"next_requirements", blockers);
    set_text(separate, L"schema", "oddtake-draft-visual-notes");
    set_number(separate, L"version", 1);
    separate.SetNamedValue(L"anchors", notes);
    if (manual) set_text(separate, L"source_kind", "authored-dialogue");
    auto words = std::vector<unsigned char>(utf8.begin(), utf8.end());
    auto visual = bytes(separate);

    a::headroom(project.root, words.size() + visual.size() + 256 * 1024);
    const auto parent = project.root / directory;
    if (!CreateDirectoryW(a::native(parent).c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
        a::fail("Could not create project-owned Production draft storage");
    const auto pinned = a::pin_directory(parent);
    Staging staging(parent);
    auto pin = a::pin_directory(staging.path);
    set_text(result, L"initial_script_sha256", publish_file(staging.path, dialogue_name, words));
    set_text(result, L"initial_visual_notes_sha256", publish_file(staging.path, visual_name, visual));
    auto record = bytes(result);
    (void)publish_file(staging.path, draft_name, record);
    pin.reset();
    if (named) named->before_publish();
    staging.commit(project.root / relative);
    return result;
}
} // namespace oddtake::scene_preparation::draft
