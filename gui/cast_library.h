#pragma once
#include "voice_profiles.h"
#include "builtin_cast_identity.h"

namespace cast {
namespace fs=std::filesystem;
using namespace winrt::Windows::Data::Json;
struct Member {
    std::wstring id,name,sheet,catalog{},referenceHash{};
    bool operator==(const Member&)const=default;
};
struct StaleLibrary : std::runtime_error {
    StaleLibrary():std::runtime_error("Cast changed in another window. Reopen this project before editing."){}
};
inline fs::path directory(const fs::path& preview) {
    auto override=voice::environment(L"ODDTAKE_CAST_DIR");
    return override.empty()?preview.parent_path()/L"cast-library":fs::absolute(override);
}
inline bool ordinary(const fs::path& p,bool directory) {
    auto a=GetFileAttributesW(p.c_str());
    return a!=INVALID_FILE_ATTRIBUTES&&!(a&FILE_ATTRIBUTE_REPARSE_POINT)&&bool(a&FILE_ATTRIBUTE_DIRECTORY)==directory;
}
inline std::wstring format(const fs::path& file) {
    if(!fs::is_regular_file(file)||!fs::file_size(file)||fs::file_size(file)>16*1024*1024)
        throw std::runtime_error("Choose a PNG or JPEG up to 16 MB");
    Gdiplus::Bitmap image(file.c_str());
    GUID kind{};
    if(image.GetLastStatus()!=Gdiplus::Ok||image.GetRawFormat(&kind)!=Gdiplus::Ok||
       !image.GetWidth()||!image.GetHeight()||image.GetWidth()>4096||image.GetHeight()>4096)
        throw std::runtime_error("Choose a readable PNG or JPEG up to 4096 pixels per side");
    if(IsEqualGUID(kind,Gdiplus::ImageFormatPNG))return L"sheet.png";
    if(IsEqualGUID(kind,Gdiplus::ImageFormatJPEG))return L"sheet.jpg";
    throw std::runtime_error("Choose a PNG or JPEG");
}
inline bool validName(const std::wstring& name) {
    return !name.empty()&&name.size()<=48&&std::none_of(name.begin(),name.end(),[](wchar_t c){return c<32||c==127;});
}
class Library {
    fs::path root;
    std::wstring recent;
    // The existing cast.json remains the source of character identity and
    // ordering. This separate project-local list never rewrites an identity
    // or touches its media, so prior references and older builds still resolve.
    std::vector<Member> records;
    std::vector<std::wstring> archivedIds;
    std::vector<Member> held;
    static constexpr std::size_t limit=24;

