#pragma once

#include "../native/scene-preparation/scene_preparation.h"
#include "visual_style_library.h"
#include <mutex>
#include <thread>

namespace scene_ui {
namespace native=oddtake::scene_preparation;
namespace asset=oddtake::assets;
namespace fs=std::filesystem;

struct Binding {
    std::wstring id,label,wanted;
    bool script=false;
};
inline std::vector<Binding> inputs(const fs::path& directory,const std::wstring& projectId,const std::string& worksheet){
    namespace a=asset::detail;
    const a::Project project(directory);
    if(project.id!=projectId)a::fail("The active project no longer matches this worksheet selection");
    const auto folder=project.root/L"assets";
    const auto pinned=a::pin_directory(folder);
    const auto records=a::records(project,folder/L"catalog.json",false);
    const auto& row=native::select(records,{},&worksheet,L".json");
    const auto file=native::read_selected(project,row,256*1024);
    const auto doc=native::worksheet_json(file);
    if(doc.GetNamedString(L"schema",L"")!=L"oddtake-production-worksheet"||doc.GetNamedNumber(L"version",0)!=1)
        a::fail("Select an ODDTAKE production worksheet v1, not a workflow graph");
    const auto cast=doc.GetNamedArray(L"cast");
    if(!cast.Size()||cast.Size()>12)a::fail("Provide 1 to 12 cast tracks");
    std::vector<Binding> result{{L"",L"Script TXT",native::field(doc,L"script_asset",255,"Provide the imported Script TXT name"),true}};
    std::set<std::wstring> ids;
    for(const auto& item:cast){
        const auto rowDoc=item.GetObject();
        auto id=native::token(rowDoc,L"id");
        if(!ids.insert(id).second)a::fail("Duplicate cast ID");
        result.push_back({std::move(id),native::field(rowDoc,L"display_name",80,"Every cast track needs a display name"),
                          native::field(rowDoc,L"track",255,"Every cast entry needs an imported WAV name"),false});
    }
    return result;
}

struct Report{
    std::wstring project,title,package,issue;
    std::string worksheet,visual_style,visual_label,receiptHash;
    std::uint64_t frames=0,fps=0,samples=0,shots=0,cues=0,voices=0;
    bool ready()const{return !package.empty()&&issue.empty();}
};
inline fs::path package_folder(const fs::path& project,const Report& report){
    auto path=project/fs::path(report.package);
    return path.make_preferred();
}
inline std::wstring problem(const std::exception& e){
    try {return std::wstring(winrt::to_hstring(std::string_view(e.what()).substr(0,600)));}
    catch(...){return L"The selected inputs could not be verified.";}
}
inline Report prepare(const fs::path& directory,const std::wstring& projectId,const native::Selection& selection){
    namespace a=asset::detail;
    using namespace winrt::Windows::Data::Json;
    const a::Project project(directory);
    if(project.id!=projectId)a::fail("The active project no longer matches this worksheet selection");
    native::Selection frozen{selection.worksheet,{}, {},selection.visual_style,selection.custom_style};
    {
        const auto checked=native::inspect(project,selection);
        if(checked.project!=projectId||checked.worksheet.sha256!=selection.worksheet)
            a::fail("The checked worksheet does not match the project selection");
        frozen.script=checked.script.sha256;
        for(const auto& [id,track]:checked.tracks)frozen.voices.emplace(id,track.asset.sha256);
    }
    const auto receipt=native::publish(project,frozen);
    const auto used=receipt.GetNamedObject(L"inputs");
    const auto packageId=std::wstring(receipt.GetNamedString(L"package_id"));
    const auto relative=std::wstring(receipt.GetNamedString(L"package_path"));
    if(receipt.GetNamedString(L"schema")!=L"oddtake-scene-preparation-result"||receipt.GetNamedNumber(L"version")!=1||
       receipt.GetNamedString(L"status")!=L"prepared"||receipt.GetNamedString(L"project_id")!=projectId||
       !voice::validId(packageId)||relative!=L"prepared-scenes/"+packageId||
       winrt::to_string(receipt.GetNamedObject(L"style").GetNamedString(L"scene"))!=frozen.visual_style||
       winrt::to_string(used.GetNamedObject(L"worksheet").GetNamedString(L"sha256"))!=frozen.worksheet||
       winrt::to_string(used.GetNamedObject(L"script").GetNamedString(L"sha256"))!=*frozen.script)
        a::fail("A package may exist, but its result did not match the reviewed selection");
    if(frozen.custom_style){
        const auto styles=receipt.GetNamedObject(L"style").GetNamedArray(L"custom");
        if(styles.Size()!=1||visual_style::library::decode(styles.GetObjectAt(0))!=*frozen.custom_style)
            a::fail("The prepared style did not match the selected saved direction");
    }else if(receipt.GetNamedObject(L"style").HasKey(L"custom"))
        a::fail("Unexpected custom art direction in the prepared result");
    const auto tracks=used.GetNamedObject(L"cast_wavs");
    if(tracks.Size()!=frozen.voices.size())a::fail("The package receipt is missing verified cast tracks");
    for(const auto& [id,digest]:frozen.voices)
        if(winrt::to_string(tracks.GetNamedObject(winrt::hstring(id)).GetNamedString(L"sha256"))!=digest)
            a::fail("A packaged cast track does not match the reviewed selection");
    for(const auto* name:{L"scene_plan_sha256",L"review_audio_sha256",L"provenance_sha256"})
        if(!a::valid_hash(winrt::to_string(receipt.GetNamedString(name))))a::fail("The package receipt has an invalid file hash");
    const auto number=[&](const wchar_t* key,std::uint64_t limit){
        return native::integer(receipt.GetNamedNumber(key),1,limit,"The package receipt includes an invalid scene count");
    };
    const auto label=frozen.custom_style?frozen.custom_style->name:
        std::string(oddtake::render_settings::look(frozen.visual_style).label);
    return {projectId,std::wstring(receipt.GetNamedString(L"title")),relative,L"",selection.worksheet,frozen.visual_style,label,winrt::to_string(receipt.GetNamedString(L"provenance_sha256")),
            number(L"frame_count",43200),number(L"frame_rate",240),number(L"sample_count",4320000),
            number(L"shot_count",256),number(L"cue_count",256),number(L"cast_count",12)};
}

class Worker{
    std::wstring project;
    std::mutex gate;
    std::optional<Report> finished;
    std::thread job;
public:
    ~Worker(){if(job.joinable())job.join();}
    bool running()const{return job.joinable();}
    bool owned_by(const std::wstring& id)const{return running()&&project==id;}
    void start(fs::path root,std::wstring id,native::Selection choice){
        if(running())throw std::runtime_error("A scene preparation is already running");
        project=id;
        job=std::thread([this,root=std::move(root),id=std::move(id),choice=std::move(choice)]{
            Report value;
            value.project=id;value.worksheet=choice.worksheet;value.visual_style=choice.visual_style;
            try{
                winrt::init_apartment(winrt::apartment_type::single_threaded);
                struct Apartment{~Apartment(){winrt::uninit_apartment();}} apartment;
                try{value=prepare(root,id,choice);}
                catch(const winrt::hresult_error& e){
                    value.issue=L"Malformed worksheet or project data: "+std::wstring(e.message()).substr(0,450);
                }
                catch(const std::exception& e){value.issue=problem(e);}
            }catch(...){value.issue=L"Could not prepare the scene. The active dialogue was not changed.";}
            std::lock_guard lock(gate);finished=std::move(value);
        });
    }
    std::optional<Report> poll(){
        std::optional<Report> value;
        {
            std::lock_guard lock(gate);
            if(!finished)return {};
            value=std::move(finished);finished.reset();
        }
        if(job.joinable())job.join();
        project.clear();return value;
    }
};
}
