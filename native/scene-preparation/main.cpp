#include "named_voice_prepare.h"
#include "production_duration.h"
#include <iostream>

namespace s = oddtake::scene_preparation;
namespace a = s::a;

namespace {
namespace duration = s::duration;

s::Selection selected_assets(int argc, wchar_t** argv, int worksheetArg) {
    s::Selection select{winrt::to_string(winrt::hstring(argv[worksheetArg])), {}, {}};
    for (int i = worksheetArg + 1; i < argc;) {
        const std::wstring_view flag(argv[i++]);
        if (flag == L"--script" && i < argc && !select.script) {
            select.script = winrt::to_string(winrt::hstring(argv[i++]));
        } else if (flag == L"--track" && i + 1 < argc) {
            const auto id = std::wstring(argv[i++]);
            if (!select.voices.emplace(id, winrt::to_string(winrt::hstring(argv[i++]))).second)
                a::fail("A cast track was selected twice");
        } else {
            a::fail("Invalid scene preparation selection");
        }
    }
    return select;
}
void print(const s::JsonObject& report) {std::cout << winrt::to_string(report.Stringify()) << '\n';}

int plan_duration(int argc, wchar_t** argv) {
    if (argc < 3 || (argc - 3) % 3 != 0)
        a::fail("Usage: scene-preparation.exe plan-duration SECONDS [--scene ID SECONDS]...");
    const auto seconds = duration::parse(argv[2]);
    std::vector<duration::AuthoredScene> scene_budgets;
    for (int i = 3; i < argc; i += 3) {
        if (std::wstring_view(argv[i]) != L"--scene")
            a::fail("Specify each authored scene with --scene ID SECONDS");
        scene_budgets.push_back({std::wstring(argv[i + 1]), duration::parse(argv[i + 2])});
    }
    print(duration::report(duration::plan(seconds, scene_budgets)));
    return 0;
}
int check_duration(int argc, wchar_t** argv) {
    if (argc < 5)
        a::fail("Usage: scene-preparation.exe check-duration SECONDS PROJECT_DIR WORKSHEET_SHA256 [--script SHA256] [--track CAST_ID SHA256]...");
    const auto seconds = duration::parse(argv[2]);
    const auto source = s::inspect(a::Project(argv[3]), selected_assets(argc, argv, 4));
    const auto compared = duration::compare(seconds, source.frames, source.fps);
    auto report = duration::report(compared, "imported-worksheet");
    a::json_string(report, L"project_id", source.project);
    a::json_string(report, L"title", source.title);
    report.SetNamedValue(L"inputs", s::input_manifest(source));
    auto locked = report.GetNamedObject(L"locked_timing");
    s::set_number(locked, L"sample_rate_hz", s::sample_rate);
    s::set_number(locked, L"sample_count", source.samples);
    print(report);
    return compared.matches ? 0 : duration::mismatch_exit;
}
int compare_duration(int argc, wchar_t** argv) {
    if (argc != 7 || std::wstring_view(argv[5]) != L"--receipt-sha256")
        a::fail("Usage: scene-preparation.exe compare-duration SECONDS PROJECT_DIR PACKAGE_ID --receipt-sha256 SHA256");
    const auto seconds = duration::parse(argv[2]);
    const auto source = s::film::qualify(a::Project(argv[3]), argv[4], winrt::to_string(winrt::hstring(argv[6])));
    const auto timeline = source.GetNamedObject(L"timeline");
    const auto frames = s::integer(timeline.GetNamedNumber(L"frame_count"), 1, s::max_seconds * 120, "Invalid verified frame count");
    const auto rate = s::integer(timeline.GetNamedNumber(L"frame_rate"), 1, 120, "Invalid verified frame rate");
    const auto compared = duration::compare(seconds, frames, rate);
    auto report = duration::report(compared, "prepared-package");
    for (const auto* key : {L"project_id", L"package_id", L"title", L"provenance_sha256", L"scene_plan_sha256", L"review_audio"})
        report.SetNamedValue(key, source.GetNamedValue(key));
    print(report);
    return compared.matches ? 0 : duration::mismatch_exit;
}
}

