#pragma once

// Whole per-turn recording files are the only timing reference here. Never
// substitute draft estimates, audition samples, guessed trims, or new voices.
#include "dialogue_recordings.h"

namespace oddtake::scene_preparation::turn_recordings {
inline constexpr wchar_t directory[] = L"turn-recordings";
inline constexpr U64 frame_audio = recordings::samples_per_frame;
inline constexpr U64 max_frames = max_seconds * recordings::fps;
inline constexpr U64 max_samples = max_frames * frame_audio;

inline std::vector<std::int16_t> read_full_turn(const a::Handle& file) {
    const auto length = a::length(file);
    a::wave(file, length);
    std::array<unsigned char, 8> header{};
    for (U64 at = 12; at + 8 <= length;) {
        a::seek(file, at);
        a::read_exact(file, header);
        const auto size = a::le32(header.data() + 4);
        if (a::mark(header.data(), "data")) {
            if (!size || size % 2 || size / 2 > max_samples) a::fail("Invalid full turn PCM sample count");
            return read_pcm(file, size / 2);
        }
        at += 8 + size + (size & 1);
    }
    a::fail("A recorded turn has no valid PCM data");
}

struct Silence {
    std::wstring id, camera, action;
    U64 count = 0;
};
inline std::map<U64, Silence> silences(const JsonObject& doc, size_t count) {
    const auto values = doc.GetNamedArray(L"silent_beats", JsonArray{});
    if (values.Size() > count + 1) a::fail("Use at most one explicit silent beat at each turn boundary");
    std::map<U64, Silence> result;
    for (const auto& value : values) {
        const auto row = value.GetObject();
        if (!draft::known_fields(row, {L"after_turn", L"frames", L"camera", L"action"}))
            a::fail("A silent beat needs an after-turn anchor, whole frames, camera and action");
        const auto position = integer(row.GetNamedNumber(L"after_turn"), 0, count, "Invalid silent beat turn anchor");
        const auto frames = integer(row.GetNamedNumber(L"frames"), 1, max_frames, "Invalid explicit silent beat length");
        const auto id = position == 0 ? L"opening" : (L"after-" + std::to_wstring(position));
        if (!result.emplace(position, Silence{id, field(row, L"camera", 500, "Provide silent beat camera text"),
                                              field(row, L"action", 2000, "Provide silent beat action text"), frames}).second)
            a::fail("A silent beat was supplied twice for the same turn boundary");
    }
    return result;
}
inline JsonObject shot_row(const std::wstring& id, U64 first, U64 end, const std::wstring& camera,
                           const std::wstring& action) {
    JsonObject result;
    a::json_string(result, L"id", id);
    result.SetNamedValue(L"frames", film::interval(first, end));
    a::json_string(result, L"camera", camera);
    a::json_string(result, L"action", action);
    return result;
}
inline JsonObject timing_report(const a::Project& project, const recordings::Source& source) {
    auto report = recordings::report(project, source);
    set_text(report, L"schema", "oddtake-production-turn-recordings");
    set_text(report, L"timing_basis", "complete-pcm-files");
    report.SetNamedValue(L"used_script_timing_estimates", JsonValue::CreateBooleanValue(false));
    if (source.named) {
        set_number(report, L"source_version", 2);
        report.SetNamedValue(L"cast", source.named->identities);
    }
    return report;
}
inline JsonObject missing_report(const a::Project& project, const recordings::Source& source) {
    auto report = timing_report(project, source);
    set_text(report, L"status", "missing-bound-turn-recordings");
    set_text(report, L"detail", "Bind an imported full WAV and the reviewed exact words to each numbered turn. A draft estimate or voice audition cannot fill it.");
    JsonArray rows;
    for (size_t i = 0; i < source.turns.size(); ++i) {
        JsonObject row;
        set_number(row, L"turn_index", i + 1);
        const auto& actor = source.actors[source.turns[i].actor];
        a::json_string(row, L"speaker", actor.id);
        if (source.named) a::json_string(row, L"speaker_name", actor.name);
        a::json_string(row, L"transcript", source.turns[i].words);
        rows.Append(row);
    }
    report.SetNamedValue(L"needed_turns", rows);
    return report;
}

inline void verify_request(const a::Project& project, const recordings::Source& source, const JsonObject& request) {
    if (request.GetNamedString(L"schema", L"") != L"oddtake-dialogue-turn-recordings" ||
        request.GetNamedNumber(L"version", 0) != (source.named ? 2 : 1) ||
        !a::equal(request.GetNamedString(L"project_id", L""), project.id) ||
        !a::equal(request.GetNamedString(L"draft_id", L""), source.id) ||
        !draft::known_fields(request, {L"schema", L"version", L"project_id", L"draft_id", L"script_sha256",
                                      L"scene", L"silent_beats", L"turns", L"voice_generation"}))
        a::fail("Select per-turn WAV bindings for this exact project and staged draft");
    if (request.HasKey(L"voice_generation")) {
        if (!source.named) a::fail("Generated voice bindings require a named staged draft");
        const auto info = request.GetNamedObject(L"voice_generation");
        if (!draft::known_fields(info, {L"assignment_sha256", L"voice_catalog_sha256", L"voices"}))
            a::fail("Invalid reported voice assignment metadata");
        (void)film::hash(info, L"assignment_sha256", "Invalid voice assignment checksum");
        (void)film::hash(info, L"voice_catalog_sha256", "Invalid voice catalog checksum");
        const auto voices = info.GetNamedObject(L"voices");
        if (voices.Size() != source.actors.size()) a::fail("Voice assignment metadata does not match the selected Cast");
        std::set<std::wstring> presets;
        for (const auto& actor : source.actors) {
            const auto voice = voices.GetNamedObject(actor.id);
            if (!draft::known_fields(voice, {L"provider", L"preset"}) ||
                voice.GetNamedString(L"provider", L"") != L"qwen-customvoice" ||
                !presets.insert(field(voice, L"preset", 48, "Invalid selected voice preset")).second)
                a::fail("Generated voice metadata must name one distinct local preset per actor");
        }
    }
    if (film::hash(request, L"script_sha256", "Invalid recorded script hash") != source.hash)
        a::fail("The staged script changed after binding these full recordings");
    const auto scene = request.GetNamedObject(L"scene");
    if (!draft::known_fields(scene, {L"setting", L"visual_reveal"})) a::fail("Invalid authored scene metadata");
    (void)field(scene, L"setting", 2000, "Provide the recorded scene's setting");
    const auto turns = request.GetNamedArray(L"turns");
    if (turns.Size() != source.turns.size()) a::fail("Bind a complete recording for every staged dialogue turn");
    const auto silent = silences(request, turns.Size());
    if (turns.Size() + silent.size() > 256) a::fail("Scene has too many authored shots; split into explicit separate scenes");
}

inline void verify_turn(const JsonObject& row, const recordings::Source& source, U64 index) {
    const auto& turn = source.turns[static_cast<size_t>(index)];
    if (!draft::known_fields(row, {L"turn_index", L"speaker", L"transcript", L"recording_sha256", L"camera", L"action"}) ||
        integer(row.GetNamedNumber(L"turn_index"), 1, source.turns.size(), "Invalid recording turn index") != index + 1 ||
        row.GetNamedString(L"speaker", L"") != source.actors[turn.actor].id ||
        row.GetNamedString(L"transcript", L"") != turn.words)
        a::fail("Recording binding must match its exact turn number, staged speaker and complete transcript");
    (void)field(row, L"camera", 500, "Provide the intended camera for this recorded turn");
    (void)field(row, L"action", 2000, "Provide the intended action for this recorded turn");
}
struct Verified { JsonObject worksheet, summary; Prepared plan; };
inline Verified check_binding(const a::Project& project, const recordings::Source& source,
                              const JsonObject& request, const std::string& binding_hash, const auto& read_take) {
    verify_request(project, source, request);
    const auto scene = request.GetNamedObject(L"scene");
    const auto turns = request.GetNamedArray(L"turns");
    const auto silent = silences(request, turns.Size());
    JsonArray shots, cues, cast, provenance;
    if (turns.Size() + silent.size() > 256) a::fail("Scene has too many authored shots; split into explicit separate scenes");
    Verified result;
    auto& plan = result.plan;
    for (const auto& actor : source.actors) plan.tracks.emplace_back(actor.token, Track{});
    auto report = timing_report(project, source);
    std::set<std::string> used;
    U64 cursor = 0, exact_recorded = 0;
    const auto room = [&](U64 n) {
        if (n > max_frames - cursor) a::fail("Full recordings exceed one native prepared scene; split at a turn without clipping lines");
    };
    const auto add_silence = [&](U64 position) {
        if (const auto gap = silent.find(position); gap != silent.end()) {
            const auto& beat = gap->second;
            room(beat.count);
            shots.Append(shot_row(beat.id, cursor, cursor + beat.count, beat.camera, beat.action));
            cursor += beat.count;
        }
    };
    add_silence(0);
    for (uint32_t i = 0; i < turns.Size(); ++i) {
        const auto row = turns.GetObjectAt(i);
        const auto& turn = source.turns[i];
        const auto& actor = source.actors[turn.actor];
        verify_turn(row, source, i);
        const auto hash = film::hash(row, L"recording_sha256", "Choose a complete imported turn WAV SHA-256");
        if (!used.insert(hash).second) a::fail("The same recording cannot stand in for two different turns");
        const auto [wav, pcm] = read_take(i, hash);
        const U64 speech_frames = (pcm.size() + frame_audio - 1) / frame_audio;
        room(speech_frames);
        const auto camera = field(row, L"camera", 500, "Provide the intended camera for this recorded turn");
        const auto action = field(row, L"action", 2000, "Provide the intended action for this recorded turn");
        const auto begin = cursor * frame_audio;
        const auto end = begin + pcm.size();
        const auto frame_end = cursor + speech_frames;
        const auto id = L"turn-" + std::to_wstring(i + 1);
        auto& track = plan.tracks[turn.actor].second.pcm;
        track.resize(static_cast<size_t>(end), 0);
        std::copy(pcm.begin(), pcm.end(), track.begin() + static_cast<std::ptrdiff_t>(begin));
        shots.Append(shot_row(id, cursor, frame_end, camera, action));
        JsonObject cue, entry;
        a::json_string(cue, L"id", L"line-" + std::to_wstring(i + 1));
        a::json_string(cue, L"speaker", actor.token);
        a::json_string(cue, L"camera", id);
        a::json_string(cue, L"words", turn.words);
        cue.SetNamedValue(L"dry_audio_sample_range", film::interval(begin, end));
        cue.SetNamedValue(L"start_seconds", JsonValue::CreateNumberValue(static_cast<double>(begin) / sample_rate));
        cue.SetNamedValue(L"end_seconds", JsonValue::CreateNumberValue(static_cast<double>(end) / sample_rate));
        cues.Append(cue);
        set_number(entry, L"turn_index", U64{i} + 1);
        a::json_string(entry, L"speaker", actor.id);
        if (source.named) {
            a::json_string(entry, L"speaker_name", actor.name);
            a::json_string(entry, L"worksheet_cast_id", actor.token);
        }
        entry.SetNamedValue(L"asset", describe(wav));
        entry.SetNamedValue(L"source_samples", film::interval(0, pcm.size()));
        entry.SetNamedValue(L"scene_samples", film::interval(begin, end));
        entry.SetNamedValue(L"shot_frames", film::interval(cursor, frame_end));
        provenance.Append(entry);
        cursor = frame_end;
        exact_recorded += pcm.size();
        add_silence(U64{i} + 1);
    }
    for (size_t index = 0; index < plan.tracks.size(); ++index) {
        auto& [id, prepared] = plan.tracks[index];
        prepared.pcm.resize(static_cast<size_t>(cursor * frame_audio), 0);
        JsonObject item;
        a::json_string(item, L"id", id);
        a::json_string(item, L"display_name", source.actors[index].name);
        a::json_string(item, L"track", source.actors[index].stem);
        cast.Append(item);
    }
    auto& worksheet = result.worksheet;
    set_text(worksheet, L"schema", "oddtake-production-worksheet");
    set_number(worksheet, L"version", 1);
    a::json_string(worksheet, L"title", source.title);
    a::json_string(worksheet, L"script_asset", draft::dialogue_name);
    worksheet.SetNamedValue(L"scene", scene);
    worksheet.SetNamedValue(L"shots", shots);
    worksheet.SetNamedValue(L"cast", cast);
    worksheet.SetNamedValue(L"dialogue", cues);
    recordings::describe_format(worksheet, cursor);
    parse_format(worksheet, plan);
    parse_shots(worksheet, plan);
    parse_dialogue(worksheet, plan, source.words);
    // The request does not select this exception or supply a WAV for the listener.
    // It comes from the same validated Stage as the script and cast bindings.
    mix(plan, source.silent_listener);
    if (scene.HasKey(L"visual_reveal")) {
        const auto reveal = scene.GetNamedObject(L"visual_reveal");
        if (!draft::known_fields(reveal, {L"prop", L"legible_lines"})) a::fail("Invalid authored visual reveal metadata");
        plan.authored = worksheet;
        JsonArray issues;
        (void)film::evidence(plan, shots, issues);
        if (issues.Size()) a::fail("Place the authored reveal in one explicit silent beat; no evidence slot was inferred");
    }
    if (bytes(worksheet).size() > recordings::source_limit) a::fail("Recorded worksheet exceeds the scene preparation size limit");
    result.summary = report;
    set_text(report, L"status", "turn-recordings-verified");
    set_text(report, L"bindings_sha256", binding_hash);
    set_number(report, L"frame_rate", plan.fps);
    set_number(report, L"frame_count", plan.frames);
    set_number(report, L"sample_rate_hz", sample_rate);
    set_number(report, L"sample_count", plan.samples);
    set_number(report, L"recorded_sample_count", exact_recorded);
    set_number(report, L"inter_turn_and_scene_silence_samples", plan.samples - exact_recorded);
    report.SetNamedValue(L"turn_recordings", provenance);
    if (request.HasKey(L"voice_generation"))
        report.SetNamedValue(L"reported_voice_generation", request.GetNamedValue(L"voice_generation"));
    report.SetNamedValue(L"timing_and_pcm_verified", JsonValue::CreateBooleanValue(true));
    set_text(report, L"scope", "Exact source-sample coverage, explicit cast/transcript bindings and locked frame plan. No audible identity, lip sync, picture or approval verified.");
    return result;
}
inline Verified check(const a::Project& project, const recordings::Source& source, const std::string& binding_hash) {
    if (!a::valid_hash(binding_hash)) a::fail("Select the exact imported per-turn recording binding SHA-256");
    const auto assets_path = project.root / L"assets";
    const auto pinned = a::pin_directory(assets_path);
    const auto list = a::records(project, assets_path / L"catalog.json", false);
    const auto& binding = select(list, {}, &binding_hash, L".json");
    const auto binding_file = read_selected(project, binding, recordings::source_limit);
    const auto request = film::checked_json(binding_file, recordings::source_limit, "Malformed or duplicate per-turn recording bindings");
    return check_binding(project, source, request, binding.sha256, [&](uint32_t, const std::string& hash) {
        const auto& wav = select(list, {}, &hash, L".wav");
        const auto file = read_selected(project, wav, max_samples * 2 + 64 * 1024);
        return std::pair{wav, read_full_turn(file)};
    });
}

struct FullTake {
    std::wstring name;
    a::Handle source;
    U64 bytes;
    std::string hash;
};
inline std::wstring take_name(U64 index) {
    return L"turn-" + std::to_wstring(index + 1) + L".wav";
}
struct Staging {
    fs::path path;
    bool complete = false;
    size_t input_count = 0;
    const std::vector<recordings::Actor>& actors;
    Staging(const fs::path& parent, const std::vector<recordings::Actor>& cast)
        : path(parent / (L".pending-" + a::token())), actors(cast) {
        if (!CreateDirectoryW(a::native(path).c_str(), nullptr)) a::fail("Could not reserve staged per-turn recording storage");
    }
    Staging(const Staging&) = delete;
    Staging& operator=(const Staging&) = delete;
    ~Staging() {
        if (!complete) {
            for (const auto* leaf : {recordings::worksheet_name, draft::dialogue_name, recordings::receipt_name})
                DeleteFileW(a::native(path / leaf).c_str());
            for (const auto& actor : actors) DeleteFileW(a::native(path / actor.stem).c_str());
            for (size_t i = 0; i < input_count; ++i) DeleteFileW(a::native(path / take_name(i)).c_str());
            if (input_count) DeleteFileW(a::native(path / L"turn-bindings.json").c_str());
            RemoveDirectoryW(a::native(path).c_str());
        }
    }
    void commit(const fs::path& target) {
        if (!MoveFileExW(a::native(path).c_str(), a::native(target).c_str(), MOVEFILE_WRITE_THROUGH))
            a::fail("Could not publish recorded turn inputs; no existing work was replaced");
        complete = true;
    }
};
inline JsonObject publish_checked(const a::Project& project, recordings::Source& source,
                                  Verified checked, const std::wstring& id,
                                  const std::vector<FullTake>& takes = {},
                                  std::vector<unsigned char> bindings = {}) {
    auto worksheet = bytes(checked.worksheet);
    U64 source_bytes = 0;
    for (const auto& take : takes) source_bytes += take.bytes;
    a::headroom(project.root, source_bytes + bindings.size() +
                2 * source.actors.size() * checked.plan.samples + worksheet.size() + source.original.size() + 512 * 1024);
    const auto parent = project.root / directory;
    if (!CreateDirectoryW(a::native(parent).c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
        a::fail("Could not create project-owned turn recordings storage");
    const auto pinned = a::pin_directory(parent);
    Staging staging(parent, source.actors);
    staging.input_count = takes.size();
    auto stage_pin = a::pin_directory(staging.path);
    const auto relative = fs::path(directory) / id;
    auto result = checked.summary;
    set_text(result, L"status", "turn-recordings-published");
    a::json_string(result, L"input_id", id);
    a::json_string(result, L"worksheet_path", (relative / recordings::worksheet_name).generic_wstring());
    a::json_string(result, L"script_path", (relative / draft::dialogue_name).generic_wstring());
    a::json_string(result, L"receipt_path", (relative / recordings::receipt_name).generic_wstring());
    set_text(result, L"worksheet_sha256", publish_file(staging.path, recordings::worksheet_name, worksheet));
    if (publish_file(staging.path, draft::dialogue_name, source.original) != source.hash)
        a::fail("Published script byte identity changed");
    JsonObject outputs;
    Prepared stem;
    stem.samples = checked.plan.samples;
    for (size_t i = 0; i < checked.plan.tracks.size(); ++i) {
        const auto& name = source.actors[i].stem;
        stem.mixed = std::move(checked.plan.tracks[i].second.pcm);
        auto data = wav(stem);
        JsonObject item;
        a::json_string(item, L"path", (relative / name).generic_wstring());
        set_text(item, L"sha256", publish_file(staging.path, name.c_str(), data));
        set_number(item, L"sample_count", stem.samples);
        outputs.SetNamedValue(checked.plan.tracks[i].first, item);
    }
    result.SetNamedValue(L"cast_stems", outputs);
    if (!takes.empty()) {
        for (const auto& take : takes) {
            std::vector<unsigned char> original(static_cast<size_t>(take.bytes));
            a::seek(take.source, 0);
            a::read_exact(take.source, original);
            if (publish_file(staging.path, take.name.c_str(), original) != take.hash)
                a::fail("A complete generated recording changed before publication");
        }
        const auto expected = film::hash(result, L"bindings_sha256", "Invalid generated bindings hash");
        if (publish_file(staging.path, L"turn-bindings.json", bindings) != expected)
            a::fail("Generated recording bindings changed before publication");
        a::json_string(result, L"bindings_path", (relative / L"turn-bindings.json").generic_wstring());
    }
    auto receipt = bytes(result);
    (void)publish_file(staging.path, recordings::receipt_name, receipt);
    stage_pin.reset();
    if (source.named) source.named->before_publish();
    staging.commit(project.root / relative);
    return result;
}
inline JsonObject publish(const a::Project& project, recordings::Source& source, const std::string& hash) {
    return publish_checked(project, source, turn_recordings::check(project, source, hash), a::token());
}

inline JsonObject publish_fresh(const a::Project& project, recordings::Source& source,
                                const fs::path& selection, const std::string& expected) {
    if (!source.named || !a::valid_hash(expected)) a::fail("Select exact bindings for a named staged draft");
    const auto path = a::local_path(selection, false);
    const auto pinned = a::pin_chain(path.parent_path());
    const auto file = a::read_file(path, true);
    const auto size = a::length(file);
    if (!size || size > recordings::source_limit || a::digest(file, size) != expected)
        a::fail("The exact generated voice binding file changed");
    const auto request = film::checked_json(file, recordings::source_limit, "Malformed generated voice bindings");
    std::vector<unsigned char> original(static_cast<size_t>(size));
    a::seek(file, 0); a::read_exact(file, original);
    std::vector<FullTake> takes;
    const auto id = a::token();
    const auto relative = fs::path(directory) / id;
    auto verified = check_binding(project, source, request, expected, [&](uint32_t index, const std::string& hash) {
        const auto name = take_name(index);
        auto wave = a::read_file(path.parent_path() / name, true);
        const auto length = a::length(wave);
        if (!length || length > max_samples * 2 + 64 * 1024 || a::digest(wave, length) != hash)
            a::fail("A complete generated turn WAV changed before preparation");
        auto pcm = read_full_turn(wave);
        takes.push_back({name, std::move(wave), length, hash});
        return std::pair{Record{name, relative / name, L"voice", false, hash, length}, std::move(pcm)};
    });
    return publish_checked(project, source, std::move(verified), id, takes, std::move(original));
}
} // namespace oddtake::scene_preparation::turn_recordings
