#pragma once

// Native local voice-profile store and optional description-to-audition provider.
#include "gallery.h"
#include <objbase.h>
#include <commdlg.h>
#include <map>

namespace voice {
using namespace winrt::Windows::Data::Json;
namespace fs=std::filesystem;
inline constexpr const wchar_t* established=L"established";
inline constexpr const wchar_t* unassigned=L"none";
inline constexpr const wchar_t* ids[]={L"leon",L"mara"};
inline bool builtIn(std::wstring_view id){return id==ids[0]||id==ids[1];}
inline const wchar_t* originalSelection(std::wstring_view id){return builtIn(id)?established:unassigned;}

inline std::wstring tag() {
    GUID id{};
    wchar_t result[40]{};
    if(CoCreateGuid(&id)!=S_OK||!StringFromGUID2(id,result,40))
        throw std::runtime_error("Cannot allocate a unique voice profile");
    return std::wstring(result+1,36);
}
inline fs::path environment(const wchar_t* name) {
    wchar_t result[32768]{};
    auto n=GetEnvironmentVariableW(name,result,DWORD(std::size(result)));
    return n&&n<std::size(result)?fs::path(result):fs::path();
}
inline fs::path storePath() {
    const auto custom=environment(L"ODDTAKE_VOICE_PROFILE_DIR");
    if(!custom.empty())return fs::absolute(custom);
    const auto local=environment(L"LOCALAPPDATA");
    if(local.empty())throw std::runtime_error("No local application data path");
    return local/L"ODDTAKE"/L"Good Company"/L"voice-profiles";
}
inline bool validId(std::wstring_view id) {
    if(id.size()!=36)return false;
    for(size_t i=0;i<36;i++) {
        const auto c=id[i];
        if(i==8||i==13||i==18||i==23) { if(c!=L'-')return false; }
        else if(!((c>=L'0'&&c<=L'9')||(c>=L'a'&&c<=L'f')||(c>=L'A'&&c<=L'F')))return false;
    }
    return true;
}
inline std::wstring trim(std::wstring_view in) {
    auto from=in.find_first_not_of(L" \t\r\n"), to=in.find_last_not_of(L" \t\r\n");
    return from==std::wstring_view::npos?L"":std::wstring(in.substr(from,to-from+1));
}
inline void jsonString(JsonObject& object,const wchar_t* key,const std::wstring& value) {
    object.SetNamedValue(key,JsonValue::CreateStringValue(winrt::hstring(value)));
}
inline void writeJson(const fs::path& path,const JsonObject& object) {
    const auto bytes=winrt::to_string(object.Stringify());
    std::ofstream out(path,std::ios::binary|std::ios::trunc);
    out.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
    out.close();
    if(!out)throw std::runtime_error("Could not write voice profile data");
}
inline constexpr std::uintmax_t maxMetadataBytes=1024u*1024u;
struct AuditionChanged : std::runtime_error {
    AuditionChanged():std::runtime_error("Audition changed before save"){}
};
struct ProfileCapacity : std::runtime_error {
    ProfileCapacity():std::runtime_error("Voice profile metadata exceeds its read limit"){}
};
inline JsonObject readJson(const fs::path& path) {
    std::ifstream in(path,std::ios::binary);
    if(!in||fs::file_size(path)>maxMetadataBytes)throw std::runtime_error("Cannot read voice profiles");
    const std::string bytes{std::istreambuf_iterator<char>(in),{}};
    return JsonObject::Parse(winrt::to_hstring(bytes));
}
struct Profile { std::wstring id,name,description,origin,transcript; };
struct Character {
    std::wstring defaultId=unassigned;
    std::vector<Profile> profiles;
};

class Store {
    fs::path root;
    std::map<std::wstring,Character> records;
    Character& ensure(const std::wstring& key){
        if(!builtIn(key)&&!validId(key))throw std::runtime_error("Invalid character identity");
        auto [at,added]=records.try_emplace(key);
        if(added)at->second.defaultId=originalSelection(key);
        return at->second;
    }
    fs::path metadata(bool custom) const {return root/(custom?L"custom-profiles.json":L"profiles.json");}
    bool loadScope(bool custom) {
        try {
            const auto file=metadata(custom);
            if(!fs::exists(file))return true;
            const auto doc=readJson(file);
            if(doc.GetNamedNumber(L"version")!=1)throw std::runtime_error("Unknown profile format");
            const auto chars=doc.GetNamedObject(L"characters");
            if(chars.Size()>(custom?512u:2u))throw std::runtime_error("Too many character profile records");
            std::map<std::wstring,Character> staged;
            for(const auto& item:chars) {
                const std::wstring key(item.Key());
                if((custom?!validId(key):!builtIn(key))||
                   std::any_of(staged.begin(),staged.end(),[&](const auto& entry){return _wcsicmp(key.c_str(),entry.first.c_str())==0;}))
                    throw std::runtime_error("Invalid character record for this profile store");
                const auto data=item.Value().GetObject();
                Character row{std::wstring(data.GetNamedString(L"default")),{}};
                const auto profiles=data.GetNamedArray(L"profiles");
                if(profiles.Size()>32)throw std::runtime_error("Too many stored voice profiles");
                for(unsigned i=0;i<profiles.Size();i++) {
                    const auto saved=profiles.GetObjectAt(i);
                    Profile p{std::wstring(saved.GetNamedString(L"id")),std::wstring(saved.GetNamedString(L"name")),
                              std::wstring(saved.GetNamedString(L"description")),std::wstring(saved.GetNamedString(L"origin")),
                              std::wstring(saved.GetNamedString(L"transcript",L""))};
                    if(!validId(p.id)||trim(p.name).empty()||trim(p.description).empty()||p.name.size()>48||p.description.size()>1500||
                       (p.origin!=L"provider"&&p.origin!=L"imported")||
                       std::any_of(row.profiles.begin(),row.profiles.end(),[&](const Profile& prior){return _wcsicmp(prior.id.c_str(),p.id.c_str())==0;}))
                        throw std::runtime_error("Invalid saved voice profile");
                    row.profiles.push_back(std::move(p));
                }
                if(row.defaultId!=originalSelection(key)&&
                   std::none_of(row.profiles.begin(),row.profiles.end(),[&](const Profile& p){return p.id==row.defaultId;}))
                    throw std::runtime_error("Missing voice default metadata");
                staged.emplace(key,std::move(row));
            }
            if(!custom&&staged.size()!=2)throw std::runtime_error("Built-in profile records are incomplete");
            for(auto& [key,row]:staged)records.insert_or_assign(key,std::move(row));
            return true;
        }catch(...){return false;}
    }
public:
    bool available=false,customAvailable=false;
    void open(fs::path location) {
        root=std::move(location);
        records.clear();ensure(ids[0]);ensure(ids[1]);
        // The older Windows shell may still write profiles.json. Never put
        // new Cast metadata in its two-character file.
        available=loadScope(false);
        customAvailable=loadScope(true);
    }
    bool ready(const std::wstring& key) const{return builtIn(key)?available:customAvailable;}
    const Character& character(const std::wstring& key) const {
        static const Character builtin{established,{}}, missing{};
        const auto at=records.find(key);
        return at!=records.end()?at->second:(builtIn(key)?builtin:missing);
    }
    const Character& character(int actor) const{return character(ids[actor]);}
    const Profile* find(const std::wstring& key,const std::wstring& id) const {
        const auto& rows=character(key).profiles;
        auto at=std::find_if(rows.begin(),rows.end(),[&](const Profile& p){return p.id==id;});
        return at==rows.end()?nullptr:&*at;
    }
    const Profile* active(const std::wstring& key) const {return ready(key)?find(key,character(key).defaultId):nullptr;}
    const Profile* active(int actor) const{return active(ids[actor]);}
    fs::path audition(const std::wstring& key,const Profile& p) const{return root/key/(p.id+L".wav");}

