#pragma once
#include "workspace_next_action.h"

// A next click is a live command, not the latest worksheet or a claim that media exists.
namespace production_navigation {
enum class Action {
    none, script, cast, add_character, write, surprise, stage_draft, stage_dialogue, setup_previews,
    open_previews, back_to_script, generate_voices, prepare_voices,
    prepare_worksheet, check_worksheet, review_worksheet, generate_worksheet, open_worksheet_queue
};
using Next=workspace_navigation::NextAction<Action>;
enum class Voice { closed, unavailable, needs_choices, can_generate, can_prepare };
enum class Worksheet { none, unprepared, unchecked, review, generate, queue };
struct Facts {
    int step{};  // 0 Describe, 1 Script, 2 Plan, 3 Preview.
    bool busy{}, auto_running{}, auto_review{};
    bool editor_lines{}, saved_draft{}, writer_draft{}, selected_cast{}, premise{}, characters_missing{};
    Voice voice{};
    Worksheet worksheet{};
};
constexpr Next next(Facts f){
    using enum Action;
    if(f.auto_running)return {open_previews,L"Open preview progress",L"See finished clips and any warnings. This doesn't start another job."};
    if(f.busy)return {none,L"Working...",L"Your script and completed clips stay available."};
    switch(f.voice){
    case Voice::unavailable:
        return {back_to_script,L"Back to script",L"Voice choices didn't load. Your script is still saved."};
    case Voice::needs_choices:
        return {none,L"Choose voices",L"Pick one voice per speaker and enter the scene setting."};
    case Voice::can_generate:
        return {generate_voices,L"Generate voices",L"Records the dialogue without making video."};
    case Voice::can_prepare:
        return {prepare_voices,L"Prepare scene with voices",L"Checks the manual recordings and their timing."};
    default: break;
    }
    if(!f.selected_cast&&!f.saved_draft&&(f.step==1||(f.step==0&&(f.premise||f.editor_lines)))){
        if(f.characters_missing)return {add_character,L"Add a character",L"Opens New character in Cast without changing your script."};
        return {cast,L"Choose cast",L"Select who speaks before staging or generating a script."};
    }
    if(f.step==0)
        return {script,L"Open script",L"Write, paste, or import dialogue. Use Let AI Decide to draft it instead."};
    if(f.saved_draft){
        if(f.step==3&&f.auto_review)
            return {open_previews,L"Open scene previews",L"Review the separate clips. Only Produce combines them."};
        return {setup_previews,L"Set up scene previews",L"Opens the saved script in preview setup. No video starts yet."};
    }
    if(f.step==1){
        if(f.editor_lines)
            return {f.writer_draft?stage_draft:stage_dialogue,f.writer_draft?L"Stage draft":L"Stage dialogue",
                L"Save these exact lines and speakers for preview setup."};
        return {f.premise?write:surprise,f.premise?L"Generate script":L"Let AI Decide",L"No scenes or video are generated at this step."};
    }
    if(f.editor_lines)return {script,L"Open script",L"Stage your edited dialogue before setting up new previews."};
    if(f.step==3&&f.auto_review)return {open_previews,L"Open scene previews",L"See the available clips without starting a new job."};
    switch(f.worksheet){
    case Worksheet::unprepared:
        return {prepare_worksheet,L"Prepare worksheet",L"Checks the selected imported scene and its recordings."};
    case Worksheet::unchecked:
        return {check_worksheet,L"Check worksheet inputs",L"No new video starts until you generate candidates."};
    case Worksheet::review:
        return {review_worksheet,L"Review worksheet shots",L"See the inputs needed for the imported scene."};
    case Worksheet::generate:
        return {generate_worksheet,L"Generate worksheet shots",L"Generate candidates for this imported scene only."};
    case Worksheet::queue:
        return {open_worksheet_queue,L"Open worksheet shot queue",L"Read the generation status for this imported scene."};
    default:
        return {script,L"Open script",L"Stage a script first, or import a worksheet in Plan Production."};
    }
}
} // namespace production_navigation
