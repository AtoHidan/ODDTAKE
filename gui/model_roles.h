#pragma once
// Only desktop actions that actually start a model consult this policy.
// A job receives an immutable child environment; no process/global env edits.
#include <windows.h>
#include <filesystem>
#include <string>
#include <vector>
#include <cwchar>
#include <stdexcept>
#include <iterator>

namespace model_roles {
namespace fs=std::filesystem;
using std::wstring;
enum class Role { writer,video,dialogue,none };
inline constexpr auto writerKey=L"ODDTAKE_LOCAL_WRITER_MODEL";
inline bool supported(Role role,const wstring& value){
    return (role==Role::writer&&(value==L"ornith"||value==L"qwen"))||
           (role==Role::video&&value==L"ltx")||(role==Role::dialogue&&value==L"custom");
}
inline constexpr const wchar_t* defaultFor(Role role){
    return role==Role::writer?L"ornith":role==Role::video?L"ltx":role==Role::dialogue?L"custom":L"";
}
inline wstring initial(Role role){
    if(role!=Role::writer)return defaultFor(role);
    wchar_t text[16]{};
    SetLastError(ERROR_SUCCESS);
    const auto n=GetEnvironmentVariableW(writerKey,text,DWORD(std::size(text)));
    if(!n&&GetLastError()==ERROR_ENVVAR_NOT_FOUND)return defaultFor(role);
    if(!n||n>=std::size(text))return {};
    if(!_wcsicmp(text,L"ornith"))return L"ornith";
    if(!_wcsicmp(text,L"qwen"))return L"qwen";
    return {}; // explicit unknown override: never silently switch
}
inline constexpr DWORD disallowedEntry=FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_OFFLINE;
enum class Entry { missing,unusable,ordinary };
inline constexpr Entry preferenceEntry(DWORD attributes,DWORD error){
    if(attributes==INVALID_FILE_ATTRIBUTES)
        return error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND?Entry::missing:Entry::unusable;
    return attributes&disallowedEntry?Entry::unusable:Entry::ordinary;
}
struct Preferences {
    fs::path directory;
    fs::path file(Role role)const{
        return directory/(role==Role::writer?L"writer.role":role==Role::video?L"video.role":L"dialogue.role");
    }
    bool usable(bool create)const{
        if(!directory.is_absolute()||directory.root_name().native().size()!=2||
           GetDriveTypeW(directory.root_path().c_str())!=DRIVE_FIXED)return false;
        auto at=directory.root_path();
        for(const auto& part:directory.relative_path()){
            if(part==L".."||part==L".")return false;
            at/=part;
            auto attr=GetFileAttributesW(at.c_str());
            if(attr==INVALID_FILE_ATTRIBUTES){
                const auto error=GetLastError();
                if(error!=ERROR_FILE_NOT_FOUND&&error!=ERROR_PATH_NOT_FOUND)return false;
                if(!create)return true;
                if(!CreateDirectoryW(at.c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)return false;
                attr=GetFileAttributesW(at.c_str());
            }
            if(!(attr&FILE_ATTRIBUTE_DIRECTORY)||attr&(FILE_ATTRIBUTE_OFFLINE|FILE_ATTRIBUTE_REPARSE_POINT))return false;
        }
        return true;
    }
    wstring read(Role role)const{
        if(role==Role::none)return {};
        // No reliable parent store: leave the pre-existing routes unmanaged.
        // In a usable store only actual absence means default; an unusable
        // entry could hold an explicit Off or another model. Never follow it.
        if(directory.empty()||!usable(false))return initial(role);
        const auto path=file(role);
        const auto attr=GetFileAttributesW(path.c_str());
        const auto entry=preferenceEntry(attr,attr==INVALID_FILE_ATTRIBUTES?GetLastError():ERROR_SUCCESS);
        if(entry==Entry::missing)return initial(role);
        if(entry!=Entry::ordinary)return {};
        auto h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,
                           OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(h==INVALID_HANDLE_VALUE)return {}; // a known explicit preference could not be read
        char bytes[16]{};
        DWORD length=0;
        BY_HANDLE_FILE_INFORMATION info{};
        const auto ok=GetFileInformationByHandle(h,&info)&&!(info.dwFileAttributes&disallowedEntry)&&
                      ReadFile(h,bytes,sizeof bytes,&length,nullptr);
        CloseHandle(h);
        if(!ok)return {};
        if(!length||length==sizeof bytes)return {};
        wstring value;
        for(DWORD i=0;i<length;++i)value.push_back(static_cast<unsigned char>(bytes[i]));
        return value==L"off"||supported(role,value)?value:wstring{};
    }
    // One small file per role: a change cannot reset another role or edit a project.
    bool save(Role role,const wstring& value)const{
        if(role==Role::none||(value!=L"off"&&!supported(role,value))||!usable(true))return false;
        const auto path=file(role);
        const auto attributes=GetFileAttributesW(path.c_str());
        if(preferenceEntry(attributes,attributes==INVALID_FILE_ATTRIBUTES?GetLastError():ERROR_SUCCESS)==Entry::unusable)
            return false;
        const auto temp=path.native()+L"."+std::to_wstring(GetCurrentProcessId())+L".tmp";
        std::string text;
        for(const auto c:value)text.push_back(static_cast<char>(c)); // only whitelisted ASCII keys
        auto h=CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(h==INVALID_HANDLE_VALUE)return false;
        DWORD done=0;
        const bool ok=WriteFile(h,text.data(),DWORD(text.size()),&done,nullptr)&&done==text.size()&&FlushFileBuffers(h);
        CloseHandle(h);
        if(ok&&MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
            return read(role)==value;
        DeleteFileW(temp.c_str());return false;
    }
    bool allow(Role role,wstring& notice,wstring* writer=nullptr)const{
        const auto value=read(role);
        if(writer)writer->clear();
        if(!supported(role,value)){
            const auto name=role==Role::writer?L"Scriptwriting":role==Role::video?L"Video":L"Dialogue voice";
            notice=wstring(name)+(value==L"off"?L" is off. Enable it in Model Hub.":L" needs a valid choice in Model Hub.");
            return false;
        }
        if(writer)*writer=value;
        return true;
    }
};
inline std::vector<wchar_t> jobEnvironment(const wstring& writer){
    if(writer.empty())return {}; // staged script, take selection, playback or export
    if(!supported(Role::writer,writer))throw std::runtime_error("Choose a scriptwriter in Model Hub.");
    struct Env {LPWCH p=GetEnvironmentStringsW();~Env(){if(p)FreeEnvironmentStringsW(p);}} env;
    if(!env.p)throw std::runtime_error("Could not read the local runtime settings.");
    const auto setting=wstring(writerKey)+L"="+writer;
    std::vector<wchar_t> block;
    bool added=false;
    for(const wchar_t* item=env.p;*item;item+=std::wcslen(item)+1){
        const auto equal=std::wcschr(item+1,L'=');
        const auto cmp=CompareStringOrdinal(item,equal?int(equal-item):-1,writerKey,-1,TRUE);
        if(!cmp)throw std::runtime_error("Could not check the local runtime settings.");
        if(cmp==CSTR_EQUAL)continue;
        if(!added&&cmp==CSTR_GREATER_THAN){
            block.insert(block.end(),setting.c_str(),setting.c_str()+setting.size()+1);added=true;
        }
        block.insert(block.end(),item,item+std::wcslen(item)+1);
    }
    if(!added)block.insert(block.end(),setting.c_str(),setting.c_str()+setting.size()+1);
    block.push_back(0);
    return block;
}
} // namespace model_roles
