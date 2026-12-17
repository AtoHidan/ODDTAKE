#pragma once

#include "projects.h"
#include "production_desk.h"
#include "production_duration_ui.h"

namespace production_start {
inline constexpr UINT untitled=1,builtIn=2,firstNamed=10;

// Detached planning stays in memory. A saved project never inherits another
// project's worksheet, style file, prepared package or media.
struct Draft {
    production_desk::Output output;
    production_duration_ui::Target target;
    std::string style="ps2-cutscene";
};

inline std::wstring menuLabel(std::wstring text){
    for(std::size_t at=0;(at=text.find(L'&',at))!=std::wstring::npos;at+=2)text.insert(at,1,L'&');
    return text;
}
inline HMENU projectMenu(const projects::Index& index,const std::wstring& current){
    const auto menu=CreatePopupMenu();
    if(!menu)return nullptr;
    auto add=[&](UINT command,const std::wstring& name,bool chosen){
        return AppendMenuW(menu,MF_STRING|(chosen?MF_CHECKED:0),command,menuLabel(name).c_str())!=FALSE;
    };
    bool ok=add(untitled,L"Untitled (session draft)",current.empty())&&
            add(builtIn,L"Good Company (built-in reference)",current==projects::legacy);
    if(index.available&&!index.entries.empty()){
        ok=ok&&AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        for(std::size_t i=0;i<index.entries.size()&&ok;++i){
            const auto& project=index.entries[i];
            ok=add(firstNamed+UINT(i),project.name,project.id==current);
        }
    }
    if(!ok){DestroyMenu(menu);return nullptr;}
    return menu;
}

// A worksheet-specific entry should not import arbitrary workflow graphs.
// Keep the opened source and parent chain pinned through the existing guarded
// copy so the file that passed the format check is the one copied.
inline auto importWorksheet(const std::filesystem::path& project,const std::filesystem::path& chosen){
    namespace native=oddtake::scene_preparation;
    namespace assets=oddtake::assets;
    namespace a=assets::detail;
    const auto path=a::local_path(chosen,false);
    if(path.extension()!=L".json"&&!projects::equal(path.extension().native(),L".json"))
        a::fail("Choose an ODDTAKE production worksheet JSON file");
    const auto folders=a::pin_chain(path.parent_path());
    const auto source=a::read_file(path);
    const auto doc=native::worksheet_json(source);
    if(doc.GetNamedString(L"schema",L"")!=L"oddtake-production-worksheet"||doc.GetNamedNumber(L"version",0)!=1)
        a::fail("Choose an ODDTAKE production worksheet v1, not a workflow graph");
    native::Prepared checked;
    native::parse_format(doc,checked);
    return assets::import_asset(project,path,assets::AssetKind::workflow);
}
}
