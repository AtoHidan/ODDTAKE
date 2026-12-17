#pragma once

// Explicit pending adoption only: no Cast activation, voice mapping or render.
#include "cast_library.h"
#include "builtin_cast_identity.h"

namespace cast::pending_builtin {
namespace a=oddtake::assets::detail;
using namespace winrt::Windows::Data::Json;
using builtin_identity::directory;
using builtin_identity::receipt;
using builtin_identity::Record;

// Retain the fixture helper that proves cross-project paths are rejected.
inline Record inspect(const a::Project& project,const std::wstring& key,const fs::path& folder,bool reused) {
    if(folder!=project.root/directory/key)a::fail("The pending cast reference belongs to another project.");
    return builtin_identity::inspect(project,key,reused);
}
inline void known_source(const std::wstring& key) {
    if(!builtin_identity::find(key))a::fail("Choose an exact built-in catalog entry.");
}
struct Folder {
    fs::path path;
    bool published=false;
    explicit Folder(const fs::path& root):path(root/(L".pending-"+a::token())){
        if(!CreateDirectoryW(a::native(path).c_str(),nullptr))a::fail("Could not reserve pending cast reference storage.");
    }
    Folder(const Folder&)=delete;
    Folder& operator=(const Folder&)=delete;
    ~Folder(){
        if(!published){
            for(const auto* item:{L"sheet.png",L"sheet.jpg",receipt})DeleteFileW(a::native(path/item).c_str());
            RemoveDirectoryW(a::native(path).c_str());
        }
    }
};
inline Record stage(const a::Project& project,const std::wstring& key,const fs::path& chosen){
    known_source(key);
    const auto input=a::local_path(chosen,false);
    const auto inputFolders=a::pin_chain(input.parent_path());
    const auto inputFile=a::read_file(input);
    const auto n=a::length(inputFile);
    if(!n||n>16u*1024u*1024u)a::fail("Choose a PNG or JPEG production reference up to 16 MB.");
    const auto leaf=cast::format(input);
    const auto hash=a::digest(inputFile,n);
    const auto root=project.root/directory;
    if(!CreateDirectoryW(a::native(root).c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)
        a::fail("Could not open project-owned cast reference storage.");
    const auto rootPin=a::pin_directory(root);
    const auto target=root/key;
    auto existing=[&](){
        auto record=inspect(project,key,target,true);
        if(record.hash!=hash)a::fail("A different reference is already staged for this character. Nothing was replaced.");
        return record;
    };
    if(a::path_exists(target))return existing();
    a::headroom(project.root,n+8192);
    Folder temp(root);
    {
        const auto pinned=a::pin_directory(temp.path);
        a::Temp image(temp.path);
        if(a::digest(inputFile,n,&image.file,project.root)!=hash)a::fail("The selected reference changed during staging.");
        image.promote(temp.path/leaf);
        if(cast::format(temp.path/leaf)!=leaf)a::fail("The copied cast reference is not valid.");
        JsonObject doc;
        doc.SetNamedValue(L"version",JsonValue::CreateNumberValue(1));
        a::json_string(doc,L"schema",L"oddtake-pending-built-in-cast");
        a::json_string(doc,L"project_id",project.id);
        a::json_string(doc,L"catalog_id",key);
        a::json_string(doc,L"proposed_cast_id",a::token());
        a::json_string(doc,L"source_kind",L"explicitly-chosen-local-reference");
        a::json_string(doc,L"reference",leaf);
        a::json_string(doc,L"reference_sha256",a::widen_ascii(hash));
        doc.SetNamedValue(L"active",JsonValue::CreateBooleanValue(false));
        doc.SetNamedValue(L"voice_bound",JsonValue::CreateBooleanValue(false));
        const auto data=winrt::to_string(doc.Stringify());
        a::Temp metadata(temp.path);
        a::write_exact(metadata.file,{reinterpret_cast<const unsigned char*>(data.data()),data.size()});
        metadata.promote(temp.path/receipt);
    }
    if(!MoveFileExW(a::native(temp.path).c_str(),a::native(target).c_str(),MOVEFILE_WRITE_THROUGH)){
        if(a::path_exists(target))return existing();
        a::fail("Could not publish the cast reference; no identity was activated.");
    }
    temp.published=true;
    return inspect(project,key,target,false);
}
}
