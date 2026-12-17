#pragma once
#include "project_assets.h"

namespace cast::builtin_identity {
namespace a=oddtake::assets::detail;
namespace fs=std::filesystem;
using namespace winrt::Windows::Data::Json;
inline constexpr wchar_t directory[]=L"pending-built-in-cast";
inline constexpr wchar_t receipt[]=L"reference.json";
struct Catalog { const wchar_t* key; const wchar_t* name; };
inline constexpr Catalog entries[]={{L"leon",L"Leon"},{L"mara",L"Mara"}};
inline const Catalog* find(std::wstring_view key){
    for(const auto& entry:entries)if(entry.key==key)return &entry;
    return nullptr;
}
inline bool reserved(std::wstring_view name){
    for(const auto& entry:entries)if(a::equal(entry.name,name))return true;
    return false;
}
struct Record {
    std::wstring id;
    fs::path file;
    std::string hash;
    bool reused=false;
};
inline Record inspect(const a::Project& project,const std::wstring& key,bool reused=false){
    if(!find(key))a::fail("Choose an exact built-in catalog entry.");
    const auto folder=project.root/directory/key;
    const auto pins=a::pin_chain(folder);
    const auto doc=a::json(a::read_file(folder/receipt,true),8192,"Cannot verify the pending cast reference receipt.");
    const auto id=std::wstring(doc.GetNamedString(L"proposed_cast_id",L""));
    const auto leaf=std::wstring(doc.GetNamedString(L"reference",L""));
    const auto hash=winrt::to_string(doc.GetNamedString(L"reference_sha256",L""));
    if(doc.GetNamedString(L"schema",L"")!=L"oddtake-pending-built-in-cast"||
       doc.GetNamedNumber(L"version",0)!=1||doc.GetNamedString(L"project_id",L"")!=project.id||
       doc.GetNamedString(L"catalog_id",L"")!=key||doc.GetNamedString(L"source_kind",L"")!=L"explicitly-chosen-local-reference"||
       !a::guid(id)||id.find_first_not_of(L"0-")==std::wstring::npos||
       (leaf!=L"sheet.png"&&leaf!=L"sheet.jpg")||!a::valid_hash(hash)||
       doc.GetNamedBoolean(L"active",true)||doc.GetNamedBoolean(L"voice_bound",true))
        a::fail("The pending cast identity or source receipt does not match this project.");
    const auto path=folder/leaf;
    const auto file=a::read_file(path,true);
    const auto n=a::length(file);
    if(!n||n>16u*1024u*1024u||a::digest(file,n)!=hash)
        a::fail("The saved cast reference did not pass its checksum.");
    return {id,path,hash,reused};
}
inline void verify_active(const a::Project& project,const std::wstring& key,const std::wstring& id,
                          const std::wstring& name,const std::wstring& sheet,std::wstring_view expected){
    const auto entry=find(key);
    if(!entry||name!=entry->name||!a::guid(id))a::fail("Invalid linked built-in Cast identity.");
    const auto source=inspect(project,key);
    if(source.id!=id||source.file.filename().native()!=sheet||a::widen_ascii(source.hash)!=expected)
        a::fail("The active built-in Cast link does not match the project reference.");
    const auto folder=project.root/L"cast-library"/id;
    const auto pins=a::pin_chain(folder);
    const auto file=a::read_file(folder/sheet,true);
    const auto n=a::length(file);
    if(!n||n>16u*1024u*1024u||a::digest(file,n)!=source.hash)
        a::fail("The active built-in Cast reference changed.");
}
}
