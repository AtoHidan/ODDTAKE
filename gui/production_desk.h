#pragma once

// Production's lightweight readiness adapter. No renderer, media player,
// model process, network or output file writer is reachable from this panel.
#include "scene_preparation_ui.h"
#include "production_readiness_bridge.h"
#include "../native/scene-preparation/film_handoff.h"
#include "production_delivery.h"
#include <future>
#include <chrono>

namespace production_desk {
namespace backend=oddtake::render_settings;
namespace native=oddtake::scene_preparation;
namespace asset=oddtake::assets::detail;
namespace fs=std::filesystem;
using namespace winrt::Windows::Data::Json;
struct Option {
    const wchar_t* name;
    std::uint64_t width,height;
};
inline constexpr std::array resolutions{
    Option{L"Quick",864,480},Option{L"Balanced",1024,576},Option{L"Large",1280,704}
};
inline constexpr std::size_t default_resolution=1;
struct Output {
    std::size_t resolution=default_resolution;
    delivery::Preset deliverySize=delivery::Preset::working;
    bool operator==(const Output&)const=default;
};
enum class Picker {resolution,quality,fps};
inline const Option& dimensions(Output output){return resolutions.at(output.resolution);}
inline std::wstring resolutionText(const Option& size){
    return std::to_wstring(size.width)+L" \u00d7 "+std::to_wstring(size.height);
}
inline bool applyResolution(UINT cmd,Output& selection){
    if(cmd<1||std::size_t(cmd-1)>=resolutions.size())return false;
    const auto& option=resolutions[cmd-1];
    if(!delivery::compatible(selection.deliverySize,option.width,option.height))return false;
    selection.resolution=std::size_t(cmd-1);return true;
}
inline HMENU menu(Picker pick,Output output){
    const auto popup=CreatePopupMenu();
    if(!popup)return nullptr;
    auto item=[&](UINT id,const std::wstring& label,bool enabled=true,bool selected=false){
        return AppendMenuW(popup,MF_STRING|(enabled?0:MF_GRAYED)|(selected?MF_CHECKED:0),id,label.c_str())!=FALSE;
    };
    bool ok=true;
    if(pick==Picker::resolution){
        for(std::size_t i=0;i<resolutions.size()&&ok;++i){
            const auto& option=resolutions[i];
            const bool compatible=delivery::compatible(output.deliverySize,option.width,option.height);
            ok=item(UINT(i+1),std::wstring(option.name)+L"  "+resolutionText(option)+
                    (compatible?L"":L" (requires Same as working delivery)"),compatible,i==output.resolution);
        }
    }else if(pick==Picker::fps){
        ok=item(1,L"24 fps (native)",true,true)&&item(101,L"30 fps (not supported by this route)",false);
    }else{
        ok=item(1,L"Draft (dialogue-led)",true,true)&&item(101,L"Refine (not supported for dialogue)",false);
    }
    if(!ok){DestroyMenu(popup);return nullptr;}
    return popup;
}
inline oddtake::Json settings_document(Output selection){
    using oddtake::Json;
    const auto& d=dimensions(selection);
    Json root=backend::object(),out=backend::object(),ltx=backend::object();
    out.object={{"width",Json::integer(d.width)},{"height",Json::integer(d.height)},{"fps",Json::integer(24)}};
    ltx.object={{"mode",backend::text("draft")}};
    root.object={{"schema",backend::text("oddtake-render-settings")},{"version",Json::integer(1)},
                 {"style_atlas_version",Json::integer(backend::style_atlas_version)},
                 {"engine",backend::text("ltx-local-take")},{"output",std::move(out)},{"ltx",std::move(ltx)}};
    delivery::writeRequest(root,selection.deliverySize,d.width,d.height);
    return root;
}
enum class ShotStatus {blocked,candidateReady,reviewedSource};
struct Shot {
    std::wstring id,kind,speaker,code,next,detail;
    std::uint64_t begin=0,end=0;
    ShotStatus status=ShotStatus::blocked;
    bool reference=false,video=false;
};
inline std::wstring kindTitle(std::wstring_view kind){
    if(kind==L"intro")return L"Opening";
    if(kind==L"dialogue")return L"Dialogue";
    if(kind==L"insert")return L"Evidence insert";
    return L"Reaction";
}
inline std::wstring statusText(ShotStatus state){
    if(state==ShotStatus::candidateReady)return L"Candidate inputs bound";
    if(state==ShotStatus::reviewedSource)return L"Reviewed source bound";
    return L"Needs input";
}
struct Readiness {
    std::wstring project,package,issue;
    std::string style;
    Output output;
    unsigned slotCount=0;
    bool verified=false,settingsBound=false;
    std::vector<Shot> shots;
    std::wstring checkerNotice,sceneBlocker;
    std::string bindingsHash,receiptHash;
    bool launcherVerified=false;
    unsigned blocked()const{
        return unsigned(std::count_if(shots.begin(),shots.end(),[](const auto& shot){return shot.status==ShotStatus::blocked;}));
    }
};
inline std::wstring optionalText(const JsonObject& doc,const wchar_t* name){
    if(!doc.HasKey(name))return {};
    const auto value=doc.GetNamedValue(name);
    if(value.ValueType()==JsonValueType::Null)return {};
    return std::wstring(value.GetString());
}
inline void nativeShots(Readiness& review,const JsonObject& handoff,const scene_ui::Report& verified){
    std::map<std::wstring,std::pair<std::wstring,std::wstring>> issues;
    for(const auto& item:handoff.GetNamedArray(L"blockers")){
        const auto row=item.GetObject();
        const auto key=std::wstring(row.GetNamedString(L"shot_id",L""));
        if(!key.empty())issues.try_emplace(key,row.GetNamedString(L"code"),row.GetNamedString(L"detail"));
    }
    const auto slots=handoff.GetNamedObject(L"timeline").GetNamedArray(L"slots");
    if(slots.Size()!=verified.shots||slots.Size()>256)asset::fail("Video check received a different authored shot list");
    for(const auto& item:slots){
        const auto row=item.GetObject();
        Shot shot;
        shot.id=native::token(row,L"id");shot.kind=std::wstring(row.GetNamedString(L"kind"));
        shot.speaker=optionalText(row,L"actor");
        const auto span=native::range(row,L"frame_range",verified.frames,"Invalid prepared shot frames");
        shot.begin=span.begin;shot.end=span.end;
        const auto blocker=issues.find(shot.id);
        if(blocker!=issues.end()){
            shot.code=blocker->second.first;shot.next=blocker->second.second;
        }else shot.next=L"Inspect the reviewed input for this shot before creating any candidate.";
        review.shots.push_back(std::move(shot));
    }
    review.slotCount=slots.Size();
}
inline void checkedShots(Readiness& review,const JsonObject& report,const scene_ui::Report& verified){
    const auto output=report.GetNamedObject(L"output");
    const auto& d=dimensions(review.output);
    if(report.GetNamedString(L"schema",L"")!=L"oddtake-production-readiness"||report.GetNamedNumber(L"version",0)!=1||
       report.GetNamedString(L"project_id",L"")!=verified.project||
       report.GetNamedString(L"package_id",L"")!=bridge::packageId(verified)||
       winrt::to_string(report.GetNamedString(L"provenance_sha256",L""))!=verified.receiptHash||
       winrt::to_string(winrt::hstring(optionalText(report,L"bindings_sha256")))!=review.bindingsHash||
       !report.GetNamedBoolean(L"package_verified",false)||
       report.GetNamedString(L"mode",L"")!=L"read-only"||report.GetNamedBoolean(L"render_started",true)||
       report.GetNamedBoolean(L"ready_to_assemble",true)||report.GetNamedBoolean(L"final_published",true)||
       native::integer(output.GetNamedNumber(L"width"),256,1280,"Invalid checked output width")!=d.width||
       native::integer(output.GetNamedNumber(L"height"),256,1280,"Invalid checked output height")!=d.height||
       native::integer(output.GetNamedNumber(L"fps"),24,24,"Invalid checked frame rate")!=24||
       native::integer(output.GetNamedNumber(L"locked_frames"),1,43200,"Invalid checked frame count")!=verified.frames||
       !delivery::verified(report,review.output.deliverySize,d.width,d.height))
        asset::fail("The read-only checker responded for a different scene or output setting");
    auto shots=review.shots;
    const auto rows=report.GetNamedArray(L"shots");
    if(rows.Size()!=shots.size())asset::fail("The checker did not review the exact authored shot list");
    for(unsigned n=0;n<rows.Size();++n){
        auto& shot=shots[n];
        const auto row=rows.GetObjectAt(n);
        const auto span=native::range(row,L"editorial_frames",verified.frames,"Invalid checked shot frames");
        const auto next=row.GetNamedObject(L"next");
        const auto status=row.GetNamedString(L"status",L"");
        if(row.GetNamedString(L"id",L"")!=shot.id||row.GetNamedString(L"kind",L"")!=shot.kind||
           optionalText(row,L"speaker")!=shot.speaker||span.begin!=shot.begin||span.end!=shot.end)
            asset::fail("The checker reported a different shot or speaker");
        shot.code=std::wstring(next.GetNamedString(L"code",L""));
        shot.next=std::wstring(next.GetNamedString(L"message",L""));
        shot.detail=optionalText(next,L"detail");
        if(!asset::clean_name(shot.code,100)||!asset::clean_name(shot.next,640)||
           (!shot.detail.empty()&&!asset::clean_name(shot.detail,320)))
            asset::fail("The checker did not report a usable next action");
        shot.reference=row.GetNamedBoolean(L"reference_bound");
        shot.video=row.GetNamedBoolean(L"visual_source_bound");
        if(status==L"blocked")shot.status=ShotStatus::blocked;
        else if(status==L"candidate_ready"&&shot.reference&&!shot.video)
            shot.status=ShotStatus::candidateReady;
        else if(status==L"reviewed_source_bound"&&shot.video)
            shot.status=ShotStatus::reviewedSource;
        else asset::fail("The checker reported an unsupported shot readiness state");
    }
    std::wstring sceneBlocker;
    if(report.HasKey(L"global_blockers")){
        const auto issues=report.GetNamedArray(L"global_blockers");
        if(issues.Size()>16)asset::fail("The checker returned too many scene requirements");
        for(const auto& item:issues){
            const auto row=item.GetObject();
            const auto message=std::wstring(row.GetNamedString(L"message"));
            if(!asset::clean_name(message,320))asset::fail("Invalid scene blocker from the checker");
            if(sceneBlocker.empty())sceneBlocker=message;
        }
    }
    const auto status=report.GetNamedString(L"status",L"");
    const bool blocked=!sceneBlocker.empty()||
        std::any_of(shots.begin(),shots.end(),[](const auto& s){return s.status==ShotStatus::blocked;});
    if(status!=(blocked?L"blocked":L"inputs_ready"))asset::fail("The checker's overall and per-shot states do not match");
    review.shots=std::move(shots);review.sceneBlocker=std::move(sceneBlocker);review.launcherVerified=true;
}
inline void inspect(const fs::path& directory,const scene_ui::Report& chosen,const std::optional<bridge::BindingFile>& bindings,
                    Readiness& review){
    const asset::Project project(directory);
    if(project.id!=chosen.project||!chosen.ready()||!asset::valid_hash(chosen.receiptHash))
        asset::fail("Select a prepared scene verified in the active project");
    const auto packageId=fs::path(chosen.package).filename().native();
    const auto handoff=native::film::qualify(project,packageId,chosen.receiptHash);
    if(handoff.GetNamedString(L"schema",L"")!=L"oddtake-prepared-film-handoff"||
       handoff.GetNamedString(L"status",L"")!=L"blocked"||
       handoff.GetNamedString(L"project_id",L"")!=chosen.project||
       handoff.GetNamedString(L"package_id",L"")!=packageId||
       !handoff.GetNamedBoolean(L"package_verified",false)||handoff.GetNamedBoolean(L"render_started",true))
        asset::fail("Video readiness did not match the reviewed scene");
    review.verified=true;
    nativeShots(review,handoff,chosen);
    const auto parent=project.root/native::output_dir, folder=parent/packageId;
    const auto pp=asset::pin_directory(parent),pin=asset::pin_directory(folder);
    const auto file=asset::read_file(folder/L"scene-plan.json",true);
    const auto planHash=winrt::to_string(handoff.GetNamedString(L"scene_plan_sha256"));
    const auto planSize=asset::length(file);
    if(planSize>512*1024||asset::digest(file,planSize)!=planHash)
        asset::fail("Scene plan changed after verification; prepare the scene again");
    const auto doc=native::film::checked_json(file,512*1024,"Invalid prepared scene plan");
    const auto locked=oddtake::JsonReader(winrt::to_string(doc.Stringify()),true).parse();
    const auto settings=backend::bind_prepared_style(backend::parse(settings_document(review.output)),locked,false);
    const auto requested=backend::plan(settings,backend::from_prepared(locked)).get("output");
    const auto& d=dimensions(review.output);
    if(settings.scene_style!=chosen.visual_style||settings.refine||
       backend::num(requested.get("width"),"planned width",256,1280)!=d.width||
       backend::num(requested.get("height"),"planned height",256,1280)!=d.height||
       backend::num(requested.get("fps"),"planned FPS",24,24)!=24)
        asset::fail("Video settings do not match the verified scene and selected output");
    review.style=settings.scene_style;review.settingsBound=true;
    const auto executable=bridge::runtime();
    if(!executable.ready()){review.checkerNotice=executable.problem;return;}
    try { checkedShots(review,bridge::run(executable,directory,chosen,settings_document(review.output),bindings),chosen); }
    catch(const std::exception& e){review.checkerNotice=scene_ui::problem(e);}
    catch(...){review.checkerNotice=L"Could not verify the selected inputs. Showing the prepared scene's native requirements only.";}
}
class Worker {
    std::future<Readiness> pending;
public:
    bool running() const{return pending.valid();}
    void start(fs::path directory,scene_ui::Report report,Output output,std::optional<bridge::BindingFile> bindings={}){
        if(running())throw std::runtime_error("A video readiness check is already running");
        pending=std::async(std::launch::async,[directory=std::move(directory),report=std::move(report),output,bindings=std::move(bindings)]{
            Readiness result;
            result.project=report.project;result.package=report.package;result.style=report.visual_style;
            result.output=output;result.receiptHash=report.receiptHash;
            if(bindings)result.bindingsHash=bindings->hash;
            try{
                winrt::init_apartment(winrt::apartment_type::single_threaded);
                struct Apartment{~Apartment(){winrt::uninit_apartment();}} apartment;
                try{inspect(directory,report,bindings,result);}
                catch(const winrt::hresult_error& e){result.issue=std::wstring(e.message()).substr(0,400);}
                catch(const std::exception& e){result.issue=scene_ui::problem(e);}
            }catch(...){result.issue=L"Could not inspect this scene on this PC.";}
            return result;
        });
    }
    std::optional<Readiness> poll(){
        if(!pending.valid()||pending.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return {};
        return pending.get();
    }
};
}
