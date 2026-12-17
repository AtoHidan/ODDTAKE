#pragma once

// Guided Production: exact named stage -> explicit local voices -> native Prepare.
#include "production_review.h"
#include "../native/scene-preparation/dialogue_recordings.h"
#include <atomic>

namespace production_desk::named_voice {
namespace a=oddtake::assets::detail;
namespace n=oddtake::scene_preparation;
using namespace winrt::Windows::Data::Json;
struct Actor {std::wstring id,name;std::string preset;};
struct Preset {std::string key;uint64_t token;};
struct Setup {
    fs::path directory,models;
    std::wstring project,draft,title,setting;
    std::string scriptHash;
    std::vector<Actor> actors;
    std::vector<Preset> options;
    bool complete()const{
        if(setting.empty()||actors.empty()||options.empty())return false;
        std::set<uint64_t> selected;
        for(const auto& actor:actors){
            const auto found=std::find_if(options.begin(),options.end(),[&](const auto& p){return p.key==actor.preset;});
            if(found==options.end()||!selected.insert(found->token).second)return false;
        }
        return true;
    }
};
struct Bundle {
    std::wstring id;
    std::string hash,worksheet;
    uint64_t frames=0,samples=0;
};
inline std::string hash(const JsonObject& doc,const wchar_t* key){
    return n::film::hash(doc,key,"The voice worker's checksum is missing or invalid.");
}
inline bool preset_name(std::string_view key){
    return !key.empty()&&key.size()<=48&&std::all_of(key.begin(),key.end(),[](auto c){
        return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_';
    });
}
inline Setup read(const production_review::Draft& draft,const std::wstring& projectId,const fs::path& projectRoot){
    auto runtime=bridge::runtime();
    if(!runtime.ready())throw std::runtime_error(winrt::to_string(runtime.problem));
    if(!bridge::regular(runtime.root/L"studio.py")||!bridge::regular(runtime.root/L"src"/L"named_voice_stage_plan.py"))
        a::fail("The named production voice worker is not installed.");
    const a::Project project(projectRoot);
    const auto id=draft.directory.filename().native();
    if(project.id!=projectId||draft.project!=projectId||draft.textChanged||draft.prepared||
       draft.directory!=project.root/n::draft::directory/id||!a::guid(id))
        a::fail("Choose an unchanged named draft with its original staged shot notes.");
    const auto source=n::recordings::open(project,id);
    if(!source.named||source.turns.empty()||source.turns.size()>24)
        a::fail("This voice pass needs a named cast and 1 to 24 staged dialogue turns.");
    const auto doc=n::film::checked_json(a::read_file(draft.directory/n::draft::draft_name,true),
                                        256*1024,"Invalid original draft receipt.");
    if(hash(doc,L"initial_script_sha256")!=source.hash)
        a::fail("The script changed. Stage it with reviewed visual notes before generating voices.");
    Setup setup{project.root,runtime.root/L"assets"/L"acting",project.id,id,source.title,{},source.hash,{},{}};
    for(const auto& actor:source.actors)setup.actors.push_back({actor.id,actor.name,{}});
    for(const auto* name:{L"config.json",L"vocab.json",L"merges.txt",L"text_embed.onnx",L"codec_embed.onnx",
        L"talker_cache.onnx",L"code_predictor.onnx",L"residual_embed.onnx",L"tok_decoder.onnx"})
        if(!bridge::regular(setup.models/name))
            a::fail("The local Qwen CPU voice bundle is incomplete. No voices were selected or generated.");
    const auto catalog=n::film::checked_json(a::read_file(setup.models/L"config.json",true),
                                             256*1024,"Invalid installed voice preset catalog.");
    const auto entries=catalog.GetNamedObject(L"talker_config").GetNamedObject(L"spk_id");
    if(!entries.Size()||entries.Size()>24)a::fail("The installed voice preset catalog is not usable.");
    for(const auto& entry:entries){
        auto key=winrt::to_string(entry.Key());
        if(!preset_name(key))a::fail("The installed voice catalog has an invalid preset name.");
        setup.options.push_back({std::move(key),n::integer(entry.Value().GetNumber(),0,1'000'000,
                                                        "The installed voice catalog has an invalid preset ID.")});
    }
    std::sort(setup.options.begin(),setup.options.end(),[](const auto& x,const auto& y){return x.key<y.key;});
    return setup;
}
inline JsonObject run(const fs::path& program,const fs::path& cwd,const std::vector<std::wstring>& argv,
                      const std::atomic_bool& canceled,DWORD timeoutMs){
    const bridge::Scratch work;
    const auto reply=work.root/L"result.json",log=work.root/L"check.stderr";
    DWORD code=DWORD(-1);
    {
        a::Handle job(CreateJobObjectW(nullptr,nullptr));
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION lifetime{};
        lifetime.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if(!job||!SetInformationJobObject(job.get(),JobObjectExtendedLimitInformation,&lifetime,sizeof(lifetime)))
            a::fail("Could not start the local voice worker.");
        SECURITY_ATTRIBUTES inherit{sizeof(inherit),nullptr,TRUE};
        a::Handle output(CreateFileW(reply.c_str(),GENERIC_WRITE,FILE_SHARE_READ,&inherit,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        a::Handle errors(CreateFileW(log.c_str(),GENERIC_WRITE,FILE_SHARE_READ,&inherit,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        a::Handle input(CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&inherit,OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL,nullptr));
        if(!output||!errors||!input)a::fail("Could not capture the local voice result.");
        std::array only{input.get(),output.get(),errors.get()};
        creation::InheritedHandles inheritOnly(only);
        STARTUPINFOEXW si{};si.StartupInfo.cb=sizeof(si);si.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput=input.get();si.StartupInfo.hStdOutput=output.get();si.StartupInfo.hStdError=errors.get();
        si.lpAttributeList=inheritOnly.get();
        PROCESS_INFORMATION proc{};
        auto args=voice::argument(program.native());
        for(const auto& arg:argv)args+=L" "+voice::argument(arg);
        if(canceled.load())a::fail("Voice generation canceled.");
        if(!CreateProcessW(program.c_str(),args.data(),nullptr,nullptr,TRUE,
            CREATE_NO_WINDOW|CREATE_SUSPENDED|EXTENDED_STARTUPINFO_PRESENT,nullptr,cwd.c_str(),&si.StartupInfo,&proc))
            a::fail("Could not launch the local voice worker.");
        a::Handle child(proc.hProcess),thread(proc.hThread);
        if(!AssignProcessToJobObject(job.get(),child.get())||ResumeThread(thread.get())==DWORD(-1)){
            TerminateProcess(child.get(),1);a::fail("Could not start the local voice worker.");
        }
        const auto began=GetTickCount64();
        for(;;){
            const auto wait=WaitForSingleObject(child.get(),150);
            if(wait==WAIT_OBJECT_0)break;
            if(wait!=WAIT_TIMEOUT||canceled.load()||GetTickCount64()-began>timeoutMs){
                TerminateJobObject(job.get(),1);WaitForSingleObject(child.get(),2000);
                if(canceled.load())a::fail("Voice generation canceled. No partial audio was selected.");
                a::fail("The local voice operation did not complete.");
            }
        }
        if(!GetExitCodeProcess(child.get(),&code))a::fail("Could not verify the local voice worker result.");
    }
    if(code){
        std::wstring detail;
        try{
            const auto data=n::film::checked_json(a::read_file(reply,true),1024*1024,"No voice result.");
            detail=std::wstring(data.GetNamedString(L"message",L""));
        }catch(...){}
        if(detail.empty())try{
            detail=dialogue_brief::normalize(a::text(a::read_file(log,true),8192));
        }catch(...){}
        if(detail.empty())a::fail("The local voice operation did not produce the requested result.");
        throw std::runtime_error(winrt::to_string(winrt::hstring(detail.substr(0,320))));
    }
    return n::film::checked_json(a::read_file(reply,true),1024*1024,"Invalid local voice response.");
}
inline Bundle generate(const Setup& setup,const std::atomic_bool& canceled){
    if(!setup.complete())a::fail("Choose a different installed voice for every actor and add the scene setting.");
    const auto exe=bridge::runtime();
    if(!exe.ready())throw std::runtime_error(winrt::to_string(exe.problem));
    std::vector<std::wstring> args{L"-B",L"-u",(exe.root/L"studio.py").native(),L"--named-voice-turns",L"--generate",
      setup.directory.native(),setup.draft,L"--from-staged",L"--stage-script-sha256",creation::wide(setup.scriptHash),
      L"--setting",setup.setting,L"--models",setup.models.native()};
    for(const auto& row:setup.actors){
        args.push_back(L"--voice");args.push_back(row.id+L"="+creation::wide(row.preset));
    }
    const auto report=run(exe.python,exe.root,args,canceled,45u*60u*1000u);
    if(report.GetNamedString(L"schema",L"")!=L"oddtake-named-voice-turns"||report.GetNamedNumber(L"version",0)!=1||
       report.GetNamedString(L"status",L"")!=L"voice_turns_awaiting_review"||report.GetNamedString(L"project_id",L"")!=setup.project||
       report.GetNamedString(L"draft_id",L"")!=setup.draft||hash(report,L"script_sha256")!=setup.scriptHash||
       !report.GetNamedBoolean(L"complete_turn_wavs_present",false)||report.GetNamedBoolean(L"render_started",true)||
       report.GetNamedBoolean(L"ready",true)||report.GetNamedBoolean(L"approved",true))
        a::fail("The audio worker did not seal complete recordings for this script.");
    const auto voices=report.GetNamedObject(L"voices");
    if(voices.Size()!=setup.actors.size())a::fail("The saved recordings do not match the selected cast.");
    for(const auto& actor:setup.actors){
        const auto row=voices.GetNamedObject(actor.id);
        if(row.GetNamedString(L"provider",L"")!=L"qwen-customvoice"||
           winrt::to_string(row.GetNamedString(L"preset",L""))!=actor.preset)
            a::fail("The saved recordings do not match an explicitly selected actor voice.");
    }
    const auto recordings=report.GetNamedObject(L"recordings");
    const auto id=std::wstring(recordings.GetNamedString(L"input_id",L""));
    const auto digest=hash(report,L"recordings_receipt_sha256");
    if(!a::guid(id))a::fail("The audio worker did not return a local recording bundle.");
    const auto path=setup.directory/L"turn-recordings"/id;
    const auto paths=a::pin_chain(path);
    const auto file=a::read_file(path/L"recordings.json",true);
    if(a::length(file)>256*1024||a::digest(file,a::length(file))!=digest)
        a::fail("The exact local recordings receipt changed.");
    return {id,digest,hash(recordings,L"worksheet_sha256"),
        n::integer(recordings.GetNamedNumber(L"frame_count"),1,4320,"Invalid recorded video frame budget."),
        n::integer(recordings.GetNamedNumber(L"sample_count"),1,4320000,"Invalid recorded sample count.")};
}
inline std::pair<scene_ui::Report,n::Selection> prepare(const Setup& setup,const Bundle& bundle,const std::string& style,
                                                        const std::atomic_bool& canceled){
    const auto exe=production_draft_stage::worker_path();
    if(!bridge::regular(exe))a::fail("The local scene preparation helper is not installed.");
    const auto doc=run(exe,setup.directory,{L"prepare-named-voice-scene",setup.directory.native(),setup.draft,bundle.id,
                      L"--receipt-sha256",creation::wide(bundle.hash),L"--style",creation::wide(style)},canceled,120000);
    const auto id=std::wstring(doc.GetNamedString(L"package_id",L"")),path=L"prepared-scenes/"+id;
    const auto sceneStyle=doc.GetNamedObject(L"style");
    const auto provenance=hash(doc,L"provenance_sha256");
    const auto inputs=doc.GetNamedObject(L"inputs");
    if(doc.GetNamedString(L"schema",L"")!=L"oddtake-scene-preparation-result"||doc.GetNamedNumber(L"version",0)!=1||
       doc.GetNamedString(L"status",L"")!=L"prepared"||doc.GetNamedString(L"project_id",L"")!=setup.project||
       doc.GetNamedString(L"draft_id",L"")!=setup.draft||doc.GetNamedString(L"voice_bundle_id",L"")!=bundle.id||
       !voice::validId(id)||doc.GetNamedString(L"package_path",L"")!=path||hash(doc,L"voice_bundle_sha256")!=bundle.hash||
       hash(inputs.GetNamedObject(L"worksheet"),L"sha256")!=bundle.worksheet||
       hash(inputs.GetNamedObject(L"script"),L"sha256")!=setup.scriptHash||doc.GetNamedBoolean(L"ready_to_export",true)||
       doc.GetNamedBoolean(L"render_started",true)||doc.GetNamedBoolean(L"approved",true)||
       doc.GetNamedBoolean(L"visual_media_qualified",true)||doc.GetNamedNumber(L"frame_rate",0)!=24||
       doc.GetNamedNumber(L"frame_count",0)!=double(bundle.frames)||doc.GetNamedNumber(L"sample_count",0)!=double(bundle.samples)||
       winrt::to_string(sceneStyle.GetNamedString(L"scene",L""))!=style||sceneStyle.HasKey(L"custom"))
        a::fail("The prepared scene did not match the selected script, voices and style.");
    const a::Project project(setup.directory);
    const auto qualified=n::film::qualify(project,id,provenance);
    if(!qualified.GetNamedBoolean(L"package_verified",false)||qualified.GetNamedBoolean(L"visual_media_qualified",true))
        a::fail("The prepared scene did not reverify as an audio-only review package.");
    const auto count=[&](const wchar_t* key,uint64_t limit){
        return n::integer(doc.GetNamedNumber(key),1,limit,"Invalid voice scene metadata.");
    };
    scene_ui::Report report{setup.project,std::wstring(doc.GetNamedString(L"title")),path,L"",bundle.worksheet,
      style,std::string(oddtake::render_settings::look(style).label),provenance,bundle.frames,24,bundle.samples,
      count(L"shot_count",256),count(L"cue_count",256),count(L"cast_count",5)};
    return {std::move(report),n::film::freeze(inputs)};
}
struct Result{
    fs::path directory;
    std::wstring project,draft,issue;
    std::optional<Bundle> bundle;
    std::optional<std::pair<scene_ui::Report,n::Selection>> scene;
};
class Worker{
    // Declare the cancellation state before the future so destruction waits
    // for the process while the captured state remains alive.
    std::atomic_bool canceled{false};
    std::future<Result> pending;
    bool preparing_{};
public:
    bool running()const{return pending.valid();}
    bool preparing()const{return running()&&preparing_;}
    void cancel(){if(running()&&!preparing_)canceled.store(true);}
    void start(Setup setup,std::optional<Bundle> bundle={},std::string style={}){
        if(running())a::fail("Another local voice operation is already running.");
        canceled.store(false);preparing_=bundle.has_value();
        pending=std::async(std::launch::async,[this,setup=std::move(setup),bundle=std::move(bundle),style=std::move(style)]{
            Result out{setup.directory,setup.project,setup.draft,{},{},{}};
            try{
                winrt::init_apartment(winrt::apartment_type::single_threaded);
                struct Apartment{~Apartment(){winrt::uninit_apartment();}} apartment;
                if(bundle)out.scene=prepare(setup,*bundle,style,canceled);
                else out.bundle=generate(setup,canceled);
            }catch(const winrt::hresult_error& e){out.issue=std::wstring(e.message()).substr(0,300);}
             catch(const std::exception& e){out.issue=scene_ui::problem(e);}
             catch(...){out.issue=L"Could not verify the selected voice operation.";}
            return out;
        });
    }
    std::optional<Result> poll(){
        if(!running()||pending.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return {};
        return pending.get();
    }
};
} // namespace production_desk::named_voice
