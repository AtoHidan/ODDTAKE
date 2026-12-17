#pragma once

// A mutable project preference, separate from immutable prepared/render inputs.
#include "visual_style_library.h"
#include <optional>

namespace visual_style::selection {
namespace lib=library;
namespace a=lib::a;
namespace fs=lib::fs;
namespace backend=lib::backend;
using namespace winrt::Windows::Data::Json;
inline constexpr auto filename=L"visual-style-selection.json";
struct Style {
    std::string id;
    std::optional<backend::CustomStyle> custom;
    bool operator==(const Style&)const=default;
};
inline JsonObject record(const a::Handle& file,const a::Project& project){
    const auto doc=a::json(file,lib::maxRecordBytes,"Invalid selected visual style");
    if(doc.Size()!=4||doc.GetNamedString(L"schema",L"")!=L"oddtake-selected-visual-style"||
       doc.GetNamedNumber(L"version",0)!=1||doc.GetNamedString(L"project_id",L"")!=project.id)
        a::fail("The selected style file has a different project or version");
    return doc.GetNamedObject(L"style");
}
inline void validate(const Style& style,const std::vector<backend::CustomStyle>& custom){
    if(style.custom){
        const auto* existing=lib::find(custom,style.id);
        if(!existing||*existing!=*style.custom)a::fail("The selected custom style no longer matches this project");
    }else if(std::none_of(backend::looks.begin(),backend::looks.end(),[&](const auto& look){return look.id==style.id;}))
        a::fail("Choose a supported Visual style from the Atlas");
}
inline Style decode(const JsonObject& obj){
    Style result{winrt::to_string(obj.GetNamedString(L"scene",L"")),{}};
    if(obj.Size()==2){
        const auto saved=obj.GetNamedArray(L"custom");
        if(saved.Size()!=1)a::fail("Invalid saved custom style selection");
        result.custom=lib::decode(saved.GetObjectAt(0));
    }else if(obj.Size()!=1)a::fail("Invalid selected visual style");
    return result;
}
inline std::optional<Style> load(const fs::path& path,const std::wstring& projectId,
                                  const std::vector<backend::CustomStyle>& custom){
    const a::Project project(path);
    if(project.id!=projectId)a::fail("The active project no longer matches this style selection");
    const auto target=project.root/filename;
    if(!a::path_exists(target))return {};
    const auto file=a::read_file(target,true);
    auto result=decode(record(file,project));validate(result,custom);
    return result;
}
inline void save(const fs::path& path,const std::wstring& projectId,const Style& style){
    const a::Project project(path);
    if(project.id!=projectId)a::fail("The active project no longer matches this style selection");
    validate(style,style.custom?lib::load(path,projectId):std::vector<backend::CustomStyle>{});
    const auto target=project.root/filename;
    const bool replacing=a::path_exists(target);

    if(replacing){
        const auto previous=a::read_file(target,true);
        // Never replace an unrelated, redirected or incompatible file.
        const auto before=decode(record(previous,project));
        if(before==style)return;
    }
    JsonObject doc, choice;
    a::json_string(doc,L"schema",L"oddtake-selected-visual-style");
    a::json_string(doc,L"project_id",project.id);
    doc.SetNamedValue(L"version",JsonValue::CreateNumberValue(1));
    choice.SetNamedValue(L"scene",JsonValue::CreateStringValue(winrt::to_hstring(style.id)));
    if(style.custom){
        JsonArray definitions;
        definitions.Append(lib::json(*style.custom));
        choice.SetNamedValue(L"custom",definitions);
    }
    doc.SetNamedValue(L"style",choice);
    const auto bytes=winrt::to_string(doc.Stringify());
    a::Temp pending(project.root);
    a::write_exact(pending.file,{reinterpret_cast<const unsigned char*>(bytes.data()),bytes.size()});
    pending.promote(target,replacing);
}
}
