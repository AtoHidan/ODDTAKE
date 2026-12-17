#pragma once
#include "production_auto.h"
#include <cstring>

// Video, dialogue and reference files can be shared across approved edits.
// Archive just the terminal status record. Both desktop discovery and the
// worker require progress.json; neither treats an archived run as current.
namespace production_auto::archive {
namespace a=retake::a;
using std::wstring;
inline constexpr auto activeName=L"progress.json",archivedName=L"archived-progress.json";
struct Entry {
    fs::path folder;
    wstring state,title,reviewId;
    std::string statusHash,recordHash;
    std::uint64_t stamp{},fileId{};
    bool archived=false;
    bool operator==(const Entry&)const=default;
    bool film()const{return state==L"complete";}
    bool ready()const{return state==L"review_ready";}
    wstring kind()const{
        if(film())return L"Final film";
        if(ready())return L"Ready";
        if(state==L"review_partial")return L"Failed (partial)";
        return state==L"blocked"?L"Blocked":L"Failed";
    }
    wstring localTime()const{
        FILETIME utc{DWORD(stamp),DWORD(stamp>>32)},local{};
        SYSTEMTIME t{};
        if(!FileTimeToLocalFileTime(&utc,&local)||!FileTimeToSystemTime(&local,&t))return {};
        wchar_t when[28]{};
        swprintf_s(when,L"%04u-%02u-%02u %02u:%02u",unsigned(t.wYear),unsigned(t.wMonth),unsigned(t.wDay),
                   unsigned(t.wHour),unsigned(t.wMinute));
        return when;
    }
    wstring shortId()const{return folder.filename().native().substr(0,8);}
};
inline void checkProject(const a::Project& project,const wstring& owner){
    if(!a::equal(project.id,owner)||!a::equal(project.root.filename().native(),owner))
        a::fail("Reopen the original project.");
}
inline Entry inspectEntry(const a::Project& project,const fs::path& job,bool archived,const a::Handle& file){
    const auto identity=a::inspect(file,false,true);
    const auto progress=a::json(file,65536,"Cannot read the production status.");
    Entry entry;
    entry.folder=job;entry.archived=archived;
    entry.fileId=(std::uint64_t(identity.nFileIndexHigh)<<32)|identity.nFileIndexLow;
    entry.stamp=retake::written(file);
    entry.statusHash=a::digest(file,a::length(file));
    entry.state=progress.GetNamedString(L"status",L"").c_str();
    if(entry.ready()||entry.state==L"review_partial"){
        const auto review=retake::readIndex(project.root,project.id,job);
        if(review.partial==entry.ready())a::fail("The review changed.");
        entry.recordHash=review.hash;
    }else if(entry.film()){
        const auto receipt=a::read_file(job/L"receipt.json",true);
        const auto record=a::json(receipt,1024*1024,"Missing export receipt.");
        entry.recordHash=a::digest(receipt,a::length(receipt));
        const auto source=record.GetNamedString(L"review_job_id",L"");
        if(a::guid(source))entry.reviewId=source.c_str();
        if(!a::length(a::read_file(job/L"film.mp4",true)))a::fail("Missing final film.");
    }else if(entry.state!=L"failed"&&entry.state!=L"blocked"&&entry.state!=L"error"){
        a::fail("This job is not finished.");
    }
    // A failed job may have no script. Its stable ID still identifies it.
    try{
        const auto script=a::json(a::read_file(job/L"script.json",true),1024*1024,"Invalid script.");
        const auto title=script.GetNamedString(L"title",L"");
        if(a::clean_name(title,160))entry.title=title.c_str();
    }catch(...){/* The title is optional; never follow links. */}
    return entry;
}
inline std::vector<Entry> list(const fs::path& root,const wstring& owner,bool archived){
    const a::Project project(root);
    checkProject(project,owner);
    const auto parent=project.root/L"automatic-production";
    if(!a::path_exists(parent))return {};
    const auto guard=a::pin_directory(parent);
    std::vector<Entry> entries;
    for(const auto& item:fs::directory_iterator(parent)){
        const auto job=item.path();
        if(!a::guid(job.filename().native()))continue;
        try{
            const auto pinned=a::pin_directory(job);
            const auto path=job/(archived?archivedName:activeName);
            if(!a::path_exists(path))continue;
            entries.push_back(inspectEntry(project,job,archived,a::read_file(path,true)));
        }catch(...){continue;} // Unreadable, active and foreign jobs are never offered.
    }
    std::sort(entries.begin(),entries.end(),[](const auto& x,const auto& y){
        return x.stamp!=y.stamp?x.stamp>y.stamp:x.folder>y.folder;
    });
    return entries;
}
struct IdleGuard {
    std::vector<a::Handle> paths;
    a::Handle lock;
    explicit IdleGuard(const fs::path& root):paths(a::pin_chain(a::local_path(root/L"temp",true))),
        lock(CreateFileW(a::native(root/L"temp"/L"studio.lock").c_str(),GENERIC_READ,0,nullptr,
                         OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr)){
        a::inspect(lock,false,true);
    }
};
inline void toggle(const fs::path& root,const wstring& owner,const fs::path& checkout,const Entry& chosen){
    // Use the same two exclusive worker files, in the same order as Auto
    // Produce. Fail closed if another process owns a lock or either is missing.
    if(checkout.empty())a::fail("ODDTAKE's workspace was not found.");
    const IdleGuard shared(checkout.parent_path().parent_path()/L"AI Video Studio"),local(checkout);
    const a::Project project(root);
    checkProject(project,owner);
    const auto& job=chosen.folder;
    if(!a::guid(job.filename().native())||job.parent_path()!=project.root/L"automatic-production")
        a::fail("Choose a production in this project.");
    const auto pinned=a::pin_chain(a::local_path(job,true));
    const auto source=job/(chosen.archived?archivedName:activeName);
    const auto target=job/(chosen.archived?activeName:archivedName);
    if(a::path_exists(target))a::fail("A saved record is already there.");
    a::Handle file(CreateFileW(a::native(source).c_str(),GENERIC_READ|DELETE,0,nullptr,
                               OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if(inspectEntry(project,job,chosen.archived,file)!=chosen)a::fail("The production changed.");
    // Rename the verified handle (never a path reopened after checking it).
    // No overwrite, no recursive move and no change to the original timestamp.
    const auto path=a::native(target);
    const auto bytes=DWORD(path.size()*sizeof(wchar_t));
    std::vector<unsigned char> data(sizeof(FILE_RENAME_INFO)+bytes);
    auto info=reinterpret_cast<FILE_RENAME_INFO*>(data.data());
    info->ReplaceIfExists=FALSE;info->RootDirectory=nullptr;info->FileNameLength=bytes;
    std::memcpy(info->FileName,path.data(),bytes);
    if(!SetFileInformationByHandle(file.get(),FileRenameInfo,info,DWORD(data.size())))
        a::fail("Cannot move the production record.");
}
} // namespace production_auto::archive