    std::vector<short> preview(const std::wstring& key) const {
        if(const auto* p=active(key)){
            try{return gallery::readPcm(audition(key,*p));}catch(...){}
        }
        return {};
    }
    void persist(const std::wstring& character) const {
        if(!ready(character))throw std::runtime_error("Voice profile store unavailable");
        fs::create_directories(root);
        const bool custom=!builtIn(character);
        JsonObject doc,chars;
        doc.SetNamedValue(L"version",JsonValue::CreateNumberValue(1));
        for(const auto& [key,record]:records) {
            if(builtIn(key)==custom)continue;
            JsonObject row;
            JsonArray profiles;
            jsonString(row,L"default",record.defaultId);
            for(const auto& p:record.profiles) {
                JsonObject item;
                jsonString(item,L"id",p.id);jsonString(item,L"name",p.name);
                jsonString(item,L"description",p.description);jsonString(item,L"origin",p.origin);
                jsonString(item,L"transcript",p.transcript);
                jsonString(item,L"audition_wav",key+L"/"+p.id+L".wav");
                profiles.Append(item);
            }
            row.SetNamedValue(L"profiles",profiles);
            chars.SetNamedValue(winrt::hstring(key),row);
        }
        doc.SetNamedValue(L"characters",chars);
        const auto draft=root/(tag()+L".json.tmp");
        try {
            writeJson(draft,doc);
            // Never replace a readable store with one that cannot reopen.
            if(fs::file_size(draft)>maxMetadataBytes)throw ProfileCapacity{};
            // Do not publish a half-written profile document.
            if(!MoveFileExW(draft.c_str(),metadata(custom).c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
                throw std::runtime_error("Could not publish voice profile data");
        } catch(...) {
            DeleteFileW(draft.c_str());throw;
        }
    }

    Profile save(const std::wstring& key,const std::wstring& name,const std::wstring& description,const fs::path& wav,
                 bool designed,const std::wstring& transcript,const std::vector<short>* auditioned=nullptr) {
        auto& record=ensure(key);
        if(!ready(key)||trim(name).empty()||trim(description).empty()||name.size()>48||description.size()>1500||record.profiles.size()>=32)
            throw std::runtime_error("Invalid voice profile");
        Profile p{tag(),trim(name),trim(description),designed?L"provider":L"imported",transcript};
        const auto dest=audition(key,p);
        fs::create_directories(dest.parent_path());
        fs::copy_file(wav,dest); // No overwriting; one new artifact per profile.
        try {
            // Match the exact samples loaded into Voice Designer, not just a reusable path.
            if(const auto pcm=gallery::readPcm(dest);auditioned&&pcm!=*auditioned)throw AuditionChanged{};
            record.profiles.push_back(p);
            try {persist(key);}
            catch(...){record.profiles.pop_back();throw;}
        } catch(...) {DeleteFileW(dest.c_str());throw;}
        return p;
    }
    void select(const std::wstring& key,const std::wstring& id) {
        if(!ready(key))throw std::runtime_error("Voice profile store unavailable");
        if(id!=originalSelection(key)){
            auto p=find(key,id);
            if(!p)throw std::runtime_error("Voice profile missing");
            (void)gallery::readPcm(audition(key,*p));
        }
        auto& value=ensure(key).defaultId;
        auto old=value;
        value=id;
        try {persist(key);}
        catch(...){value=std::move(old);throw;}
    }
};

struct WavChoice { fs::path file; DWORD dialogError{}; };
inline WavChoice chooseWav(HWND owner) {
    wchar_t path[32768]{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize=sizeof(dialog);dialog.hwndOwner=owner;
    dialog.lpstrFilter=L"PCM audio (*.wav)\0*.wav\0";
    dialog.lpstrFile=path;dialog.nMaxFile=DWORD(std::size(path));
    dialog.lpstrTitle=L"Load a local voice audition";
    dialog.Flags=OFN_EXPLORER|OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_DONTADDTORECENT;
    if(GetOpenFileNameW(&dialog))return {fs::path(path),0};
    // The common dialog returns FALSE for both cancellation and failure.
    return {{},CommDlgExtendedError()};
}

inline std::wstring argument(const std::wstring& s) {
    std::wstring out=L"\"";
    size_t backslashes=0;
    for(auto c:s){
        if(c==L'\\'){++backslashes;continue;}
        if(c==L'"')out.append(backslashes+1,L'\\');
        out.append(backslashes,L'\\');backslashes=0;out+=c;
    }
    out.append(2*backslashes,L'\\');return out+L'"';
}
class Provider {
    HANDLE child{};
    fs::path dir;
    ULONGLONG began{};
    void release() {
        if(child){CloseHandle(child);child=nullptr;}
    }
public:
    Provider()=default;
    Provider(const Provider&)=delete;
    Provider& operator=(const Provider&)=delete;
    ~Provider(){clear();}
    static fs::path executable() {
        wchar_t path[32768]{};
        SetLastError(ERROR_SUCCESS);
        const auto n=GetEnvironmentVariableW(L"ODDTAKE_VOICE_DESIGNER",path,DWORD(std::size(path)));
        if(n||GetLastError()!=ERROR_ENVVAR_NOT_FOUND){
            // An explicit but invalid override must not choose another engine.
            if(!n||n>=std::size(path))return {};
            const fs::path p(path);
            std::error_code ec;
            if(!p.is_absolute()||_wcsicmp(p.extension().c_str(),L".exe")!=0||!fs::is_regular_file(p,ec))return {};
            return p;
        }

        const auto count=GetModuleFileNameW(nullptr,path,DWORD(std::size(path)));
        if(!count||count>=std::size(path))return {};
        const auto bin=fs::path(std::wstring_view(path,count)).parent_path();
        const auto gui=bin.parent_path();
        if(_wcsicmp(bin.filename().c_str(),L"bin")!=0||_wcsicmp(gui.filename().c_str(),L"gui")!=0)return {};
        const auto assets=gui.parent_path()/L"assets";
        const auto bundle=assets/L"voice-designer-native";
        const auto exe=bundle/L"oddtake-voice-design.exe";
        // This is the one bundled installation location. Do not search gallery
        // worktrees, the working directory, PATH, or follow redirected assets.
        const DWORD dirAttributes=FILE_ATTRIBUTE_DIRECTORY;
        for(const auto& part:{assets,bundle,exe}){
            const auto attributes=GetFileAttributesW(part.c_str());
            if(attributes==INVALID_FILE_ATTRIBUTES||(attributes&FILE_ATTRIBUTE_REPARSE_POINT)||
               bool(attributes&dirAttributes)!=(part!=exe))return {};
        }
        return exe;
    }
    bool running()const{return child!=nullptr;}
    fs::path result()const{return dir.empty()?fs::path():dir/L"audition.wav";}
    void clear(){
        if(child){TerminateProcess(child,1);WaitForSingleObject(child,3000);release();}
        if(!dir.empty()){
            DeleteFileW((dir/L"request.json").c_str());DeleteFileW((dir/L"audition.wav").c_str());
            RemoveDirectoryW(dir.c_str());dir.clear();
        }
    }
    void start(const std::wstring& character,const std::wstring& description,const std::wstring& text) {
        const auto exe=executable();
        if(exe.empty())throw std::runtime_error("Voice engine is not configured");
        clear();
        auto scratch=fs::temp_directory_path()/(L"oddtake-voice-"+tag());
        if(!fs::create_directory(scratch))throw std::runtime_error("Cannot stage voice request");
        dir=std::move(scratch);
        try {
            JsonObject request;
            request.SetNamedValue(L"version",JsonValue::CreateNumberValue(1));
            jsonString(request,L"character_id",character);jsonString(request,L"description",description);
            jsonString(request,L"audition_text",text);
            const auto json=dir/L"request.json";
            writeJson(json,request);
            auto args=argument(exe.native())+L" --request "+argument(json.native())+L" --output "+argument(result().native());
            STARTUPINFOW startup{};startup.cb=sizeof(startup);
            PROCESS_INFORMATION process{};
            if(!CreateProcessW(exe.c_str(),args.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,exe.parent_path().c_str(),&startup,&process))
                throw std::runtime_error("Voice engine could not start");
            CloseHandle(process.hThread);child=process.hProcess;began=GetTickCount64();
        } catch(...) {clear();throw;}
    }
    // Returns 0 while running, 1 for success, -2 for invalid input, -3 for missing engine/models,
    // and -1 for a failed command or timeout. Audio is validated by the caller.
    int poll() {
        if(!child)return -1;
        const auto state=WaitForSingleObject(child,0);
        if(state==WAIT_TIMEOUT&&GetTickCount64()-began<180000)return 0;
        if(state!=WAIT_OBJECT_0){clear();return -1;}
        DWORD status=1;
        GetExitCodeProcess(child,&status);release();
        return status==0?1:(status==3?-3:(status==2?-2:-1));
    }
};
}
