#pragma once
#include <array>
#include <string>
#include <string_view>

namespace scene_ideas {
struct Choice {const wchar_t* name;const wchar_t* note;};
inline constexpr std::array<Choice,6> choices{{
    {L"None",L""},
    {L"Slow reveal",L"Hold the evidence until the other character reacts. Then show one detail that changes what they think."},
    {L"Quick back-and-forth",L"Use short replies. Make each person change tactics, then let one quick answer turn the conversation."},
    {L"Quiet tension",L"Keep the voices understated. Let what they avoid saying tighten the scene until one small decision breaks it."},
    {L"Reaction hold",L"After the turning line, leave one beat for the listener's reaction. Let that reaction shape the next reply."},
    {L"Cold open",L"Start mid-action with a choice already underway. Let the first replies reveal the situation without an introduction."}
}};

}
