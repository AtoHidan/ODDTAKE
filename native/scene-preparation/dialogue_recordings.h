#pragma once

// Add *recorded* dialogue to a staged script. All cue/shot ranges come
// from explicit measured input, never a writer estimate or WAV duration.
#include "dialogue_draft.h"

namespace oddtake::scene_preparation::recordings {
inline constexpr wchar_t directory[] = L"recorded-drafts";
inline constexpr wchar_t worksheet_name[] = L"worksheet.json";
inline constexpr wchar_t receipt_name[] = L"recordings.json";
inline constexpr int missing = 3;
inline constexpr U64 fps = 24;
inline constexpr U64 samples_per_frame = sample_rate / fps;
inline constexpr U64 source_limit = 256 * 1024;

struct Actor { std::wstring token, id, name, stem; };
struct Turn { std::wstring speaker, words; size_t actor; };
struct Source {
    std::wstring id, title, words;
    std::string hash;
    std::vector<unsigned char> original;
    std::vector<Turn> turns;
    std::vector<Actor> actors;
    std::optional<draft::NamedCast> named;
    a::Handle pinned;
    std::wstring silent_listener; // Trusted only after validating the exact authored Stage.
};

inline Source open(const a::Project& project, std::wstring_view id) {
    if (!a::guid(id)) a::fail("Select a staged Production draft ID");
    const auto parent = project.root / draft::directory;
    const auto folder = parent / fs::path(id);
    const auto parent_pin = a::pin_directory(parent);
    const auto folder_pin = a::pin_directory(folder);
    const auto metadata = a::read_file(folder / draft::draft_name, true);
    const auto saved = film::checked_json(metadata, source_limit, "Malformed staged Production draft metadata");
    if (saved.GetNamedString(L"schema", L"") != L"oddtake-production-draft" ||
        saved.GetNamedNumber(L"version", 0) != 1 || saved.GetNamedString(L"status", L"") != L"draft-staged" ||
        !a::equal(saved.GetNamedString(L"project_id", L""), project.id) ||
        !a::equal(saved.GetNamedString(L"draft_id", L""), id) ||
        saved.GetNamedBoolean(L"approved", true) || saved.GetNamedBoolean(L"ready", true))
        a::fail("The staged Production draft does not belong to this project or is not an unapproved draft");
    const auto version = saved.GetNamedNumber(L"source_version", 1);
    Source out;
    if (version == 2) {
        out.named.emplace(project, saved);
        for (const auto& member : out.named->selected) {
            auto token = member.id;
            for (auto& ch : token) if (ch >= L'A' && ch <= L'F') ch += L'a' - L'A';
            out.actors.push_back({token, member.id, member.name, token + L" - recorded dialogue.wav"});
        }
    } else if (version == 1) {
        out.actors = {{L"leon", L"leon", L"Leon", L"Leon - recorded dialogue.wav"},
                      {L"mara", L"mara", L"Mara", L"Mara - recorded dialogue.wav"}};
    } else {
        a::fail("Unsupported staged dialogue draft version");
    }
    out.id = std::wstring(saved.GetNamedString(L"draft_id"));
    out.title = field(saved, L"title", 100, "Use a draft title of 100 characters or fewer for a production worksheet");
    out.pinned = a::read_file(folder / draft::dialogue_name, true);
    out.words = a::text(out.pinned, source_limit);
    out.hash = a::digest(out.pinned, a::length(out.pinned));
    out.original.resize(static_cast<size_t>(a::length(out.pinned)));
    a::seek(out.pinned, 0);
    a::read_exact(out.pinned, out.original);
    std::set<size_t> seen;
    for (size_t cursor = 0; cursor < out.words.size();) {
        const auto end = out.words.find(L'\n', cursor);
        auto line = std::wstring_view(out.words).substr(cursor, end - cursor);
        cursor = end == std::wstring::npos ? out.words.size() : end + 1;
        if (line.ends_with(L'\r')) line.remove_suffix(1);
        if (line.empty()) continue;
        const auto separator = line.find(L": ");
        const auto name = line.substr(0, separator);
        const auto actor = std::find_if(out.actors.begin(), out.actors.end(),
                                       [&](const Actor& candidate) { return candidate.name == name; });
        if (separator == std::wstring_view::npos || actor == out.actors.end() ||
            !draft::clean_line(line.substr(separator + 2), 500)) {
            if (out.named) a::fail("Use one exact selected Cast name and spoken line per turn, without visual directions");
            a::fail("Use one Leon: or Mara: line per turn in the staged script, without visual directions");
        }
        const auto index = static_cast<size_t>(actor - out.actors.begin());
        seen.insert(index);
        out.turns.push_back({actor->name, std::wstring(line.substr(separator + 2)), index});
        if (out.turns.size() > 128) a::fail("The staged script has too many dialogue turns");
    }
    // A listener can be visible without being assigned a dummy recording.
    bool listener = false;
    if (saved.HasKey(L"voice_cues")) {
        if (!out.named || winrt::to_string(saved.GetNamedString(L"initial_script_sha256")) != out.hash)
            a::fail("Stage this script again to use edited lines with voice timing");
        const auto bindings = saved.GetNamedArray(L"initial_turn_bindings");
        const auto cues = draft::voice_cues(saved, bindings);
        if (cues.size() != out.turns.size()) a::fail("Voice cue count changed");
        for (uint32_t i = 0; i < bindings.Size(); ++i)
            if (bindings.GetObjectAt(i).GetNamedString(L"speaker_id") != out.actors[out.turns[i].actor].id)
                a::fail("Voice cue speaker changed");
        listener = saved.GetNamedString(L"source_kind", L"") == L"authored-dialogue" &&
                   out.actors.size() == 2 && seen.size() == 1 && draft::directed_listener(cues);
    }
    if (listener) {
        const auto missing = seen.contains(0) ? 1u : 0u; // Exactly one of two selected actors spoke.
        out.silent_listener = out.actors[missing].token;
    }
    if (seen.size() != out.actors.size() && !listener) {
        if (out.named) a::fail("Named recording needs at least one spoken turn for every selected Cast member");
        a::fail("The staged script needs both Leon and Mara");
    }
    return out;
}

inline JsonObject report(const a::Project& project, const Source& source) {
    JsonObject result;
    set_text(result, L"schema", "oddtake-production-dialogue-recordings");
    set_number(result, L"version", 1);
    a::json_string(result, L"project_id", project.id);
    a::json_string(result, L"draft_id", source.id);
    a::json_string(result, L"title", source.title);
    set_text(result, L"script_sha256", source.hash);
    set_number(result, L"turn_count", source.turns.size());
    result.SetNamedValue(L"approved", JsonValue::CreateBooleanValue(false));
    result.SetNamedValue(L"ready", JsonValue::CreateBooleanValue(false));
    result.SetNamedValue(L"speaker_and_words_audibly_verified", JsonValue::CreateBooleanValue(false));
    return result;
}

inline JsonObject missing_report(const a::Project& project, const Source& source) {
    auto result = report(project, source);
    if (source.named)
        a::fail("Named drafts use complete per-turn WAVs; use check-turn-recordings or publish-turn-recordings");
    set_text(result, L"status", "missing-measured-recordings");
    set_text(result, L"detail", "Import real Leon and Mara dry stems and a measured marker manifest bound to this exact script. Estimates cannot supply recording marks.");
    JsonArray turns;
    for (size_t i = 0; i < source.turns.size(); ++i) {
        JsonObject row;
        set_number(row, L"turn_index", i + 1);
        a::json_string(row, L"speaker", source.turns[i].speaker);
        turns.Append(row);
    }
    result.SetNamedValue(L"needed_turns", turns);
    return result;
}

inline std::wstring cast_id(std::wstring_view value) {
    if (value == L"Leon") return L"leon";
    if (value == L"Mara") return L"mara";
    a::fail("Unknown draft speaker");
}

inline void describe_format(const JsonObject& worksheet, U64 frames) {
    JsonObject format, audio;
    const auto seconds = JsonValue::CreateNumberValue(static_cast<double>(frames) / fps);
    format.SetNamedValue(L"duration_seconds", seconds);
    set_number(format, L"frame_rate", fps);
    set_number(format, L"frame_count", frames);
    set_text(format, L"frame_ranges", "start inclusive, end exclusive");
    set_text(audio, L"codec", "PCM16");
    set_number(audio, L"channels", 1);
    set_number(audio, L"sample_rate_hz", sample_rate);
    set_number(audio, L"all_tracks_start_at_seconds", 0);
    audio.SetNamedValue(L"expected_track_seconds", seconds);
    set_text(audio, L"sample_ranges", "start inclusive, end exclusive");
    format.SetNamedValue(L"audio", audio);
    worksheet.SetNamedValue(L"format", format);
}

struct Verified { JsonObject worksheet, summary; };
inline Verified check(const a::Project& project, const Source& source, const std::string& manifest_id) {
    if (source.named)
        a::fail("Named drafts use complete per-turn WAVs; use check-turn-recordings or publish-turn-recordings");
    if (!a::valid_hash(manifest_id)) a::fail("Select an exact imported recording-alignment SHA-256");
    const auto storage = project.root / L"assets";
    const auto pinned = a::pin_directory(storage);
    const auto assets = a::records(project, storage / L"catalog.json", false);
    const auto& choice = select(assets, {}, &manifest_id, L".json");
    const auto input = read_selected(project, choice, source_limit);
    const auto markers = film::checked_json(input, source_limit, "Malformed or duplicate recording-alignment JSON");
    if (markers.GetNamedString(L"schema", L"") != L"oddtake-dialogue-recording-alignment" ||
        markers.GetNamedNumber(L"version", 0) != 1 ||
        !a::equal(markers.GetNamedString(L"project_id", L""), project.id) ||
        !a::equal(markers.GetNamedString(L"draft_id", L""), source.id) ||
        !draft::known_fields(markers, {L"schema", L"version", L"project_id", L"draft_id", L"script_sha256",
                                      L"frame_rate", L"sample_rate_hz", L"frame_count", L"scene", L"shots",
                                      L"cast_wavs", L"turns"}))
        a::fail("Select measured recording markers for this exact project and staged draft");
    if (film::hash(markers, L"script_sha256", "Invalid aligned script hash") != source.hash)
        a::fail("The staged dialogue changed after recording alignment; use matching recordings and markers");
    if (markers.GetNamedNumber(L"frame_rate", 0) != fps || markers.GetNamedNumber(L"sample_rate_hz", 0) != sample_rate)
        a::fail("Measured recording markers must be for the existing 24 fps and 24 kHz timeline");
    const auto frame_count = integer(markers.GetNamedNumber(L"frame_count"), 1, max_seconds * fps,
                                     "Invalid measured scene frame count");
    const auto scene = markers.GetNamedObject(L"scene");
    if (!draft::known_fields(scene, {L"setting", L"visual_reveal"})) a::fail("Invalid measured scene metadata");
    (void)field(scene, L"setting", 2000, "Provide the recorded scene's setting");
    auto shots = markers.GetNamedArray(L"shots");
    for (const auto& value : shots)
        if (!draft::known_fields(value.GetObject(), {L"id", L"frames", L"camera", L"action"}))
            a::fail("Provide exact authored shot IDs, frame spans, camera and action");

    Verified result;
    auto& worksheet = result.worksheet;
    set_text(worksheet, L"schema", "oddtake-production-worksheet");
    set_number(worksheet, L"version", 1);
    a::json_string(worksheet, L"title", source.title);
    a::json_string(worksheet, L"script_asset", draft::dialogue_name);
    worksheet.SetNamedValue(L"scene", scene);
    worksheet.SetNamedValue(L"shots", shots);
    describe_format(worksheet, frame_count);

    Prepared parsed;
    parse_format(worksheet, parsed);
    parse_shots(worksheet, parsed);
    const auto recordings = markers.GetNamedObject(L"cast_wavs");
    if (!draft::known_fields(recordings, {L"leon", L"mara"}) || recordings.Size() != 2)
        a::fail("Explicitly select one measured dry WAV for Leon and one for Mara");
    JsonArray cast;
    JsonObject pins;
    std::set<std::string> unique;
    for (const auto* who : {L"Leon", L"Mara"}) {
        const auto id = cast_id(who);
        const auto hash = film::hash(recordings, id.c_str(), "A cast recording must be an imported WAV SHA-256");
        if (!unique.insert(hash).second) a::fail("Leon and Mara need distinct imported dry WAVs");
        const auto& asset = select(assets, {}, &hash, L".wav");
        const auto file = read_selected(project, asset, parsed.samples * 2 + 64 * 1024);
        parsed.tracks.emplace_back(id, Track{asset, read_pcm(file, parsed.samples)});
        JsonObject actor;
        a::json_string(actor, L"id", id);
        a::json_string(actor, L"display_name", who);
        a::json_string(actor, L"track", asset.name);
        cast.Append(actor);
        pins.SetNamedValue(id, describe(asset));
    }
    worksheet.SetNamedValue(L"cast", cast);

    const auto times = markers.GetNamedArray(L"turns");
    if (times.Size() != source.turns.size()) a::fail("Provide exactly one measured marker pair per staged dialogue turn");
    JsonArray cues;
    for (uint32_t i = 0; i < times.Size(); ++i) {
        const auto marker = times.GetObjectAt(i);
        const auto& turn = source.turns[i];
        const auto speaker = cast_id(turn.speaker);
        if (!draft::known_fields(marker, {L"turn_index", L"speaker", L"dry_audio_sample_range"}) ||
            integer(marker.GetNamedNumber(L"turn_index"), 1, times.Size(), "Invalid measured turn index") != U64{i} + 1 ||
            marker.GetNamedString(L"speaker", L"") != speaker)
            a::fail("Measured markers must match the order and exact speaker of each staged turn");
        const auto span = range(marker, L"dry_audio_sample_range", parsed.samples, "Invalid measured dialogue sample span");
        const auto shot = std::find_if(parsed.shots.begin(), parsed.shots.end(), [&](const Shot& row) {
            return span.begin >= row.frames.begin * samples_per_frame && span.end <= row.frames.end * samples_per_frame;
        });
        if (shot == parsed.shots.end()) a::fail("A measured dialogue turn crosses an authored shot boundary");
        JsonObject cue;
        a::json_string(cue, L"id", L"line-" + std::to_wstring(i + 1));
        a::json_string(cue, L"speaker", speaker);
        a::json_string(cue, L"camera", shot->id);
        a::json_string(cue, L"words", turn.words);
        cue.SetNamedValue(L"dry_audio_sample_range", film::interval(span.begin, span.end));
        cue.SetNamedValue(L"start_seconds", JsonValue::CreateNumberValue(static_cast<double>(span.begin) / sample_rate));
        cue.SetNamedValue(L"end_seconds", JsonValue::CreateNumberValue(static_cast<double>(span.end) / sample_rate));
        cues.Append(cue);
    }
    worksheet.SetNamedValue(L"dialogue", cues);
    parse_dialogue(worksheet, parsed, source.words);
    mix(parsed);
    if (scene.HasKey(L"visual_reveal")) {
        const auto reveal = scene.GetNamedObject(L"visual_reveal");
        if (!draft::known_fields(reveal, {L"prop", L"legible_lines"})) a::fail("Invalid supplied visual reveal metadata");
        parsed.authored = worksheet;
        JsonArray problems;
        (void)film::evidence(parsed, shots, problems);
        // Pixel evidence remains outside this recording verification.
    }
    if (bytes(worksheet).size() > source_limit) a::fail("Generated worksheet exceeds the scene preparation size limit");

    auto summary = report(project, source);
    set_text(summary, L"status", "recordings-verified");
    set_text(summary, L"alignment_sha256", choice.sha256);
    summary.SetNamedValue(L"timing_and_pcm_verified", JsonValue::CreateBooleanValue(true));
    summary.SetNamedValue(L"cast_wavs", pins);
    set_number(summary, L"frame_rate", parsed.fps);
    set_number(summary, L"frame_count", parsed.frames);
    set_number(summary, L"sample_rate_hz", sample_rate);
    set_number(summary, L"sample_count", parsed.samples);
    set_number(summary, L"shot_count", parsed.shots.size());
    set_number(summary, L"pcm_peak", parsed.peak);
    set_text(summary, L"scope", "Verified measured ranges, labeled project WAV assignments and PCM. No audible identity, words, performance, pictures or approval were inferred.");
    result.summary = summary;
    return result;
}

struct Staging {
    fs::path path;
    bool published = false;
    explicit Staging(const fs::path& parent) : path(parent / (L".pending-" + a::token())) {
        if (!CreateDirectoryW(a::native(path).c_str(), nullptr)) a::fail("Could not reserve recorded draft storage");
    }
    Staging(const Staging&) = delete;
    Staging& operator=(const Staging&) = delete;
    ~Staging() {
        if (!published) {
            for (const auto* leaf : {worksheet_name, draft::dialogue_name, receipt_name})
                DeleteFileW(a::native(path / leaf).c_str());
            RemoveDirectoryW(a::native(path).c_str());
        }
    }
    void commit(const fs::path& target) {
        if (!MoveFileExW(a::native(path).c_str(), a::native(target).c_str(), MOVEFILE_WRITE_THROUGH))
            a::fail("Could not publish recorded scene inputs; nothing was replaced");
        published = true;
    }
};

inline JsonObject publish(const a::Project& project, Source& source, const std::string& alignment) {
    // The pinned current script stays locked for reading through fresh validation and publication.
    const auto checked = check(project, source, alignment);
    auto worksheet = bytes(checked.worksheet);
    a::headroom(project.root, worksheet.size() + source.original.size() + 64 * 1024);
    const auto parent = project.root / directory;
    if (!CreateDirectoryW(a::native(parent).c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
        a::fail("Could not create project-owned recording input storage");
    const auto pinned = a::pin_directory(parent);
    Staging staging(parent);
    auto stage_pin = a::pin_directory(staging.path);
    const auto id = a::token();
    const auto path = fs::path(directory) / id;
    auto result = checked.summary;
    set_text(result, L"status", "recorded-inputs-published");
    a::json_string(result, L"input_id", id);
    a::json_string(result, L"worksheet_path", (path / worksheet_name).generic_wstring());
    a::json_string(result, L"script_path", (path / draft::dialogue_name).generic_wstring());
    a::json_string(result, L"receipt_path", (path / receipt_name).generic_wstring());
    set_text(result, L"worksheet_sha256", publish_file(staging.path, worksheet_name, worksheet));
    if (publish_file(staging.path, draft::dialogue_name, source.original) != source.hash)
        a::fail("Staged recorded script no longer matches the original hash");
    auto receipt = bytes(result);
    (void)publish_file(staging.path, receipt_name, receipt);
    stage_pin.reset();
    staging.commit(project.root / path);
    return result;
}
} // namespace oddtake::scene_preparation::recordings
