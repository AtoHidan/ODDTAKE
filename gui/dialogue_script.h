#pragma once
#include "projects.h"
#include "model_roles.h"
#include "dialogue_brief.h"
#include "scene_types.h"
#include "dialogue_timing.h"

namespace dialogue_script {
namespace fs=std::filesystem;
using namespace winrt::Windows::Data::Json;
enum class Status{idle,waiting,draft,rejected,error,invalid,cancelled,timeout};
struct Runtime{
    fs::path checkout,python,studio;
    std::wstring missing,writerChoice;
    bool ready()const{return missing.empty();}
};
inline Runtime find_runtime(){
    Runtime r;
    wchar_t module[32768]{};
    auto n=GetModuleFileNameW(nullptr,module,DWORD(std::size(module)));
    if(!n||n>=std::size(module)){r.missing=L"Writing is unavailable: cannot locate the ODDTAKE checkout.";return r;}
    const auto bin=fs::path(std::wstring_view(module,n)).parent_path(),gui=bin.parent_path();
    if(_wcsicmp(bin.filename().c_str(),L"bin")!=0||_wcsicmp(gui.filename().c_str(),L"gui")!=0){
        r.missing=L"Writing is unavailable: run ODDTAKE from its gui/bin folder.";return r;
    }
    r.checkout=gui.parent_path();r.studio=r.checkout/L"studio.py";
    if(!cast::ordinary(r.studio,false)||!cast::ordinary(r.checkout/L"src"/L"dialogue_script_request.py",false)){
        r.missing=L"Writing bridge not installed in this ODDTAKE checkout.";return r;
    }
    r.python=voice::environment(L"ODDTAKE_WRITER_PYTHON");
    if(r.python.empty()){
        const auto local=voice::environment(L"LOCALAPPDATA");
        const auto bundled=r.checkout/L"deps"/L"python"/L"python.exe";
        if(cast::ordinary(bundled,false))r.python=bundled;
        else if(!local.empty())r.python=local/L"Programs"/L"Python"/L"Python312"/L"python.exe";
    }
    if(!projects::local(r.python)||_wcsicmp(r.python.filename().c_str(),L"python.exe")!=0||!cast::ordinary(r.python,false))
        r.missing=L"Local Python writing runtime not found. Configure ODDTAKE_WRITER_PYTHON.";
    return r;
}
inline std::wstring strip(std::wstring_view in){return std::wstring(dialogue_brief::trimmed(in));}
struct Result{
    Status status=Status::idle;
    std::wstring title,body;
    JsonObject data{nullptr};
    double estimatedSeconds=0.0;
    std::optional<dialogue_timing::Millis> requestedSeconds{};
    std::optional<dialogue_timing::Plan> lineTiming{};
};
inline bool plain_view_text(const std::wstring& s,size_t cap){
    return s.size()<=cap&&std::none_of(s.begin(),s.end(),[](wchar_t c){return !c||((c<32)&&(c!=L'\r'&&c!=L'\n'&&c!=L'\t'));});
}
struct Scope {
    fs::path folder;
    std::wstring project;
    std::vector<std::pair<std::wstring,std::wstring>> cast; // ordered UUID, display label
};
inline Result read_result(const fs::path& path,DWORD exit,const Scope* scope=nullptr){
    auto doc=voice::readJson(path);
    auto requested=doc.GetNamedString(L"status");
    if(doc.GetNamedNumber(L"version")!=(scope?2:1)||doc.GetNamedBoolean(L"approved"))
        throw std::runtime_error("Unknown or approved writer result");
    auto status=requested==L"draft"?Status::draft:(requested==L"rejected"?Status::rejected:(requested==L"error"?Status::error:Status::invalid));
    if(status==Status::invalid||exit!=(status==Status::draft?0u:(status==Status::rejected?3u:2u)))
        throw std::runtime_error("Writer result disagrees with process exit");
    const auto title=std::wstring(doc.GetNamedString(L"title"));
    const auto turns=doc.GetNamedArray(L"turns"),issues=doc.GetNamedArray(L"issues"),shots=doc.GetNamedArray(L"shots");
    auto seconds=doc.GetNamedNumber(L"estimated_seconds"),words=doc.GetNamedNumber(L"words");
    if(!std::isfinite(seconds)||seconds<0||!std::isfinite(words)||words<0||std::floor(words)!=words||
       turns.Size()>128||issues.Size()>64||shots.Size()>128||!plain_view_text(title,240))
        throw std::runtime_error("Writer result metadata is invalid");
    for(unsigned i=0;i<shots.Size();i++)(void)shots.GetObjectAt(i);
    std::wstring notes,dialogue;
    auto timing=status==Status::draft?dialogue_timing::read(doc,turns.Size()):std::nullopt;
    for(unsigned i=0;i<issues.Size();i++){
        const auto issue=std::wstring(issues.GetStringAt(i));
        if(!plain_view_text(issue,2000))throw std::runtime_error("Writer result issue is invalid");
        notes+=issue+L"\r\n";
    }
    std::vector<bool> spoken(scope?scope->cast.size():0);
    if(scope&&(status==Status::draft||(status==Status::rejected&&turns.Size()))){
        if(doc.GetNamedString(L"project_id")!=std::wstring_view(scope->project))
            throw std::runtime_error("Writer result project does not match");
        const auto verified=doc.GetNamedArray(L"cast");
        if(verified.Size()!=scope->cast.size())throw std::runtime_error("Writer result cast count does not match");
        for(unsigned i=0;i<verified.Size();++i){
            const auto actor=verified.GetObjectAt(i);
            if(actor.GetNamedString(L"id")!=std::wstring_view(scope->cast[i].first)||
               actor.GetNamedString(L"name")!=std::wstring_view(scope->cast[i].second))
                throw std::runtime_error("Writer result cast does not match");
        }
    }
    bool leon=false,mara=false;
    for(unsigned i=0;i<turns.Size();i++){
        const auto row=turns.GetObjectAt(i);
        const auto who=row.GetNamedString(L"speaker");
        const auto text=std::wstring(row.GetNamedString(L"say"));
        if(strip(text).empty()||!plain_view_text(text,4000))
            throw std::runtime_error("Writer result has an unsupported turn");
        if(scope){
            const auto id=row.GetNamedString(L"speaker_id");
            const auto actor=std::find_if(scope->cast.begin(),scope->cast.end(),[&](const auto& member){
                return id==std::wstring_view(member.first)&&who==std::wstring_view(member.second);
            });
            if(actor==scope->cast.end())throw std::runtime_error("Writer named an unselected speaker");
            spoken[size_t(actor-scope->cast.begin())]=true;
        }else{
            if(who!=L"Leon"&&who!=L"Mara")throw std::runtime_error("Writer named an unsupported speaker");
            leon|=who==L"Leon";mara|=who==L"Mara";
        }
        dialogue+=dialogue_timing::line(std::wstring(who),text,timing?&timing->rows[i]:nullptr);
    }
    const bool castInvalid=scope?std::none_of(spoken.begin(),spoken.end(),[](bool b){return b;}):!leon||!mara;
    if(status==Status::draft&&(castInvalid||strip(title).empty()||issues.Size()))
        throw std::runtime_error("Writer result is not a reviewable two-character draft");
    return {status,title,status==Status::draft?dialogue:notes,doc,seconds,dialogue_timing::requested(doc),std::move(timing)};
}
// read_result already validated the dialogue and the project/cast IDs.
inline std::wstring editor_dialogue(const Result& result){
    if(!result.data||(result.status!=Status::draft&&result.status!=Status::rejected))return {};
    const auto turns=result.data.GetNamedArray(L"turns");
    std::wstring text;
    for(unsigned i=0;i<turns.Size();++i){
        const auto row=turns.GetObjectAt(i);
        if(!text.empty())text+=L"\r\n";
        text+=std::wstring(row.GetNamedString(L"speaker"))+L": "+std::wstring(row.GetNamedString(L"say"));
    }
    return text;
}
inline void save_draft(const Result& result,const fs::path& target){
    if(result.status!=Status::draft||!projects::local(target)||
       _wcsicmp(target.extension().c_str(),L".json")!=0||!cast::ordinary(target.parent_path(),true)||
       GetFileAttributesW(target.c_str())!=INVALID_FILE_ATTRIBUTES)
        throw std::runtime_error("Choose a new JSON file");
    auto staged=target.parent_path()/(voice::tag()+L".draft.tmp");
    try{
        voice::writeJson(staged,result.data);
        if(!MoveFileExW(staged.c_str(),target.c_str(),MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("Could not save new draft");
    }catch(...){DeleteFileW(staged.c_str());throw;}
}
inline fs::path choose_save(HWND owner){
    wchar_t file[32768]=L"Dialogue draft.json";
    OPENFILENAMEW dialog{};
    dialog.lStructSize=sizeof(dialog);dialog.hwndOwner=owner;dialog.lpstrFilter=L"ODDTAKE draft (*.json)\0*.json\0";
    dialog.lpstrDefExt=L"json";dialog.lpstrFile=file;dialog.nMaxFile=DWORD(std::size(file));dialog.lpstrTitle=L"Save a separate unapproved draft";
    dialog.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|OFN_DONTADDTORECENT;
    return GetSaveFileNameW(&dialog)?fs::path(file):fs::path();
}
class Writer {
    HANDLE child{},job{};
    fs::path dir;
    ULONGLONG started{};
    std::optional<Scope> named;
    void release(){
        if(job){CloseHandle(job);job=nullptr;}
        if(child){CloseHandle(child);child=nullptr;}
    }
public:
    Writer()=default;
    Writer(const Writer&)=delete;
    Writer& operator=(const Writer&)=delete;
    ~Writer(){clear();}
    bool running()const{return child!=nullptr;}
    fs::path output()const{return dir/L"result.json";}
    void clear(){
        if(child&&job){TerminateJobObject(job,1);WaitForSingleObject(child,3000);}
        release();
        if(!dir.empty()){
            for(const auto file:{L"request.json",L"result.json",L"writer.stdout.log",L"writer.stderr.log"})DeleteFileW((dir/file).c_str());
            RemoveDirectoryW(dir.c_str());dir.clear();
        }
    }
    void start(const Runtime& runtime,const dialogue_brief::Submission& brief,const Scope* scope=nullptr,
               const scene_types::Selection* sceneTypes=nullptr,bool automaticScene=false){
        if(!runtime.ready()||!brief.ready())throw std::runtime_error("Writing runtime is unavailable or brief is invalid");
        clear();
        named.reset();
        if(scope){
            if(!projects::local(scope->folder)||!cast::ordinary(scope->folder,true)||scope->project.empty()||
                scope->cast.empty()||scope->cast.size()>5)throw std::runtime_error("Select a local project and 1 to 5 characters");
            named=*scope;
        }
        const auto scratch=fs::temp_directory_path()/(L"oddtake-script-"+voice::tag());
        if(!fs::create_directory(scratch))throw std::runtime_error("Could not stage writing request");
        dir=scratch;
        try{
            JsonObject request;JsonArray cast;
            request.SetNamedValue(L"version",JsonValue::CreateNumberValue(named?2:1));
            if(named){
                voice::jsonString(request,L"project_id",named->project);
                for(const auto& [id,label]:named->cast)cast.Append(JsonValue::CreateStringValue(id));
            }else for(auto name:{L"Leon",L"Mara"})cast.Append(JsonValue::CreateStringValue(name));
            request.SetNamedValue(L"cast",cast);voice::jsonString(request,L"premise",brief.premise);
            if(!brief.direction.empty())voice::jsonString(request,L"editing_direction",brief.direction);
            if(named&&sceneTypes){
                JsonObject intent;
                voice::jsonString(intent,L"mode",automaticScene?L"automatic":L"authored");
                JsonArray types;
                for(int i=0;i<scene_types::optionCount;++i)if(sceneTypes->selected(i))
                    types.Append(JsonValue::CreateStringValue(scene_types::options[i].id));
                intent.SetNamedValue(L"scene_types",types);
                request.SetNamedValue(L"scene_intent",intent);
            }
            const auto requestPath=dir/L"request.json";voice::writeJson(requestPath,request);
            auto args=voice::argument(runtime.python.native())+L" -B -u "+voice::argument(runtime.studio.native())+L" --dialogue-script "+
                voice::argument(requestPath.native())+L" "+voice::argument(output().native());
            if(named)args+=L" --project "+voice::argument(named->folder.native());
            job=CreateJobObjectW(nullptr,nullptr);
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
            limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            if(!job||!SetInformationJobObject(job,JobObjectExtendedLimitInformation,&limits,sizeof(limits)))
                throw std::runtime_error("Could not create cancellable writing job");
            SECURITY_ATTRIBUTES inherit{sizeof(SECURITY_ATTRIBUTES),nullptr,TRUE};
            struct Log {HANDLE value=INVALID_HANDLE_VALUE;~Log(){if(value!=INVALID_HANDLE_VALUE)CloseHandle(value);}};
            Log out{CreateFileW((dir/L"writer.stdout.log").c_str(),GENERIC_WRITE,FILE_SHARE_READ,&inherit,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr)};
            Log err{CreateFileW((dir/L"writer.stderr.log").c_str(),GENERIC_WRITE,FILE_SHARE_READ,&inherit,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr)};
            Log input{CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&inherit,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr)};
            if(out.value==INVALID_HANDLE_VALUE||err.value==INVALID_HANDLE_VALUE||input.value==INVALID_HANDLE_VALUE)
                throw std::runtime_error("Could not open writing logs");
            STARTUPINFOW start{};start.cb=sizeof(start);start.dwFlags=STARTF_USESTDHANDLES;
            start.hStdInput=input.value;start.hStdOutput=out.value;start.hStdError=err.value;
            PROCESS_INFORMATION p{};
            auto env=model_roles::jobEnvironment(runtime.writerChoice);
            if(!CreateProcessW(runtime.python.c_str(),args.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW|CREATE_SUSPENDED|CREATE_UNICODE_ENVIRONMENT,
                              env.empty()?nullptr:env.data(),runtime.checkout.c_str(),&start,&p))throw std::runtime_error("Could not launch writing runtime");
            Log thread{p.hThread};child=p.hProcess;
            if(!AssignProcessToJobObject(job,child)||ResumeThread(thread.value)==DWORD(-1)){
                TerminateProcess(child,1);throw std::runtime_error("Could not start cancellable writing runtime");
            }
            started=GetTickCount64();
        }catch(...){clear();throw;}
    }
    Result poll(){
        if(!child)return {};
        const auto state=WaitForSingleObject(child,0);
        if(state==WAIT_TIMEOUT){
            if(GetTickCount64()-started<360000)return {Status::waiting,L"",L"",JsonObject{nullptr}};
            clear();return {Status::timeout,L"",L"The writer timed out. No draft was saved.",JsonObject{nullptr}};
        }
        DWORD code=DWORD(-1);
        if(state==WAIT_OBJECT_0)GetExitCodeProcess(child,&code);
        release();
        if(!fs::is_regular_file(output())){
            std::ifstream log(dir/L"writer.stderr.log",std::ios::binary);
            char buffer[660]{};log.read(buffer,sizeof(buffer));
            std::wstring reason=L"The writer exited without a result (exit "+std::to_wstring(code)+L"). No draft was created.";
            try{
                std::wstring detail(winrt::to_hstring(std::string(buffer,size_t(log.gcount()))));
                if(!detail.empty()&&plain_view_text(detail,660))reason+=L"\r\n\r\n"+detail;
            }catch(...){}
            return {Status::error,L"",std::move(reason),JsonObject{nullptr}};
        }
        try{return read_result(output(),code,named?&*named:nullptr);}
        catch(...){return {Status::invalid,L"",L"The writer returned an invalid or mismatched response; nothing was saved.",JsonObject{nullptr}};}
    }
};
struct Proposal {
    Status status=Status::idle;
    int line=0;
    std::wstring suggestion,body;
};
// Rewrites one numbered line with the same local writer. The request carries
// the whole scene as context; only the replacement line comes back.
class LineWriter {
    HANDLE child{},job{};
    fs::path dir;
    ULONGLONG started{};
    void release(){
        if(job){CloseHandle(job);job=nullptr;}
        if(child){CloseHandle(child);child=nullptr;}
    }
public:
    LineWriter()=default;
    LineWriter(const LineWriter&)=delete;
    LineWriter& operator=(const LineWriter&)=delete;
    ~LineWriter(){clear();}
    bool running()const{return child!=nullptr;}
    fs::path output()const{return dir/L"result.json";}
    void clear(){
        if(child&&job){TerminateJobObject(job,1);WaitForSingleObject(child,3000);}
        release();
        if(!dir.empty()){
            for(const auto file:{L"request.json",L"result.json",L"writer.stdout.log",L"writer.stderr.log"})DeleteFileW((dir/file).c_str());
            RemoveDirectoryW(dir.c_str());dir.clear();
        }
    }
    void start(const Runtime& runtime,const std::vector<std::pair<std::wstring,std::wstring>>& turns,size_t index){
        if(!runtime.ready()||!cast::ordinary(runtime.checkout/L"src"/L"dialogue_rewrite.py",false)||
           turns.empty()||turns.size()>24||index>=turns.size())
            throw std::runtime_error("The rewrite runtime or the chosen line is unavailable");
        clear();
        const auto scratch=fs::temp_directory_path()/(L"oddtake-rewrite-"+voice::tag());
        if(!fs::create_directory(scratch))throw std::runtime_error("Could not stage rewrite request");
        dir=scratch;
        try{
            JsonObject request;JsonArray rows;
            request.SetNamedValue(L"version",JsonValue::CreateNumberValue(1));
            request.SetNamedValue(L"line",JsonValue::CreateNumberValue(double(index+1)));
            voice::jsonString(request,L"speaker",turns[index].first);
            voice::jsonString(request,L"say",turns[index].second);
            for(const auto& [speaker,say]:turns){
                JsonObject row;voice::jsonString(row,L"speaker",speaker);voice::jsonString(row,L"say",say);
                rows.Append(row);
            }
            request.SetNamedValue(L"lines",rows);
            const auto requestPath=dir/L"request.json";voice::writeJson(requestPath,request);
            auto args=voice::argument(runtime.python.native())+L" -B -u "+voice::argument(runtime.studio.native())+
                L" --rewrite-line "+voice::argument(requestPath.native())+L" "+voice::argument(output().native());
            job=CreateJobObjectW(nullptr,nullptr);
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
            limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            if(!job||!SetInformationJobObject(job,JobObjectExtendedLimitInformation,&limits,sizeof(limits)))
                throw std::runtime_error("Could not create cancellable rewrite job");
            SECURITY_ATTRIBUTES inherit{sizeof(SECURITY_ATTRIBUTES),nullptr,TRUE};
            struct Log {HANDLE value=INVALID_HANDLE_VALUE;~Log(){if(value!=INVALID_HANDLE_VALUE)CloseHandle(value);}};
            Log out{CreateFileW((dir/L"writer.stdout.log").c_str(),GENERIC_WRITE,FILE_SHARE_READ,&inherit,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr)};
            Log err{CreateFileW((dir/L"writer.stderr.log").c_str(),GENERIC_WRITE,FILE_SHARE_READ,&inherit,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr)};
            Log input{CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&inherit,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr)};
            if(out.value==INVALID_HANDLE_VALUE||err.value==INVALID_HANDLE_VALUE||input.value==INVALID_HANDLE_VALUE)
                throw std::runtime_error("Could not open rewrite logs");
            STARTUPINFOW start{};start.cb=sizeof(start);start.dwFlags=STARTF_USESTDHANDLES;
            start.hStdInput=input.value;start.hStdOutput=out.value;start.hStdError=err.value;
            PROCESS_INFORMATION p{};
            auto env=model_roles::jobEnvironment(runtime.writerChoice);
            if(!CreateProcessW(runtime.python.c_str(),args.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW|CREATE_SUSPENDED|CREATE_UNICODE_ENVIRONMENT,
                              env.empty()?nullptr:env.data(),runtime.checkout.c_str(),&start,&p))throw std::runtime_error("Could not launch rewrite runtime");
            Log thread{p.hThread};child=p.hProcess;
            if(!AssignProcessToJobObject(job,child)||ResumeThread(thread.value)==DWORD(-1)){
                TerminateProcess(child,1);throw std::runtime_error("Could not start cancellable rewrite runtime");
            }
            started=GetTickCount64();
        }catch(...){clear();throw;}
    }
    Proposal poll(){
        if(!child)return {};
        const auto state=WaitForSingleObject(child,0);
        if(state==WAIT_TIMEOUT){
            if(GetTickCount64()-started<180000)return {Status::waiting};
            clear();return {Status::timeout,0,L"",L"The writer timed out. Your script is unchanged."};
        }
        DWORD code=DWORD(-1);
        if(state==WAIT_OBJECT_0)GetExitCodeProcess(child,&code);
        release();
        if(!fs::is_regular_file(output())){
            return {Status::error,0,L"",L"The writer exited without a rewrite (exit "+std::to_wstring(code)+L"). Your script is unchanged."};
        }
        try{
            auto doc=voice::readJson(output());
            if(doc.GetNamedNumber(L"version")!=1)throw std::runtime_error("Unknown rewrite result");
            const double ordinal=doc.GetNamedNumber(L"line",0);
            const int line=ordinal>=1&&ordinal<=24&&std::floor(ordinal)==ordinal?int(ordinal):0;
            if(doc.GetNamedString(L"status")==L"ok"){
                if(code!=0)throw std::runtime_error("Rewrite process did not finish successfully");
                const auto suggestion=std::wstring(doc.GetNamedString(L"suggestion"));
                if(line<1||strip(suggestion).empty()||!plain_view_text(suggestion,200)||
                   suggestion.find_first_of(L"\r\n\t")!=std::wstring::npos)
                    throw std::runtime_error("Invalid rewrite result");
                return {Status::draft,line,suggestion,L""};
            }
            auto issue=std::wstring(doc.GetNamedString(L"issue",L""));
            if(!plain_view_text(issue,2000))issue.clear();
            return {Status::error,line,L"",issue.empty()?L"The writer could not rewrite this line.":issue};
        }catch(...){return {Status::invalid,0,L"",L"The writer returned an invalid rewrite; nothing changed."};}
    }
};
}
