#pragma once

// Music timing is a local scratchpad. Never pass user/project paths or arguments
// to the browser. Resolve only the fixed bundle next to this installation.
#include <windows.h>
#include <shellapi.h>
#include <filesystem>
#include <string_view>
#include <iterator>

namespace music_timing {
namespace fs = std::filesystem;
inline fs::path pageFor(const fs::path& exe, decltype(&GetFileAttributesW) attributes=GetFileAttributesW) {
    const auto bin=exe.parent_path(), gui=bin.parent_path();
    if(!exe.is_absolute() || exe.root_name().native().size()!=2 ||
       _wcsicmp(bin.filename().c_str(),L"bin") ||
       _wcsicmp(gui.filename().c_str(),L"gui"))return {};
    const auto drive=GetDriveTypeW(exe.root_path().c_str());
    if(drive!=DRIVE_FIXED && drive!=DRIVE_REMOVABLE)return {};
    const auto plain=[&](const fs::path& path,bool directory){
        const auto attr=attributes(path.c_str());
        return attr!=INVALID_FILE_ATTRIBUTES && !(attr&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DEVICE)) &&
               bool(attr&FILE_ATTRIBUTE_DIRECTORY)==directory;
    };
    // Visit parents first. Do not follow a junction (including one in an installation
    // ancestor) to find an otherwise ordinary-looking HTML or script file.
    auto parent=exe.root_path();
    for(const auto& part:bin.relative_path()){
        if(part==L"."||part==L"..")return {};
        parent/=part;
        if(!plain(parent,true))return {};
    }
    const auto assets=gui/L"assets",root=assets/L"music-timing",branding=gui/L"branding";
    if(!plain(assets,true)||!plain(root,true)||!plain(root/L"vendor",true)||
       !plain(branding,true)||!plain(branding/L"oddtake-jump-cut-mark.png",false))return {};
    for(const auto* name:{L"index.html", L"score.js", L"score.css", L"vendor/Tone.js"})
        if(!plain(root/name,false))return {};
    return root/L"index.html";
}

inline const wchar_t* open(HWND owner, decltype(&ShellExecuteW) launch=ShellExecuteW) {
    wchar_t image[32768]{};
    const DWORD n=GetModuleFileNameW(nullptr,image,DWORD(std::size(image)));
    const auto page=(!n||n>=std::size(image))?fs::path{}:pageFor(fs::path(std::wstring_view(image,n)));
    if(page.empty())return L"Music timing unavailable. Check the local app files.";
    if(reinterpret_cast<INT_PTR>(launch(owner,L"open",page.c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32)
        return L"Could not open Music timing. Check your default browser.";
    return L"Music timing opened in your browser. The film is unchanged.";
}
} // namespace music_timing
