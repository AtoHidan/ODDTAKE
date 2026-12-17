#pragma once

// A read-only process boundary for the local Production input inspector. No
// shell interpolation, PATH interpreter search, generation flag or fallback.
#include "scene_preparation_ui.h"
#include "production_scene_worker.h"
#include "../native/scene-preparation/film_handoff.h"

namespace production_desk::bridge {
namespace fs=std::filesystem;
namespace a=oddtake::assets::detail;
namespace f=oddtake::scene_preparation::film;
using namespace winrt::Windows::Data::Json;
struct BindingFile {
    fs::path file;
    std::wstring project,package;
    std::string hash;
};
inline std::wstring packageId(const scene_ui::Report& scene){
    return fs::path(scene.package).filename().native();
}
inline BindingFile choose(const fs::path& directory,const scene_ui::Report& scene,const fs::path& selected){
    const a::Project project(directory);
    if(project.id!=scene.project||!scene.ready()||!a::valid_hash(scene.receiptHash))
        a::fail("Prepare the active project's scene before choosing reviewed inputs");
    const auto file=a::local_path(selected,true);
    auto inside=file.begin();
    for(const auto& part:project.root){
        if(inside==file.end()||!a::equal(inside->native(),part.native()))
            a::fail("Choose a reviewed bindings JSON inside this project folder");
        ++inside;
    }
    if(inside==file.end()||!a::equal(file.extension().native(),L".json"))
        a::fail("Choose a reviewed bindings JSON inside this project folder");
    const auto pins=a::pin_chain(file.parent_path());
    const auto input=a::read_file(file,true);
    const auto doc=f::checked_json(input,64*1024,"Select an existing reviewed Production bindings JSON (64 KiB maximum)");
    if(doc.GetNamedString(L"schema",L"")!=L"oddtake-production-bindings"||doc.GetNamedNumber(L"version",0)!=1||
       doc.GetNamedString(L"project_id",L"")!=scene.project||
       doc.GetNamedString(L"package_id",L"")!=packageId(scene)||
       winrt::to_string(doc.GetNamedString(L"provenance_sha256",L""))!=scene.receiptHash)
        a::fail("This reviewed inputs file does not match the active prepared scene");
    return {file,scene.project,scene.package,a::digest(input,a::length(input))};
}
struct Runtime {
    fs::path root,python,entry;
    std::wstring problem;
    bool ready()const{return problem.empty();}
};
inline bool regular(const fs::path& path) {
    try{const auto parent=a::pin_chain(path.parent_path());const auto file=a::read_file(path);return bool(file);}
    catch(...){return false;}
}
inline Runtime runtime(){
    Runtime result;
    wchar_t path[32768]{};
    const auto n=GetModuleFileNameW(nullptr,path,DWORD(std::size(path)));
    if(!n||n>=std::size(path)){result.problem=L"Could not locate this ODDTAKE installation.";return result;}
    const fs::path bin=fs::path(std::wstring_view(path,n)).parent_path();
    const auto gui=bin.parent_path();
    if(!a::equal(bin.filename().native(),L"bin")||!a::equal(gui.filename().native(),L"gui")){
        result.problem=L"Open installed ODDTAKE from its gui/bin folder to check reviewed inputs.";return result;
    }
    result.root=gui.parent_path();result.entry=result.root/L"src"/L"production_readiness.py";
    if(!regular(result.entry)){
        result.problem=L"The production input checker is not installed. Showing the prepared scene's native requirements only.";return result;
    }
    if(!regular(production_scene_worker::from_root(result.root))){
        result.problem=L"The native scene checker is missing or invalid. Showing the prepared scene's native requirements only.";return result;
    }
    const auto bundled=result.root/L"deps"/L"python"/L"python.exe";
    const auto local=voice::environment(L"LOCALAPPDATA");
    if(regular(bundled))result.python=bundled;
    else if(!local.empty())result.python=local/L"Programs"/L"Python"/L"Python312"/L"python.exe";
    if(!result.python.is_absolute()||!regular(result.python))
        result.problem=L"Local Python runtime is unavailable. Showing the prepared scene's native requirements only.";
    return result;
}
class Scratch {
public:
    fs::path root;
    Scratch(){
        root=fs::temp_directory_path()/(L"oddtake-video-check-"+a::token());
        if(!fs::create_directory(root))a::fail("Could not stage the read-only video check");
    }
    ~Scratch(){
        for(const auto* name:{L"settings.json",L"result.json",L"check.stderr"})
            DeleteFileW((root/name).c_str());
        RemoveDirectoryW(root.c_str());
    }
};
inline JsonObject run(const Runtime& executable,const fs::path& project,const scene_ui::Report& scene,
                      const oddtake::Json& settings,const std::optional<BindingFile>& bindings){
    if(!executable.ready())a::fail("The production input checker is not available");
    if(bindings&&(bindings->project!=scene.project||bindings->package!=scene.package||!a::valid_hash(bindings->hash)))
        a::fail("The reviewed inputs selection is not for this prepared scene");
    const Scratch temporary;
    const auto config=temporary.root/L"settings.json", result=temporary.root/L"result.json",
               log=temporary.root/L"check.stderr";
    {
        const auto bytes=oddtake::dump(settings);
        a::Handle file(CreateFileW(config.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        if(!file)a::fail("Could not save temporary output settings for the checker");
        a::write_exact(file,{reinterpret_cast<const unsigned char*>(bytes.data()),bytes.size()});
    }
    auto args=voice::argument(executable.python.native())+L" -B -u "+voice::argument(executable.entry.native())+L" "+
        voice::argument(project.native())+L" "+voice::argument(packageId(scene))+L" --receipt-sha256 "+
        voice::argument(std::wstring(scene.receiptHash.begin(),scene.receiptHash.end()))+L" --settings "+voice::argument(config.native());
    if(bindings)args+=L" --bindings "+voice::argument(bindings->file.native())+L" --bindings-sha256 "+
                    voice::argument(std::wstring(bindings->hash.begin(),bindings->hash.end()));
    DWORD exitCode=DWORD(-1);
    {
        a::Handle job(CreateJobObjectW(nullptr,nullptr));
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if(!job||!SetInformationJobObject(job.get(),JobObjectExtendedLimitInformation,&limits,sizeof(limits)))
            a::fail("Could not safely start the read-only checker");
        SECURITY_ATTRIBUTES inherit{sizeof(inherit),nullptr,TRUE};
        a::Handle output(CreateFileW(result.c_str(),GENERIC_WRITE,FILE_SHARE_READ,&inherit,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        a::Handle error(CreateFileW(log.c_str(),GENERIC_WRITE,FILE_SHARE_READ,&inherit,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        a::Handle input(CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&inherit,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
        if(!output||!error||!input)a::fail("Could not capture video check result");
        STARTUPINFOW start{};start.cb=sizeof(start);start.dwFlags=STARTF_USESTDHANDLES;
        start.hStdInput=input.get();start.hStdOutput=output.get();start.hStdError=error.get();
        PROCESS_INFORMATION launched{};
        if(!CreateProcessW(executable.python.c_str(),args.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW|CREATE_SUSPENDED,
                            nullptr,executable.root.c_str(),&start,&launched))
            a::fail("Could not open the local production input checker");
        a::Handle child(launched.hProcess),thread(launched.hThread);
        if(!AssignProcessToJobObject(job.get(),child.get())||ResumeThread(thread.get())==DWORD(-1)){
            TerminateProcess(child.get(),1);a::fail("Could not safely start the read-only checker");
        }
        if(WaitForSingleObject(child.get(),65000)!=WAIT_OBJECT_0){
            TerminateJobObject(job.get(),1);WaitForSingleObject(child.get(),3000);
            a::fail("The input check timed out. No generation started.");
        }
        if(!GetExitCodeProcess(child.get(),&exitCode))a::fail("The production input checker did not finish safely");
    }
    if(exitCode!=0){
        // No absolute filenames or raw process output in the workspace.
        if(bindings)a::fail("The checker could not verify the selected reviewed inputs. Check the file or clear it and try again.");
        a::fail("The checker could not verify this scene and its output settings. Prepare the scene again and retry.");
    }
    const auto file=a::read_file(result,true);
    return f::checked_json(file,1024*1024,"The checker returned an invalid read-only report");
}
}
