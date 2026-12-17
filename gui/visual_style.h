#pragma once

// The shared Atlas owns the preset identifiers, labels, groups and direction.
// This popup selects intent for the next prepared package, never renderer/output quality.
#include "visual_style_library.h"
#include <windows.h>
#include <memory>

namespace visual_style {
namespace backend=oddtake::render_settings;
inline constexpr UINT first=1, customFirst=100, newStyle=200, savePreview=201;
inline constexpr const auto& choices(){return backend::looks;}
static_assert(choices().size() < customFirst-first);
inline std::wstring widen(std::string_view text){return std::wstring(winrt::to_hstring(text));}
inline std::wstring label(std::string_view id,const backend::CustomStyle* custom=nullptr){
    if(custom&&custom->id==id)return widen(custom->name);
    return widen(backend::look(id).label);
}
inline std::wstring note(std::string_view id){return widen(backend::look(id).subject);}
inline bool apply(UINT picked,std::string& to){
    if(picked<first||size_t(picked-first)>=choices().size())return false;
    to=choices()[picked-first].id;
    return true;
}
inline constexpr auto originalsHeading=L"ODDTAKE Originals";
inline constexpr auto customHeading=L"Saved in this project";
}