int wmain(int argc, wchar_t** argv) {
    try {
        winrt::init_apartment(winrt::apartment_type::single_threaded);
        struct Apartment { ~Apartment() { winrt::uninit_apartment(); } } apartment;
        if (argc >= 2) {
            const auto mode = std::wstring_view(argv[1]);
            if (mode == L"plan-duration") return plan_duration(argc, argv);
            if (mode == L"check-duration") return check_duration(argc, argv);
            if (mode == L"compare-duration") return compare_duration(argc, argv);
            if (mode == L"check-named-voice-scene" || mode == L"prepare-named-voice-scene") {
                if (argc != 9 || std::wstring_view(argv[5]) != L"--receipt-sha256" ||
                    std::wstring_view(argv[7]) != L"--style")
                    a::fail("Usage: scene-preparation.exe check-named-voice-scene|prepare-named-voice-scene PROJECT_DIR DRAFT_ID BUNDLE_ID --receipt-sha256 SHA256 --style STYLE_ID");
                const a::Project project(argv[2]);
                auto source = s::recordings::open(project, argv[3]);
                print(s::named_voice_prepare::run(project, source, argv[4], winrt::to_string(winrt::hstring(argv[6])),
                    winrt::to_string(winrt::hstring(argv[8])), mode == L"prepare-named-voice-scene"));
                return 0;
            }
            if (mode == L"publish-fresh-turn-recordings") {
                if (argc != 6)
                    a::fail("Usage: scene-preparation.exe publish-fresh-turn-recordings PROJECT_DIR DRAFT_ID BINDINGS_FILE SHA256");
                const a::Project project(argv[2]);
                auto source = s::recordings::open(project, argv[3]);
                print(s::turn_recordings::publish_fresh(project, source, argv[4],
                                                       winrt::to_string(winrt::hstring(argv[5]))));
                return 0;
            }
            if (mode == L"check-turn-recordings" || mode == L"publish-turn-recordings") {
                const bool publish = mode == L"publish-turn-recordings";
                if (argc != 5 && (publish || argc != 4))
                    a::fail("Usage: scene-preparation.exe check-turn-recordings PROJECT_DIR DRAFT_ID [BINDINGS_SHA256] or publish-turn-recordings PROJECT_DIR DRAFT_ID BINDINGS_SHA256");
                const a::Project project(argv[2]);
                auto source = s::recordings::open(project, argv[3]);
                if (argc == 4) {
                    print(s::turn_recordings::missing_report(project, source));
                    return s::recordings::missing;
                }
                const auto hash = winrt::to_string(winrt::hstring(argv[4]));
                print(publish ? s::turn_recordings::publish(project, source, hash) :
                                s::turn_recordings::check(project, source, hash).summary);
                return 0;
            }
            if (mode == L"check-recordings" || mode == L"publish-recordings") {
                const bool publish = mode == L"publish-recordings";
                if (argc != 5 && (publish || argc != 4))
                    a::fail("Usage: scene-preparation.exe check-recordings PROJECT_DIR DRAFT_ID [ALIGNMENT_SHA256] or publish-recordings PROJECT_DIR DRAFT_ID ALIGNMENT_SHA256");
                const a::Project project(argv[2]);
                auto source = s::recordings::open(project, argv[3]);
                if (argc == 4) {
                    print(s::recordings::missing_report(project, source));
                    return s::recordings::missing;
                }
                const auto hash = winrt::to_string(winrt::hstring(argv[4]));
                print(publish ? s::recordings::publish(project, source, hash) :
                                s::recordings::check(project, source, hash).summary);
                return 0;
            }
            if (mode == L"stage-draft") {
                if (argc != 4) a::fail("Usage: scene-preparation.exe stage-draft PROJECT_DIR SAVED_DRAFT_JSON");
                print(s::draft::stage(a::Project(argv[2]), argv[3]));
                return 0;
            }
        }
        if (argc >= 2 && (std::wstring_view(argv[1]) == L"qualify-generation" ||
                          std::wstring_view(argv[1]) == L"schedule-shots")) {
            if (argc != 8 || std::wstring_view(argv[4]) != L"--receipt-sha256" ||
                std::wstring_view(argv[6]) != L"--settings")
                a::fail("Usage: scene-preparation.exe qualify-generation|schedule-shots PROJECT_DIR PACKAGE_ID --receipt-sha256 SHA256 --settings SETTINGS_JSON");
            const auto request = a::read_file(argv[7], true);
            const auto settings = s::film::checked_json(request, 64 * 1024, "Malformed or duplicate generation settings");
            const auto report = s::film::qualify(a::Project(argv[2]), argv[3],
                winrt::to_string(winrt::hstring(argv[5])), settings);
            if (std::wstring_view(argv[1]) == L"schedule-shots") {
                const auto plan = report.GetNamedObject(L"shot_schedule");
                print(plan);
                return plan.GetNamedString(L"status") == L"planned" ? 0 : s::schedule::blocked_exit;
            }
            print(report);
            return s::film::no_visual_sources;
        }
        if (argc >= 2 && std::wstring_view(argv[1]) == L"qualify") {
            if (argc != 4 && (argc != 6 || std::wstring_view(argv[4]) != L"--receipt-sha256"))
                a::fail("Usage: scene-preparation.exe qualify PROJECT_DIR PACKAGE_ID [--receipt-sha256 SHA256]");
            std::optional<std::string> expected;
            if (argc == 6) expected = winrt::to_string(winrt::hstring(argv[5]));
            const a::Project project(argv[2]);
            const auto report = s::film::qualify(project, argv[3], expected);
            std::cout << winrt::to_string(report.Stringify()) << '\n';
            return s::film::no_visual_sources;
        }
        if (argc < 4 || (std::wstring_view(argv[1]) != L"check" && std::wstring_view(argv[1]) != L"prepare"))
            a::fail("Usage: scene-preparation.exe check|prepare PROJECT_DIR WORKSHEET_SHA256 [--script SHA256] [--track CAST_ID SHA256]...");
        const bool prepare = std::wstring_view(argv[1]) == L"prepare";
        const auto selection = selected_assets(argc, argv, 3);
        const a::Project project(argv[2]);
        auto result = prepare ? s::publish(project, selection) : s::summary(s::inspect(project, selection));
        std::cout << winrt::to_string(result.Stringify()) << '\n';
        return 0;
    } catch (const winrt::hresult_error& error) {
        std::cerr << "Malformed worksheet or project data: " << winrt::to_string(error.message()) << '\n';
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
    }
    return 2;
}
