#pragma once
#include "dialogue_brief.h"
#include <array>

namespace scene_types {
struct Option { const wchar_t *id,*label,*direction; };
// IDs are stable on the wire. The click order does not change planning priorities.
inline constexpr Option options[]={
    {L"dialogue",L"Dialogue",L"Let the exchange drive the scene and show the listener's reactions."},
    {L"action",L"Action",L"Give the characters purposeful movement that changes the situation."},
    {L"cinematic",L"Cinematic",L"Use the setting, light and changes of viewpoint to reveal story details."},
    {L"montage",L"Montage",L"Connect short visual beats through a continuing action or motif."},
    {L"custom",L"Custom",L"Follow the specific staging in the brief, filling in only unspecified details."}
};
inline constexpr int optionCount=int(std::size(options));
class Selection {
    std::array<bool,optionCount> included{};
    bool chosen=false;
public:
    bool explicitlyChosen()const{return chosen;}
    bool selected(int i)const{return i>=0&&i<optionCount&&included[size_t(i)];}
    void toggle(int i){
        if(i>=0&&i<optionCount){included[size_t(i)]=!selected(i);chosen=true;}
    }
    int count()const{
        int result=0;
        for(bool item:included)if(item)++result;
        return result;
    }
    std::wstring labels()const{
        std::wstring result;
        for(int i=0;i<optionCount;++i)if(selected(i)){
            if(!result.empty())result+=L", ";
            result+=options[i].label;
        }
        return result;
    }
    // Preserve the writer's existing brief/notes contract. Never add directions to spoken text.
    std::wstring writingPrompt(const std::wstring& text,bool decide)const{
        std::wstring input=text;
        if(decide&&dialogue_brief::trimmed(input).empty())
            input=L"Invent an original short of about 55 seconds. Give the character or characters clear goals, "
                  L"a visual clue that changes the outcome, and a payoff the audience can see.";
        if(!count()||dialogue_brief::trimmed(input).empty())return input;
        const auto normalized=dialogue_brief::normalize(input);
        input+=L"\r\n";
        if(!dialogue_brief::split(normalized).explicitNotes){
            input+=dialogue_brief::marker;
            input+=L" ";
        }
        input+=L"Scene types: "+labels()+L". Combine these in one scene. Choose a location and background "
               L"that support the action unless already specified. Keep the author's instructions first.";
        for(int i=0;i<optionCount;++i)if(selected(i)){
            input+=L" ";
            input+=options[i].direction;
        }
        return input;
    }
};
}