    struct Roster {std::vector<Member> shown, archived;};
    static Roster split(const std::vector<Member>& all,const std::vector<std::wstring>& inactive){
        Roster r;
        for(const auto& m:all){
            auto& target=std::find(inactive.begin(),inactive.end(),m.id)==inactive.end()?r.shown:r.archived;
            target.push_back(m);
        }
        return r;
    }
    void publish(Roster r){members.swap(r.shown);held.swap(r.archived);}
    // The catalog and archive are separate files but one logical roster.
    // Atomic replacements alone do not protect a stale second window.
    oddtake::assets::detail::Handle writeLock()const{
        namespace a=oddtake::assets::detail;
        fs::create_directories(root);
        if(!ordinary(root,true))a::fail("Cast directory is not available");
        a::Handle lock(CreateFileW(a::native(root/L"cast.write.lock").c_str(),
            GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr));
        if(!lock)a::fail("Cast is being edited in another window. Try again.");
        Library latest;latest.open(root);
        if(latest.records!=records||latest.archivedIds!=archivedIds||latest.recent!=recent)
            throw StaleLibrary{};
        return lock;
    }
    void write(const fs::path& dest,const JsonObject& doc)const{
        if(!ordinary(root,true)||(fs::exists(dest)&&!ordinary(dest,false)))
            throw std::runtime_error("Invalid Cast metadata path");
        const auto tmp=root/(voice::tag()+L".json.tmp");
        try {
            voice::writeJson(tmp,doc);
            if(!MoveFileExW(tmp.c_str(),dest.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
                throw std::runtime_error("Could not save cast metadata");
        }catch(...){DeleteFileW(tmp.c_str());throw;}
    }
    void persist()const{
        JsonObject doc;JsonArray rows;
        doc.SetNamedValue(L"version",JsonValue::CreateNumberValue(1));
        voice::jsonString(doc,L"last_created",recent);
        for(const auto& m:records) {
            JsonObject row;voice::jsonString(row,L"id",m.id);voice::jsonString(row,L"name",m.name);
            voice::jsonString(row,L"sheet",m.sheet);
            if(!m.catalog.empty()){
                voice::jsonString(row,L"builtin_catalog_id",m.catalog);
                voice::jsonString(row,L"reference_sha256",m.referenceHash);
            }
            rows.Append(row);
        }
        doc.SetNamedValue(L"characters",rows);
        write(root/L"cast.json",doc);
    }
    bool setArchived(const std::wstring& id,bool archived){
        if(!available||!voice::validId(id))return false;
        const auto lock=writeLock();
        if(std::none_of(records.begin(),records.end(),[&](const Member& m){return m.id==id;}))return false;
        auto next=archivedIds;
        const auto pos=std::find(next.begin(),next.end(),id);
        if(archived==(pos!=next.end()))return false;
        if(archived)next.push_back(id);else next.erase(pos);
        auto updated=split(records,next);
        JsonObject doc;JsonArray list;
        doc.SetNamedValue(L"version",JsonValue::CreateNumberValue(1));
        for(const auto& key:next)list.Append(JsonValue::CreateStringValue(winrt::hstring(key)));
        doc.SetNamedValue(L"archived",list);
        write(root/L"cast-archive.json",doc);
        archivedIds.swap(next);publish(std::move(updated));
        return true;
    }
public:
    bool available=false;
    std::vector<Member> members;
    const auto& archived()const{return held;}
    bool archive(const std::wstring& id){return setArchived(id,true);}
    bool restore(const std::wstring& id){return setArchived(id,false);}
    std::wstring lastCreated()const{return recent;}
    fs::path sheetPath(const Member& m) const{
        if(!voice::validId(m.id)||(m.sheet!=L"sheet.png"&&m.sheet!=L"sheet.jpg"))return {};
        const auto dir=root/m.id, path=dir/m.sheet;
        return ordinary(root,true)&&ordinary(dir,true)&&ordinary(path,false)?path:fs::path();
    }
    void open(fs::path location) {
        available=false;root=std::move(location);
        records.clear();members.clear();held.clear();archivedIds.clear();recent.clear();
        if(fs::exists(root)&&!ordinary(root,true))throw std::runtime_error("Cast directory must be local and not redirected");
        const auto p=root/L"cast.json";
        if(fs::exists(p)) {
            if(!ordinary(p,false))throw std::runtime_error("Invalid Cast metadata path");
            auto doc=voice::readJson(p);
            if(doc.GetNamedNumber(L"version")!=1)throw std::runtime_error("Unsupported cast library");
            recent=std::wstring(doc.GetNamedString(L"last_created",L""));
            auto rows=doc.GetNamedArray(L"characters");
            if(rows.Size()>limit)throw std::runtime_error("Too many custom cast members");
            for(unsigned i=0;i<rows.Size();++i) {
                auto row=rows.GetObjectAt(i);
                Member m{std::wstring(row.GetNamedString(L"id")),std::wstring(row.GetNamedString(L"name")),
                         std::wstring(row.GetNamedString(L"sheet",L"")),
                         std::wstring(row.GetNamedString(L"builtin_catalog_id",L"")),
                         std::wstring(row.GetNamedString(L"reference_sha256",L""))};
                if(!voice::validId(m.id)||!validName(m.name)||(!m.sheet.empty()&&m.sheet!=L"sheet.png"&&m.sheet!=L"sheet.jpg")||
                   std::any_of(records.begin(),records.end(),[&](const Member& n){return n.id==m.id;}))
                    throw std::runtime_error("Invalid cast member data");
                if(!m.catalog.empty()){
                    const oddtake::assets::detail::Project project(root.parent_path());
                    builtin_identity::verify_active(project,m.catalog,m.id,m.name,m.sheet,m.referenceHash);
                }else if(!m.referenceHash.empty()||builtin_identity::reserved(m.name))
                    throw std::runtime_error("A built-in character needs an explicit project Cast link");
                records.push_back(std::move(m));
            }
        }
        const auto archiveFile=root/L"cast-archive.json";
        if(fs::exists(archiveFile)){
            if(!ordinary(archiveFile,false))throw std::runtime_error("Invalid Cast archive path");
            const auto doc=voice::readJson(archiveFile);
            if(doc.GetNamedNumber(L"version")!=1)throw std::runtime_error("Unsupported Cast archive");
            const auto ids=doc.GetNamedArray(L"archived");
            if(ids.Size()>records.size())throw std::runtime_error("Too many archived cast members");
            for(unsigned i=0;i<ids.Size();++i){
                std::wstring id(ids.GetStringAt(i));
                if(!voice::validId(id)||std::find(archivedIds.begin(),archivedIds.end(),id)!=archivedIds.end()||
                    std::none_of(records.begin(),records.end(),[&](const Member& m){return m.id==id;}))
                    throw std::runtime_error("Invalid Cast archive identity");
                archivedIds.push_back(std::move(id));
            }
        }
        publish(split(records,archivedIds));available=true;
    }
    Member activateBuiltin(const oddtake::assets::detail::Project& project,const std::wstring& key){
        namespace a=oddtake::assets::detail;
        if(!available||!a::equal(root.native(),(project.root/L"cast-library").native()))
            a::fail("Select the project that owns the pending cast reference.");
        const auto entry=builtin_identity::find(key);
        if(!entry)a::fail("Choose an exact built-in catalog entry.");
        const auto pending=builtin_identity::inspect(project,key);
        const auto lock=writeLock();
        const Member member{pending.id,entry->name,pending.file.filename().native(),key,a::widen_ascii(pending.hash)};
        for(const auto& prior:records){
            if(prior.id==member.id&&prior.catalog==key){
                builtin_identity::verify_active(project,key,prior.id,prior.name,prior.sheet,prior.referenceHash);
                if(std::find(archivedIds.begin(),archivedIds.end(),prior.id)!=archivedIds.end())
                    a::fail("This character is archived. Restore it in Cast if you want to use it.");
                return prior;
            }
            if(a::equal(prior.id,member.id)||a::equal(prior.name,member.name)||prior.catalog==key)
                a::fail("That identity already exists in Cast. Nothing was replaced.");
        }
        if(records.size()>=limit)a::fail("This Cast library is full.");
        const auto rootPin=a::pin_directory(root);
        const auto folder=root/member.id, file=folder/member.sheet;
        const bool fresh=CreateDirectoryW(a::native(folder).c_str(),nullptr)!=FALSE;
        if(!fresh&&GetLastError()!=ERROR_ALREADY_EXISTS)a::fail("Could not reserve built-in Cast storage.");
        try{
            const auto directoryPin=a::pin_directory(folder);
            if(!a::path_exists(file)){
                const auto sourceFolders=a::pin_chain(pending.file.parent_path());
                const auto source=a::read_file(pending.file,true);
                const auto n=a::length(source);
                if(!n||n>16u*1024u*1024u)a::fail("Invalid pending character reference.");
                a::headroom(project.root,n);
                a::Temp image(folder);
                if(a::digest(source,n,&image.file,project.root)!=pending.hash)
                    a::fail("The pending character reference changed.");
                image.promote(file);
            }
            builtin_identity::verify_active(project,key,member.id,member.name,member.sheet,member.referenceHash);
            auto earlier=recent;
            records.push_back(member);
            try{auto next=split(records,archivedIds);recent=member.id;persist();publish(std::move(next));}
            catch(...){records.pop_back();recent=std::move(earlier);throw;}
            return member;
        }catch(...){
            if(fresh){DeleteFileW(a::native(file).c_str());RemoveDirectoryW(a::native(folder).c_str());}
            throw;
        }
    }
    Member create(std::wstring name,const fs::path& source) {
        name=voice::trim(name);
        if(!available||!validName(name))throw std::runtime_error("Enter a valid unique character name");
        const auto lock=writeLock();
        if(records.size()>=limit)throw std::runtime_error("This Cast library is full.");
        if(_wcsicmp(name.c_str(),L"Leon")==0||_wcsicmp(name.c_str(),L"Mara")==0||
           std::any_of(records.begin(),records.end(),[&](const Member& n){return _wcsicmp(n.name.c_str(),name.c_str())==0;}))
            throw std::runtime_error("A character already has that name");
        Member m{voice::tag(),std::move(name),source.empty()?L"":format(source)};
        const auto folder=root/m.id, path=folder/m.sheet;
        bool made=false;
        try {
            if(!m.sheet.empty()) {
                made=fs::create_directory(folder);
                if(!made)throw std::runtime_error("Could not reserve unique character sheet storage");
                fs::copy_file(source,path);
                if(format(path)!=m.sheet)throw std::runtime_error("The source changed while it was copied");
            }
            auto prior=recent;
            records.push_back(m);
            try {auto updated=split(records,archivedIds);recent=m.id;persist();publish(std::move(updated));}
            catch(...){records.pop_back();recent=std::move(prior);throw;}
        }catch(...){
            if(made){DeleteFileW(path.c_str());RemoveDirectoryW(folder.c_str());}
            throw;
        }
        return m;
    }
};
inline fs::path chooseSheet(HWND owner) {
    wchar_t result[32768]{};OPENFILENAMEW dialog{};
    dialog.lStructSize=sizeof(dialog);dialog.hwndOwner=owner;
    dialog.lpstrFilter=L"Character sheets (*.png;*.jpg;*.jpeg)\0*.png;*.jpg;*.jpeg\0";
    dialog.lpstrFile=result;dialog.nMaxFile=DWORD(std::size(result));dialog.lpstrTitle=L"Choose a local character sheet";
    dialog.Flags=OFN_EXPLORER|OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_DONTADDTORECENT;
    return GetOpenFileNameW(&dialog)?fs::path(result):fs::path();
}
}
