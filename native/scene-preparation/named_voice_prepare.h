#pragma once

// A published named voice bundle is not yet a prepared scene. Re-derive it
// from the exact complete turns before registering any assets. No inference.
#include "turn_recordings.h"

namespace oddtake::scene_preparation::named_voice_prepare {
struct Input {
    std::wstring name;
    std::string hash;
    a::Handle source;
};

inline Input pin(const fs::path& folder, std::wstring name, const std::string& expected, U64 limit) {
    auto file = a::read_file(folder / name, true);
    const auto count = a::length(file);
    if (!a::valid_hash(expected) || !count || count > limit || a::digest(file, count) != expected)
        a::fail("A selected named voice input changed or is incomplete");
    return {std::move(name), expected, std::move(file)};
}

inline std::string canonical_value(const IJsonValue& value) {
    return oddtake::dump(oddtake::JsonReader(winrt::to_string(value.Stringify()), true).parse());
}

inline JsonObject run(const a::Project& project, recordings::Source& source, std::wstring_view id,
                      const std::string& expected, const std::string& style, bool prepare) {
    if (!source.named || !a::guid(id)) a::fail("Select a published recording bundle for this named staged draft");
    const auto style_id = oddtake::render_settings::look(style).id;
    const auto parent = project.root / turn_recordings::directory;
    const auto dir = parent / fs::path(id);
    const auto parent_pin = a::pin_directory(parent);
    const auto dir_pin = a::pin_directory(dir);
    const auto seal = pin(dir, recordings::receipt_name, expected, recordings::source_limit);
    const auto receipt = film::checked_json(seal.source, recordings::source_limit, "Malformed named recording receipt");
    if (receipt.GetNamedString(L"schema", L"") != L"oddtake-production-turn-recordings" ||
        receipt.GetNamedNumber(L"version", 0) != 1 || receipt.GetNamedNumber(L"source_version", 0) != 2 ||
        receipt.GetNamedString(L"status", L"") != L"turn-recordings-published" ||
        receipt.GetNamedString(L"project_id", L"") != project.id ||
        receipt.GetNamedString(L"draft_id", L"") != source.id ||
        receipt.GetNamedString(L"input_id", L"") != id ||
        film::hash(receipt, L"script_sha256", "Invalid named script checksum") != source.hash ||
        receipt.GetNamedBoolean(L"approved", true) || receipt.GetNamedBoolean(L"ready", true) ||
        receipt.GetNamedBoolean(L"speaker_and_words_audibly_verified", true))
        a::fail("The exact selected recordings no longer match the project, staged script or bundle");
    const auto binding_hash = film::hash(receipt, L"bindings_sha256", "Invalid named recording binding checksum");
    const auto binding = pin(dir, L"turn-bindings.json", binding_hash, recordings::source_limit);
    const auto request = film::checked_json(binding.source, recordings::source_limit, "Malformed named recording bindings");
    if (!request.HasKey(L"voice_generation"))
        a::fail("Select the explicit local named voice route's sealed full-turn bundle");
    std::vector<Input> full_takes;
    const auto relative = fs::path(turn_recordings::directory) / fs::path(id);
    auto verified = turn_recordings::check_binding(project, source, request, binding_hash,
        [&](uint32_t index, const std::string& hash) {
            full_takes.push_back(pin(dir, turn_recordings::take_name(index), hash, turn_recordings::max_samples * 2 + 64 * 1024));
            const auto& exact = full_takes.back();
            return std::pair{Record{exact.name, relative / exact.name, L"voice", false, hash, a::length(exact.source)},
                             turn_recordings::read_full_turn(exact.source)};
        });
    for (const auto* key : {L"bindings_sha256", L"cast", L"turn_recordings", L"reported_voice_generation",
                            L"frame_count", L"sample_count", L"recorded_sample_count",
                            L"timing_and_pcm_verified", L"used_script_timing_estimates"})
        if (canonical_value(verified.summary.GetNamedValue(key)) != canonical_value(receipt.GetNamedValue(key)))
            a::fail("The sealed voice receipt no longer describes the exact source takes");
    auto worksheet = bytes(verified.worksheet);
    Selection selection;
    selection.visual_style = style_id;
    selection.worksheet = digest(worksheet);
    if (film::hash(receipt, L"worksheet_sha256", "Invalid recorded worksheet checksum") != selection.worksheet)
        a::fail("The recorded worksheet no longer reproduces the full takes");
    const auto worksheet_pin = pin(dir, recordings::worksheet_name, selection.worksheet, recordings::source_limit);
    selection.script = source.hash;
    const auto script = pin(dir, draft::dialogue_name, source.hash, recordings::source_limit);
    std::vector<Input> stems;
    const auto recorded_stems = receipt.GetNamedObject(L"cast_stems");
    if (recorded_stems.Size() != source.actors.size()) a::fail("The sealed cast stems do not match the selected voices");
    for (size_t i = 0; i < source.actors.size(); ++i) {
        const auto& actor = source.actors[i];
        const auto& pcm = verified.plan.tracks.at(i).second.pcm;
        Prepared stem;
        stem.samples = verified.plan.samples;
        stem.mixed = pcm;
        auto audio = wav(stem);
        const auto hash = digest(audio);
        if (film::hash(recorded_stems.GetNamedObject(actor.token), L"sha256", "Missing selected voice stem") != hash)
            a::fail("A selected cast stem no longer reproduces the complete per-turn samples");
        stems.push_back(pin(dir, actor.stem, hash, audio.size()));
        selection.voices.emplace(actor.token, hash);
    }
    source.named->before_publish(); // current actor names and active states, not archived/cross-project.
    JsonObject result;
    if (prepare) {
        // Registered copies use the same immutable import API and qualify path
        // as ordinary Project Assets. Source handles remain pinned throughout.
        const auto import = [&](const Input& input, oddtake::assets::AssetKind kind) {
            const auto imported = oddtake::assets::import_asset(project.root, dir / input.name, kind);
            if (imported.asset.sha256 != input.hash) a::fail("Could not register the exact sealed voice input");
        };
        import(worksheet_pin, oddtake::assets::AssetKind::workflow);
        import(script, oddtake::assets::AssetKind::script);
        for (const auto& stem : stems) import(stem, oddtake::assets::AssetKind::voice);
        source.named->before_publish();
        result = publish(project, selection);
    } else {
        result = verified.summary;
        set_text(result, L"status", "named-voice-inputs-verified");
    }
    a::json_string(result, L"draft_id", source.id);
    a::json_string(result, L"voice_bundle_id", std::wstring(id));
    set_text(result, L"voice_bundle_sha256", expected);
    set_text(result, L"script_sha256", source.hash);
    result.SetNamedValue(L"approved", JsonValue::CreateBooleanValue(false));
    result.SetNamedValue(L"visual_media_qualified", JsonValue::CreateBooleanValue(false));
    result.SetNamedValue(L"ready_to_export", JsonValue::CreateBooleanValue(false));
    result.SetNamedValue(L"render_started", JsonValue::CreateBooleanValue(false));
    result.SetNamedValue(L"speaker_and_words_audibly_verified", JsonValue::CreateBooleanValue(false));
    result.SetNamedValue(L"audible_review_required", JsonValue::CreateBooleanValue(true));
    return result;
}
} // namespace oddtake::scene_preparation::named_voice_prepare
