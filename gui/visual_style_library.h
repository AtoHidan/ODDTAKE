#pragma once

// A small, project-owned library of immutable art direction cards. A saved
// style is text only. Never read or resolve a filesystem path from a style.
#include "project_assets.h"
#include "../native/render-settings/settings.h"
#include "../native/render-settings/custom_styles.h"

namespace visual_style::library {
namespace backend=oddtake::render_settings;
namespace a=oddtake::assets::detail;
namespace fs=std::filesystem;
using backend::CustomStyle;
using namespace winrt::Windows::Data::Json;
inline constexpr size_t maxStyles=16;
inline constexpr a::U64 maxRecordBytes=8192;

inline JsonObject json(const CustomStyle& style) {
    backend::validate_custom_style(style);
    JsonObject result;
    for(const auto& [key,data]:std::array<std::pair<const wchar_t*,std::string_view>,3>{
        {{L"id",style.id},{L"name",style.name},{L"direction",style.direction}}})
        result.SetNamedValue(key,JsonValue::CreateStringValue(winrt::to_hstring(data)));
    return result;
}
inline CustomStyle decode(const JsonObject& doc) {
    if(doc.Size()!=3)a::fail("Invalid visual style data");
    CustomStyle style{winrt::to_string(doc.GetNamedString(L"id",L"")),winrt::to_string(doc.GetNamedString(L"name",L"")),
                      winrt::to_string(doc.GetNamedString(L"direction",L""))};
    backend::validate_custom_style(style);return style;
}
inline const CustomStyle* find(const std::vector<CustomStyle>& styles,std::string_view id){
    const auto at=std::find_if(styles.begin(),styles.end(),[&](const auto& style){return style.id==id;});
    return at==styles.end()?nullptr:&*at;
}
inline std::vector<CustomStyle> list(const a::Project& project, const fs::path& directory){
    std::vector<CustomStyle> styles;
    for(const auto& entry:fs::directory_iterator(directory)){
        const auto path=entry.path();
        if(path.extension()!=L".json")continue;
        const auto stem=path.stem().native();
        // This directory belongs to visual styles, but ignore unrelated
        // filenames and interrupted .pending writes. Open known IDs only.
        if(stem.size()!=43||!stem.starts_with(L"custom-")||
           !std::all_of(stem.begin(),stem.end(),[](wchar_t c){return c>=L' '&&c<=L'~';}))continue;
        const auto id=winrt::to_string(winrt::hstring(stem));
        if(!backend::custom_style_id(id))continue;
        if(styles.size()>=maxStyles)a::fail("This project can save up to 16 custom styles");
        const auto file=a::read_file(path,true);
        const auto doc=a::json(file,maxRecordBytes,"Invalid saved visual style");
        if(doc.Size()!=4||doc.GetNamedString(L"schema",L"")!=L"oddtake-custom-visual-style"||
           doc.GetNamedNumber(L"version",0)!=1||doc.GetNamedString(L"project_id",L"")!=project.id)
            a::fail("A saved visual style belongs to a different project or version");
        auto style=decode(doc.GetNamedObject(L"style"));
        if(style.id!=id)a::fail("A saved visual style ID does not match its file");
        styles.push_back(std::move(style));
    }
    std::sort(styles.begin(),styles.end(),[](const auto& lhs,const auto& rhs){return lhs.name<rhs.name;});
    return styles;
}
inline std::vector<CustomStyle> load(const fs::path& path,const std::wstring& projectId){
    const a::Project project(path);
    if(project.id!=projectId)a::fail("The active project no longer matches this style library");
    const auto directory=project.root/L"visual-styles";
    if(!a::path_exists(directory))return {};
    const auto pinned=a::pin_directory(directory);
    return list(project,directory);
}
inline CustomStyle save(const fs::path& path,const std::wstring& projectId,
                        const std::wstring& name,const std::wstring& direction){
    const a::Project project(path);
    if(project.id!=projectId)a::fail("The active project no longer matches this style library");
    auto id=winrt::to_string(winrt::hstring(a::token()));
    for(auto& c:id)if(c>='A'&&c<='F')c=static_cast<char>(c-'A'+'a');
    CustomStyle style{std::string(backend::custom_prefix)+id,winrt::to_string(winrt::hstring(name)),
                       winrt::to_string(winrt::hstring(direction))};
    backend::validate_custom_style(style);
    const auto directory=project.root/L"visual-styles";
    if(!CreateDirectoryW(a::native(directory).c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)
        a::fail("Could not create project-owned style storage");
    const auto pinned=a::pin_directory(directory);
    const auto styles=list(project,directory);
    if(styles.size()>=maxStyles)a::fail("This project can save up to 16 custom styles");
    auto namesMatch=[&](std::string_view other){
        const auto wide=winrt::to_hstring(other);
        return CompareStringOrdinal(name.c_str(),-1,wide.c_str(),-1,TRUE)==CSTR_EQUAL;
    };
    if(std::any_of(styles.begin(),styles.end(),[&](const auto& row){return namesMatch(row.name);})||
       std::any_of(backend::looks.begin(),backend::looks.end(),[&](const auto& row){return namesMatch(row.label);}))
        a::fail("Choose a different style name; this project already has that name");
    JsonObject doc;
    a::json_string(doc,L"schema",L"oddtake-custom-visual-style");
    a::json_string(doc,L"project_id",project.id);
    doc.SetNamedValue(L"version",JsonValue::CreateNumberValue(1));
    doc.SetNamedValue(L"style",json(style));
    const auto bytes=winrt::to_string(doc.Stringify());
    a::Temp pending(directory);
    a::write_exact(pending.file,{reinterpret_cast<const unsigned char*>(bytes.data()),bytes.size()});
    // Unique per-style path; never replace the user's prior definition.
    pending.promote(directory/(std::wstring(style.id.begin(),style.id.end())+L".json"));
    return style;
}
}
