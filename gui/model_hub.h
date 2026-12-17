#pragma once
// Read-only inventory of ODDTAKE's own known bundles, never a scan of arbitrary user folders.
// We request attributes, not model bytes. A file being present isn't a compatibility or integrity test.
#include <windows.h>
#include <dxgi.h>
#include "model_hub_fit.h"
#include "model_roles.h"
#include <filesystem>
#include <algorithm>
#include <array>
#include <vector>
#include <string>
#include <set>
#include <cstdint>
#include <cwchar>
#pragma comment(lib,"dxgi.lib")

namespace model_hub {
namespace fs=std::filesystem;
using std::wstring;
using Bytes=std::uint64_t;
enum Control { Open=8700, Search, Clear, Category, Filter, Sort, Refresh, Local, Writers, Motion, Speech, Images,
               Source, Reset, Installed, ToggleRole, Row=8750 };
inline constexpr const wchar_t* categories[]={L"All types",L"Writing",L"Video",L"Voice",L"Image"};
inline constexpr const wchar_t* filters[]={L"Any source",L"ODDTAKE",L"LM Studio",L"Shared files",L"Configured writer"};
inline constexpr const wchar_t* sorting[]={L"By role",L"Name A to Z",L"Size: largest first",L"Size: smallest first",L"Engine A to Z"};
inline wstring sizeLabel(Bytes bytes){
    if(!bytes)return L"0 B";
    wchar_t result[64]{};
    if(bytes>=(1ull<<30))swprintf_s(result,L"%.2f GiB",double(bytes)/(1ull<<30));
    else if(bytes>=(1ull<<20))swprintf_s(result,L"%.1f MiB",double(bytes)/(1ull<<20));
    else swprintf_s(result,L"%llu B",static_cast<unsigned long long>(bytes));
    return result;
}
struct Record {
    Pack pack{};
    wstring name,params,format,role,engine,detail;
    int category{};
    fs::path directory;
    std::vector<wstring> files;
    Bytes logical{},allocated{};
    unsigned found=0;
    bool shared=false,inaccessible=false,invalid=false,allocationKnown=true,configured=false;
    bool chosen=false,selectable=false;
    model_roles::Role job()const{
        using Role=model_roles::Role;
        return pack==Pack::ornith||pack==Pack::qwen?Role::writer:pack==Pack::ltx?Role::video:
               pack==Pack::custom?Role::dialogue:Role::none;
    }
    const wchar_t* key()const{
        return pack==Pack::ornith?L"ornith":pack==Pack::qwen?L"qwen":pack==Pack::ltx?L"ltx":
               pack==Pack::custom?L"custom":L"";
    }
    enum class Action { none, enable, disable, restore };
    Action action(bool installed)const{
        if(job()==model_roles::Role::none)return Action::none;
        if(!chosen&&!wcscmp(key(),model_roles::defaultFor(job())))return Action::restore;
        if(!installed||!complete())return Action::none;
        return chosen?Action::disable:selectable?Action::enable:Action::none;
    }
    bool complete()const{return !inaccessible&&!invalid&&found==files.size()&&found>0;}
    const wchar_t* status()const{
        if(inaccessible)return L"Check files";
        if(invalid)return L"Incomplete";
        if(!found)return L"Not installed";
        return complete()?L"Installed":L"Partial";
    }
    wstring diskLabel()const{return !allocationKnown||!found?L"\u2014":sizeLabel(allocated);}
};
using Identity=std::pair<DWORD,Bytes>;
inline bool missing(DWORD err){return err==ERROR_PATH_NOT_FOUND||err==ERROR_FILE_NOT_FOUND;}
inline bool localDirectory(const fs::path& dir,Record& row){
    if(!dir.is_absolute()||dir.root_name().native().size()!=2||GetDriveTypeW(dir.root_path().c_str())!=DRIVE_FIXED){
        row.inaccessible=true;return false;
    }
    fs::path part=dir.root_path();
    for(const auto& item:dir.relative_path()){
        part/=item;
        const DWORD attr=GetFileAttributesW(part.c_str());
        if(attr==INVALID_FILE_ATTRIBUTES){row.inaccessible=!missing(GetLastError());return false;}
        if(!(attr&FILE_ATTRIBUTE_DIRECTORY)||(attr&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_OFFLINE))){
            row.inaccessible=true;return false;
        }
    }
    return true;
}
inline void measure(Record& row,std::set<Identity>& volumeFiles,Bytes& total){
    if(!localDirectory(row.directory,row))return;
    std::set<Identity> files;
    for(const auto& name:row.files){
        const auto full=row.directory/name;
        const DWORD attr=GetFileAttributesW(full.c_str());
        if(attr==INVALID_FILE_ATTRIBUTES){if(!missing(GetLastError()))row.inaccessible=true;continue;}
        if(attr&(FILE_ATTRIBUTE_OFFLINE|FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY)){
            row.inaccessible=true;continue;
        }
        const HANDLE h=CreateFileW(full.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                                   nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(h==INVALID_HANDLE_VALUE){row.inaccessible=true;continue;}
        BY_HANDLE_FILE_INFORMATION info{};FILE_STANDARD_INFO allocation{};
        const bool ok=GetFileInformationByHandle(h,&info)!=FALSE;
        const bool sized=GetFileInformationByHandleEx(h,FileStandardInfo,&allocation,sizeof allocation)!=FALSE;
        CloseHandle(h);
        if(!ok||info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_OFFLINE|FILE_ATTRIBUTE_REPARSE_POINT)){
            row.inaccessible=true;continue;
        }
        const Bytes length=(Bytes(info.nFileSizeHigh)<<32)|info.nFileSizeLow;
        const Identity id{info.dwVolumeSerialNumber,(Bytes(info.nFileIndexHigh)<<32)|info.nFileIndexLow};
        if(!length||!files.insert(id).second){row.invalid=true;continue;}
        ++row.found;row.logical+=length;
        if(info.nNumberOfLinks>1)row.shared=true;
        if(!sized||allocation.AllocationSize.QuadPart<0){row.allocationKnown=false;continue;}
        const Bytes allocated=Bytes(allocation.AllocationSize.QuadPart);
        row.allocated+=allocated;
        if(volumeFiles.insert(id).second)total+=allocated;
    }
}
struct Machine:DeviceInfo {
    Bytes free{};
    wstring drive;
    bool haveFree=false;
    void read(const fs::path& checkout){
        readCpu();gpu=L"Not detected";
        MEMORYSTATUSEX memory{};memory.dwLength=sizeof(memory);
        if(GlobalMemoryStatusEx(&memory)) ram=memory.ullTotalPhys;
        IDXGIFactory1* factory{};
        if(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))){
            for(UINT i=0;i<32;++i){
                IDXGIAdapter1* adapter{};
                if(FAILED(factory->EnumAdapters1(i,&adapter)))break;
                DXGI_ADAPTER_DESC1 desc{};
                if(SUCCEEDED(adapter->GetDesc1(&desc))&&!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)){
                    ++adapters;
                    if(adapters==1||desc.DedicatedVideoMemory>vram){
                        vendor=desc.VendorId;device=desc.DeviceId;
                        gpu=desc.Description;vram=desc.DedicatedVideoMemory;
                    }
                }
                adapter->Release();
            }
            factory->Release();
        }
        if(!checkout.is_absolute()||GetDriveTypeW(checkout.root_path().c_str())!=DRIVE_FIXED)return;
        ULARGE_INTEGER available{};
        drive=checkout.root_name().native();
        haveFree=GetDiskFreeSpaceExW(checkout.root_path().c_str(),&available,nullptr,nullptr)!=FALSE;
        if(haveFree)free=available.QuadPart;
    }
};
struct Inventory{
    std::vector<Record> rows;
    Bytes allocated{};
    bool allocationKnown=true;
    Machine machine;
    void scan(const fs::path& checkout,const fs::path& home,const model_roles::Preferences& prefs,const fs::path& python){
        *this=Inventory{};
        const auto assets=checkout/L"assets", lm=home/L".lmstudio"/L"models";
        // Source of each list: planner.local, auto_produce.preflight, voice_profiles,
        // score.py and production_plate_candidate.py. Registered packs, not an online catalog.
        rows={
            {Pack::ornith,L"Ornith 1.5",L"9B",L"GGUF",L"Writing",L"llama.cpp",L"Script drafts and line rewrites  \u00b7  Q6_K",1,
              lm/L"PocketAiHub/Ornith-1.5-9B-Abliterated-GGUF",{L"Ornith-1.5-9B-Abliterated-Q6_K.gguf"}},
            {Pack::qwen,L"Qwen3",L"14B",L"GGUF",L"Writing",L"llama.cpp",L"Alternative scriptwriter  \u00b7  Q5_K_M  \u00b7  Separate from Qwen voices",1,
              lm/L"Qwen/Qwen3-14B-GGUF",{L"Qwen3-14B-Q5_K_M.gguf"}},
            {Pack::ltx,L"LTX 2.5",L"\u2014",L"Mixed",L"Video",L"sd.cpp",L"Animation  \u00b7  Transformer, encoder and both VAEs  \u00b7  GGUF + Safetensors",2,
              assets/L"ltx-test",{L"transformer.gguf",L"encoder.gguf",L"audio-vae.safetensors",L"video-vae.safetensors"}},
            {Pack::custom,L"Qwen3 CustomVoice",L"1.7B",L"ONNX",L"Dialogue",L"ONNX",L"Spoken dialogue  \u00b7  Qwen3-TTS preset voices",3,
              assets/L"acting",{L"config.json",L"vocab.json",L"merges.txt",L"text_embed.onnx",L"codec_embed.onnx",
                                L"talker_cache.onnx",L"code_predictor.onnx",L"residual_embed.onnx",L"tok_decoder.onnx"}},
            {Pack::designer,L"Qwen3 VoiceDesign",L"1.7B",L"GGUF",L"Voice design",L"qwentts.cpp",L"Voice Designer  \u00b7  Talker and tokenizer  \u00b7  Q4_K_M",3,
              assets/L"voice-designer-native/models",{L"qwen-talker-1.7b-voicedesign-Q4_K_M.gguf",L"qwen-tokenizer-12hz-Q4_K_M.gguf"}},
            {Pack::kokoro,L"Kokoro 1.0",L"82M",L"ONNX",L"Dialogue",L"ONNX",L"Spoken dialogue  \u00b7  Includes the voice bank",3,
              assets,{L"kokoro-v1.0.onnx",L"voices-v1.0.bin"}},
            {Pack::lessac,L"Lessac",L"\u2014",L"ONNX",L"Dialogue",L"Piper",L"Local narration  \u00b7  Lessac voice and settings",3,
              assets,{L"lessac.onnx",L"lessac.onnx.json"}},
            {Pack::ryan,L"Ryan",L"\u2014",L"ONNX",L"Dialogue",L"Piper",L"Local narration  \u00b7  Ryan voice and settings",3,
              assets,{L"ryan.onnx",L"ryan.onnx.json"}},
            {Pack::dream,L"DreamShaper 8",L"\u2014",L"Safetensors",L"Scenery",L"sd.cpp",L"Still backgrounds and scene plates",4,
              assets,{L"dream.safetensors"}}
        };
        std::set<Identity> ids;
        for(auto& row:rows){measure(row,ids,allocated);if(!row.allocationKnown||row.inaccessible)allocationKnown=false;}
        machine.read(checkout);
        machine.runtime.read(checkout,home,python);
        // Read each role once, so two open windows cannot produce two selected writers in one list.
        using Role=model_roles::Role;
        const auto writer=prefs.read(Role::writer),video=prefs.read(Role::video),dialogue=prefs.read(Role::dialogue);
        for(auto& row:rows){
            const auto role=row.job();
            if(role==Role::none)continue;
            row.chosen=(role==Role::writer?writer:role==Role::video?video:dialogue)==row.key();
            row.configured=role==Role::writer&&row.chosen;
            const auto backend=role==Role::writer?machine.runtime.writer:role==Role::video?machine.runtime.video:machine.runtime.voice;
            row.selectable=row.complete()&&backend&&verdict(row.pack,machine).rating!=Rating::unsupported;
        }
    }
};
struct State{
    Inventory inventory;
    int category=0,filter=0,sort=0,selected=-1;
    wstring query,notice;
    bool active=false,installedOnly=true;
    HWND edit{};
    HFONT font{};
    int fontPx=0;
    void reset(){category=filter=sort=0;selected=-1;query.clear();if(edit)SetWindowTextW(edit,L"");}
    bool match(const Record& row)const{
        if(installedOnly&&!row.complete())return false;
        if(category&&category!=row.category)return false;
        if(filter==1&&row.category==1)return false;
        if(filter==2&&row.category!=1)return false;
        if(filter==3&&!row.shared)return false;
        if(filter==4&&!row.configured)return false;
        if(!query.empty()){
            const auto hay=row.name+L" "+row.role+L" "+row.engine+L" "+row.params+L" "+row.format+L" "+row.detail+L" "+categories[row.category];
            if(std::search(hay.begin(),hay.end(),query.begin(),query.end(),[](wchar_t a,wchar_t b){
                return towlower(a)==towlower(b);})==hay.end())return false;
        }
        return true;
    }
    std::vector<int> visible()const{
        std::vector<int> out;
        const auto& rows=inventory.rows;
        for(int i=0;i<int(rows.size());++i)if(match(rows[size_t(i)]))out.push_back(i);
        if(sort)std::stable_sort(out.begin(),out.end(),[&](int a,int b){
            const auto& r=rows[size_t(a)];const auto& s=rows[size_t(b)];
            if(sort==1)return r.name<s.name;
            if(sort==4)return r.engine<s.engine;
            if(!r.allocationKnown||!s.allocationKnown)return r.allocationKnown&&!s.allocationKnown;
            return sort==2?r.allocated>s.allocated:r.allocated<s.allocated;
        });
        return out;
    }
};
} // namespace model_hub
