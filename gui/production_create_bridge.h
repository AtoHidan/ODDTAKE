#pragma once

// Explicit local Create video. This bridge cannot run the legacy renderer or
// turn draft shots into an approved film. The backend re-verifies every input.
#include "production_desk.h"

namespace production_desk::creation {
namespace a=oddtake::assets::detail;
using namespace winrt::Windows::Data::Json;
struct Endpoint {
    bridge::Runtime executable;
    bool ready()const{return executable.ready();}
};
inline Endpoint endpoint(){
    auto runtime=bridge::runtime();
    if(runtime.ready()){
        runtime.entry=runtime.root/L"src"/L"create_video.py";
        if(!bridge::regular(runtime.entry))runtime.problem=L"The Create video runtime is not installed.";
    }
    return {std::move(runtime)};
}
struct Spec {
    fs::path directory;
    scene_ui::Report scene;
    Output output;
    bridge::BindingFile bindings;
    std::vector<Shot> shots;
    std::string settingsHash;
    std::wstring projectName;
};
enum class Step {queued,creating,review,retained,failed,notRun};
struct TimelineRow {
    Step step=Step::queued;
    uint64_t began=0,ended=0;
};
inline std::wstring clockText(uint64_t ms){
    const auto seconds=ms/1000,minutes=seconds/60;
    if(minutes<60)return std::to_wstring(minutes)+L":"+(seconds%60<10?L"0":L"")+std::to_wstring(seconds%60);
    return std::to_wstring(minutes/60)+L":"+(minutes%60<10?L"0":L"")+std::to_wstring(minutes%60)+
           L":"+(seconds%60<10?L"0":L"")+std::to_wstring(seconds%60);
}
inline std::optional<uint64_t> remaining(const std::vector<Shot>& shots,const std::vector<TimelineRow>& states,uint64_t now){
    if(shots.size()!=states.size())return {};
    struct Speed{double ms=0,frames=0;};
    std::map<std::wstring,Speed> known;
    for(size_t i=0;i<shots.size();++i){
        const auto& row=states[i];const auto& shot=shots[i];
        if(row.step==Step::review&&shot.status==ShotStatus::candidateReady&&row.ended>row.began&&shot.end>shot.begin){
            auto& comparable=known[shot.kind];
            comparable.ms+=double(row.ended-row.began);comparable.frames+=double(shot.end-shot.begin);
        }
    }
    double sum=0;
    for(size_t i=0;i<shots.size();++i){
        const auto& row=states[i];const auto& shot=shots[i];
        if(shot.status!=ShotStatus::candidateReady||(row.step!=Step::queued&&row.step!=Step::creating))continue;
        const auto comparable=known.find(shot.kind);
        if(comparable==known.end()||shot.end<=shot.begin)return {};
        double budget=double(shot.end-shot.begin)*comparable->second.ms/comparable->second.frames;
        if(row.step==Step::creating){
            if(now<row.began||budget<=double(now-row.began))return {};
            budget-=double(now-row.began);
        }
        sum+=budget;
    }
    if(!std::isfinite(sum)||sum<=0||sum>double(UINT64_MAX/2))return {};
    return uint64_t(std::ceil(sum/1000.0))*1000;
}
struct Event {
    enum class State {none,working,blocked,needsReview,failed,invalid};
    State state=State::none;
    std::wstring phase,shot,detail,jobReceipt;
    unsigned generated=0,retained=0,seen=0,total=0;
};
class Scratch {
public:
    fs::path root;
    Scratch(){
        root=fs::temp_directory_path()/(L"oddtake-create-video-"+a::token());
        if(!fs::create_directory(root))a::fail("Could not stage Create video");
    }
    ~Scratch(){
        for(const auto* name:{L"settings.json",L"events.jsonl",L"create.stderr"})DeleteFileW((root/name).c_str());
        RemoveDirectoryW(root.c_str());
    }
};
class InheritedHandles {
    std::vector<unsigned char> storage;
    LPPROC_THREAD_ATTRIBUTE_LIST list{};
public:
    explicit InheritedHandles(std::array<HANDLE,3>& only){
        SIZE_T size=0;
        InitializeProcThreadAttributeList(nullptr,1,0,&size);
        if(!size)a::fail("Could not configure Create video process handles");
        storage.resize(size);
        list=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        if(!InitializeProcThreadAttributeList(list,1,0,&size))a::fail("Could not configure Create video process handles");
        if(!UpdateProcThreadAttribute(list,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,only.data(),
                                      sizeof(only),nullptr,nullptr)){
            DeleteProcThreadAttributeList(list);list=nullptr;
            a::fail("Could not restrict Create video process handles");
        }
    }
    ~InheritedHandles(){if(list)DeleteProcThreadAttributeList(list);}
    InheritedHandles(const InheritedHandles&)=delete;
    LPPROC_THREAD_ATTRIBUTE_LIST get()const{return list;}
};
inline std::wstring wide(std::string_view text){return std::wstring(winrt::to_hstring(text));}
inline std::wstring field(const JsonObject& doc,const wchar_t* name,std::size_t cap=480){
    const auto value=optionalText(doc,name);
    if(!value.empty()&&!a::clean_name(value,cap))a::fail("The Create video worker returned unusable text");
    return value;
}
inline bool safeReceipt(std::wstring_view raw){
    const fs::path path(raw);
    if(raw.empty()||path.is_absolute()||raw.find_first_of(L"\\:")!=std::wstring_view::npos)return false;
    auto part=path.begin();
    if(part==path.end()||part->native()!=L"production-jobs")return false;
    unsigned depth=0;
    for(;part!=path.end();++part){
        const auto value=part->native();
        if(value==L"."||value==L".."||!a::clean_name(value,128))return false;
        ++depth;
    }
    return depth>=3&&depth<=6&&path.extension()==L".json";
}
class Worker {
    a::Handle child;
    std::unique_ptr<Scratch> scratch;
    std::optional<Spec> current;
    std::string partial;
    uint64_t cursor=0,startedAt=0,finishedAt=0;
    std::vector<TimelineRow> timeline_;
    bool malformed=false,terminal=false,preflight=false,canRun=false,inFlight=false;
    std::wstring job;
    Event state;
    void finish(){child=a::Handle{};scratch.reset();partial.clear();}
    void receive(std::string_view line);
    void readEvents(){
        if(malformed||!scratch)return;
        auto file=a::Handle(CreateFileW((scratch->root/L"events.jsonl").c_str(),GENERIC_READ,
            FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
        LARGE_INTEGER size{},offset{};
        if(!file||!GetFileSizeEx(file.get(),&size)||size.QuadPart<0||
           uint64_t(size.QuadPart)<cursor||size.QuadPart>2*1024*1024)
            a::fail("Could not verify the Create video log");
        if(uint64_t(size.QuadPart)==cursor)return;
        offset.QuadPart=static_cast<LONGLONG>(cursor);
        if(!SetFilePointerEx(file.get(),offset,nullptr,FILE_BEGIN))a::fail("Could not read the Create video log");
        char bytes[16*1024];
        while(cursor<uint64_t(size.QuadPart)){
            const auto planned=DWORD(std::min<uint64_t>(sizeof(bytes),uint64_t(size.QuadPart)-cursor));
            DWORD read=0;
            if(!ReadFile(file.get(),bytes,planned,&read,nullptr)||read!=planned)a::fail("Could not read Create video progress");
            cursor+=read;partial.append(bytes,read);
            for(;;){
                const auto end=partial.find('\n');
                if(end==std::string::npos)break;
                auto line=std::string_view(partial).substr(0,end);
                if(!line.empty()&&line.back()=='\r')line.remove_suffix(1);
                if(line.empty()||line.size()>128*1024)a::fail("Invalid Create video event length");
                receive(line);partial.erase(0,end+1);
            }
            if(partial.size()>128*1024)a::fail("Invalid Create video event length");
        }
    }
public:
    Worker()=default;
    Worker(const Worker&)=delete;
    Worker& operator=(const Worker&)=delete;
    bool running()const{return bool(child);}
    const Spec* spec()const{return current?&*current:nullptr;}
    const Event& event()const{return state;}
    const auto& timeline()const{return timeline_;}
    uint64_t elapsed(uint64_t now)const{return startedAt?(finishedAt?finishedAt:now)-startedAt:0;}
    std::optional<uint64_t> eta(uint64_t now)const{
        return running()&&!terminal&&!malformed&&current?remaining(current->shots,timeline_,now):std::nullopt;
    }
    void start(const Endpoint& start,Spec spec){
        if(running()||!start.ready())a::fail("The Create video runtime is not ready");
        if(!spec.scene.ready()||!a::valid_hash(spec.bindings.hash)||spec.bindings.project!=spec.scene.project||spec.bindings.package!=spec.scene.package)a::fail("Check this scene's reviewed inputs first");
        auto temporary=std::make_unique<Scratch>();
        const auto config=temporary->root/L"settings.json";
        {
            const auto bytes=oddtake::dump(settings_document(spec.output));
            a::Handle file(CreateFileW(config.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
            if(!file)a::fail("Could not stage the selected video settings");
            a::write_exact(file,{reinterpret_cast<const unsigned char*>(bytes.data()),bytes.size()});
        }
        {const auto staged=a::read_file(config,true);spec.settingsHash=a::digest(staged,a::length(staged));}
        const auto& executable=start.executable;
        auto args=voice::argument(executable.python.native())+L" -B -u "+voice::argument(executable.entry.native())+
            L" --start "+voice::argument(spec.directory.native())+L" "+voice::argument(bridge::packageId(spec.scene))+
            L" --receipt-sha256 "+voice::argument(wide(spec.scene.receiptHash))+L" --settings "+voice::argument(config.native())+
            L" --settings-sha256 "+voice::argument(wide(spec.settingsHash))+
            L" --bindings "+voice::argument(spec.bindings.file.native())+L" --bindings-sha256 "+voice::argument(wide(spec.bindings.hash));
        SECURITY_ATTRIBUTES inherit{sizeof(inherit),nullptr,TRUE};
        a::Handle out(CreateFileW((temporary->root/L"events.jsonl").c_str(),GENERIC_WRITE,FILE_SHARE_READ,
                                 &inherit,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        a::Handle error(CreateFileW((temporary->root/L"create.stderr").c_str(),GENERIC_WRITE,FILE_SHARE_READ,
                                   &inherit,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        a::Handle input(CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&inherit,OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL,nullptr));
        if(!out||!error||!input)a::fail("Could not capture Create video progress");
        std::array only{input.get(),out.get(),error.get()};
        InheritedHandles inherited(only);
        STARTUPINFOEXW launch{};launch.StartupInfo.cb=sizeof(launch);launch.lpAttributeList=inherited.get();
        launch.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
        launch.StartupInfo.hStdInput=input.get();launch.StartupInfo.hStdOutput=out.get();launch.StartupInfo.hStdError=error.get();
        current=std::move(spec);scratch=std::move(temporary);
        cursor=0;partial.clear();job.clear();malformed=terminal=preflight=canRun=inFlight=false;
        state={};state.state=Event::State::working;state.total=unsigned(current->shots.size());
        timeline_.assign(current->shots.size(),{});startedAt=GetTickCount64();finishedAt=0;
        PROCESS_INFORMATION process{};
        if(!CreateProcessW(executable.python.c_str(),args.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW|EXTENDED_STARTUPINFO_PRESENT,
                            nullptr,executable.root.c_str(),&launch.StartupInfo,&process)){
            finish();current.reset();state={};
            a::fail("Could not start the local Create video worker");
        }
        child=a::Handle(process.hProcess);
        CloseHandle(process.hThread);
    }
    bool poll(){
        if(!child)return false;
        const auto previous=state.seen;
        const auto wasMalformed=malformed;
        const auto wait=WaitForSingleObject(child.get(),0);
        try{readEvents();}
        catch(...){malformed=true;state.detail=L"Waiting for the local worker to exit; its progress log could not be verified.";}
        if(wait==WAIT_TIMEOUT)return previous!=state.seen||wasMalformed!=malformed;
        DWORD code=DWORD(-1);
        if(wait==WAIT_OBJECT_0)GetExitCodeProcess(child.get(),&code);
        if(malformed||!terminal||!partial.empty()||
           (state.state==Event::State::needsReview?code!=0:state.state==Event::State::blocked?code!=3:
            state.state==Event::State::failed?code!=4:code!=2)){
            state.state=Event::State::invalid;
            state.detail=L"Could not verify the job result. No final video was published by the app.";
            state.jobReceipt.clear();
        }
        finishedAt=GetTickCount64();
        for(auto& row:timeline_){
            if(row.step==Step::creating){row.step=Step::failed;row.ended=finishedAt;}
            else if(row.step==Step::queued)row.step=Step::notRun;
        }
        finish();return true;
    }
};

inline void Worker::receive(std::string_view line){
    if(terminal||!current)a::fail("Unexpected Create video event after terminal");
    (void)oddtake::JsonReader(line,true).parse(); // duplicate keys are never authoritative
    const auto doc=JsonObject::Parse(winrt::to_hstring(line));
    const auto& spec=*current;
    if(doc.GetNamedString(L"schema",L"")!=L"oddtake-create-video-event"||doc.GetNamedNumber(L"version",0)!=1||
       doc.GetNamedBoolean(L"final_published",true)||doc.GetNamedString(L"package_id",L"")!=bridge::packageId(spec.scene)||
       field(doc,L"provenance_sha256",64)!=wide(spec.scene.receiptHash))
        a::fail("Create video reported a different scene");
    const auto type=doc.GetNamedString(L"event",L""),status=doc.GetNamedString(L"status",L"");
    const auto project=field(doc,L"project_id",160),ledger=field(doc,L"bindings_sha256",64),
               settings=field(doc,L"settings_sha256",64),eventJob=field(doc,L"job_id",32);
    if((!project.empty()&&project!=spec.scene.project)||(!ledger.empty()&&ledger!=wide(spec.bindings.hash))||
       (!settings.empty()&&settings!=wide(spec.settingsHash))||
       (!eventJob.empty()&&(eventJob.size()!=32||eventJob.find_first_not_of(L"0123456789abcdef")!=std::wstring::npos||
                            (!job.empty()&&eventJob!=job))))
        a::fail("Create video reported a different job or input version");
    auto verified=[&](){return project==spec.scene.project&&ledger==wide(spec.bindings.hash)&&settings==wide(spec.settingsHash);};
    auto reason=[&](){
        const auto global=doc.GetNamedArray(L"global_blockers",JsonArray{});
        const auto shots=doc.GetNamedArray(L"blockers",JsonArray{});
        if(global.Size())return field(global.GetObjectAt(0),L"message");
        for(const auto& item:shots){
            const auto row=item.GetObject();const auto id=field(row,L"id",100);
            const auto shot=std::find_if(spec.shots.begin(),spec.shots.end(),[&](const auto& value){return value.id==id;});
            if(shot==spec.shots.end())a::fail("Create video reported a blocker for an unknown shot");
            auto title=kindTitle(shot->kind);
            if(!shot->speaker.empty())title+=L" / "+shot->speaker;
            return title+L": "+field(row.GetNamedObject(L"next"),L"message");
        }
        return std::wstring{};
    };
    if(type==L"preflight"){
        if(preflight||!verified()||!eventJob.empty()||doc.GetNamedBoolean(L"render_started",true)||
           native::integer(doc.GetNamedNumber(L"shot_count"),1,256,"Invalid preflight shot count")!=spec.shots.size())
            a::fail("Could not verify the Create video preflight");
        const auto output=doc.GetNamedObject(L"output");
        const auto& target=dimensions(spec.output);
        if(native::integer(output.GetNamedNumber(L"width"),256,1280,"Invalid checked output width")!=target.width||
           native::integer(output.GetNamedNumber(L"height"),256,1280,"Invalid checked output height")!=target.height||
           native::integer(output.GetNamedNumber(L"fps"),24,24,"Invalid checked frame rate")!=24||
           native::integer(output.GetNamedNumber(L"locked_frames"),1,43200,"Invalid checked frame count")!=spec.scene.frames||
           !delivery::verified(doc,spec.output.deliverySize,target.width,target.height))
            a::fail("Create video used different output settings");
        preflight=true;
        canRun=status==L"inputs_ready";
        if(!canRun&&status!=L"blocked")a::fail("Unexpected Create video preflight state");
        state.phase=canRun?L"Verified inputs. Starting the candidate queue.":L"Inputs changed or cannot be used.";
        ++state.seen;return;
    }
    if(type==L"terminal"){
        if(doc.GetNamedBoolean(L"ready_to_assemble",true))a::fail("Unexpected final render claim");
        state.jobReceipt=field(doc,L"job_receipt",400);
        if(job.empty()&&status==L"failed"&&preflight&&canRun&&verified()&&!state.jobReceipt.empty())job=eventJob;
        if(!state.jobReceipt.empty()&&(eventJob.empty()||!verified()||!safeReceipt(state.jobReceipt)||
            state.jobReceipt!=L"production-jobs/"+eventJob+L"/job.json"||job!=eventJob))
            a::fail("Invalid project-local Create video receipt");
        if(status==L"needs_review"){
            if(!preflight||!canRun||state.jobReceipt.empty()||inFlight||
               !state.generated||state.generated+state.retained!=state.total||
               doc.GetNamedArray(L"shots").Size()!=state.total)a::fail("Incomplete Create video queue");
            state.state=Event::State::needsReview;
            state.detail=std::to_wstring(state.generated)+L" candidate shots need review. No finished video was exported.";
        }else if(status==L"blocked"){
            const auto globals=doc.GetNamedArray(L"global_blockers",JsonArray{});
            const bool headroom=canRun&&!state.generated&&!state.retained&&!inFlight&&globals.Size()==1&&
                field(globals.GetObjectAt(0),L"code",100)==L"storage_headroom_required";
            if(!preflight||(canRun&&!headroom)||!verified()||!eventJob.empty()||doc.GetNamedBoolean(L"render_started",true))
                a::fail("Invalid blocked Create video state");
            state.state=Event::State::blocked;state.detail=reason();
            if(state.detail.empty())state.detail=L"Current inputs are not ready. Check them again.";
        }else if(status==L"failed"||status==L"invalid"){
            if((!job.empty()&&(state.jobReceipt.empty()||status!=L"failed"))||
               (!eventJob.empty()&&job.empty()))a::fail("Unverified job failure");
            state.state=status==L"failed"?Event::State::failed:Event::State::invalid;
            state.detail=field(doc,L"message");
            if(state.detail.empty())state.detail=L"Create video could not finish. Check the scene and try again.";
        }else a::fail("Unsupported Create video result");
        terminal=true;++state.seen;return;
    }
    if(!preflight||!canRun||!verified()||eventJob.empty())a::fail("Create video reported work before its preflight");
    if(job.empty())job=eventJob;
    const auto index=native::integer(doc.GetNamedNumber(L"index"),1,256,"Invalid Create video shot index");
    if(index!=state.generated+state.retained+1||index>spec.shots.size()||
       native::integer(doc.GetNamedNumber(L"total"),1,256,"Invalid Create video shot count")!=spec.shots.size())
        a::fail("Create video skipped an authored shot");
    const auto& shot=spec.shots[size_t(index-1)];
    auto& track=timeline_[size_t(index-1)];
    const auto now=GetTickCount64();
    const auto span=native::range(doc,L"editorial_frames",spec.scene.frames,"Invalid Create video shot frames");
    if(field(doc,L"shot_id",100)!=shot.id||field(doc,L"kind",32)!=shot.kind||
       field(doc,L"speaker",128)!=shot.speaker||span.begin!=shot.begin||span.end!=shot.end)
        a::fail("Create video reported a different shot or speaker");
    state.shot=kindTitle(shot.kind)+(shot.speaker.empty()?L"":L" / "+shot.speaker);
    if(type==L"shot_started"&&status==L"rendering_candidate"&&shot.status==ShotStatus::candidateReady&&!inFlight){
        track.step=Step::creating;track.began=now;
        inFlight=true;state.phase=L"Creating shot "+std::to_wstring(index)+L" of "+std::to_wstring(state.total)+L": "+state.shot;
    }else if(type==L"shot_candidate"&&status==L"candidate_needs_review"&&inFlight&&shot.status==ShotStatus::candidateReady){
        const auto receipt=field(doc,L"candidate_receipt",400),movie=field(doc,L"candidate_path",400);
        const auto prefix=L"production-jobs/"+eventJob+L"/";
        if(!safeReceipt(receipt)||!receipt.starts_with(prefix)||!receipt.ends_with(L"/candidate.json")||
           movie!=receipt.substr(0,receipt.size()-14)+L"candidate.mp4"||
           !a::valid_hash(winrt::to_string(winrt::hstring(field(doc,L"candidate_sha256",64))))||
           field(doc,L"approval",32)!=L"review_required")a::fail("Unverified Create video candidate");
        track.step=Step::review;track.ended=now;
        inFlight=false;++state.generated;state.phase=L"Candidate saved for review: "+state.shot;
    }else if(type==L"shot_source_retained"&&status==L"reviewed_source_retained"&&!inFlight&&shot.status==ShotStatus::reviewedSource){
        track.step=Step::retained;
        ++state.retained;state.phase=L"Reviewed source retained: "+state.shot;
    }else a::fail("Create video changed an authored shot's status");
    ++state.seen;
}
}
