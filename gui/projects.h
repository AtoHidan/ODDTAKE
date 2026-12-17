#pragma once
#include "cast_library.h"
#include "project_assets.h"

namespace projects {
namespace fs=std::filesystem;
using namespace winrt::Windows::Data::Json;
inline constexpr const wchar_t* legacy=L"good-company";
inline constexpr const wchar_t* legacyName=L"Good Company";
inline constexpr size_t maxProjects=48;
struct Entry {std::wstring id,name;fs::path manifest;};
inline fs::path home(){
    const auto custom=voice::environment(L"ODDTAKE_PROJECTS_DIR");
    if(!custom.empty())return fs::absolute(custom);
    const auto local=voice::environment(L"LOCALAPPDATA");
    if(local.empty())throw std::runtime_error("Local project directory is unavailable");
    return local/L"ODDTAKE"/L"projects";
}
inline bool equal(const std::wstring& a,const std::wstring& b){
    return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_EQUAL;
}
inline bool local(const fs::path& path){
    return path.is_absolute()&&!path.native().starts_with(L"\\\\");
}
inline Entry readProject(const fs::path& path){
    if(!local(path)||!equal(path.filename().native(),L"project.json")||!cast::ordinary(path,false)||!cast::ordinary(path.parent_path(),true))
        throw std::runtime_error("Project file is missing or not local");
    const auto manifest=fs::canonical(path);
    auto json=voice::readJson(manifest);
    if(json.GetNamedNumber(L"version")!=1)throw std::runtime_error("Unsupported project file");
    Entry entry{std::wstring(json.GetNamedString(L"id")),std::wstring(json.GetNamedString(L"name")),manifest};
    if(!voice::validId(entry.id)||!cast::validName(entry.name)||voice::trim(entry.name)!=entry.name||
       entry.name.find(L'\0')!=std::wstring::npos||equal(entry.name,legacyName))
        throw std::runtime_error("Invalid project metadata");
    return entry;
}
class Index {
    fs::path root;
    void save(bool adding=false){
        if(!available)throw std::runtime_error("Project library is unavailable");
        fs::create_directories(root);
        if(!cast::ordinary(root,true))throw std::runtime_error("Project library must not be redirected");
        // A second window can register projects after this window opens. Check
        // and publish under one writer lock; atomic replacement alone loses rows.
        oddtake::assets::detail::Handle lock(CreateFileW((root/L"projects.write.lock").c_str(),
            GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr));
        if(!lock)throw std::runtime_error("The project list is busy. Try again.");
        Index latest;
        latest.open(root);
        const auto count=entries.size()-(adding?1u:0u);
        if(latest.entries.size()<count||!std::equal(entries.begin(),entries.begin()+count,latest.entries.begin(),
           [](const Entry& a,const Entry& b){return a.id==b.id&&a.name==b.name&&a.manifest==b.manifest;}))
            throw std::runtime_error("The project list changed. Reopen ODDTAKE.");
        if(adding){
            const auto& e=entries.back();
            if(latest.entries.size()>=maxProjects||std::any_of(latest.entries.begin(),latest.entries.end(),[&](const Entry& row){
                return equal(row.id,e.id)||equal(row.name,e.name)||equal(row.manifest.native(),e.manifest.native());
            }))throw std::runtime_error("This project conflicts with the latest project list.");
            latest.entries.push_back(e);
        }
        if(active==legacy&&lastNamed.empty())lastNamed=latest.lastNamed;
        JsonObject doc;JsonArray list;
        doc.SetNamedValue(L"version",JsonValue::CreateNumberValue(1));
        voice::jsonString(doc,L"active",active);
        if(!lastNamed.empty())voice::jsonString(doc,L"last_named",lastNamed);
        for(const auto& e:latest.entries){
            JsonObject row;
            voice::jsonString(row,L"id",e.id);voice::jsonString(row,L"name",e.name);
            voice::jsonString(row,L"manifest",e.manifest.native());list.Append(row);
        }
        doc.SetNamedValue(L"projects",list);
        const auto draft=root/(voice::tag()+L".json.tmp");
        try {
            voice::writeJson(draft,doc);
            if(fs::file_size(draft)>1024*1024)throw std::runtime_error("Project list too large to reopen");
            if(!MoveFileExW(draft.c_str(),(root/L"projects.json").c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
                throw std::runtime_error("Could not save projects");
            if(latest.entries.size()!=entries.size())entries.swap(latest.entries);
        }catch(...){DeleteFileW(draft.c_str());throw;}
    }
    void registerAndSelect(const Entry& e){
        for(const auto& prior:entries){
            if(equal(prior.id,e.id)){
                if(!equal(prior.manifest.native(),e.manifest.native()))
                    throw std::runtime_error("That project ID is registered from another folder");
                select(prior.id);return;
            }
            if(equal(prior.manifest.native(),e.manifest.native()))
                throw std::runtime_error("That project file was registered under a different identity");
            if(equal(prior.name,e.name))throw std::runtime_error("That project name already exists");
        }
        if(entries.size()>=maxProjects)throw std::runtime_error("Project list is full");
        auto old=active,oldNamed=lastNamed;entries.push_back(e);
        try{active=lastNamed=e.id;save(true);}
        catch(...){active=std::move(old);lastNamed=std::move(oldNamed);entries.pop_back();throw;}
    }
public:
    bool available=false;
    std::wstring active,lastNamed;
    std::vector<Entry> entries;
    void open(fs::path location){
        root=std::move(location);
        active.clear();lastNamed.clear();entries.clear();available=false;
        if(!local(root)||(fs::exists(root)&&!cast::ordinary(root,true)))
            throw std::runtime_error("Project directory is unavailable");
        const auto path=root/L"projects.json";
        if(fs::exists(path)){
            if(!cast::ordinary(path,false))throw std::runtime_error("Project list is unavailable");
            const auto doc=voice::readJson(path);
            if(doc.GetNamedNumber(L"version")!=1)throw std::runtime_error("Unsupported project list");
            active=std::wstring(doc.GetNamedString(L"active",L""));
            const auto rows=doc.GetNamedArray(L"projects");
            if(rows.Size()>maxProjects)throw std::runtime_error("Project list is too large");
            for(unsigned i=0;i<rows.Size();++i){
                auto row=rows.GetObjectAt(i);
                auto file=std::wstring(row.GetNamedString(L"manifest"));
                Entry e{std::wstring(row.GetNamedString(L"id")),std::wstring(row.GetNamedString(L"name")),fs::path(file)};
                if(!voice::validId(e.id)||!cast::validName(e.name)||equal(e.name,legacyName)||!local(e.manifest)||
                   file.find(L'\0')!=std::wstring::npos||std::any_of(entries.begin(),entries.end(),[&](const Entry& prior){
                       return equal(prior.id,e.id)||equal(prior.name,e.name)||equal(prior.manifest.native(),file);}))
                    throw std::runtime_error("Invalid saved project");
                entries.push_back(std::move(e));
            }
            if(!active.empty()&&active!=legacy&&!find(active))throw std::runtime_error("Invalid active project");
            const auto savedNamed=std::wstring(doc.GetNamedString(L"last_named",L""));
            if(!active.empty()&&active!=legacy)lastNamed=active;
            else if(!savedNamed.empty()&&find(savedNamed))lastNamed=savedNamed;
        }
        available=true;
    }
    const Entry* find(const std::wstring& id)const{
        auto row=std::find_if(entries.begin(),entries.end(),[&](const Entry& e){return e.id==id;});
        return row==entries.end()?nullptr:&*row;
    }
    fs::path location(const std::wstring& id)const{
        auto e=find(id);
        if(!e)throw std::runtime_error("Project is not registered");
        auto current=readProject(e->manifest);
        if(!equal(current.id,e->id)||!equal(current.name,e->name))throw std::runtime_error("Project file identity changed");
        return current.manifest.parent_path();
    }
    std::wstring startup()const{
        if(!active.empty()&&active!=legacy&&find(active))return active;
        return !lastNamed.empty()&&find(lastNamed)?lastNamed:std::wstring{};
    }
    void select(std::wstring id){
        if(!available)throw std::runtime_error("Project list is unavailable");
        if(id!=legacy)(void)location(id);
        auto old=active,oldNamed=lastNamed;
        try{
            if(id!=legacy)lastNamed=id;
            else if(!active.empty()&&active!=legacy)lastNamed=active;
            active=std::move(id);save();
        }catch(...){active=std::move(old);lastNamed=std::move(oldNamed);throw;}
    }
    void registerFile(const fs::path& path){registerAndSelect(readProject(path));}
    void create(std::wstring name){
        name=voice::trim(name);
        if(!available||!cast::validName(name)||equal(name,legacyName)||entries.size()>=maxProjects||
           std::any_of(entries.begin(),entries.end(),[&](const Entry& e){return equal(e.name,name);}))
            throw std::runtime_error("Enter a new project name");
        fs::create_directories(root);
        if(!cast::ordinary(root,true))throw std::runtime_error("Project library must not be redirected");
        const auto id=voice::tag();const auto dir=root/id;const auto file=dir/L"project.json";const auto media=dir/L"media";
        if(!fs::create_directory(dir))throw std::runtime_error("Could not safely create project directory");
        try{
            if(!fs::create_directory(media))throw std::runtime_error("Could not create project media directory");
            JsonObject doc;
            doc.SetNamedValue(L"version",JsonValue::CreateNumberValue(1));
            voice::jsonString(doc,L"id",id);voice::jsonString(doc,L"name",name);
            voice::writeJson(file,doc);
            registerAndSelect(readProject(file));
        }catch(...){
            DeleteFileW(file.c_str());RemoveDirectoryW(media.c_str());RemoveDirectoryW(dir.c_str());throw;
        }
    }
};
inline fs::path choose(HWND owner){
    wchar_t result[32768]{};OPENFILENAMEW dialog{};
    dialog.lStructSize=sizeof(dialog);dialog.hwndOwner=owner;
    dialog.lpstrFilter=L"ODDTAKE project manifest (project.json)\0project.json\0";
    dialog.lpstrFile=result;dialog.nMaxFile=DWORD(std::size(result));dialog.lpstrTitle=L"Open a local ODDTAKE project";
    dialog.Flags=OFN_EXPLORER|OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_DONTADDTORECENT;
    return GetOpenFileNameW(&dialog)?fs::path(result):fs::path();
}
}
