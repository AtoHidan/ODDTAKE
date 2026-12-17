#pragma once

// A package ships the scene-preparation worker next to ODDTAKE.exe.
// Keep the existing developer build tree working without searching PATH,
// CWD, environment overrides, or the user's selected project directory.
#include <filesystem>
#include <windows.h>

namespace production_scene_worker {
namespace fs=std::filesystem;
inline fs::path from_root(const fs::path& root) {
    const auto packaged=root/L"gui"/L"bin"/L"scene-preparation.exe";
    for(const auto& parent:{root/L"gui",packaged.parent_path()}){
        const auto status=GetFileAttributesW(parent.c_str());
        if(status!=INVALID_FILE_ATTRIBUTES&&
           (!(status&FILE_ATTRIBUTE_DIRECTORY)||(status&FILE_ATTRIBUTE_REPARSE_POINT)))return packaged;
    }
    const auto attributes=GetFileAttributesW(packaged.c_str());
    if(attributes!=INVALID_FILE_ATTRIBUTES)return packaged; // caller rejects unsuitable entries
    const auto error=GetLastError();
    if(error!=ERROR_FILE_NOT_FOUND&&error!=ERROR_PATH_NOT_FOUND)return packaged;
    return root/L"temp"/L"scene-preparation-build"/L"Release"/L"scene-preparation.exe";
}
}
