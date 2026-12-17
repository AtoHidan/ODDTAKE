#pragma once

// Validate and package an explicitly selected worksheet and imported dry audio.
// No workflow executes; no synthesis, playback, or video work occurs here.
#include "../../gui/project_assets.h"
#include "../dialogue-assembly/json.h"
#include "../render-settings/settings.h"
#include "../render-settings/custom_styles.h"

#include <cmath>
#include <optional>

namespace oddtake::scene_preparation {
namespace a = oddtake::assets::detail;
namespace fs = std::filesystem;
using Record = oddtake::assets::AssetRecord;
using a::U64;
using namespace winrt::Windows::Data::Json;
constexpr U64 sample_rate = 24000;
constexpr U64 max_seconds = 180;
constexpr wchar_t output_dir[] = L"prepared-scenes";

struct Selection {
    std::string worksheet;
    std::optional<std::string> script;
    std::map<std::wstring, std::string> voices;
    std::string visual_style{oddtake::render_settings::default_style};
    std::optional<oddtake::render_settings::CustomStyle> custom_style;
};
struct Range { U64 begin, end; };
struct Shot { std::wstring id; Range frames; };
struct Cue { std::wstring id, speaker, words, camera; Range samples; };
struct Track { Record asset; std::vector<std::int16_t> pcm; };
struct Prepared {
    std::wstring project, title;
    std::string visual_style;
    std::optional<oddtake::render_settings::CustomStyle> custom_style;
    Record worksheet, script;
    std::vector<std::pair<std::wstring, Track>> tracks;
    std::vector<Shot> shots;
    std::vector<Cue> cues;
    U64 frames = 0, fps = 0, samples = 0;
    JsonObject authored{nullptr};
    std::vector<std::int16_t> mixed;
    unsigned peak = 0;
    U64 nonzero = 0;
};

inline std::wstring token(const JsonObject& doc, const wchar_t* key) {
    auto s = std::wstring(doc.GetNamedString(key, L""));
    if (s.empty() || s.size() > 64 || s.front() == L'-' ||
        std::any_of(s.begin(), s.end(), [](wchar_t c) {
            return !((c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9') || c == L'-' || c == L'_');
        })) a::fail("Cast, cue and shot IDs must be short lowercase identifiers");
    return s;
}
inline std::wstring field(const JsonObject& doc, const wchar_t* key, size_t max, const char* error) {
    auto s = std::wstring(doc.GetNamedString(key, L""));
    if (!a::clean_name(s, max) || s.find_first_not_of(L" ") == std::wstring::npos) a::fail(error);
    return s;
}
inline U64 integer(double x, U64 min, U64 max, const char* error) {
    if (!std::isfinite(x) || x < static_cast<double>(min) || x > static_cast<double>(max) || std::floor(x) != x)
        a::fail(error);
    return static_cast<U64>(x);
}
inline Range range(const JsonObject& doc, const wchar_t* key, U64 max, const char* error) {
    const auto row = doc.GetNamedArray(key);
    if (row.Size() != 2) a::fail(error);
    const Range parsed{integer(row.GetNumberAt(0), 0, max, error), integer(row.GetNumberAt(1), 0, max, error)};
    if (parsed.begin >= parsed.end) a::fail(error);
    return parsed;
}
inline U64 samples(double seconds, const char* error) {
    if (!std::isfinite(seconds) || seconds < 0 || seconds > max_seconds) a::fail(error);
    return static_cast<U64>(std::llround(seconds * sample_rate));
}
inline const Record& select(const std::vector<Record>& list, std::wstring_view name,
                            const std::string* hash, const wchar_t* suffix) {
    const Record* selected = nullptr;
    if (hash && !a::valid_hash(*hash)) a::fail("Select a valid imported asset ID (SHA-256)");
    for (const auto& asset : list) {
        if (!a::equal(asset.stored_path.extension().native(), suffix)) continue;
        if (hash ? asset.sha256 != *hash : !a::equal(asset.name, name)) continue;
        if (selected) a::fail("A worksheet asset name is ambiguous; select its exact imported asset ID");
        selected = &asset;
    }
    if (!selected) a::fail("A selected worksheet, Script TXT or cast WAV is missing from this project");
    return *selected;
}
inline a::Handle read_selected(const a::Project& project, const Record& asset, U64 limit) {
    if (asset.bytes > limit) a::fail("A selected imported asset exceeds the preparation size limit");
    auto file = a::read_file(project.root / asset.stored_path, true);
    if (a::length(file) != asset.bytes || a::digest(file, asset.bytes) != asset.sha256)
        a::fail("A selected imported asset no longer matches its saved SHA-256");
    return file;
}
inline JsonObject worksheet_json(const a::Handle& file) {
    auto text = winrt::to_string(winrt::hstring(a::text(file, 256 * 1024)));
    try {
        (void)oddtake::JsonReader(text, true).parse();
        return JsonObject::Parse(winrt::to_hstring(text));
    } catch (const std::exception&) {
        a::fail("Worksheet JSON is malformed or contains duplicate keys");
    }
}
inline std::wstring spoken_text(std::wstring text) {
    std::wstring normalized; bool pendingSpace = false;
    for (auto ch : text) {
        if (ch == L'\r' || ch == L'\n' || ch == L'\t' || ch == L' ' || ch == L'\u00a0') {
            pendingSpace = !normalized.empty();
            continue;
        }
        if (pendingSpace) normalized += L' ';
        pendingSpace = false;
        if (ch == L'\u2018' || ch == L'\u2019') ch = L'\'';
        if (ch == L'\u201c' || ch == L'\u201d') ch = L'"';
        normalized += ch;
    }
    return normalized;
}
inline std::vector<std::int16_t> read_pcm(const a::Handle& input, U64 expected) {
    const auto length = a::length(input);
    a::wave(input, length);
    std::array<unsigned char, 16> b{};
    std::vector<std::int16_t> pcm;
    for (U64 at = 12; at + 8 <= length;) {
        a::seek(input, at);
        a::read_exact(input, std::span(b).first(8));
        const auto n = a::le32(b.data() + 4);
        const auto dataAt = at + 8;
        if (a::mark(b.data(), "fmt ")) {
            a::read_exact(input, b);
            if (a::le16(b.data()) != 1 || a::le16(b.data()+2) != 1 ||
                a::le32(b.data()+4) != sample_rate || a::le32(b.data()+8) != 2 * sample_rate ||
                a::le16(b.data()+12) != 2 || a::le16(b.data()+14) != 16)
                a::fail("Every dry track must be 24 kHz mono PCM16 (no resampling)");
        } else if (a::mark(b.data(), "data")) {
            if (n != expected * 2) a::fail("A dry track does not have the exact expected sample count");
            std::vector<unsigned char> data(static_cast<size_t>(n));
            a::read_exact(input, data);
            pcm.reserve(static_cast<size_t>(expected));
            for (size_t i = 0; i < data.size(); i += 2)
                pcm.push_back(static_cast<std::int16_t>(a::le16(data.data() + i)));
        }
        at = dataAt + n + (n & 1);
    }
    if (pcm.size() != expected) a::fail("A dry track is missing its expected PCM samples");
    return pcm;
}
inline void parse_format(const JsonObject& doc, Prepared& plan) {
    const auto f = doc.GetNamedObject(L"format");
    const auto audio = f.GetNamedObject(L"audio");
    if (audio.GetNamedString(L"codec", L"") != L"PCM16" || audio.GetNamedNumber(L"channels", 0) != 1 ||
        audio.GetNamedNumber(L"sample_rate_hz", 0) != sample_rate ||
        audio.GetNamedNumber(L"all_tracks_start_at_seconds", -1) != 0 ||
        f.GetNamedString(L"frame_ranges", L"") != L"start inclusive, end exclusive" ||
        audio.GetNamedString(L"sample_ranges", L"") != L"start inclusive, end exclusive")
        a::fail("Worksheet must use start-aligned 24 kHz mono PCM16 and half-open sample and frame ranges");
    plan.fps = integer(f.GetNamedNumber(L"frame_rate", 0), 1, 120, "Use an integer frame rate from 1 to 120");
    plan.frames = integer(f.GetNamedNumber(L"frame_count", 0), 1, max_seconds * plan.fps, "Invalid worksheet frame count");
    plan.samples = samples(f.GetNamedNumber(L"duration_seconds", -1), "Invalid worksheet duration");
    if (!plan.samples || plan.frames * sample_rate != plan.samples * plan.fps ||
        samples(audio.GetNamedNumber(L"expected_track_seconds", -1), "Invalid dry track duration") != plan.samples)
        a::fail("Worksheet duration, frame count and audio duration do not align exactly");
}
inline void parse_shots(const JsonObject& doc, Prepared& plan) {
    const auto shots = doc.GetNamedArray(L"shots");
    if (!shots.Size() || shots.Size() > 256) a::fail("Provide 1 to 256 ordered shots");
    std::set<std::wstring> ids;
    U64 end = 0;
    for (const auto& item : shots) {
        auto row = item.GetObject();
        auto id = token(row, L"id");
        auto frames = range(row, L"frames", plan.frames, "Invalid shot frame range");
        if (frames.begin != end || !ids.insert(id).second)
            a::fail("Shots must be unique, contiguous and chronological from frame zero");
        (void)field(row, L"camera", 500, "Provide a plain-text camera description for every shot");
        (void)field(row, L"action", 2000, "Provide plain-text action for every shot");
        plan.shots.push_back({std::move(id), frames});
        end = frames.end;
    }
    if (end != plan.frames) a::fail("Shots do not cover the full declared scene timeline");
}
inline void parse_dialogue(const JsonObject& doc, Prepared& plan, const std::wstring& script) {
    const auto dialogue = doc.GetNamedArray(L"dialogue");
    if (!dialogue.Size() || dialogue.Size() > 256) a::fail("Provide 1 to 256 ordered dialogue cues");
    const auto spoken = spoken_text(script);
    size_t cursor = 0;
    U64 end = 0;
    std::set<std::wstring> ids;
    for (const auto& item : dialogue) {
        const auto row = item.GetObject();
        auto id = token(row, L"id"), speaker = token(row, L"speaker"), camera = token(row, L"camera");
        auto words = field(row, L"words", 500, "Every cue needs plain dialogue text");
        const auto within = range(row, L"dry_audio_sample_range", plan.samples, "Invalid dry audio cue sample range");
        if (within.begin < end || !ids.insert(id).second)
            a::fail("Dialogue cues must be unique, chronological and non-overlapping");
        if (samples(row.GetNamedNumber(L"start_seconds", -1), "Invalid dialogue start") != within.begin ||
            samples(row.GetNamedNumber(L"end_seconds", -1), "Invalid dialogue end") != within.end)
            a::fail("Dialogue timestamps do not match their exact sample ranges");
        auto shot = std::find_if(plan.shots.begin(), plan.shots.end(), [&](const Shot& s){return s.id == camera;});
        if (shot == plan.shots.end() || within.begin * plan.fps < shot->frames.begin * sample_rate ||
            within.end * plan.fps > shot->frames.end * sample_rate)
            a::fail("A dialogue cue is outside its referenced shot");
        auto inCast = std::find_if(plan.tracks.begin(), plan.tracks.end(), [&](const auto& t){ return t.first == speaker; });
        if (inCast == plan.tracks.end()) a::fail("A dialogue cue refers to an unknown cast member");
        auto match = spoken_text(words);
        auto at = spoken.find(match, cursor);
        if (at == std::wstring::npos) a::fail("Imported Script TXT does not contain every dialogue line in cue order");
        cursor = at + match.size();
        plan.cues.push_back({std::move(id), std::move(speaker), std::move(words), std::move(camera), within});
        end = within.end;
    }
}
inline void mix(Prepared& plan, std::wstring_view silent_listener = {}) {
    plan.mixed.assign(static_cast<size_t>(plan.samples), 0);
    for (const auto& [id, track] : plan.tracks) {
        U64 at = 0, used = 0;
        auto quiet_until = [&](U64 end) {
            for (; at < end; ++at)
                if (track.pcm[static_cast<size_t>(at)] != 0)
                    a::fail("A dry track has nonzero audio outside its speaker's declared cues");
        };
        for (const auto& cue : plan.cues) {
            if (cue.speaker != id) continue;
            quiet_until(cue.samples.begin);
            U64 active = 0;
            for (; at < cue.samples.end; ++at) {
                const auto x = track.pcm[static_cast<size_t>(at)];
                const auto magnitude = static_cast<unsigned>(std::abs(static_cast<int>(x)));
                if (magnitude >= 32767) a::fail("A dry cue includes a full-scale clipped sample");
                if (magnitude >= 262) ++active;
                if (x != 0) ++plan.nonzero;
                plan.peak = (std::max)(magnitude, plan.peak);
                plan.mixed[static_cast<size_t>(at)] = x; // Non-overlap checked during parsing.
            }
            if (active < 24) a::fail("A dialogue cue has no measurable audible PCM content");
            ++used;
        }
        // A caller can name only the exact Stage-validated actor with no spoken
        // turns. The usual outside-cue test then requires every sample to be zero.
        if (!used && (silent_listener.empty() || id != silent_listener))
            a::fail("Each dry cast track must have at least one dialogue cue");
        if (used && id == silent_listener)
            a::fail("A silent listener must not have a dialogue cue");
        quiet_until(plan.samples);
    }
}
inline Prepared inspect(const a::Project& project, const Selection& selection) {
    const auto directory = project.root / L"assets";
    auto pinned = a::pin_directory(directory);
    const auto list = a::records(project, directory / L"catalog.json", false);
    Prepared plan;
    plan.project = project.id;
    if(selection.custom_style){
        oddtake::render_settings::validate_custom_style(*selection.custom_style);
        if(selection.visual_style!=selection.custom_style->id)
            a::fail("A saved visual direction does not match the selected style ID");
        plan.visual_style=selection.visual_style;
        plan.custom_style=selection.custom_style;
    }else plan.visual_style=oddtake::render_settings::look(selection.visual_style).id;
    plan.worksheet = select(list, {}, &selection.worksheet, L".json");
    auto wf = read_selected(project, plan.worksheet, 256 * 1024);
    plan.authored = worksheet_json(wf);
    const auto& doc = plan.authored;
    if (doc.GetNamedString(L"schema", L"") != L"oddtake-production-worksheet" || doc.GetNamedNumber(L"version", 0) != 1)
        a::fail("Select an ODDTAKE production worksheet v1, not a workflow graph");
    plan.title = field(doc, L"title", 100, "Provide a short worksheet title");
    const auto scene = doc.GetNamedObject(L"scene");
    (void)field(scene, L"setting", 2000, "Provide a plain-text scene setting");
    parse_format(doc, plan);
    const auto scriptName = field(doc, L"script_asset", 255, "Provide the imported Script TXT name");
    plan.script = select(list, scriptName, selection.script ? &*selection.script : nullptr, L".txt");
    auto scriptFile = read_selected(project, plan.script, 256 * 1024);
    const auto script = a::text(scriptFile, 256 * 1024);
    const auto cast = doc.GetNamedArray(L"cast");
    if (!cast.Size() || cast.Size() > 12) a::fail("Provide 1 to 12 cast tracks");
    std::set<std::wstring> ids; std::set<std::string> selected;
    for (const auto& item : cast) {
        const auto row = item.GetObject();
        auto id = token(row, L"id");
        if (!ids.insert(id).second) a::fail("Duplicate cast ID");
        (void)field(row, L"display_name", 80, "Every cast track needs a display name");
        const auto trackName = field(row, L"track", 255, "Every cast entry needs an imported WAV name");
        const auto explicitId = selection.voices.find(id);
        const auto& asset = select(list, trackName, explicitId == selection.voices.end() ? nullptr : &explicitId->second, L".wav");
        if (!selected.insert(asset.sha256).second) a::fail("Assign a different dry WAV to each cast track");
        auto file = read_selected(project, asset, plan.samples * 2 + 64 * 1024);
        plan.tracks.emplace_back(std::move(id), Track{asset, read_pcm(file, plan.samples)});
    }
    for (const auto& [id, hash] : selection.voices) {
        (void)hash;
        if (!ids.contains(id)) a::fail("An explicit cast WAV assignment refers to an unknown cast member");
    }
    parse_shots(doc, plan);
    parse_dialogue(doc, plan, script);
    mix(plan);
    return plan;
}


inline void set_number(JsonObject& o, const wchar_t* key, U64 n) {
    o.SetNamedValue(key, JsonValue::CreateNumberValue(static_cast<double>(n)));
}
inline void set_text(JsonObject& o, const wchar_t* key, const std::string& value) {
    o.SetNamedValue(key, JsonValue::CreateStringValue(winrt::to_hstring(value)));
}
inline JsonObject describe(const Record& asset) {
    JsonObject data;
    a::json_string(data, L"name", asset.name);
    a::json_string(data, L"project_path", asset.stored_path.generic_wstring());
    set_text(data, L"sha256", asset.sha256);
    set_number(data, L"bytes", asset.bytes);
    return data;
}
inline JsonObject input_manifest(const Prepared& plan) {
    JsonObject inputs;
    inputs.SetNamedValue(L"worksheet", describe(plan.worksheet));
    inputs.SetNamedValue(L"script", describe(plan.script));
    JsonObject tracks;
    for (const auto& [id, track] : plan.tracks)
        tracks.SetNamedValue(winrt::hstring(id), describe(track.asset));
    inputs.SetNamedValue(L"cast_wavs", tracks);
    return inputs;
}
inline JsonObject style_manifest(const Prepared& plan) {
    // Style intent uses the render planner's style.scene field. There is
    // deliberately no engine, quality preset, output shape or shot override.
    JsonObject style;
    set_text(style, L"scene", plan.visual_style);
    if(plan.custom_style){
        JsonObject custom;
        set_text(custom,L"id",plan.custom_style->id);
        set_text(custom,L"name",plan.custom_style->name);
        set_text(custom,L"direction",plan.custom_style->direction);
        JsonArray definitions;
        definitions.Append(custom);
        style.SetNamedValue(L"custom",definitions);
    }
    return style;
}
inline JsonObject summary(const Prepared& plan) {
    JsonObject doc;
    set_text(doc, L"schema", "oddtake-scene-preparation-result");
    set_number(doc, L"version", 1);
    set_text(doc, L"status", "verified");
    a::json_string(doc, L"project_id", plan.project);
    a::json_string(doc, L"title", plan.title);
    set_number(doc, L"sample_count", plan.samples);
    set_number(doc, L"sample_rate_hz", sample_rate);
    set_number(doc, L"frame_count", plan.frames);
    set_number(doc, L"frame_rate", plan.fps);
    set_number(doc, L"shot_count", plan.shots.size());
    set_number(doc, L"cue_count", plan.cues.size());
    set_number(doc, L"cast_count", plan.tracks.size());
    set_number(doc, L"pcm_peak", plan.peak);
    set_number(doc, L"nonzero_samples", plan.nonzero);
    doc.SetNamedValue(L"inputs", input_manifest(plan));
    doc.SetNamedValue(L"style", style_manifest(plan));
    return doc;
}
inline std::vector<unsigned char> wav(const Prepared& plan) {
    const auto count = static_cast<unsigned>(2 * plan.samples);
    std::vector<unsigned char> data;
    data.reserve(44 + count);
    auto tag = [&](std::string_view s) { data.insert(data.end(), s.begin(), s.end()); };
    auto u16 = [&](unsigned n) { data.push_back(static_cast<unsigned char>(n)); data.push_back(static_cast<unsigned char>(n >> 8)); };
    auto u32 = [&](unsigned n) { u16(n); u16(n >> 16); };
    tag("RIFF"); u32(36 + count); tag("WAVEfmt "); u32(16);
    u16(1); u16(1); u32(sample_rate); u32(2 * sample_rate); u16(2); u16(16); tag("data"); u32(count);
    for (auto v : plan.mixed) u16(static_cast<std::uint16_t>(v));
    return data;
}
inline std::vector<unsigned char> bytes(const JsonObject& doc) {
    const auto value = winrt::to_string(doc.Stringify());
    return {value.begin(), value.end()};
}
inline std::string digest(std::span<unsigned char> content) {
    a::Hash hash;
    hash.update(content);
    return hash.finish();
}
inline JsonObject packaged(const Prepared& plan, const std::string& audioHash) {
    JsonObject doc;
    set_text(doc, L"schema", "oddtake-prepared-scene");
    set_number(doc, L"version", 1);
    a::json_string(doc, L"project_id", plan.project);
    a::json_string(doc, L"title", plan.title);
    set_text(doc, L"scope", "Verified dry audio and worksheet, plus visual style intent only. No restyling, render, or quality approval.");
    doc.SetNamedValue(L"inputs", input_manifest(plan));
    doc.SetNamedValue(L"style", style_manifest(plan));
    for (const wchar_t* key : {L"scene", L"format", L"cast", L"dialogue", L"shots"})
        doc.SetNamedValue(key, plan.authored.GetNamedValue(key));
    JsonObject mix;
    set_text(mix, L"file", "review.wav");
    set_text(mix, L"sha256", audioHash);
    set_number(mix, L"sample_rate_hz", sample_rate);
    set_number(mix, L"sample_count", plan.samples);
    set_number(mix, L"pcm_peak", plan.peak);
    set_number(mix, L"nonzero_samples", plan.nonzero);
    doc.SetNamedValue(L"review_audio", mix);
    return doc;
}
inline std::string publish_file(const fs::path& dir, const wchar_t* name, std::vector<unsigned char>& data) {
    const auto hash = digest(data);
    auto file = dir / name;
    a::Temp tmp(dir);
    a::write_exact(tmp.file, data);
    tmp.promote(file);
    auto saved = a::read_file(file, true);
    if (a::length(saved) != data.size() || a::digest(saved, data.size()) != hash)
        a::fail("A staged scene output failed its integrity check");
    return hash;
}
struct Staging {
    fs::path path;
    bool published = false;
    explicit Staging(const fs::path& parent) : path(parent / (L".pending-" + a::token())) {
        if (!CreateDirectoryW(a::native(path).c_str(), nullptr)) a::fail("Could not reserve fresh scene staging");
    }
    Staging(const Staging&) = delete;
    Staging& operator=(const Staging&) = delete;
    ~Staging() {
        if (!published) {
            for (const wchar_t* name : {L"scene-plan.json", L"review.wav", L"provenance.json"})
                DeleteFileW(a::native(path / name).c_str());
            RemoveDirectoryW(a::native(path).c_str());
        }
    }
    void commit(const fs::path& target) {
        if (!MoveFileExW(a::native(path).c_str(), a::native(target).c_str(), MOVEFILE_WRITE_THROUGH))
            a::fail("Could not publish a fresh prepared scene; nothing was replaced");
        published = true;
    }
};
inline JsonObject publish(const a::Project& project, const Selection& selection) {
    // Re-open and re-validate selected assets even after a successful check.
    const auto plan = inspect(project, selection);
    a::headroom(project.root, 2 * plan.samples + 2 * 1024 * 1024);
    const auto parent = project.root / output_dir;
    if (!CreateDirectoryW(a::native(parent).c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
        a::fail("Could not create project-owned prepared scene storage");
    auto pinned = a::pin_directory(parent);
    const auto id = a::token();
    const auto target = parent / id;
    Staging stage(parent);
    auto stagePin = a::pin_directory(stage.path);
    auto audio = wav(plan);
    const auto audioHash = publish_file(stage.path, L"review.wav", audio);
    auto scene = bytes(packaged(plan, audioHash));
    const auto sceneHash = publish_file(stage.path, L"scene-plan.json", scene);
    JsonObject provenance;
    set_text(provenance, L"schema", "oddtake-scene-provenance");
    set_number(provenance, L"version", 1);
    a::json_string(provenance, L"project_id", plan.project);
    a::json_string(provenance, L"package_id", id);
    set_text(provenance, L"integrity", "SHA-256 content hashes; no signing key was used");
    provenance.SetNamedValue(L"inputs", input_manifest(plan));
    provenance.SetNamedValue(L"style", style_manifest(plan));
    JsonObject outputs;
    set_text(outputs, L"scene-plan.json", sceneHash);
    set_text(outputs, L"review.wav", audioHash);
    provenance.SetNamedValue(L"output_sha256", outputs);
    auto receipt = bytes(provenance);
    const auto receiptHash = publish_file(stage.path, L"provenance.json", receipt);
    auto result = summary(plan);
    set_text(result, L"status", "prepared");
    a::json_string(result, L"package_id", id);
    a::json_string(result, L"package_path", (fs::path(output_dir) / id).generic_wstring());
    set_text(result, L"scene_plan_sha256", sceneHash);
    set_text(result, L"review_audio_sha256", audioHash);
    set_text(result, L"provenance_sha256", receiptHash);
    stagePin.reset();
    stage.commit(target);
    return result;
}
} // namespace oddtake::scene_preparation
