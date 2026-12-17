#include "worker_poll_redraw.h"
#define UNICODE
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <gdiplus.h>
#include "paint_buffer.h"
#include "desktop_settings.h"
#include <dwmapi.h>
#include <mmsystem.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <algorithm>
#include <memory>
#include <cmath>
#include "gallery.h"
#include "voice_profiles.h"
#include "voice_delivery.h"
#include "voice_line_presets.h"
#include "cast_library.h"
#include "projects.h"
#include "project_assets.h"
#include "builtin_cast_adoption.h"
#include "scene_preparation_ui.h"
#include "production_desk.h"
#include "production_navigation.h"
#include "production_create_bridge.h"
#include "production_auto.h"
#include "production_archive.h"
#include "retake_player.h"
#include "production_queue_ui.h"
#include "production_draft_stage.h"
#include "production_review.h"
#include "production_draft_preview.h"
#include "production_final_export.h"
#include "production_timing_preview.h"
#include "named_voice_scene.h"
#include "production_shots_ui.h"
#include "production_duration_ui.h"
#include "production_start.h"
#include "visual_style.h"
#include "visual_style_selection.h"
#include "visual_style_editor.h"
#include "dialogue_script.h"
#include "rough_draft_feedback.h"
#include "script_voice_timing.h"
#include "coverage_review.h"
#include "production_references.h"
#include "preview_availability_ui.h"
#include "scene_ideas.h"
#include "dialogue_workspace.h"
#include "studio_chrome.h"
#include "visual_style_picker.h"
#include "workspace_chrome.h"
#include "workspace_body_help.h"
#include "scene_composer.h"
#include "brand.h"
#include "cast_studio.h"
#include "voice_eq_graph.h"
#include "music_timing.h"
#include "model_hub.h"
#include "voice_preview_win.h"
using namespace Gdiplus;
using namespace std;
namespace fs = std::filesystem;

using gallery::names;
using gallery::Cue;
using gallery::sampleRate;
gallery::Preview preview;
const auto& cues=preview.cues;
auto& samples=preview.audio;
const wchar_t* details[]={L"Navy suit   /   Red tie   /   Gold lapel pin",L"Burgundy blazer   /   Pendant   /   Silver earrings"};
unique_ptr<Bitmap> still[2],projectArt,brandMark;
HWAVEOUT device{};
WAVEHDR hdr{};
bool audioError=false;
int tab=0, actor=-1, selected[]={-1,-1},hover=-1;
HWND window;
voice::Store voices;
voice::Provider provider;
voice::delivery::Controls voiceDelivery;
voice::delivery::Values savedDelivery{};
voice::line_presets::Controls voiceLine;
voice::line_presets::Choice savedLine{};
cast::Library castLibrary;
projects::Index projectIndex;
wstring currentProject,projectName,projectStatus,starterWords,savedName,savedPrompt,savedWords;
fs::path projectFolder;
bool projectsPane=true,productionPane=false,creatingProject=false,guardProjects=false,guardProduction=false;
production_auto::Worker autoWorker;
bool autoPanel=false;
HWND autoPremise=nullptr;
wstring autoFormProject,autoMessage,autoStagedIssue,autoStageProjectInFlight,autoPremiseFromDesk;
std::uint64_t autoLatestStagePublished=0;
enum class AutoScriptSource { choose, writeNew, useStaged };
AutoScriptSource autoScriptSource=AutoScriptSource::choose;
optional<production_auto::StagedDraft> autoStagedOffer,autoStagedPicked;
optional<coverage_review::Approval> approvedFrames;
struct AutoStageAck { production_draft_stage::Result staged; bool fromDialogue; };
std::map<wstring,AutoStageAck> autoStageAcknowledgments;
fs::path autoFilm;
production_auto::review_player::Player autoPlayer;
bool autoPlayerCandidate=false,autoPlayerWaiting=false,autoViewingScript=false;
size_t autoScriptPage=0;
void closeAutoPlayer(){autoPlayer.close();autoPlayerWaiting=false;KillTimer(window,16);}
// In-flight previews stay with their own project when switching workspaces.
std::map<wstring,production_auto::retake::Session> autoTakes;
production_auto::retake::Session autoEarlierReview;
bool autoViewingEarlierReview=false;
bool viewingEarlierReview(){
    return autoViewingEarlierReview&&autoEarlierReview.reviewable()&&
        autoEarlierReview.index.owner==currentProject&&autoEarlierReview.index.project==projectFolder;
}
production_auto::retake::Session& shownAutoReview(){
    return viewingEarlierReview()?autoEarlierReview:autoTakes[currentProject];
}
void refreshEarlierReview(){
    autoViewingEarlierReview=false;autoEarlierReview.reset();
    const auto& latest=autoTakes[currentProject];
    if(latest.index.partial)
        autoEarlierReview.attachDiscovered(
            production_auto::previousCompleteReviewIndex(projectFolder,currentProject,latest.index.base));
}
void refreshAutoFilm(){
    autoFilm=production_auto::latestFilm(projectFolder);
    autoTakes[currentProject].attachDiscovered(production_auto::latestReviewIndex(projectFolder,currentProject));
    refreshEarlierReview();
}
std::array<wstring,2> autoCast;
std::string autoStyle="random";
int guardWorkspaceTab=-1;
bool returnAssetsToProduction=false;
int productionScroll=0;
production_desk::Output productionOutput;
production_desk::Worker productionWorker;
production_desk::creation::Worker productionCreate;
optional<production_desk::creation::Endpoint> productionCreateEndpoint;
wstring productionCreateNotice;
bool productionQueuePane=false;
int productionQueueScroll=0;
optional<production_desk::Readiness> productionReadiness;
optional<production_desk::bridge::BindingFile> productionBinding;
wstring productionBindingNotice;
bool productionShotPane=false;
int productionShotScroll=0,productionShot=0;
production_duration_ui::Target productionTarget;
optional<production_duration_ui::Timing> productionAuthoredTiming;
production_duration_ui::Editor productionLengthEditor;
bool productionLengthEdit=false;
wstring productionLengthStatus;
production_start::Draft productionDraft;
bool createFromProduction=false;
wstring productionProjectNotice,productionWorksheetNotice;
bool assetsPane=false,workspaceAssetsReady=false;
std::vector<oddtake::assets::AssetRecord> projectAssets;
wstring assetsStatus;
scene_ui::Worker sceneWorker;
scene_ui::native::Selection sceneChoice;
optional<scene_ui::Report> sceneReport;
vector<scene_ui::Binding> sceneBindings;
wstring sceneNotice;
bool sceneInputsPane=false,sceneStyleForm=false,sceneStyleLibraryReady=true;
visual_style::Editor sceneStyleEditor;
vector<oddtake::render_settings::CustomStyle> sceneCustomStyles;
wstring sceneStyleStatus,sceneStyleSelectionNotice;
visual_style::picker::Popup visualStylePicker;
int sceneInputScroll=0;
int projectScroll=0;
bool readAssets();
int assetScroll=0;
bool designer=false, engineReady=false;
bool creatingCharacter=false,castArchivePane=false;
int castArchiveScroll=0;
wstring pendingCastRemoval,castArchiveStatus;
int voiceIndex=0,castActor=0,dialogueActor=0,castScroll=0;
fs::path pendingSheet;
unique_ptr<Bitmap> sheetPreview,activeSheet;
wstring castStatus;
HWND voiceName{},voicePrompt{},voiceTranscript{};
HWND scriptPremise{},scriptReview{},scriptVisual{},deskBrief{};
HFONT deskBriefFont{};
HBRUSH deskBriefBrush{};
int deskBriefHeight{},deskGuide{},deskEditStep=-1;
bool deskBriefSync=false;
wstring deskBriefOwner;
struct DeskLineChange {
    size_t line=0;
    fs::path project,review;
    std::string reviewHash;
    wstring baseScript;
    bool playable=false;
};
struct DeskDraft {
    wstring premise,script,notice,generatedText,roughText;
    vector<wstring> cast;
    optional<dialogue_script::Result> generated;
    optional<rough_draft_feedback::Feedback> roughFeedback;
    optional<DeskLineChange> lineChange;
    script_voice::VoiceCues voiceCues;
    scene_types::Selection types;
    bool fromAutoPreview=false,needsStagedPreviews=false;
    wstring stagedForPreviews;
    void requireNewPreview(){needsStagedPreviews=true;stagedForPreviews.clear();}
};
vector<pair<wstring,DeskDraft>> deskDrafts;
DeskDraft& deskDraft(){
    for(auto& [key,draft]:deskDrafts)if(key==currentProject)return draft;
    deskDrafts.emplace_back(currentProject,DeskDraft{});
    return deskDrafts.back().second;
}
HFONT scriptFont{};
int scriptFontHeight{};
bool scriptPane=false,scriptSaved=false,ideaMenu=false,scriptValidation=false;
size_t scriptIdea=0,submittedIdea=0,savedIdea=0;
dialogue_script::Runtime scriptRuntime;
dialogue_script::Writer scriptWorker,deskWriter;
optional<dialogue_script::Scope> deskWritingScope;
wstring deskWritingOriginal;
fs::path deskStageSource;
wstring deskStageProject;
bool deskStageAuthored=false;
dialogue_script::Result scriptResult;
wstring scriptStatus,submittedPremise,savedPremise;
production_draft_stage::Worker draftStageWorker;
optional<production_draft_stage::Result> draftStageResult;
optional<production_draft_stage::Source> savedDialogueSource;
bool draftStageFromDialogue=false,untitledWritingRoute=false,untitledWriterCast=false;
int deskSample=0,deskTab=0,deskZoom=1,deskMark=-1,deskLimit=0;
wstring musicTimingNotice;
bool deskMute=false;
vector<short> deskPcm;
Rect deskScrub;
bool deskInfo=true,deskFocus=false;
bool productionScriptReview=false,productionReviewPlaying=false,productionShowStaged=false;
int productionScriptPage=0;
dialogue_script::LineWriter scriptLineWriter;
struct ScriptRewrite { size_t line=0; wstring original,suggestion,project,source; vector<wstring> cast; };
optional<ScriptRewrite> scriptRewrite,scriptRewritePending;
int scriptRewritePage=0;
optional<production_review::Draft> productionScriptDraft,productionPreparedScript,sessionScriptDraft;
vector<short> productionReviewPcm;
wstring productionScriptNotice;
production_desk::draft_preview::Worker draftPreviewWorker;
optional<production_desk::draft_preview::Result> draftPreviewResult;
optional<production_desk::draft_preview::Source> draftPreviewPending;
wstring draftPreviewNotice;
production_desk::final_export::Worker finalExportWorker;
optional<production_desk::final_export::Result> finalExportResult;
wstring finalExportNotice;
production_desk::timing_preview::Worker timingWorker;
optional<production_desk::timing_preview::Result> timingResult;
wstring timingNotice;
namespace named_voice=production_desk::named_voice;
named_voice::Worker deskVoiceWorker;
optional<named_voice::Setup> deskVoiceSetup;
optional<named_voice::Bundle> deskVoiceBundle;
bool deskVoicePane=false;
wstring deskVoiceNotice;
void refreshProductionScript();
void openSavedSessionDraft();
void promptSendDialogue();
void promptStageSavedDraft();
void copyStagedDraftPath(bool fromDialogue);
HFONT editFont{};
HBRUSH editBrush{};
int editFontHeight{};
wstring voiceStatus, draftTranscript, providerDescription, readOnlyVoiceName;
fs::path draftPath;
vector<short> draftSamples, defaultSamples;
bool draftDesigned=false, playingDraft=false;
namespace voiceeq=oddtake::voiceeq;
static_assert(sampleRate==voiceeq::sampleRate);
voiceeq::live::Parameters voiceEq;
voiceeq::live::Preview voicePreview;
voiceeq::ui::Controls voiceEqControls;
voiceeq::ui::Graph voiceEqGraph;
namespace caststudio=oddtake::caststudio;
unique_ptr<Bitmap> studioArt[2];
bool studioArtTried[2]{};
caststudio::Wave draftWave;
uint64_t draftRevision=0;
enum VoiceAction{OpenVoice=20,CloseVoice,VoicePrev,VoiceNext,PlayVoice,SetVoice,GenerateVoice,ImportVoice,PlayDraft,SaveVoice};
constexpr int LoadTestVoice=36,UseSavedDescription=37;
enum CastAction{NewCharacter=40,CancelCharacter,PickSheet,ClearSheet,CreateCharacter,ScrollCastUp,ScrollCastDown,
    OpenCastArchive,CloseCastArchive,ReviewCastRemoval,CancelCastRemoval,ConfirmCastRemoval,CastArchiveBack,CastArchiveNext};
constexpr int castRestoreBase=55,castArchiveRows=6;
bool isCastArchiveAction(int id){return (id>=OpenCastArchive&&id<=CastArchiveNext)||(id>=castRestoreBase&&id<castRestoreBase+castArchiveRows);}
enum ProjectsAction{ShowProjects=70,ReturnToProject,BeginProject,CancelProject,SaveProject,OpenProjectFile,KeepDraft,DiscardDraft,ProjectBack,ProjectForward};
enum AssetsAction{OpenAssets=80,CloseAssets,ImportVoiceAsset,ImportScriptAsset,ImportWorkflowAsset,AssetBack,AssetForward,
                  StageSavedDraft,CopyProductionDraftPath};
enum SceneAction{PrepareAssets=1700,SceneInputs,CloseSceneInputs,SceneInputsBack,SceneInputsNext,CopyScenePath,ChooseVisualStyle,
                 SaveVisualStyle,CancelVisualStyle,StyleExample,SceneInputsPrepare};
constexpr int sceneWorksheetBase=1900,sceneInputBase=1920,sceneInputRows=5;
enum ProductionAction{ShowProduction=1950,ProductionAssets,ProductionResolution,ProductionFps,ProductionQuality,
                      CheckVideoReadiness,WorksheetPrev,WorksheetNext,ProductionProjects,OpenShotReadiness,CloseShotReadiness,
                      ChooseReviewedInputs,ClearReviewedInputs,ProductionShotPrev,ProductionShotNext,
                      ProductionLength,ApplyProductionLength,CancelProductionLength};
enum ProductionStartAction{ProductionStartCreate=1968,ProductionStartWrite=1969,ProductionStartImport=1978};
enum AutoProductionAction{OpenAutoProduction=2140,CloseAutoProduction,AutoLead,AutoPartner,AutoStyle,
                          RunAutoProduction,OpenAutoFilm,OpenAutoJobFolder,AutoPremiseFocus,
                          PickAutoShot,PlayAutoShot,GenerateAutoTake,PreviewAutoTake,ApproveAutoTake,KeepAutoTake,CancelAutoTake,ProduceAutoFilm,CloseAutoPlayer,ShowAutoScript,AutoScriptPrev,AutoScriptNext,PickAutoScriptSource,EditAutoDraft,ToggleEarlierAutoReview,
                          ArchiveAutoProduction,RestoreAutoProduction,AutoShotsPrev,AutoShotsNext,
                          AutoShotRowOne,AutoShotRowTwo,AutoShotRowThree,AutoChooseFrames,AutoUseCastPortraits,OpenProductionReferences};
static_assert(int(ProductionStartCreate)>int(CancelProductionLength));
constexpr int StartCreateVideo=1970,CopyCreateReceipt=1971,OpenCreateQueue=1972,CloseCreateQueue=1973,
              ProductionQueuePrev=1974,ProductionQueueNext=1975;
constexpr int ProductionDelivery=1979;
constexpr int videoShotBase=1980,videoShotRows=production_desk::shot_ui::rows;
enum ProductionScriptAction{OpenProductionScript=2100,CloseProductionScript,StageProductionScript,CopyProductionScript,
                            ProductionScriptPrev,ProductionScriptNext,PlayProductionReview,ProductionScriptRecordings,
                            ToggleProductionScript,OpenSavedSessionDraft};
constexpr int productionScriptRows=6;
constexpr int ScriptRewriteBase=2130,KeepScriptRewrite=2136,UseScriptRewrite=2137,
              ScriptRewritePrev=2138,ScriptRewriteNext=2139,scriptRewriteRows=3,
              ScriptEditBase=8562,ScriptGoChangedScene=8568,ScriptTimingBase=8570,ScriptOpenStaged=8573;
constexpr int GenerateDraftPreview=2110,OpenDraftPreview=2111,RunFinalExport=2112;
enum ScriptAction{OpenScript=90,CloseScript,GenerateScript,CancelScript,SaveScript,DiscardScript,ToggleIdeas,EditIdeaInPremise,
                  SendScriptDraft,CopyScriptDraftPath};
constexpr int scriptPremiseFocus=1600,scriptReviewFocus=1601,scriptVisualFocus=1602,ideaOptionBase=1610;
constexpr int ChooseUntitledWritingCast=2120,ContinueUntitledScript=2121;
bool ideaOption(int id){return id>=ideaOptionBase&&id<ideaOptionBase+int(scene_ideas::choices.size());}
constexpr int castRowBase=100, castRows=5,projectRowBase=200,projectRows=6;
int firstCast(){return cues.empty()?2:0;}
int castCount(){return int(castLibrary.members.size())+2;}
int castRowId(int slot){return slot<2?2+slot:castRowBase+slot;}
int castPageStart(int requested){
    // Slots 0 and 1 belong to the reference gallery, not to named projects.
    const int first=firstCast();
    return clamp(requested,first,max(first,castCount()-castRows));
}
bool hasActor(){return actor>=firstCast()&&actor<castCount();}
void closeCastArchivePane(){castArchivePane=false;castArchiveScroll=0;pendingCastRemoval.clear();castArchiveStatus.clear();}
wstring actorKey(int a){return a<2?voice::ids[a]:castLibrary.members[size_t(a-2)].id;}
wstring actorName(int a){return a<2?names[a]:castLibrary.members[size_t(a-2)].name;}
wstring actorInitial(const wstring& name){
    if(name.empty())return L"?";
    if(IS_HIGH_SURROGATE(name.front()))
        return name.size()>1&&IS_LOW_SURROGATE(name[1])?name.substr(0,2):L"?";
    return IS_LOW_SURROGATE(name.front())?L"?":name.substr(0,1);
}
int line(){return actor>=0&&actor<2?selected[actor]:-1;}
int cueCount(){return int(cues.size());}
int wrapCue(int i,int direction){return (i+cueCount()+direction)%cueCount();}
void stop(){
    KillTimer(window,1);KillTimer(window,4);
    playingDraft=productionReviewPlaying=false;voicePreview.stop();
    if(device){
        waveOutReset(device);
        waveOutUnprepareHeader(device,&hdr,sizeof hdr);
        waveOutClose(device);
        device=nullptr;
    }
}
void playSamples(short* audio,size_t length){
    stop();
    if(!audio||!length){audioError=true;return;}
    WAVEFORMATEX fmt={WAVE_FORMAT_PCM,1,sampleRate,2*sampleRate,2,16,0};
    audioError=true;
    if(waveOutOpen(&device,WAVE_MAPPER,&fmt,0,0,CALLBACK_NULL)!=MMSYSERR_NOERROR)return;
    hdr={};
    hdr.lpData=reinterpret_cast<char*>(audio);
    hdr.dwBufferLength=DWORD(length*sizeof(short));
    if(waveOutPrepareHeader(device,&hdr,sizeof hdr)||waveOutWrite(device,&hdr,sizeof hdr)){stop();return;}
    audioError=false;
    SetTimer(window,1,35,nullptr);
}
void play(){if(line()>=0){const auto& c=cues[line()];playSamples(samples.data()+c.start,size_t(c.end-c.start));}}
void playClip(vector<short>& clip){playSamples(clip.data(),clip.size());}
void (*productionReviewOutput)(vector<short>&)=playClip;
bool startVoiceLoop(const short* audio,size_t length,bool draft){
    if(!audio||!length)return false;
    stop();audioError=false;
    if(!voicePreview.start(std::span<const short>(audio,length),voiceEq)){
        audioError=true;return false;
    }
    playingDraft=draft;
    SetTimer(window,4,50,nullptr);
    return true;
}
void refreshVoice(){
    defaultSamples=hasActor()?voices.preview(actorKey(actor)):vector<short>{};
}
void refreshSheet(){
    activeSheet.reset();
    if(hasActor()&&actor>=2){auto p=castLibrary.sheetPath(castLibrary.members[size_t(actor-2)]);
        if(!p.empty()){
            auto image=make_unique<Bitmap>(p.c_str());
            if(image->GetLastStatus()==Ok&&image->GetWidth()&&image->GetHeight())activeSheet=std::move(image);
        }
    }
}
wstring rawEditorText(HWND edit){
    int n=GetWindowTextLengthW(edit);
    wstring out(size_t(n)+1,L'\0');
    out.resize(size_t(GetWindowTextW(edit,out.data(),n+1)));
    return out;
}
wstring editorText(HWND edit){return voice::trim(rawEditorText(edit));}
using ScriptStatus=dialogue_script::Status;
constexpr auto scriptStartMessage=L"Enter a short hint or a full brief, then Generate script.";
dialogue_brief::Submission scriptInput(){
    return dialogue_brief::prepare(editorText(scriptPremise),scene_ideas::choices[scriptIdea].note);
}
bool checkScriptInput(const dialogue_brief::Submission& brief){
    if(brief.ready())return true;
    scriptValidation=true;scriptStatus=dialogue_brief::problem(brief.issue);
    SetFocus(scriptPremise);
    return false;
}
wstring scriptCount(size_t count){
    auto formatted=to_wstring(count);
    if(formatted.size()>3)formatted.insert(formatted.size()-3,1,L',');
    return formatted;
}
void scriptEditors(bool show){
    if(scriptPremise)ShowWindow(scriptPremise,show?SW_SHOWNA:SW_HIDE);
    if(scriptReview)ShowWindow(scriptReview,show&&GetWindowTextLengthW(scriptReview)>0?SW_SHOWNA:SW_HIDE);
    if(scriptVisual)ShowWindow(scriptVisual,show&&GetWindowTextLengthW(scriptVisual)>0?SW_SHOWNA:SW_HIDE);
}
void emptyScript(){
    if(window)KillTimer(window,3);
    scriptWorker.clear();scriptResult={};scriptSaved=false;scriptPane=false;savedDialogueSource.reset();
    ideaMenu=scriptValidation=false;scriptIdea=submittedIdea=savedIdea=0;
    scriptStatus.clear();submittedPremise.clear();savedPremise.clear();scriptEditors(false);
    if(scriptPremise)SetWindowTextW(scriptPremise,L"");
    if(scriptReview)SetWindowTextW(scriptReview,L"");
    if(scriptVisual)SetWindowTextW(scriptVisual,L"");
}
bool unsavedScript(){
    if(scriptWorker.running()||(scriptResult.status==ScriptStatus::draft&&!scriptSaved))return true;
    const auto brief=scriptInput();
    return !brief.authored.empty()&&(brief.authored!=savedPremise||(!brief.explicitNotes&&scriptIdea!=savedIdea));
}
bool scriptWritingScope(){
    return !currentProject.empty()||untitledWritingRoute;
}
std::optional<production_review::Draft> makeSessionScript(const dialogue_script::Result& result){
    if(result.status!=ScriptStatus::draft)return {};
    try{
        const auto turns=result.data.GetNamedArray(L"turns");
        production_review::Draft value{};
        value.project=currentProject;value.title=result.title;value.estimatedSeconds=result.estimatedSeconds;
        for(const auto& item:turns){
            const auto turn=item.GetObject();
            const auto name=std::wstring(turn.GetNamedString(L"speaker"));
            if(name!=L"Leon"&&name!=L"Mara")return {};
            value.lines.push_back(name+L": "+std::wstring(turn.GetNamedString(L"say")));
        }
        if(!value.lines.empty())return value;
    }catch(...){}
    return {};
}
void rememberSessionScript(){
    if(scriptWritingScope())if(auto draft=makeSessionScript(scriptResult))sessionScriptDraft=std::move(draft);
}
void openScript(){
    if(!scriptWritingScope()||tab!=1||projectsPane)return;
    stop();scriptPane=true;scriptRuntime=dialogue_script::find_runtime();
    if(scriptStatus.empty())scriptStatus=scriptRuntime.ready()?scriptStartMessage:scriptRuntime.missing;
    scriptEditors(true);
}
void placeScriptEditors(const Rect& premise,const Rect& words,const Rect& visual,float scale){
    int height=int(17*scale);
    if(height!=scriptFontHeight){
        auto next=CreateFontW(-height,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
        if(next){
            for(const auto edit:{scriptPremise,scriptReview,scriptVisual})SendMessage(edit,WM_SETFONT,WPARAM(next),FALSE);
            if(scriptFont)DeleteObject(scriptFont);
            scriptFont=next;scriptFontHeight=height;
        }
    }
    auto place=[&](HWND edit,const Rect& area){
        RECT r{};GetWindowRect(edit,&r);
        POINT corner{r.left,r.top};ScreenToClient(window,&corner);
        const int px=int(area.X*scale),py=int(area.Y*scale),ww=int(area.Width*scale),height=int(area.Height*scale);
        if(corner.x!=px||corner.y!=py||r.right-r.left!=ww||r.bottom-r.top!=height)
            SetWindowPos(edit,nullptr,px,py,ww,height,SWP_NOACTIVATE|SWP_NOZORDER);
    };
    place(scriptPremise,premise);place(scriptReview,words);place(scriptVisual,visual);
}
bool saveScriptTo(const fs::path& file){
    if(file.empty())return false;
    try{
        auto bytes=scene_ui::native::bytes(scriptResult.data);
        auto hash=scene_ui::native::digest(bytes);
        dialogue_script::save_draft(scriptResult,file);
        scriptSaved=true;savedPremise=submittedPremise;savedIdea=submittedIdea;
        savedDialogueSource=production_draft_stage::Source{file,std::move(hash)};
        scriptStatus=L"Saved. Send to Production to use this draft in a named project.";return true;
    }catch(...){scriptStatus=L"Could not save. Choose a new .json filename; nothing was overwritten.";return false;}
}
bool scriptStagedHere(const production_draft_stage::Result& result){
    return savedDialogueSource&&result.source.hash==savedDialogueSource->hash&&
        projects::equal(result.source.file.native(),savedDialogueSource->file.native());
}
void refreshAutoStaged();
void acknowledgeAutoStage(const production_draft_stage::Result& result,bool fromDialogue){
    // A later failure or a stage in another project must not revive an old
    // review. Remember only the most recent successful Stage for each project.
    if(!result.ready())return;
    autoStageAcknowledgments.insert_or_assign(result.target.id,AutoStageAck{result,fromDialogue});
    for(auto& [key,edit]:deskDrafts)if(key==result.target.id&&edit.needsStagedPreviews)
        edit.stagedForPreviews=result.directory.filename().native();
}
void collectDraftStaging(){
    if(!draftStageWorker.running()){KillTimer(window,8);return;}
    if(auto completed=draftStageWorker.poll()){
        KillTimer(window,8);autoStageProjectInFlight.clear();
        const auto text=completed->ready()?L"Staged in "+completed->target.name+
            L". Next: add voice recordings in Project Assets.":completed->issue;
        if(draftStageFromDialogue&&scriptStagedHere(*completed))scriptStatus=text;
        if(currentProject==completed->target.id&&assetsPane)assetsStatus=text;
        if(!deskStageSource.empty()&&projects::equal(completed->source.file.native(),deskStageSource.native())){
            if(currentProject==deskStageProject&&completed->target.id==currentProject){
                refreshProductionScript();
                deskDraft().notice=completed->ready()?(deskStageAuthored?
                    L"Your lines are saved unchanged. Next: set up scene previews.":
                    L"Draft and shot notes saved. Next: set up scene previews."):completed->issue;
                // Retain the checked source so a timing-only edit keeps the original shot notes.
            }
            DeleteFileW(deskStageSource.c_str());
            RemoveDirectoryW(deskStageSource.parent_path().c_str());
            deskStageSource.clear();deskStageProject.clear();deskStageAuthored=false;
        }
        if(currentProject==completed->target.id&&productionScriptReview){
            refreshProductionScript();productionShowStaged=true;productionScriptNotice=text;
        }
        acknowledgeAutoStage(*completed,draftStageFromDialogue);
        draftStageResult=std::move(completed);
        if(autoPanel&&autoFormProject==currentProject)refreshAutoStaged();
    }
}
void updateScriptJob(){
    if(!scriptWorker.running())return; // A queued timer cannot reset a finished or canceled review.
    try{scriptResult=scriptWorker.poll();}
    catch(...){scriptWorker.clear();scriptResult={ScriptStatus::error,L"",L"Could not read the writing job result.",dialogue_script::JsonObject{nullptr}};}
    if(scriptResult.status==ScriptStatus::waiting)return;
    KillTimer(window,3);
    switch(scriptResult.status){
    case ScriptStatus::draft: rememberSessionScript();scriptStatus=L"Draft ready for review. Save New Draft if you want to keep it.";break;
    case ScriptStatus::rejected: scriptStatus=L"No draft passed review. See Writer notes; edit the brief or try again.";break;
    case ScriptStatus::invalid: scriptStatus=L"Invalid writer result. No draft was accepted.";break;
    case ScriptStatus::timeout: scriptStatus=L"Writing timed out. No draft was saved.";break;
    default:scriptStatus=L"Writing failed. See Writer notes. Your brief was kept.";break;
    }
    SetWindowTextW(scriptReview,scriptResult.body.c_str());
    try{SetWindowTextW(scriptVisual,dialogue_workspace::visual_notes(scriptResult).c_str());}
    catch(...){SetWindowTextW(scriptVisual,L"");}
    scriptEditors(tab==1&&scriptPane&&!projectsPane);
}
void placeEditors(int x,int y,int width,float scale,const caststudio::Geometry* designerLayout=nullptr){
    auto place=[&](HWND edit,int bx,int by,int w,int h){
        RECT r{};GetWindowRect(edit,&r);
        POINT corner{r.left,r.top};ScreenToClient(window,&corner);
        const int px=int(bx*scale),py=int(by*scale),ww=int(w*scale),hh=int(h*scale);
        if(corner.x!=px||corner.y!=py||r.right-r.left!=ww||r.bottom-r.top!=hh)
            SetWindowPos(edit,nullptr,px,py,ww,hh,SWP_NOACTIVATE|SWP_NOZORDER);
    };
    int height=int((designerLayout?16:18)*scale);
    if(height!=editFontHeight){
        auto prior=editFont;
        editFont=CreateFontW(-height,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
        if(editFont){
            SendMessage(voiceName,WM_SETFONT,WPARAM(editFont),FALSE);SendMessage(voicePrompt,WM_SETFONT,WPARAM(editFont),FALSE);
            SendMessage(voiceTranscript,WM_SETFONT,WPARAM(editFont),FALSE);
            if(prior)DeleteObject(prior);
            editFontHeight=height;
        }else editFont=prior;
    }
    if(creatingCharacter||creatingProject){place(voiceName,x+10,y+102,width-20,28);return;}
    if(designerLayout){
        const auto& d=*designerLayout;
        const int left=d.x+13,inside=d.genW-26;
        const auto row=d.voiceRow();
        place(voiceName,left+7,d.fieldTop+3,row.name-14,24);
        place(voiceTranscript,left+row.name+17,d.fieldTop+3,row.words-14,24);
        place(voicePrompt,left+7,d.promptTop+2,inside-14,45);
    }
}
void clearDraft(){++draftRevision;draftPath.clear();draftSamples.clear();draftTranscript.clear();readOnlyVoiceName.clear();draftDesigned=false;}
void abandonDesigner(){
    stop();KillTimer(window,2);provider.clear();clearDraft();
    designer=false;guardProjects=false;voiceDelivery.hide();voiceEqGraph.hide(window);voiceEqControls.hide();voiceLine.hide();ShowWindow(voiceName,SW_HIDE);ShowWindow(voicePrompt,SW_HIDE);ShowWindow(voiceTranscript,SW_HIDE);SetFocus(window);
}
void openDesigner(){
    if(!hasActor())return;
    stop();designer=true;voiceEq={};
    engineReady=!voice::Provider::executable().empty();
    SetWindowTextW(voiceName,L"");SetWindowTextW(voicePrompt,L"");
    starterWords=line()>=0?cues[line()].words:L"I thought we'd have more time. Stay a little longer.";
    SetWindowTextW(voiceTranscript,starterWords.c_str());
    savedName.clear();savedPrompt.clear();savedWords=starterWords;
    voiceDelivery.reset();savedDelivery={};voiceLine.set({});savedLine={};
    const auto& record=voices.character(actorKey(actor));voiceIndex=0;
    for(size_t i=0;i<record.profiles.size();i++)if(record.defaultId==record.profiles[i].id)voiceIndex=int(i)+1;
    voiceStatus=voices.ready(actorKey(actor))?L"":L"Voice profile storage is unavailable. You can still load a clip.";
    ShowWindow(voiceName,SW_SHOWNA);ShowWindow(voicePrompt,SW_SHOWNA);ShowWindow(voiceTranscript,SW_SHOWNA);
}
const voice::Profile* selectedVoice(){
    if(!hasActor())return nullptr;
    const auto& list=voices.character(actorKey(actor)).profiles;
    int i=voiceIndex;
    return i>0&&size_t(i)<=list.size()?&list[size_t(i-1)]:nullptr;
}
void openCreate(){
    closeCastArchivePane();
    if(designer)abandonDesigner();
    stop();creatingCharacter=true;castStatus.clear();pendingSheet.clear();sheetPreview.reset();
    SetWindowTextW(voiceName,L"");ShowWindow(voiceName,SW_SHOWNA);SetFocus(voiceName);
}
void closeCreate(){
    creatingCharacter=false;pendingSheet.clear();sheetPreview.reset();
    ShowWindow(voiceName,SW_HIDE);SetFocus(window);
}
bool stageSheet(const fs::path& path){
    if(path.empty())return false;
    try{
        (void)cast::format(path);
        auto image=make_unique<Bitmap>(path.c_str());
        if(image->GetLastStatus()!=Ok)return false;
        pendingSheet=path;sheetPreview=std::move(image);castStatus.clear();return true;
    }catch(...){castStatus=L"Choose a readable PNG or JPEG, up to 16 MB and 4096 pixels per side.";return false;}
}
bool importDraft(const fs::path& file){
    if(file.empty())return false;
    try{
        auto pcm=gallery::readPcm(file);
        auto source=file;
        stop();KillTimer(window,2);provider.clear();clearDraft();
        draftPath=std::move(source);draftSamples=std::move(pcm);
        SetWindowTextW(voiceTranscript,L"");
        voiceStatus=L"WAV loaded. Enter its exact words before saving a profile.";return true;
    }catch(...){voiceStatus=L"Use a readable 24 kHz mono, 16-bit PCM WAV. Nothing was replaced.";return false;}
}
struct VoiceSource {
    enum class Kind { CurrentSaved, Established, SelectedSaved, Missing };
    Kind kind=Kind::Missing;
    const voice::Profile* profile=nullptr;
    const Cue* cue=nullptr;

    wstring name() const {
        if(profile)return profile->name;
        if(cue)return wstring(names[cue->actor])+L" / Established";
        return L"No saved voice";
    }
    bool available() const {
        if(!profile)return cue!=nullptr;
        std::error_code ec;
        return fs::is_regular_file(voices.audition(actorKey(actor),*profile),ec);
    }
    vector<short> pcm() const {
        if(profile)return gallery::readPcm(voices.audition(actorKey(actor),*profile));
        if(cue)return {samples.begin()+cue->start,samples.begin()+cue->end};
        throw runtime_error("This character has no voice recording");
    }
};
VoiceSource voiceSource(const voice::Profile* chosen,bool preferSelected=false){
    if(!hasActor())return {};
    const auto key=actorKey(actor);
    const auto* current=voices.active(key);
    if(preferSelected&&chosen)
        return {current==chosen?VoiceSource::Kind::CurrentSaved:VoiceSource::Kind::SelectedSaved,chosen};
    if(current)return {VoiceSource::Kind::CurrentSaved,current};
    if(actor<2&&line()>=0&&line()<cueCount()){
        const auto& cue=cues[line()];
        if(cue.actor==actor&&cue.start>=0&&cue.end>cue.start&&size_t(cue.end)<=samples.size())
            return {VoiceSource::Kind::Established,nullptr,&cue};
    }
    if(chosen)return {VoiceSource::Kind::SelectedSaved,chosen};
    return {};
}
bool canLoadTestVoice(){return !provider.running()&&draftPath.empty();}
void loadTestVoice(const voice::Profile* chosen){
    if(!canLoadTestVoice())return; // Preserve a generated or imported unsaved draft.
    const auto source=voiceSource(chosen);
    if(source.kind==VoiceSource::Kind::Missing){
        voiceStatus=L"No saved voice for this character. Load WAV or generate an audition.";
        return;
    }
    try{
        auto pcm=source.pcm();
        auto name=source.name();
        stop();clearDraft();draftSamples=std::move(pcm);readOnlyVoiceName=std::move(name);
        voiceStatus=L"Read-only clip ready. Use Play loop to listen. No generation or saved-voice changes.";
    }catch(...){
        voiceStatus=L"This voice recording is missing or unreadable. Nothing was replaced.";
    }
}
bool canUseSavedDescription(const voice::Profile* chosen){
    return chosen&&!chosen->description.empty()&&canLoadTestVoice();
}
void useSavedDescription(const voice::Profile* chosen){
    if(!canUseSavedDescription(chosen))return;
    if(!SetWindowTextW(voicePrompt,chosen->description.c_str())){
        voiceStatus=L"Could not copy the saved description. Your current voice is unchanged.";return;
    }
    voiceStatus=L"Description copied for a new audition only. The existing voice is unchanged.";
}

float progress(){
    if(!device)return 0;
    MMTIME t{}; t.wType=TIME_BYTES;
    if(waveOutGetPosition(device,&t,sizeof t)||t.wType!=TIME_BYTES)return 0;
    return min(1.f,float(t.u.cb)/hdr.dwBufferLength);
}
bool load(){
    preview=gallery::load();
    for(int i=0;i<2;i++){
        still[i]=make_unique<Bitmap>(preview.portraits[i].c_str());
        if(still[i]->GetLastStatus()!=Ok||still[i]->GetWidth()!=(preview.rebuilt?768u:640u)||
           still[i]->GetHeight()!=(preview.rebuilt?432u:360u))return false;
    }
    for(int i=0;i<cueCount();i++)if(selected[cues[i].actor]<0)selected[cues[i].actor]=i;
    return true;
}
void closeProductionLength(){
    if(!productionLengthEdit)return;
    productionLengthEdit=false;productionLengthStatus.clear();productionLengthEditor.hide();SetFocus(window);
}
void restoreProductionDraft(){
    productionOutput=productionDraft.output;productionTarget=productionDraft.target;
    sceneChoice.visual_style=productionDraft.style;sceneChoice.custom_style.reset();
}
void clearSceneSelection(bool preserveVisualStyle=false){
    auto style=preserveVisualStyle?sceneChoice.visual_style:string{};
    auto custom=preserveVisualStyle?std::move(sceneChoice.custom_style):nullopt;
    productionAuthoredTiming.reset();
    sceneChoice={};sceneBindings.clear();sceneNotice.clear();sceneInputsPane=false;sceneInputScroll=0;
    if(preserveVisualStyle){sceneChoice.visual_style=std::move(style);sceneChoice.custom_style=std::move(custom);}
}
void closeVisualStyle(){
    if(!sceneStyleForm)return;
    sceneStyleForm=false;sceneStyleEditor.hide();sceneStyleStatus.clear();SetFocus(window);
}
void openVisualStyle(){
    if(!sceneStyleLibraryReady||sceneCustomStyles.size()>=visual_style::library::maxStyles)return;
    sceneStyleForm=true;sceneStyleStatus.clear();sceneStyleEditor.begin();
}
void readVisualStyles(){
    try{
        sceneCustomStyles=visual_style::library::load(projectFolder,currentProject);
        sceneStyleLibraryReady=true;sceneStyleStatus.clear();
    }catch(...){
        sceneCustomStyles.clear();sceneStyleLibraryReady=false;sceneStyleStatus=L"Saved styles could not be read. The Atlas looks are still available.";
    }
}
void restoreVisualStyle(){
    readVisualStyles();
    try{
        if(auto restored=visual_style::selection::load(projectFolder,currentProject,sceneCustomStyles)){
            sceneChoice.visual_style=std::move(restored->id);sceneChoice.custom_style=std::move(restored->custom);
        }
    }catch(...){sceneStyleSelectionNotice=L"Saved Visual style could not be verified. Choose a look before preparing.";}
}
bool supportsAssets();
bool setVisualStyle(visual_style::selection::Style proposal){
    try{
        if(supportsAssets())visual_style::selection::save(projectFolder,currentProject,proposal);
    }catch(...){
        sceneStyleSelectionNotice=L"Could not save this project's Visual style. The current choice is unchanged.";
        return false;
    }
    const bool changed=proposal.id!=sceneChoice.visual_style||proposal.custom!=sceneChoice.custom_style;
    sceneStyleSelectionNotice.clear();
    sceneChoice.visual_style=std::move(proposal.id);sceneChoice.custom_style=std::move(proposal.custom);
    if(changed)sceneNotice.clear();
    return true;
}
void saveVisualStyle(){
    const auto name=editorText(sceneStyleEditor.field(0)), direction=editorText(sceneStyleEditor.field(1));
    if(name.empty()||direction.empty()){
        sceneStyleStatus=L"Add a style name and a short art direction.";
        SetFocus(sceneStyleEditor.field(name.empty()?0:1));return;
    }
    try{
        auto style=visual_style::library::save(projectFolder,currentProject,name,direction);
        sceneCustomStyles.push_back(style);
        const auto id=style.id;
        const bool applied=setVisualStyle({id,std::move(style)});
        closeVisualStyle();
        if(!applied)sceneStyleSelectionNotice=L"Custom style saved in this project, but could not be selected. The current choice is unchanged.";
    }catch(const std::exception& e){sceneStyleStatus=scene_ui::problem(e);}
    catch(...){sceneStyleStatus=L"Could not save this style. Your text is still here.";}
}
void clearProject(){
    deskVoicePane=false;deskVoiceSetup.reset();deskVoiceBundle.reset();deskVoiceNotice.clear();
    visualStylePicker.close(false);
    deskSample=deskTab=deskLimit=0;deskZoom=1;deskMark=-1;deskFocus=deskMute=false;
    if(currentProject.empty()||currentProject==projects::legacy)
        productionDraft={productionOutput,productionTarget,sceneChoice.visual_style};
    productionPane=returnAssetsToProduction=productionQueuePane=productionShotPane=false;productionScroll=productionShotScroll=productionShot=0;
    productionOutput={};productionReadiness.reset();productionBinding.reset();productionBindingNotice.clear();
    closeProductionLength();productionTarget.reset();
    closeCastArchivePane();
    closeVisualStyle();sceneCustomStyles.clear();sceneStyleLibraryReady=true;sceneStyleStatus.clear();sceneStyleSelectionNotice.clear();
    stop();KillTimer(window,2);provider.clear();clearDraft();defaultSamples.clear();
    productionScriptReview=false;productionScriptPage=0;
    productionScriptDraft.reset();productionPreparedScript.reset();productionReviewPcm.clear();productionScriptNotice.clear();
    untitledWriterCast=untitledWritingRoute=false;
    if(sessionScriptDraft&&sessionScriptDraft->project.empty())sessionScriptDraft.reset();
    emptyScript();
    selected[0]=selected[1]=-1;actor=castActor=-1;dialogueActor=0;castScroll=2;voiceIndex=0;tab=0;
    activeSheet.reset();sheetPreview.reset();projectArt.reset();for(auto& image:still)image.reset();
    // A previous gallery image (or a failed lookup) belongs to that project session.
    for(auto& art:studioArt)art.reset();
    for(auto& tried:studioArtTried)tried=false;
    castLibrary=cast::Library{};voices=voice::Store{};preview=gallery::Preview{};
    currentProject.clear();projectFolder.clear();projectName.clear();audioError=false;
    assetsPane=false;workspaceAssetsReady=false;projectAssets.clear();assetsStatus.clear();assetScroll=0;
    clearSceneSelection();
    productionProjectNotice.clear();productionWorksheetNotice.clear();
}
void activateProject(const wstring& id){
    if(id.empty())return;
    const bool legacy=id==projects::legacy;
    auto root=legacy?fs::path():projectIndex.location(id);
    auto name=legacy?wstring(projects::legacyName):projectIndex.find(id)->name;
    clearProject();
    currentProject=id;projectName=std::move(name);projectFolder=std::move(root);
    if(legacy){
        restoreProductionDraft();
        bool ok=false;try{ok=load();}catch(...){}
        if(!ok){preview=gallery::Preview{};for(auto& image:still)image.reset();}
        else{
            try{
                const auto approved=preview.directory.parent_path()/L"model-research"/L"Record Shop - cast plate.png";
                if(cast::ordinary(approved,false)&&fs::file_size(approved)<=16*1024*1024){
                    auto plate=make_unique<Bitmap>(approved.c_str());
                    if(plate->GetLastStatus()==Ok&&plate->GetWidth()>0&&plate->GetHeight()>0&&
                       plate->GetWidth()<=4096&&plate->GetHeight()<=4096)projectArt=std::move(plate);
                }
            }catch(...){}
            try{castLibrary.open(cast::directory(preview.directory));}catch(...){castLibrary=cast::Library{};}
            try{voices.open(voice::storePath());}catch(...){voices=voice::Store{};}
        }
    }else{
        try{castLibrary.open(projectFolder/L"cast-library");}catch(...){castLibrary=cast::Library{};}
        try{voices.open(projectFolder/L"voice-profiles");}catch(...){voices=voice::Store{};}
        restoreVisualStyle();
    }
    actor=castActor=firstCast()<castCount()?firstCast():-1;
    for(size_t i=0;i<castLibrary.members.size();i++)if(castLibrary.members[i].id==castLibrary.lastCreated())
        actor=castActor=int(i)+2;
    castScroll=castPageStart(actor-castRows+1);
    refreshSheet();refreshVoice();projectsPane=false;
    if(window){const auto title=projectName+L"  -  ODDTAKE";SetWindowTextW(window,title.c_str());}
}
bool unsavedCastWork(){
    return (creatingCharacter&&(!editorText(voiceName).empty()||sheetPreview))||
        (designer&&(provider.running()||!draftPath.empty()||editorText(voiceName)!=savedName||
                    editorText(voicePrompt)!=savedPrompt||editorText(voiceTranscript)!=savedWords||voiceDelivery.values()!=savedDelivery||voiceLine.value()!=savedLine));
}
bool needsDraftGuard(){return unsavedScript()||unsavedCastWork();}
bool canEnterWorkspaceTab(){
    return !creatingProject&&
           (!currentProject.empty()||(!projectsPane&&!productionPane));
}
void showProjects(){
    productionPane=returnAssetsToProduction=productionQueuePane=guardProduction=productionShotPane=productionScriptReview=false;
    closeProductionLength();
    closeCastArchivePane();
    closeVisualStyle();
    if(designer)abandonDesigner();
    if(creatingCharacter)closeCreate();
    emptyScript();stop();guardProjects=false;guardWorkspaceTab=-1;creatingProject=false;projectsPane=true;assetsPane=false;projectStatus.clear();
    createFromProduction=false;
    projectScroll=0;workspaceAssetsReady=readAssets();
}
void finishProjectForm(){
    creatingProject=false;ShowWindow(voiceName,SW_HIDE);SetFocus(window);
}
constexpr int assetRows=6,productionRows=3;
vector<size_t> productionWorksheets(){
    vector<size_t> rows;
    for(size_t n=0;n<projectAssets.size();++n)
        if(projectAssets[n].stored_path.extension()==L".json")rows.push_back(n);
    return rows;
}
void showProduction(){
    showProjects();
    projectsPane=false;productionPane=true;sceneInputsPane=false;
    if(!currentProject.empty()&&currentProject!=projects::legacy&&!projectFolder.empty())readVisualStyles();
    refreshProductionScript();
}
bool supportsAssets(){return !currentProject.empty()&&currentProject!=projects::legacy&&!projectFolder.empty();}
// The Dialogue editor writes with the open project's own cast. Good Company
// keeps its Leon and Mara route. A project without cast opens the editor but
// cannot start writing; nothing is changed until a draft is saved.
optional<dialogue_script::Scope> dialogueWritingScope(wstring& issue){
    if(!supportsAssets())return nullopt;
    if(castLibrary.members.empty()){
        issue=L"Add a character in Cast before you write a script for this project.";
        return nullopt;
    }
    if(castLibrary.members.size()>5){
        issue=L"Writing accepts 1 to 5 characters. Reduce this project's Cast, or write in Production.";
        return nullopt;
    }
    dialogue_script::Scope scope{projectFolder,currentProject};
    for(const auto& member:castLibrary.members)scope.cast.emplace_back(member.id,member.name);
    return scope;
}
void refreshProductionScript(){
    productionScriptDraft.reset();productionPreparedScript.reset();productionScriptPage=0;productionScriptNotice.clear();
    if(!supportsAssets()){
        if(sessionScriptDraft&&sessionScriptDraft->project==currentProject)productionScriptDraft=*sessionScriptDraft;
        return;
    }
    try{productionScriptDraft=production_review::latest(projectFolder,currentProject);}
    catch(...){productionScriptNotice=L"Could not verify an editable draft in this project.";}
}
bool canSwitchProductionProject(){
    return productionPane&&!creatingProject&&!sceneStyleForm&&!productionLengthEdit&&
           !sceneWorker.running()&&!productionWorker.running()&&!needsDraftGuard();
}
const oddtake::assets::AssetRecord* selectedWorksheet(){
    if(sceneChoice.worksheet.empty())return nullptr;
    const auto at=find_if(projectAssets.begin(),projectAssets.end(),[](const auto& row){
        return row.sha256==sceneChoice.worksheet&&row.stored_path.extension()==L".json";});
    return at==projectAssets.end()?nullptr:&*at;
}
const scene_ui::Report* selectedSceneReport(){
    return sceneReport&&sceneReport->project==currentProject&&sceneReport->worksheet==sceneChoice.worksheet?&*sceneReport:nullptr;
}
const production_review::Draft* scriptForProductionReview(){
    if(!productionShowStaged&&productionPreparedScript&&productionPreparedScript->project==currentProject)
        return &*productionPreparedScript;
    if(productionScriptDraft&&productionScriptDraft->project==currentProject)return &*productionScriptDraft;
    return nullptr;
}
optional<string> inputHash(const scene_ui::Binding& binding){
    if(binding.script)return sceneChoice.script;
    const auto it=sceneChoice.voices.find(binding.id);
    return it==sceneChoice.voices.end()?nullopt:optional<string>(it->second);
}
wstring inputLabel(const scene_ui::Binding& binding){
    const auto picked=inputHash(binding);
    if(!picked)return L"Worksheet: "+binding.wanted;
    const auto it=find_if(projectAssets.begin(),projectAssets.end(),[&](const auto& item){return item.sha256==*picked;});
    return it==projectAssets.end()?L"Selected input is missing":it->name+L"  (selected)";
}
void setSceneInput(const scene_ui::Binding& binding,const optional<string>& hash){
    if(hash&&!any_of(projectAssets.begin(),projectAssets.end(),[&](const auto& row){
        return row.sha256==*hash&&row.stored_path.extension()==(binding.script?L".txt":L".wav");}))return;
    if(binding.script)sceneChoice.script=hash;
    else if(hash)sceneChoice.voices.insert_or_assign(binding.id,*hash);
    else sceneChoice.voices.erase(binding.id);
    if(selectedSceneReport())sceneReport.reset();
    sceneNotice=L"Inputs updated. Prepare scene to verify them.";
}
const production_desk::bridge::BindingFile* selectedProductionBinding(){
    const auto report=selectedSceneReport();
    return productionBinding&&report&&productionBinding->project==currentProject&&productionBinding->package==report->package?
           &*productionBinding:nullptr;
}
const production_desk::Readiness* selectedReadiness(){
    const auto report=selectedSceneReport();
    const auto binding=selectedProductionBinding();
    return productionReadiness&&report&&productionReadiness->project==currentProject&&productionReadiness->package==report->package&&
           productionReadiness->receiptHash==report->receiptHash&&productionReadiness->style==sceneChoice.visual_style&&
           productionReadiness->output==productionOutput&&
           productionReadiness->bindingsHash==(binding?binding->hash:string{})?&*productionReadiness:nullptr;
}
bool thisCreateScene(){
    const auto run=productionCreate.spec();
    const auto report=selectedSceneReport();
    return run&&report&&run->scene.project==currentProject&&run->scene.package==report->package&&
           run->scene.receiptHash==report->receiptHash;
}
const auto& createEndpoint(){
    if(!productionCreateEndpoint)productionCreateEndpoint=production_desk::creation::endpoint();
    return *productionCreateEndpoint;
}
wstring createPrerequisite(){
    const auto scene=selectedSceneReport();
    const auto checked=selectedReadiness();
    const auto inputs=selectedProductionBinding();
    if(!scene||!scene->ready())return L"Prepare a worksheet before creating video.";
    if(scene->visual_style!=sceneChoice.visual_style)return L"Prepare again to use the newly selected visual style.";
    if(!checked||!checked->verified||!checked->settingsBound||!checked->launcherVerified)
        return L"Check video readiness first. No video has started.";
    if(!checked->sceneBlocker.empty())return checked->sceneBlocker;
    if(checked->blocked()||!inputs)return L"Review shots to see which approved inputs are missing.";
    if(!any_of(checked->shots.begin(),checked->shots.end(),
               [](const auto& shot){return shot.status==production_desk::ShotStatus::candidateReady;}))
        return L"No new shots are queued for this scene.";
    if(productionTarget&&!production_duration_ui::budget::compare(productionTarget->seconds,scene->frames,scene->fps).matches)
        return L"Target length differs. Use worksheet length or prepare a scene with the desired timing.";
    if(const auto& endpoint=createEndpoint();!endpoint.ready())return endpoint.executable.problem;
    return {};
}
void collectCreateVideo(){
    if(!productionCreate.running()){KillTimer(window,7);return;}
    (void)productionCreate.poll();
    if(!productionCreate.running()){
        KillTimer(window,7);
        // Rechecking is deliberate before a retry; retain the completed job receipt.
        if(thisCreateScene())productionReadiness.reset();
    }
}
bool sameDraftPreviewQueue(const production_desk::draft_preview::Source& staged){
    const auto queue=productionCreate.spec();
    return queue&&currentProject==staged.project&&queue->scene.project==staged.project&&
           queue->scene.receiptHash==staged.sceneHash&&queue->settingsHash==staged.settingsHash&&
           productionCreate.event().jobReceipt==staged.jobReceipt&&
           projects::equal(projectFolder.native(),staged.directory.native());
}
bool canGenerateDraftPreview(){
    const auto queue=productionCreate.spec();
    return queue&&productionPane&&productionQueuePane&&!productionCreate.running()&&
           currentProject==queue->scene.project&&projects::equal(projectFolder.native(),queue->directory.native())&&
           productionCreate.event().state==production_desk::creation::Event::State::needsReview&&
           !draftPreviewWorker.running()&&!finalExportWorker.running();
}
production_desk::creation::queue_ui::Preview previewControls(){
    using namespace production_desk;
    if(draftPreviewPending&&sameDraftPreviewQueue(*draftPreviewPending))
        return {false,true,false,L"Building a playable draft from this queue. Not a final export."};
    if(draftPreviewResult&&sameDraftPreviewQueue(draftPreviewResult->source)){
        const auto& result=*draftPreviewResult;
        if(!result.ready())return {canGenerateDraftPreview(),false,false,result.notice};
        return {false,false,true,draftPreviewNotice.empty()?
            L"Unapproved draft · "+to_wstring(result.width)+L" × "+to_wstring(result.height)+L" · "+
            to_wstring(result.fps)+L" fps · Opens in your default video player.":draftPreviewNotice};
    }
    if(canGenerateDraftPreview())return {true,false,false,draftPreviewNotice.empty()?
                                      L"Build a playable draft from review candidates.":draftPreviewNotice};
    return {};
}
bool selectedFinalQueue(const production_desk::draft_preview::Source& queue){
    const auto scene=selectedSceneReport();
    const auto inputs=selectedProductionBinding();
    return scene&&inputs&&scene->ready()&&queue.project==currentProject&&
           queue.package==production_desk::bridge::packageId(*scene)&&queue.sceneHash==scene->receiptHash&&
           queue.bindingsHash==inputs->hash&&projects::equal(queue.directory.native(),projectFolder.native());
}
production_desk::creation::queue_ui::FinalAction finalExportControls(){
    using namespace production_desk::final_export;
    const auto scene=selectedSceneReport();
    const auto inputs=selectedProductionBinding();
    if(finalExportWorker.running())return {false,false,L"Checking / exporting",L"Verifying exact media. No new shots are generated."};
    const bool ready=scene&&scene->ready()&&inputs&&!productionCreate.running()&&
                     !draftPreviewWorker.running()&&!timingWorker.running()&&!sceneWorker.running()&&!deskVoiceWorker.running();
    if(finalExportResult&&selectedFinalQueue(finalExportResult->source.queue)){
        const auto& done=*finalExportResult;
        const auto& note=finalExportNotice.empty()?done.note:finalExportNotice;
        if(done.state==State::published)return {ready,true,L"Open final MP4",note};
        if(done.state==State::checked)return {ready,true,L"Export final MP4",note};
        return {ready,false,L"Check final review",note};
    }
    const auto checked=selectedReadiness();
    if(checked&&std::any_of(checked->shots.begin(),checked->shots.end(),[](const auto& shot){
        return shot.code==L"dialogue_provider_missing"||shot.code==L"opening_provider_missing"||
               shot.code==L"video_device_missing"||shot.code==L"video_device_unavailable";
    }))return {ready,false,L"Check final review",L"No fresh motion provider. Export is for finished, reviewed moving takes."};
    return {ready,false,L"Check final review",finalExportNotice.empty()?
        ready?L"Select a completed queue and its final-review JSON. Timing previews are not final video.":
              L"Prepare the scene and bind reviewed inputs. Final export needs reviewed moving takes.":
        finalExportNotice};
}
bool collectFinalExport(){
    return oddtake::ui::apply_completed_worker([&]{return finalExportWorker.poll();},[&](auto complete){
        KillTimer(window,12);finalExportResult=std::move(complete);finalExportNotice.clear();
    });
}
bool collectDraftPreview(){
    if(!draftPreviewWorker.running()){KillTimer(window,9);return false;}
    return oddtake::ui::apply_completed_worker([&]{return draftPreviewWorker.poll();},[&](auto report){
        KillTimer(window,9);draftPreviewPending.reset();draftPreviewResult=std::move(report);
    });
}
bool collectVideoReadiness(){
    return oddtake::ui::apply_completed_worker([&]{return productionWorker.poll();},[&](auto report){
        KillTimer(window,6);
        const auto activeScene=selectedSceneReport();
        if(activeScene&&report->project==currentProject&&report->package==activeScene->package){
            productionReadiness=std::move(report);
            if(productionShotPane){
                const auto& shots=productionReadiness->shots;
                productionShot=clamp(productionShot,0,max(0,int(shots.size())-1));
                productionShotScroll=clamp(productionShotScroll,0,max(0,int(shots.size())-videoShotRows));
            }
        }
    });
}
bool readAssets(){
    projectAssets.clear();workspaceAssetsReady=false;
    if(!supportsAssets())return false;
    try {
        size_t missing=0;
        projectAssets=oddtake::assets::list_assets(projectIndex.location(currentProject),&missing);
        if(missing)assetsStatus=L"Some assets are missing. Reimport the matching original to restore it.";
    }catch(...) {clearSceneSelection(true);assetsStatus=L"This project's asset list could not be opened safely.";return false;}
    if(!sceneChoice.worksheet.empty()&&!selectedWorksheet())clearSceneSelection(true);
    assetScroll=min(assetScroll,max(0,int(projectAssets.size())-assetRows));
    productionScroll=min(productionScroll,max(0,int(productionWorksheets().size())-productionRows));
    return workspaceAssetsReady=true;
}
bool collectScenePreparation(){
    return oddtake::ui::apply_completed_worker([&]{return sceneWorker.poll();},[&](auto report){
        KillTimer(window,5);
        if(report->project==currentProject&&report->worksheet==sceneChoice.worksheet)sceneNotice.clear();
        sceneReport=std::move(report);
    });
}
optional<oddtake::assets::ImportResult> importChosenAsset(const fs::path& file,oddtake::assets::AssetKind kind){
    if(file.empty()||!supportsAssets())return {};
    try {
        using namespace oddtake::assets;
        const auto result=import_asset(projectIndex.location(currentProject),file,kind);
        if(!readAssets())return {};
        if(result.disposition==Disposition::duplicate)assetsStatus=L"That file is already in this project's Assets.";
        else if(result.disposition==Disposition::restored)assetsStatus=L"Restored the original asset. Existing links are unchanged.";
        else if(result.disposition==Disposition::imported)assetsStatus=L"Stored a local copy. No cast default was changed and no workflow was run.";
        return result;
    }catch(const std::exception& e){
        try{assetsStatus=std::wstring(winrt::to_hstring(e.what()));}
        catch(...){assetsStatus=L"Could not safely import that file.";}
    }
    return {};
}
#if defined(ODDTAKE_TEST_PRODUCTION_START)
fs::path (*productionDeskTestScript)()=nullptr;
#endif
fs::path pickAsset(oddtake::assets::AssetKind kind,bool worksheet=false){
    using oddtake::assets::AssetKind;
#if defined(ODDTAKE_TEST_PRODUCTION_START)
    if(kind==AssetKind::script&&productionDeskTestScript)return productionDeskTestScript();
#endif
    wchar_t result[32768]{};OPENFILENAMEW dialog{};
    dialog.lStructSize=sizeof(dialog);dialog.hwndOwner=window;
    dialog.lpstrFilter=kind==AssetKind::voice?L"Voice audio (*.wav;*.mp3)\0*.wav;*.mp3\0":
        (kind==AssetKind::script?L"Scripts and prompts (*.txt;*.md)\0*.txt;*.md\0":
         worksheet?L"ODDTAKE worksheet (*.json)\0*.json\0":L"Workflow JSON (*.json)\0*.json\0");
    dialog.lpstrFile=result;dialog.nMaxFile=DWORD(std::size(result));
    dialog.lpstrTitle=worksheet?L"Import an ODDTAKE worksheet":L"Import a local project asset";
    dialog.Flags=OFN_EXPLORER|OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_DONTADDTORECENT;
    return GetOpenFileNameW(&dialog)?fs::path(result):fs::path();
}
constexpr DWORD paper=studio_chrome::ink,muted=studio_chrome::muted,orange=studio_chrome::accent,rule=studio_chrome::edge,
    bg=studio_chrome::canvas,rail=studio_chrome::rail,active=studio_chrome::raised;
struct Hit {int id; Rect box;};
vector<Hit> hits;
vector<int> chromeActions;
int chromeFocus=-1,chromePressed=-1;
bool trackingLeave=false;
float scale=1;
enum DeskControl { DeskMin=8100, DeskMax, DeskClose, DeskDivider, DeskInfo, DeskSettings, DeskFullscreen,
    DeskReferences, DeskBack, DeskMedia, DeskVoices, DeskCopy, DeskSeek, DeskVolume,
    DeskPrevious, DeskNext, DeskLess, DeskMore, DeskFit, DeskTab=8120, DeskWrite=8130, DeskImport,
    DeskIsolate, DeskCrop, DeskCenter, DeskMark, DeskMusicTiming, DeskStage=8140, DeskCue=8200,
    DeskGuide=8500, DeskType=8510, DeskGuidePreview=8520, DeskSurprise, DeskRunWriter, DeskImportScript,
    DeskSceneUp, DeskSceneDown, DeskBriefFocus, DeskSaveScript, DeskPickCast, DeskCancelWriter, DeskTimingPreview, DeskStageGenerated,
    DeskNamedVoices, DeskNamedVoiceBack, DeskNamedVoiceGenerate, DeskNamedVoicePrepare, DeskNamedVoiceCancel, DeskStageAuthored, DeskNamedPreset=8540 };
enum DesktopControl { SettingsExit=8550, SettingsTray, SettingsMinimize, SettingsMaximized };
constexpr int DeskComposerModels=8560,DeskRoughFeedback=8561,DeskContinueProduction=8565;
desktop_settings::Preferences desktopPrefs;
desktop_settings::Tray desktopTray;
bool settingsPage=false;
model_hub::State hub;
model_roles::Preferences modelPrefs;
void refreshHub(){
    const auto runtime=dialogue_script::find_runtime();
    auto root=runtime.checkout;
    auto python=runtime.python;
#if defined(ODDTAKE_TEST_MODEL_HUB)
    const auto testAssets=voice::environment(L"ODDTAKE_MODEL_TEST_ROOT");
    if(!testAssets.empty()){
        root=testAssets;
        python=voice::environment(L"LOCALAPPDATA")/L"Programs/Python/Python312/python.exe";
    }
#endif
    hub.inventory.scan(root,voice::environment(L"USERPROFILE"),modelPrefs,python);
}
void leaveHub(){
    hub.active=false;
    if(hub.edit)ShowWindow(hub.edit,SW_HIDE);
}
wstring desktopNotice;
vector<HWND> desktopHiddenEditors;
bool canOpenSettings(){
    return !guardProjects&&!designer&&!creatingProject&&!creatingCharacter&&!sceneStyleForm&&
           !productionLengthEdit&&pendingCastRemoval.empty();
}
void showSettings(bool show){
    if(show==settingsPage)return;
    settingsPage=show;
    if(!show)leaveHub();
    chromeFocus=chromePressed=hover=-1;
    SetFocus(window);
    if(show){
        desktopNotice.clear();
        for(auto editor:{scriptPremise,scriptReview,scriptVisual,deskBrief}){
            if(editor&&(GetWindowLongPtrW(editor,GWL_STYLE)&WS_VISIBLE)){
                desktopHiddenEditors.push_back(editor);
                ShowWindow(editor,SW_HIDE);
            }
        }
    }else{
        for(auto editor:desktopHiddenEditors){
            // Production positions and syncs its editor on the next paint.
            if(editor!=deskBrief&&scriptPane&&!projectsPane&&!productionPane)ShowWindow(editor,SW_SHOWNA);
        }
        desktopHiddenEditors.clear();
    }
}
struct EditorSplit {
    Rect grip;
    int offset=0,lo=0,hi=0,start=0,base=0;
    bool dragging=false;
    void finish(HWND h){
        if(!dragging)return;
        dragging=false;
        if(GetCapture()==h)ReleaseCapture();
    }
} splitBar;
bool onDesk(){
    return productionPane&&!productionShotPane&&!productionScriptReview&&!productionQueuePane&&
           !sceneStyleForm&&!sceneInputsPane&&!guardProjects;
}

wstring deskCastLabel();
bool currentTimingPreview();
bool deskVoiceActive(){return deskGuide==1&&deskVoicePane;}
bool deskVoiceSettingReady(){
    return deskVoiceSetup&&deskVoiceSetup->complete()&&!dialogue_brief::trimmed(deskVoiceSetup->setting).empty();
}
wstring draftSummary(){
    const auto& d=deskDraft();
    return d.premise.empty()?L"Import a script or start with an idea in Step 1.":d.premise;
}
void placeDeskBrief(int x,int y,int width,int h,float factor){
    const int font=max(11,int(15*factor));
    if(font!=deskBriefHeight){
        if(auto next=CreateFontW(-font,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI")){
            SendMessageW(deskBrief,WM_SETFONT,WPARAM(next),FALSE);
            if(deskBriefFont)DeleteObject(deskBriefFont);
            deskBriefFont=next;deskBriefHeight=font;
        }
    }
    const int editStep=deskVoiceActive()&&deskVoiceSetup?5:deskGuide;
    if(deskBriefOwner!=currentProject||deskEditStep!=editStep||!IsWindowVisible(deskBrief)){
        deskBriefSync=true;deskBriefOwner=currentProject;deskEditStep=editStep;
        SendMessageW(deskBrief,EM_SETLIMITTEXT,deskEditStep==1?16000:500,0);
        const auto& text=deskEditStep==5?deskVoiceSetup->setting:deskEditStep==1?deskDraft().script:deskDraft().premise;
        if(editorText(deskBrief)!=text)SetWindowTextW(deskBrief,text.c_str());
        deskBriefSync=false;
    }
    RECT old{};GetWindowRect(deskBrief,&old);
    POINT origin{old.left,old.top};ScreenToClient(window,&origin);
    const int X=int(x*factor),Y=int(y*factor),W=int(width*factor),H=int(h*factor);
    if(X!=origin.x||Y!=origin.y||W!=old.right-old.left||H!=old.bottom-old.top)
        SetWindowPos(deskBrief,nullptr,X,Y,W,H,SWP_NOACTIVATE|SWP_NOZORDER);
    if(editStep!=5&&!IsWindowEnabled(deskBrief))EnableWindow(deskBrief,TRUE);
    if(!IsWindowVisible(deskBrief))ShowWindow(deskBrief,SW_SHOWNOACTIVATE);
}

int deskPosition(){
    if(samples.empty())return 0;
    const int limit=deskLimit?deskLimit:int(samples.size());
    return clamp(deskSample+(productionReviewPlaying?int((limit-deskSample)*progress()):0),0,limit-1);
}
int deskLine(int position){
    int n=0;
    while(n+1<int(cues.size())&&cues[n+1].start<=position)++n;
    return n;
}
void deskPlayback(int position,bool resume,int until=0){
    stop();deskLimit=clamp(until,0,int(samples.size()));
    deskSample=clamp(position,0,max(0,int(samples.size())-1));
    if(!resume||samples.empty())return;
    if(!deskMute&&!deskSample&&!deskLimit)productionReviewOutput(samples);
    else{
        deskPcm.assign(samples.begin()+deskSample,deskLimit>deskSample?samples.begin()+deskLimit:samples.end());
        if(deskMute)fill(deskPcm.begin(),deskPcm.end(),short(0));
        productionReviewOutput(deskPcm);
    }
    productionReviewPlaying=device&&!audioError;
    productionScriptNotice=productionReviewPlaying?L"":L"Windows audio output is unavailable.";
}
wstring timecode(int frames){
    wchar_t buf[30];swprintf_s(buf,L"%02d:%02d.%02d",frames/(60*sampleRate),frames/sampleRate%60,frames%sampleRate/(sampleRate/100));
    return buf;
}
struct DeskAuthoredLine {size_t number;wstring_view speaker,speech;};
struct DeskAuthoredText {vector<DeskAuthoredLine> lines;size_t bad=0;};
DeskAuthoredText parseDeskAuthored(wstring_view text){
    DeskAuthoredText out;
    for(size_t start=0,number=1;start<text.size();++number){
        const auto end=text.find_first_of(L"\r\n",start);
        auto line=text.substr(start,end==wstring_view::npos?end:end-start);
        start=end==wstring_view::npos?text.size():end+1;
        if(end!=wstring_view::npos&&text[end]==L'\r'&&start<text.size()&&text[start]==L'\n')++start;
        if(dialogue_brief::trimmed(line).empty())continue;
        const bool bold=line.starts_with(L"**");
        if(bold)line.remove_prefix(2);
        const auto colon=line.find(L':');
        if(colon==wstring_view::npos){out.bad=number;return out;}
        auto name=dialogue_brief::trimmed(line.substr(0,colon));
        auto speech=line.substr(colon+1);
        if(bold){
            if(name.ends_with(L"**")){name.remove_suffix(2);name=dialogue_brief::trimmed(name);}
            else if(speech.starts_with(L"**"))speech.remove_prefix(2);
            else {out.bad=number;return out;}
        }
        if(speech.starts_with(L" "))speech.remove_prefix(1);
        if(name.empty()||!oddtake::scene_preparation::draft::clean_line(speech,500)||out.lines.size()>=24){
            out.bad=number;return out;
        }
        out.lines.push_back({number,name,speech});
    }
    return out;
}

// Replace only one numbered line of the editor text. The speaker prefix and
// every other line, including its line ending, stay byte for byte.
bool replaceDialogueLine(wstring_view text,size_t target,const wstring& speech,wstring& out,size_t limit=200){
    if(!target||!oddtake::scene_preparation::draft::clean_line(speech,limit)||!dialogue_brief::measure(speech).valid)return false;
    size_t start=0,number=0;
    while(start<=text.size()){
        const auto end=text.find_first_of(L"\r\n",start);
        const auto stop=end==wstring_view::npos?text.size():end;
        const auto line=text.substr(start,stop-start);
        if(!dialogue_brief::trimmed(line).empty()){
            if(++number==target){
                const auto colon=line.find(L':');
                if(colon==wstring_view::npos)return false;
                auto words=colon+1;
                if(line.starts_with(L"**")&&line.substr(words).starts_with(L"**"))words+=2;
                while(words<line.size()&&(line[words]==L' '||line[words]==L'\t'))++words;
                out.assign(text.substr(0,start));
                out.append(line.substr(0,words));
                out+=speech;
                out.append(text.substr(stop));
                return true;
            }
        }
        if(end==wstring_view::npos)break;
        auto next=end+1;
        if(text[end]==L'\r'&&next<text.size()&&text[next]==L'\n')++next;
        start=next;
    }
    return false;
}
vector<pair<wstring,wstring>> deskScriptLines(size_t* bad=nullptr){
    vector<pair<wstring,wstring>> lines;
    const auto parsed=parseDeskAuthored(deskDraft().script);
    if(bad)*bad=parsed.bad;
    if(parsed.bad)return lines;
    for(const auto& line:parsed.lines)lines.emplace_back(wstring(line.speaker),wstring(line.speech));
    return lines;
}
bool lineEditReady(){
    return onDesk()&&deskGuide==1&&!deskVoiceActive()&&!deskWriter.running()&&!draftStageWorker.running()&&
           !scriptWorker.running()&&!deskVoiceWorker.running();
}
// Only an already validated one-shot-per-line index with identical cast and
// dialogue can locate an existing preview for a line. No worksheet guesses.
bool sameReviewDialogue(const production_auto::retake::Index& review,const DeskDraft& d,wstring_view source){
    if(review.project!=projectFolder||review.owner!=currentProject||!review.editable()||
       review.expectedShots!=int(review.lines.size())||review.editorCast.size()!=d.cast.size())return false;
    for(size_t n=0;n<d.cast.size();++n)if(review.editorCast[n].first!=d.cast[n])return false;
    const auto parsed=parseDeskAuthored(source);
    if(parsed.bad||parsed.lines.size()!=review.lines.size())return false;
    for(size_t n=0;n<parsed.lines.size();++n)
        if(parsed.lines[n].speaker!=review.lineSpeakers[n]||parsed.lines[n].speech!=review.lines[n])return false;
    return true;
}
DeskLineChange changedLine(const DeskDraft& d,size_t line){
    const auto& source=d.script;
    DeskLineChange change{line,projectFolder};
    if(supportsAssets()&&!projectFolder.empty()){
        try{
            const auto pinned=production_auto::latestReviewIndex(projectFolder,currentProject);
            const auto prior=d.lineChange&&pinned&&d.lineChange->review==pinned->base&&
                d.lineChange->reviewHash==pinned->hash?d.lineChange->baseScript:source;
            if(pinned&&sameReviewDialogue(*pinned,d,prior)){
                change.review=pinned->base;change.reviewHash=pinned->hash;change.baseScript=prior;
                change.playable=std::any_of(pinned->shots.begin(),pinned->shots.end(),
                                           [&](const auto& shot){return size_t(shot.number)==line;});
            }
        }catch(...){ /* An unavailable old review must not prevent a text edit. */ }
    }
    return change;
}
void editVoiceTiming(size_t index){
    if(!lineEditReady()||autoWorker.running()||!supportsAssets())return;
    const auto lines=deskScriptLines();
    const auto project=currentProject,source=deskDraft().script;
    const auto folder=projectFolder;
    const auto selected=deskDraft().cast;
    const auto before=deskDraft().voiceCues;
    if(index>=lines.size()||(!before.empty()&&before.size()!=lines.size()))return;
    const auto number=to_wstring(index+1);
    auto plan=before;
    if(plan.empty())plan.resize(lines.size());
    script_voice::dialog::Form form{L"Voice timing  /  Line "+number+L"  /  "+lines[index].first,
                                  lines[index].second,plan[index]};
    for(size_t i=0;i<index;++i)if(plan[i].start_ms)form.previous=*plan[i].start_ms;
    for(size_t i=index+1;i<plan.size();++i)if(plan[i].start_ms){form.following=*plan[i].start_ms;break;}
    try{
        const auto pinned=production_auto::latestReviewIndex(projectFolder,currentProject);
        if(pinned&&sameReviewDialogue(*pinned,deskDraft(),source))
            form.recorded=script_voice::measured(*pinned,index);
    }catch(...){ /* No trustworthy previous measurement. Keep the start editable. */ }
    const auto accepted=script_voice::dialog::edit(window,form);
    if(!lineEditReady()||currentProject!=project||projectFolder!=folder)return;
    chromeFocus=ScriptTimingBase+int(index%scriptRewriteRows);
    auto& d=deskDraft();
    if(!accepted||form.value==plan[index])return;
    if(d.script!=source||d.cast!=selected||d.voiceCues!=before||autoWorker.running()){
        d.notice=L"Script or cast changed. Reopen this line to adjust its timing.";return;
    }
    plan[index]=form.value;
    if(std::all_of(plan.begin(),plan.end(),[](const auto& row){return row==script_voice::VoiceCue{};}))plan.clear();
    d.voiceCues=std::move(plan);
    d.lineChange=changedLine(d,index+1);d.requireNewPreview();
    d.notice=L"Line "+number+L" updated.";
}
void openStagedEditor(){
    if(!lineEditReady()||!supportsAssets()||!productionScriptDraft||
       productionScriptDraft->project!=currentProject||productionScriptDraft->prepared||
       !dialogue_brief::trimmed(deskDraft().script).empty())return;
    auto& d=deskDraft();
    try{
        const auto& old=*productionScriptDraft;
        const auto staged=production_review::read_draft(oddtake::assets::detail::Project(projectFolder),old.directory.filename().native());
        if(staged.metadataHash!=old.metadataHash||staged.textChanged||staged.castIds.empty())
            throw runtime_error("This draft changed. Reopen the project first.");
        wstring text;
        for(const auto& row:staged.lines){if(!text.empty())text+=L"\r\n";text+=row;}
        if(text.size()>16000||parseDeskAuthored(text).bad)throw runtime_error("The saved script is too large for line editing.");
        optional<dialogue_script::Result> generated;
        if(!staged.authored)generated=script_voice::reopen(staged);
        d.generated=std::move(generated);d.generatedText=d.generated?text:L"";
        d.script=text;d.cast=staged.castIds;d.voiceCues=staged.voiceCues;
        d.roughText.clear();d.roughFeedback.reset();d.fromAutoPreview=false;
        d.notice=L"Saved dialogue loaded. Choose Timing on a line to move its voice.";
        d.lineChange.reset();deskEditStep=-1;scriptRewritePage=0;
    }catch(...){d.notice=L"Cannot reopen these saved lines safely. Check the original draft and cast.";}
}
bool writeSelectedLine(DeskDraft& d,size_t line,const wstring& speech,size_t limit){
    const auto source=d.script;
    wstring updated;
    if(!replaceDialogueLine(source,line,speech,updated,limit)||updated.size()>16000){
        d.notice=L"Could not update line "+to_wstring(line)+L". Your script is unchanged.";
        return false;
    }
    if(source==updated)return true;
    auto change=changedLine(d,line);
    d.script=std::move(updated);d.lineChange=std::move(change);d.requireNewPreview();
    if(deskBrief&&deskEditStep==1){
        deskBriefSync=true;SetWindowTextW(deskBrief,d.script.c_str());deskBriefSync=false;
    }
    d.notice=L"Line "+to_wstring(line)+L" updated.";
    return true;
}
void editScriptLine(size_t index){
    if(!lineEditReady())return;
    const auto& d=deskDraft();
    const auto project=currentProject,source=d.script;
    const auto folder=projectFolder;const auto cast=d.cast;
    const auto lines=deskScriptLines();
    if(index>=lines.size())return;
    const auto& [speaker,speech]=lines[index];
    const auto chosen=rough_draft_feedback::editLine(window,speech,L"Edit line "+to_wstring(index+1)+L"  /  "+speaker);
    if(!chosen){chromeFocus=ScriptEditBase+int(index%scriptRewriteRows);return;}
    if(!lineEditReady()||project!=currentProject||folder!=projectFolder)return;
    auto& current=deskDraft();
    if(current.script!=source||current.cast!=cast){
        current.notice=L"The script or cast changed. Your edits were kept.";return;
    }
    if(*chosen!=speech&&writeSelectedLine(current,index+1,*chosen,500))scriptRewrite.reset();
    chromeFocus=ScriptEditBase+int(index%scriptRewriteRows);
}
void startScriptRewrite(size_t index){
    auto& d=deskDraft();
    if(!onDesk()||deskGuide!=1||deskVoiceActive()||scriptLineWriter.running()||deskWriter.running()||
       scriptWorker.running()||draftStageWorker.running())return;
    size_t bad=0;
    const auto lines=deskScriptLines(&bad);
    if(bad){d.notice=L"Check line "+to_wstring(bad)+L": use Name: words, up to 24 lines.";return;}
    if(index>=lines.size()){d.notice=L"Choose a numbered dialogue line.";return;}
    auto runtime=dialogue_script::find_runtime();
    if(!runtime.ready()){d.notice=runtime.missing;return;}
    if(!modelPrefs.allow(model_roles::Role::writer,d.notice,&runtime.writerChoice))return;
    try{
        scriptLineWriter.start(runtime,lines,index);
        if(!SetTimer(window,14,120,nullptr))throw runtime_error("Could not monitor line rewrite");
        scriptRewrite.reset();
        scriptRewritePending=ScriptRewrite{index+1,lines[index].second,{},currentProject,d.script,d.cast};
        d.notice=L"Asking the local writer for line "+to_wstring(index+1)+L". Your script stays unchanged.";
    }catch(...){scriptLineWriter.clear();scriptRewritePending.reset();d.notice=L"Could not start the local writer for this line.";}
}
void updateScriptRewrite(){
    if(!scriptLineWriter.running())return;
    const auto result=scriptLineWriter.poll();
    if(result.status==ScriptStatus::waiting)return;
    KillTimer(window,14);scriptLineWriter.clear();
    auto pending=std::move(scriptRewritePending);scriptRewritePending.reset();
    if(!pending||!onDesk()||deskGuide!=1||currentProject!=pending->project)return;
    auto& d=deskDraft();
    if(d.script!=pending->source||d.cast!=pending->cast){
        d.notice=L"The script or cast changed. Your edits were kept.";return;
    }
    if(result.status!=ScriptStatus::draft){
        d.notice=result.body.empty()?L"The writer could not rewrite this line. Your script is unchanged.":result.body;
        return;
    }
    if(size_t(result.line)!=pending->line){d.notice=L"The writer returned a different line. Your script is unchanged.";return;}
    pending->suggestion=result.suggestion;
    scriptRewrite=std::move(pending);
    d.notice=L"Review the suggestion before replacing the line.";
}
void keepScriptRewrite(){
    scriptRewrite.reset();
    if(onDesk())deskDraft().notice=L"Kept the original line. Your script is unchanged.";
}
void applyScriptRewrite(){
    if(!scriptRewrite||!onDesk()||deskGuide!=1)return;
    auto& d=deskDraft();
    if(currentProject!=scriptRewrite->project||d.script!=scriptRewrite->source||d.cast!=scriptRewrite->cast){
        scriptRewrite.reset();d.notice=L"The script or cast changed. Your edits were kept.";return;
    }
    if(writeSelectedLine(d,scriptRewrite->line,scriptRewrite->suggestion,200))scriptRewrite.reset();
}
void reviewScriptRewrite(){
    if(!scriptRewrite||!lineEditReady())return;
    const auto pending=*scriptRewrite;
    const auto& d=deskDraft();
    if(currentProject!=pending.project||d.script!=pending.source||d.cast!=pending.cast){
        scriptRewrite.reset();deskDraft().notice=L"The script or cast changed. Your edits were kept.";return;
    }
    const auto lines=deskScriptLines();
    if(pending.line<1||pending.line>lines.size())return;
    const auto title=L"Rewrite line "+to_wstring(pending.line)+L"  /  "+lines[pending.line-1].first;
    const auto body=L"Original\r\n"+pending.original+L"\r\n\r\nSuggestion\r\n"+pending.suggestion;
    const bool use=rough_draft_feedback::compareLine(window,body,title);
    if(!lineEditReady()||!scriptRewrite||scriptRewrite->source!=pending.source||
       scriptRewrite->project!=pending.project||scriptRewrite->line!=pending.line||
       scriptRewrite->cast!=pending.cast||scriptRewrite->suggestion!=pending.suggestion)return;
    if(use)applyScriptRewrite();else keepScriptRewrite();
}

// Empty editor can reopen a saved staged draft. Nonempty editor text must
// name the same speakers and carry the same dialogue before voices can run.
bool deskScriptMatches(const production_review::Draft& staged,std::wstring_view editor){
    const auto text=dialogue_brief::normalize(editor);
    if(text.empty())return true;
    if(staged.voiceCues!=deskDraft().voiceCues)return false;
    if(staged.authored){
        const auto parsed=parseDeskAuthored(editor);
        if(parsed.bad||parsed.lines.size()!=staged.lines.size())return false;
        for(size_t i=0;i<parsed.lines.size();++i)
            if(staged.lines[i]!=wstring(parsed.lines[i].speaker)+L": "+wstring(parsed.lines[i].speech))return false;
        return true;
    }
    size_t cursor=0,i=0;
    while(cursor<text.size()){
        const auto end=text.find(L'\n',cursor);
        const auto line=dialogue_brief::trimmed(wstring_view(text).substr(cursor,end==wstring::npos?end:end-cursor));
        if(!line.empty()&&(i==staged.lines.size()||staged.lines[i++]!=line))return false;
        if(end==wstring::npos)break;
        cursor=end+1;
    }
    return i==staged.lines.size();
}

oddtake::ui::PaintBuffer paintBuffer;
const cast::Member* autoCastMember(const wstring& id){
    const auto member=std::find_if(castLibrary.members.begin(),castLibrary.members.end(),
        [&](const auto& candidate){return projects::equal(candidate.id,id);});
    return member==castLibrary.members.end()||castLibrary.sheetPath(*member).empty()?nullptr:&*member;
}
const std::array<wstring,2>& autoSelectedCast(){
    return autoScriptSource==AutoScriptSource::useStaged&&autoStagedPicked?autoStagedPicked->cast:autoCast;
}
wstring autoCastName(size_t slot){
    const auto member=autoCastMember(autoSelectedCast()[slot]);
    return member?member->name:L"Choose character";
}
bool autoCastReady(){
    return !projects::equal(autoCast[0],autoCast[1])&&autoCastMember(autoCast[0])&&autoCastMember(autoCast[1]);
}
bool autoScriptReady(){
    if(autoScriptSource==AutoScriptSource::writeNew)return autoCastReady();
    if(autoScriptSource!=AutoScriptSource::useStaged||!autoStagedPicked||autoStagedOffer!=autoStagedPicked)return false;
    const auto& ids=autoStagedPicked->cast;
    return autoCastMember(ids[0])&&autoCastMember(ids[1]);
}
production_auto::StagedDraft currentAutoStaged(){
    fs::path directory;
    const auto acknowledged=autoStageAcknowledgments.find(currentProject);
    const auto* ack=acknowledged!=autoStageAcknowledgments.end()?&acknowledged->second:nullptr;
    if(ack)directory=ack->staged.directory;
    else if(productionScriptDraft&&productionScriptDraft->project==currentProject&&!productionScriptDraft->prepared)
        directory=productionScriptDraft->directory;
    if(directory.empty())throw runtime_error("No staged script in this project. Stage a script in Production first.");
    namespace a=oddtake::assets::detail;
    const auto id=directory.filename().native();
    const a::Project project(projectFolder);
    if(project.id!=currentProject||!voice::validId(id)||directory!=project.root/L"production-drafts"/id)
        throw runtime_error("This staged draft is outside the current project.");
    const auto path=a::pin_chain(directory);
    const auto metadata=a::read_file(directory/L"draft.json",true);
    const auto check=production_review::read_draft(project,id);
    autoLatestStagePublished=production_auto::retake::written(metadata);
    if(draftStageWorker.running()&&autoStageProjectInFlight==currentProject)
        throw runtime_error("Wait for the script to finish staging.");
    const auto pinned=production_auto::readStagedDraft(projectFolder,currentProject,directory);
    // Compare the staged text with the existing editor, without importing or
    // rewriting either source. An explicitly staged snapshot stays pinned.
    if(!deskScriptMatches(check,deskDraft().script)||
       (ack&&ack->fromDialogue&&scriptResult.status==ScriptStatus::draft&&
        (!scriptStagedHere(ack->staged)||unsavedScript())))
        throw runtime_error("Stage this script again to use your edits.");
    if(!autoCastMember(pinned.cast[0])||!autoCastMember(pinned.cast[1]))
        throw runtime_error("Add reference sheets in Cast for both staged characters.");
    return pinned;
}
void refreshAutoStaged(){
    autoStagedOffer.reset();autoStagedIssue.clear();autoLatestStagePublished=0;
    try{autoStagedOffer=currentAutoStaged();}
    catch(const winrt::hresult_error& e){autoStagedIssue=wstring(e.message()).substr(0,200);}
    catch(const std::exception& e){autoStagedIssue=scene_ui::problem(e);}
    catch(...){autoStagedIssue=L"Could not verify the staged script.";}
}
bool autoReviewScriptCurrent(const production_auto::retake::Session& review){
    if(draftStageWorker.running()&&autoStageProjectInFlight==currentProject)return false;
    const auto& source=review.index.stagedScript;
    for(const auto& [key,edit]:deskDrafts)if(key==currentProject&&edit.needsStagedPreviews&&
        (!source||source->id!=edit.stagedForPreviews))return false;
    if(!source){
        // A retake changes the review index, not its script. Compare the
        // persisted Stage to the pinned original script, including on reopen.
        const bool newerStage=autoLatestStagePublished>review.index.scriptWritten;
        return autoScriptSource!=AutoScriptSource::useStaged&&!newerStage;
    }
    return autoStagedOffer&&source->id==autoStagedOffer->id&&source->scriptHash==autoStagedOffer->scriptHash&&
        source->metadataHash==autoStagedOffer->metadataHash;
}
bool deskCastMatches(const production_review::Draft& staged);
bool deskHasCurrentDraft(){
    return productionScriptDraft&&productionScriptDraft->project==currentProject&&
           !productionScriptDraft->prepared&&!productionScriptDraft->textChanged&&
           deskCastMatches(*productionScriptDraft)&&deskScriptMatches(*productionScriptDraft,deskDraft().script);
}
production_navigation::Next deskNext(){
    using namespace production_navigation;
    const auto& d=deskDraft();
    Facts f;
    f.step=deskGuide;
    f.busy=!workspaceAssetsReady||productionLengthEdit||draftStageWorker.running()||deskWriter.running()||
        scriptWorker.running()||scriptLineWriter.running()||sceneWorker.running()||productionWorker.running()||
        productionCreate.running()||timingWorker.running()||draftPreviewWorker.running()||
        finalExportWorker.running()||deskVoiceWorker.running()||autoWorker.running();
    f.auto_running=autoWorker.running()&&autoWorker.owner==currentProject;
    const auto previous=autoTakes.find(currentProject);
    f.auto_review=previous!=autoTakes.end()&&previous->second.reviewable()&&
                  (!previous->second.index.stagedScript||autoReviewScriptCurrent(previous->second));
    f.editor_lines=d.script.find_first_not_of(L" \r\n\t")!=wstring::npos;
    f.saved_draft=deskHasCurrentDraft();
    f.writer_draft=d.generated&&d.script==d.generatedText;
    f.selected_cast=!d.cast.empty();
    f.characters_missing=castLibrary.members.empty();
    f.premise=!dialogue_brief::trimmed(d.premise).empty();
    if(deskVoiceActive()&&!f.busy){
        if(!deskVoiceSetup)f.voice=Voice::unavailable;
        else if(deskVoiceBundle&&!sceneChoice.custom_style&&sceneStyleSelectionNotice.empty())f.voice=Voice::can_prepare;
        else if(!deskVoiceBundle&&deskVoiceSettingReady())f.voice=Voice::can_generate;
        else if(deskVoiceBundle)return {Action::none,L"Check visual style",L"Choose a built-in style to prepare these recordings."};
        else f.voice=Voice::needs_choices;
    }
    if(!f.busy&&!f.saved_draft&&!f.editor_lines&&deskGuide>=2&&selectedWorksheet()){
        const auto report=selectedSceneReport();
        const auto checked=selectedReadiness();
        if(thisCreateScene())f.worksheet=Worksheet::queue;
        else if(!report||!report->ready()||report->visual_style!=sceneChoice.visual_style)f.worksheet=Worksheet::unprepared;
        else if(!checked||!checked->verified||!checked->settingsBound||!checked->launcherVerified)f.worksheet=Worksheet::unchecked;
        else if(createPrerequisite().empty())f.worksheet=Worksheet::generate;
        else if(!checked->shots.empty())f.worksheet=Worksheet::review;
    }
    return next(f);
}
bool autoVisible(){
    return autoPanel&&productionPane&&!settingsPage&&autoFormProject==currentProject;
}
bool sceneComposerVisible(){
    return deskBrief&&onDesk()&&deskGuide==0&&!settingsPage&&!deskFocus&&!autoVisible();
}
bool deskRoughFeedbackVisible(){
    if(!onDesk()||settingsPage||autoVisible()||deskFocus||deskGuide>1||deskVoiceActive())return false;
    const auto& d=deskDraft();
    return d.roughFeedback.has_value()&&!d.roughText.empty();
}
void reviewDeskRoughFeedback(){
    if(!deskRoughFeedbackVisible())return;
    const auto project=currentProject,folder=projectFolder.native();
    const auto& d=deskDraft();
    const auto original=d.roughText;
    const bool exact=dialogue_brief::normalize(d.script)==dialogue_brief::normalize(original);
    const auto notes=d.roughFeedback->text(original,exact);
    if(!rough_draft_feedback::view(window,notes,exact)){
        chromeFocus=DeskRoughFeedback;
        return;
    }
    if(!deskRoughFeedbackVisible()||currentProject!=project||projectFolder.native()!=folder)return;
    const auto& current=deskDraft();
    if(current.roughText!=original||
       dialogue_brief::normalize(current.script)!=dialogue_brief::normalize(original)||
       current.roughFeedback->text(original,true)!=notes)return;
    // The Studio editor already owns these exact lines. Do not select or reload a staged script.
    deskGuide=1;deskVoicePane=false;deskEditStep=-1;
    InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);
    SetFocus(deskBrief);
}
bool deskCastMatches(const production_review::Draft& staged){
    const auto& picked=deskDraft().cast;
    return (!staged.authored&&staged.voiceCues.empty())||picked.empty()||picked==staged.castIds;
}

void draw(HDC dc,int surfaceWidth=0,int surfaceHeight=0){
    RECT r;GetClientRect(window,&r);
    int w=surfaceWidth?surfaceWidth:r.right,h=surfaceHeight?surfaceHeight:r.bottom;
    if(!w||!h)return;
    if(autoPremise&&!autoVisible())ShowWindow(autoPremise,SW_HIDE);
    if(!autoVisible()&&autoPlayer.showing())closeAutoPlayer();
    if(!((productionPane||(projectsPane&&assetsPane))&&sceneStyleForm))sceneStyleEditor.hide();
    if(!(productionPane&&!productionShotPane&&productionLengthEdit))productionLengthEditor.hide();
    scale=min(float(w)/workspace_chrome::minWidth,float(h)/workspace_chrome::minHeight);
    const int W=max(workspace_chrome::minWidth,int(w/scale)),H=max(workspace_chrome::minHeight,int(h/scale));
    splitBar.grip=Rect();
    if(!(!settingsPage&&!autoVisible()&&onDesk()&&deskGuide<=1&&!deskFocus&&(!deskVoiceActive()||deskVoiceSetup))&&deskBrief&&IsWindowVisible(deskBrief))
        ShowWindow(deskBrief,SW_HIDE);
    oddtake::ui::PaintBuffer::Frame frame(paintBuffer,w,h,!surfaceWidth&&!surfaceHeight);
    if(!frame.get())return;
    auto& canvas=*frame.get();
    Graphics g(&canvas);
    g.Clear(Color(studio_chrome::shellCanvas));g.ScaleTransform(scale,scale);
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    hits.clear();chromeActions.clear();
    auto box=[&](int x,int y,int a,int b,DWORD c){SolidBrush fill(c);g.FillRectangle(&fill,x,y,a,b);};
    auto label=[&](int x,int y,const wstring& s,int size,DWORD col,bool bold=false,const wchar_t* face=L"Segoe UI"){
        Font f(face,float(size),bold?FontStyleBold:FontStyleRegular,UnitPixel);
        SolidBrush ink(col);g.DrawString(s.c_str(),-1,&f,PointF(float(x),float(y)),&ink);
    };
    const studio_chrome::SupportingTextFamily supportingText;
    const auto* supportFamily=supportingText.get();
    auto support=[&](int x,int y,const wstring& text,int size){
        Font f(supportFamily,float(size),FontStyleRegular,UnitPixel);
        SolidBrush ink(muted);g.DrawString(text.c_str(),-1,&f,PointF(float(x),float(y)),&ink);
    };
    auto supportRect=[&](int x,int y,int w,int h,const wstring& text,float size,bool wrap=false,
                         bool bold=false,bool center=false){
        if(w<=0||h<=0||text.empty())return;
        const int weight=bold&&supportFamily->IsStyleAvailable(FontStyleBold)?FontStyleBold:FontStyleRegular;
        Font f(supportFamily,size,weight,UnitPixel);
        StringFormat format(StringFormat::GenericTypographic());
        format.SetFormatFlags(format.GetFormatFlags()|StringFormatFlagsLineLimit|(wrap?0:StringFormatFlagsNoWrap));
        format.SetTrimming(StringTrimmingEllipsisWord);
        if(center){
            format.SetAlignment(StringAlignmentCenter);
            format.SetLineAlignment(StringAlignmentCenter);
        }
        SolidBrush ink(muted);g.DrawString(text.c_str(),-1,&f,RectF(float(x),float(y),float(w),float(h)),&format,&ink);
    };
    const workspace_body_help::Style helpStyle;
    const auto bodyHelp=[&](int x,int y,int width,int height,const wstring& text){
        helpStyle.draw(g,RectF(float(x),float(y),float(width),float(height)),text);
    };
    auto hit=[&](int id,int x,int y,int a,int b){hits.push_back({id,Rect(x,y,a,b)});return hover==id;};
    auto icon=[&](int x,int y,DWORD color,bool square){
        if(square){box(x-6,y-7,13,14,color);return;}
        Point p[]={{x-5,y-9},{x+9,y},{x-5,y+9}};
        SolidBrush ink(color);g.FillPolygon(&ink,p,3);
    };
    auto button=[&](int id,int bx,int by,int bw,const wstring& text,bool enabled=true,bool strong=false){
        bool hot=enabled&&hit(id,bx,by,bw,36);
        if(enabled&&(!guardProjects||id==KeepDraft||id==DiscardDraft))chromeActions.push_back(id);
        using namespace studio_chrome;
        const auto role=strong?Role::primary:(bw<=48?Role::utility:Role::secondary);
        (void)studio_chrome::button(g,RectF(float(bx),float(by),float(bw),36.f),text,role,
                                    {enabled,hot,chromePressed==id,chromeFocus==id,false},scale);
    };
    auto plated=[&](int x,int y,int w,int h,DWORD fill,DWORD border=0,float radius=6.f){
        studio_chrome::panel(g,RectF(float(x),float(y),float(w),float(h)),fill,border,scale,radius);
    };
    auto heading=[&](int x,int y,const wstring& text,int size){
        Font face(L"Bahnschrift SemiCondensed",float(size),FontStyleBold,UnitPixel);
        if(face.GetLastStatus()!=Ok){label(x,y,text,size,paper,true);return;}
        SolidBrush ink(paper);g.DrawString(text.c_str(),-1,&face,PointF(float(x),float(y)),&ink);
    };
    auto imageFit=[&](Bitmap* image,int x,int y,int width,int height){
        box(x,y,width,height,rail);
        if(!image)return;
        const int sw=int(image->GetWidth()),sh=int(image->GetHeight());
        if(!sw||!sh)return;
        const float factor=min(float(width)/sw,float(height)/sh);
        const int w=int(sw*factor),h=int(sh*factor);
        g.DrawImage(image,Rect(x+(width-w)/2,y+(height-h)/2,w,h),0,0,sw,sh,UnitPixel);
    };
    auto shortened=[](const wstring& text,size_t n){return text.size()>n?text.substr(0,n-1)+L"\u2026":text;};
    using workspace_chrome::contentX;
    using workspace_chrome::contentY;
    using workspace_chrome::inset;
    using workspace_chrome::RailMark;
    using workspace_chrome::railEntry;
    const int cap=workspace_chrome::captionHeight,step=workspace_chrome::captionButtonWidth;
    for(int k=0;k<3;++k){
        const int xx=W-step*(3-k);
        if(hit(DeskMin+k,xx,0,step,cap))box(xx,0,step,cap,k==2?workspace_palette::closeHover:studio_chrome::shellHover);
        Font f(L"Segoe MDL2 Assets",workspace_chrome::captionGlyphSize,FontStyleRegular,UnitPixel);
        SolidBrush ink(paper);
        StringFormat fmt;fmt.SetAlignment(StringAlignmentCenter);fmt.SetLineAlignment(StringAlignmentCenter);
        g.DrawString(k==0?L"\ue921":k==1?IsZoomed(window)?L"\ue923":L"\ue922":L"\ue8bb",
            -1,&f,RectF(float(xx),0,float(step),float(cap)),&fmt,&ink);
    }
#include "workspace_shell_view.inl"
    if(hub.active){
#include "model_hub_view.inl"
        Graphics screen(dc);screen.DrawImage(&canvas,0,0,w,h);return;
    }
    if((onDesk()&&!autoVisible())||settingsPage){
#include "production_workspace.inl"
        Graphics screen(dc);screen.DrawImage(&canvas,0,0,w,h);return;
    }
    if(sceneStyleForm)
        supportRect(25,390,168,53,L"Save or cancel the style to switch tabs.",14,true);
    if(!productionPane)
        write(contentX,10,W-contentX-172,34,projectName.empty()?
              (untitledWritingRoute?L"Untitled":L"No project open"):projectName,16,muted);
    int x=contentX,y=contentY,right=W-inset,width=right-x;

    auto drawGuard=[&](){
        if(!guardProjects)return;
        box(x,H-82,width,1,rule);
        label(x,H-70,L"You have unsaved changes. Keep editing or discard before leaving this workspace.",15,workspace_palette::warningInk,true);
        button(KeepDraft,x,H-41,130,L"Keep editing");
        button(DiscardDraft,x+140,H-41,211,guardWorkspaceTab==1?L"Discard & open Dialogue":
               guardProduction?L"Discard & open Production":L"Discard & open Projects");
    };
    if(projectsPane||productionPane){
        using workspace_chrome::type;
        using workspace_chrome::line;
        const int rightEdge=W-workspace_chrome::inset;
        const int contentWidth=rightEdge-x;
        auto txt=[&](int xx,int yy,int ww,int hh,const wstring& s,int size,DWORD color,
                     bool bold=false,bool wrap=false){
            type(g,RectF(float(xx),float(yy),float(ww),float(hh)),s,float(size),color,bold,wrap);
        };
        auto divider=[&](int xx,int yy,int end){line(g,float(xx),float(yy),float(end),float(yy),rule,scale);};
        auto eyebrow=[&](int xx,int yy,int ww,const wstring& name){
            txt(xx,yy,ww,18,name,12,muted,true);
        };
        auto productionProjectPicker=[&](int rowY,bool allowCreate){
            const bool named=supportsAssets(),switchable=canSwitchProductionProject();
            const auto title=projectName.empty()?wstring(L"Untitled"):shortened(projectName,30);
            txt(x,rowY+9,88,22,L"Project",16,paper,true);
            button(ProductionProjects,x+88,rowY,320,title+L"  \u2304",switchable);
            if(allowCreate&&!named)
                button(ProductionStartCreate,x+421,rowY,148,L"Create project",projectIndex.available&&switchable);
            const auto description=!productionProjectNotice.empty()?productionProjectNotice:
                currentProject==projects::legacy?L"Built-in reference  /  Session settings only":
                !named?L"Session draft  /  No project required":L"";
            const auto nextX=x+((allowCreate&&!named)?585:424);
            supportRect(nextX,rowY+10,rightEdge-nextX,32,description,14,true);
        };
        if(autoVisible()){
            const bool busy=autoWorker.running(),owns=autoWorker.owner==currentProject;
            const bool earlier=viewingEarlierReview(),locked=busy||earlier;
            const auto& takes=shownAutoReview();
            const auto withSheets=std::count_if(castLibrary.members.begin(),castLibrary.members.end(),
                [](const auto& member){return !castLibrary.sheetPath(member).empty();});
            const bool writing=autoScriptSource==AutoScriptSource::writeNew;
            const bool usingStaged=autoScriptSource==AutoScriptSource::useStaged;
            const int formW=min(contentWidth,760),pickerW=(formW-20)/3;
            heading(x-2,y+4,L"Auto produce",46);
            button(CloseAutoProduction,rightEdge-170,y+16,170,L"Back to Production");
            if(earlier||(!busy&&takes.index.partial&&autoEarlierReview.available()))
                button(ToggleEarlierAutoReview,rightEdge-448,y+16,266,
                    earlier?L"Back to latest preview":L"View previous complete preview",!busy);
            const auto& types=deskDraft().types;
            const auto typeSummary=types.count()?types.labels():wstring(L"Auto");
            supportRect(x,y+64,min(formW,contentWidth-413),29,shortened(projectName,30)+L"   /   Scene types: "+typeSummary,16,true);
            button(ArchiveAutoProduction,rightEdge-400,y+60,205,L"Archive production...",!locked&&!takes.pending());
            button(RestoreAutoProduction,rightEdge-183,y+60,183,L"Restore archived...",!locked&&!takes.pending());
            divider(x,y+106,rightEdge);
            eyebrow(x,y+128,pickerW,L"FIRST CHARACTER");
            eyebrow(x+pickerW+10,y+128,pickerW,L"SECOND CHARACTER");
            eyebrow(x+2*(pickerW+10),y+128,pickerW,L"VISUAL STYLE");
            button(AutoLead,x,y+151,pickerW,shortened(autoCastName(0),25)+L"  \u2304",!locked&&!usingStaged&&withSheets>0);
            button(AutoPartner,x+pickerW+10,y+151,pickerW,shortened(autoCastName(1),25)+L"  \u2304",!locked&&!usingStaged&&withSheets>0);
            const auto look=autoStyle=="random"?wstring(L"Random"):visual_style::label(autoStyle);
            button(AutoStyle,x+2*(pickerW+10),y+151,pickerW,shortened(look,25)+L"  \u2304",!locked);
            eyebrow(x,y+201,formW-160,L"SCRIPT SOURCE");
            button(OpenProductionReferences,x+formW-152,y+189,152,L"References",!locked&&workspaceAssetsReady);
            const auto sourceLabel=writing?wstring(L"Write a new script"):usingStaged&&autoStagedPicked?
                L"Staged: "+shortened(autoStagedPicked->title,24):L"Choose script source";
            button(PickAutoScriptSource,x,y+224,302,sourceLabel+L"  \u2304",!locked);
            const auto sourceNote=usingStaged&&!autoScriptReady()?
                (autoStagedIssue.empty()?L"The staged draft changed. Select it again.":autoStagedIssue):
                usingStaged?L"One clip per line. Keeps your words and cast; doesn't use staged shot notes.":
                !autoStagedIssue.empty()&&!writing?autoStagedIssue:
                L"Choose a staged script or ask ODDTAKE to write one.";
            supportRect(x+316,y+226,formW-316,49,sourceNote,14,true);
            if(writing){
                supportRect(x,y+281,formW,22,L"Describe the scene, or leave it blank for a surprise.",14);
                plated(x,y+306,formW,64,scene_composer::surface,
                       GetFocus()==autoPremise?scene_composer::focus:scene_composer::edge,24.f);
                MoveWindow(autoPremise,int((x+8)*scale),int((y+312)*scale),int((formW-16)*scale),int(52*scale),TRUE);
                ShowWindow(autoPremise,SW_SHOWNOACTIVATE);
                EnableWindow(autoPremise,!locked);
                if(!locked)chromeActions.push_back(AutoPremiseFocus);
            }else if(autoPremise)ShowWindow(autoPremise,SW_HIDE);
            const bool explicitFrames=usingStaged&&autoStagedPicked&&autoStagedPicked->canReviewFrames();
            const bool need=explicitFrames&&autoStagedPicked->requiresFrames;
            const bool reviewed=explicitFrames&&approvedFrames&&approvedFrames->matches(autoStagedPicked);
            if(explicitFrames){
                button(AutoChooseFrames,x,y+301,204,reviewed?L"Review shot frames":L"Choose shot frames",!locked&&autoScriptReady(),need&&!reviewed);
                if(reviewed&&!need)button(AutoUseCastPortraits,x+216,y+301,192,L"Use Cast portraits",!locked);
                const auto note=reviewed?L"Approved frames will be used. Next: Preview scenes.":need?
                    L"Choose a 512 x 288 PNG for each required camera view.":
                    L"Without an approved frame, the shot uses its Cast portrait. Add a front or three-quarter view to use a scene frame instead.";
                supportRect(x,y+345,formW,40,note,14,true);
            }
            button(RunAutoProduction,x,y+388,156,L"Preview scenes",!locked&&!takes.pending()&&autoScriptReady()&&(!need||reviewed),true);
            const bool hasFilm=!autoFilm.empty()&&cast::ordinary(autoFilm,false);
            if(hasFilm)button(OpenAutoFilm,x+168,y+388,145,L"Open final film");
            if(!earlier&&owns&&!autoWorker.jobFolder().empty())
                button(OpenAutoJobFolder,x+(hasFilm?325:168),y+388,175,L"Open job folder");
            if(owns&&autoWorker.canCancel())button(CancelAutoTake,x+512,y+388,198,L"Cancel retake");
            const auto message=!autoMessage.empty()?autoMessage:
                earlier?wstring(L"Previous complete preview. You can play the shots and read the script."):owns&&!autoWorker.message.empty()?autoWorker.message+(busy?L"   /   Keep ODDTAKE open.":L""):
                busy?L"Automatic production is running in another project.":
                !takes.index.directionWarning.empty()?takes.index.directionWarning:
                takes.index.partial&&!takes.index.previewWarning.empty()?takes.index.previewWarning:withSheets<2?
                L"Add a reference sheet to each of two active characters in this project’s Cast.":L"Keep ODDTAKE open while previews are prepared.";
            supportRect(x,y+429,formW,24,L"Auto output: 512 × 288 at 24 fps. Final film: upscaled to 720p.",14);
            if(!message.empty())supportRect(x,y+456,formW,73,message,15,true);
            if(takes.reviewable()){
                const bool playable=takes.available(),anyPreview=takes.hasAnyPreview(),pending=takes.pending();
                const auto activeNumber=takes.selectedNumber();
                const auto activeState=takes.shotState(activeNumber);
                const auto activeReason=takes.shotReason(activeNumber);
                const bool currentScript=!earlier&&autoReviewScriptCurrent(takes),weak=!takes.index.scriptWarning.empty();
                const bool canRetake=currentScript&&playable&&!takes.index.partial&&!pending;
                const bool allAvailable=takes.playableCount()==size_t(takes.index.expectedShots);
                const bool motionNotes=!takes.qualityNotes().empty();
                divider(x,y+536,x+formW);
                eyebrow(x,y+555,formW,earlier?L"PREVIOUS COMPLETE PREVIEW":L"SHOTS FOR THIS SCRIPT");
                supportRect(x+230,y+551,formW-230,28,
                    to_wstring(takes.playableCount())+L" of "+to_wstring(takes.index.expectedShots)+L" previews available",14);
                using production_auto::retake::ShotState;
                constexpr int rowsPerPage=3;
                const int start=takes.browseStart(rowsPerPage);
                const bool canBrowse=!busy&&!pending;
                for(int row=0;row<rowsPerPage&&start+row<=takes.index.expectedShots;++row){
                    const auto n=start+row,ry=y+581+row*40,id=AutoShotRowOne+row;
                    const auto state=takes.shotState(n);
                    const bool failed=state==ShotState::failed||state==ShotState::missing;
                    const bool quality=state==ShotState::needsReview;
                    const bool selectedShot=n==activeNumber;
                    const bool hot=canBrowse&&hit(id,x,ry,formW,36);
                    if(canBrowse)chromeActions.push_back(id);
                    const auto fill=failed?workspace_palette::errorFill:quality?workspace_palette::warningFill:
                        selectedShot?studio_chrome::selection:hot?workspace_palette::hover:studio_chrome::field;
                    const auto edge=chromeFocus==id?workspace_palette::focus:selectedShot?studio_chrome::selectedEdge:
                        failed?workspace_palette::errorEdge:quality?workspace_palette::warningEdge:rule;
                    plated(x,ry,formW,36,fill,edge,5.f);
                    const auto title=L"Shot "+to_wstring(n)+(selectedShot?L"  (selected)":L"");
                    const auto who=takes.index.speaker(size_t(n-1));
                    txt(x+12,ry+9,174,18,title,14,paper,true);
                    txt(x+188,ry+9,formW-407,18,who,14,muted);
                    txt(x+formW-200,ry+9,187,18,
                        production_auto::retake::shotStateText(state),
                        14,failed?workspace_palette::errorInk:quality?workspace_palette::warningInk:paper,true);
                }
                button(AutoShotsPrev,x,y+707,110,L"Earlier",canBrowse&&start>1);
                button(AutoShotsNext,x+122,y+707,110,L"Later",canBrowse&&start+rowsPerPage<=takes.index.expectedShots);
                button(PickAutoShot,x+244,y+707,120,L"All shots...",canBrowse);
                if(playable)button(PlayAutoShot,x+376,y+707,169,L"Play selected shot",!busy);
                if(canRetake)button(GenerateAutoTake,x+557,y+707,formW-557,
                    busy&&owns&&autoWorker.retaking()?L"Retaking...":L"Retake shot "+to_wstring(activeNumber),!busy,true);
                if(pending)
                    button(PreviewAutoTake,x+557,y+707,formW-557,L"Preview new take",!busy,true);
                const auto reason=pending?L"Try the new take here. Use new take changes only this shot.":
                    !activeReason.empty()?L"Shot "+to_wstring(activeNumber)+L": "+activeReason:
                    earlier?L"Play an earlier shot without changing the current preview.":
                    L"Play each shot or remake one. Other shots stay unchanged.";
                supportRect(x,y+752,formW,42,reason,14,true);
                if(pending){
                    button(KeepAutoTake,x,y+794,152,L"Keep current",!busy);
                    button(ApproveAutoTake,x+164,y+794,170,busy&&autoWorker.approving()?L"Selecting...":L"Use new take",
                           !busy&&takes.mayApprove(),takes.mayApprove());
                    const auto note=takes.take.warning.empty()?takes.take.diagnostic:takes.take.warning;
                    supportRect(x+350,y+796,formW-350,52,note.empty()?
                        !takes.previewed?L"Play the new take to enable Use new take.":L"":note,14,true);
                }else if(!earlier){
                    if(!takes.index.partial)button(ProduceAutoFilm,x+557,y+794,formW-557,
                        busy&&owns&&autoWorker.producing()?L"Producing...":L"Produce",!busy&&currentScript&&!weak&&allAvailable,true);
                    supportRect(x,y+798,takes.index.partial?formW:formW-220,52,
                        takes.index.partial?(!playable?L"Retake is unavailable for this shot: no verified source exists.":
                            L"Retake and Produce are unavailable for this incomplete run."):
                        !allAvailable?L"Produce needs all previews to be available.":
                        weak?L"Edit and preview the script before producing the final film.":
                        !currentScript?L"Preview updated script before producing this cut.":
                        motionNotes?L"Produce will ask you whether to keep shots marked Needs review.":
                        L"Produce assembles only the selected takes. It does not generate shots.",14,true);
                }
                const int panel=x+formW+26,panelW=rightEdge-panel;
                const bool showingScript=autoViewingScript||!anyPreview;
                heading(panel,y+129,showingScript?(weak?L"Rough script":L"Scene script"):L"Shot preview",24);
                if(anyPreview)button(ShowAutoScript,rightEdge-130,y+175,130,showingScript?L"Back to shot":L"View script");
                if(!anyPreview)supportRect(panel,y+169,panelW,24,L"No shot preview to play yet.",14);
                if(showingScript){
                    const auto& lines=takes.index.lines;
                    const size_t pageSize=weak?8:10,last=lines.empty()?0:(lines.size()-1)/pageSize;
                    autoScriptPage=min(autoScriptPage,last);
                    const auto pageStart=autoScriptPage*pageSize,pageEnd=min(lines.size(),pageStart+pageSize);
                    supportRect(panel,y+(anyPreview?185:199),panelW-(anyPreview?141:0),22,L"Exact saved dialogue",13);
                    if(weak)supportRect(panel,y+224,panelW,101,takes.index.scriptWarning,14,true,true);
                    for(size_t n=pageStart;n<pageEnd;++n){
                        const auto row=y+(weak?341:237)+int(n-pageStart)*54;
                        supportRect(panel,row,panelW,18,to_wstring(n+1)+L".  "+takes.index.speaker(n),14);
                        supportRect(panel,row+19,panelW,34,lines[n],14,true);
                    }
                    button(AutoScriptPrev,panel,y+791,119,L"Earlier",autoScriptPage>0);
                    button(AutoScriptNext,panel+131,y+791,119,L"Later",autoScriptPage<last);
                    if(!earlier&&takes.index.editable())button(EditAutoDraft,rightEdge-137,y+791,137,L"Edit draft",!busy,true);
                }else{
                    const int top=y+222;
                    // Keep the player 16:9 without pushing the preview controls
                    // and review warnings below the window on wide monitors.
                    const int videoW=min(panelW,max(1,H-top-225)*16/9),videoH=videoW*9/16;
                    const int videoLeft=panel+(panelW-videoW)/2;
                    plated(videoLeft,top,videoW,videoH,studio_chrome::field,rule,5.f);
                    if(autoPlayer.showing()){
                        autoPlayer.place(int((videoLeft+1)*scale),int((top+1)*scale),int((videoW-2)*scale),int((videoH-2)*scale));
                        supportRect(panel,y+185,panelW-141,22,autoPlayerCandidate?L"New take":L"Selected take",14);
                        button(CloseAutoPlayer,videoLeft,top+videoH+12,115,L"Close preview");
                    }else if(!playable){
                        const bool bad=activeState==ShotState::failed||activeState==ShotState::missing;
                        txt(videoLeft+14,top+24,videoW-28,24,L"Shot "+to_wstring(activeNumber)+L"  /  "+
                            production_auto::retake::shotStateText(activeState),16,bad?workspace_palette::errorInk:paper,true);
                        supportRect(videoLeft+14,top+55,videoW-28,95,activeReason,15,true);
                    }else supportRect(videoLeft+14,top+24,videoW-28,60,L"Choose a shot and play it here.",15,true);
                    if(!earlier&&weak)supportRect(panel,top+videoH+142,panelW,72,L"Rough script. View script to read the warning and edit.",14,true,true);
                    if(playable&&!takes.shot().diagnostic.empty())
                        supportRect(panel,top+videoH+64,panelW,74,takes.shot().diagnostic,14,true);
                }
            }else if(hasFilm) supportRect(x,y+562,formW,50,L"Previous export available. Preview scenes to create individual shot clips.",15,true);
            Graphics screen(dc);screen.DrawImage(&canvas,0,0,w,h);return;
        }
        if(productionPane&&productionScriptReview){
            const bool galleryCut=currentProject==projects::legacy;
            const bool detachedReview=!supportsAssets();
            const bool galleryAudio=galleryCut&&!samples.empty()&&!cues.empty();
            heading(x-2,y+4,L"Script & audio",46);
            supportRect(x,y+64,contentWidth-190,30,projectName.empty()?L"Untitled":projectName,16,true);
            button(CloseProductionScript,rightEdge-170,y+16,170,L"Back to Production");
            divider(x,y+105,rightEdge);
            const int audioW=std::max(322,contentWidth*34/100);
            const int split=rightEdge-audioW,scriptW=split-x-18,body=y+125;
            const auto* draft=scriptForProductionReview();
            const auto scene=selectedSceneReport();
            eyebrow(x,body,scriptW,galleryCut&&draft&&draft->prepared?L"BUILT-IN CUT":
                    detachedReview?(draft?L"SESSION DRAFT":L"SCRIPT"):draft&&draft->prepared?L"PREPARED SCRIPT":L"STAGED SCRIPT");
            if(draft){
                heading(x,body+23,shortened(draft->title,42),27);
                const auto timing=draft->prepared?(galleryCut?L"Recorded lines from the built-in cut. Review only.":
                    L"Recorded dialogue from the selected worksheet. Review only."):
                    draft->textChanged?L"Edited text. Previous timing estimates no longer apply.":
                    draft->estimatedSeconds?L"Text timing estimate: "+to_wstring(std::lround(draft->estimatedSeconds))+L" s (not recorded audio)":
                                            L"Editable text only; no measured cues.";
                supportRect(x,body+64,scriptW,36,timing,14,true);
                const int start=body+115,rowH=49;
                for(int row=0;row<productionScriptRows&&size_t(productionScriptPage+row)<draft->lines.size();++row){
                    const auto i=size_t(productionScriptPage+row);
                    const int top=start+row*rowH;
                    divider(x,top,x+scriptW);
                    txt(x+2,top+7,37,27,to_wstring(i+1),14,muted,true);
                    txt(x+36,top+7,scriptW-42,rowH-8,draft->lines[i],16,paper,false,true);
                }
                const int footer=std::min(H-62,start+productionScriptRows*rowH+15);
                if(!draft->prepared&&!detachedReview)button(CopyProductionScript,x,footer,137,L"Copy draft path");
                if(productionScriptDraft&&productionPreparedScript)
                    button(ToggleProductionScript,x+(draft->prepared||detachedReview?0:147),footer,163,
                          galleryCut?(draft->prepared?L"View session draft":L"View built-in cut"):
                          draft->prepared?L"View staged script":L"View prepared script");
                if(draft->lines.size()>size_t(productionScriptRows)){
                    button(ProductionScriptPrev,x+scriptW-95,footer,42,L"<",productionScriptPage>0);
                    button(ProductionScriptNext,x+scriptW-42,footer,42,L">",
                           productionScriptPage+productionScriptRows<int(draft->lines.size()));
                }
            }else if(detachedReview){
                heading(x,body+26,galleryCut?L"Built-in script unavailable":L"No script yet",27);
                supportRect(x,body+74,scriptW,68,galleryCut?
                    L"The built-in recordings and lines could not be loaded.":
                    L"Start with a short brief. Choose the supported writing cast before generating anything.",15,true);
                if(galleryCut)button(ProductionStartWrite,x,body+154,185,L"Start with a script",true,true);
            }else{
                heading(x,body+26,L"No staged script",27);
                supportRect(x,body+74,scriptW,68,
                    L"Choose a saved draft for this project. New drafts are written in Script Draft; this view does not assign voices.",
                    15,true);
                button(StageProductionScript,x,body+154,180,draftStageWorker.running()?L"Staging…":L"Stage saved draft",
                       !draftStageWorker.running(),true);
            }
            plated(split,body,audioW,288,studio_chrome::surface,rule,5.f);
            const int ax=split+15,aw=audioW-30;
            eyebrow(ax,body+15,aw,L"REPLAY");
            heading(ax,body+36,L"Review audio",26);
            if(galleryAudio){
                supportRect(ax,body+78,aw,50,draft&&!draft->prepared?
                    L"This is the recording of the built-in cut, not the separate draft.":
                    L"Play the existing dialogue mix from Good Company.",15,true);
                button(PlayProductionReview,ax,body+140,165,productionReviewPlaying?L"Stop audio":L"Play built-in audio",true,true);
                if(productionReviewPlaying){
                    box(ax,body+190,aw,3,rule);box(ax,body+190,int(float(aw)*progress()),3,orange);
                }
            }else if(scene&&scene->ready()){
                const auto description=draft&&!draft->prepared?
                    L"This dry mix belongs to the prepared worksheet, not the staged script.":
                    L"Prepared dry mix for "+scene->title+L". No video or approval.";
                supportRect(ax,body+78,aw,50,description,15,true);
                button(PlayProductionReview,ax,body+140,149,productionReviewPlaying?L"Stop audio":L"Play review audio",true,true);
                if(productionReviewPlaying){
                    box(ax,body+190,aw,3,rule);box(ax,body+190,int(aw*progress()),3,orange);
                }
            }else if(detachedReview){
                supportRect(ax,body+78,aw,65,galleryCut?L"No built-in recording is available.":
                            L"No audio yet. Writing a script does not generate recordings.",15,true);
                if(!galleryCut){
                    button(ProductionStartWrite,ax,body+144,176,draft?L"Open writer":L"Start with a script",true,!draft);
                    button(OpenSavedSessionDraft,ax,body+191,176,L"Open saved draft");
                }
            }else{
                supportRect(ax,body+78,aw,54,L"Add real voice recordings and prepare a timed scene to replay it here.",15,true);
                button(ProductionScriptRecordings,ax,body+140,151,L"Add recordings",workspaceAssetsReady,draft!=nullptr);
            }
            if(!productionScriptNotice.empty())supportRect(ax,body+215,aw,56,productionScriptNotice,14,true);
            Graphics screen(dc);screen.DrawImage(&canvas,0,0,w,h);return;
        }
        if(productionPane&&productionQueuePane&&productionCreate.spec()){
            productionProjectPicker(y+2,false);
            production_desk::creation::queue_ui::draw(x,y+47,rightEdge,H-22,productionCreate,productionQueueScroll,
                {CloseCreateQueue,CopyCreateReceipt,ProductionQueuePrev,ProductionQueueNext,GenerateDraftPreview,OpenDraftPreview,RunFinalExport},
                previewControls(),heading,txt,supportRect,divider,button,finalExportControls());
            if(!productionCreateNotice.empty())
                supportRect(x+175,y+650,contentWidth-325,24,productionCreateNotice,13,true);
            Graphics screen(dc);screen.DrawImage(&canvas,0,0,w,h);return;
        }
        if(productionPane&&productionShotPane&&supportsAssets()){
            productionProjectPicker(y+2,false);
            auto row=[&](int id,int rx,int ry,int rw,int rh,bool current){
                const bool hot=hit(id,rx,ry,rw,rh);
                chromeActions.push_back(id);
                if(current||hot||chromeFocus==id)
                    plated(rx,ry,rw,rh,current?studio_chrome::selection:studio_chrome::raised,
                           chromeFocus==id?orange:current?studio_chrome::selectedEdge:rule,4.f);
                else divider(rx,ry,rx+rw);
                if(current)box(rx+1,ry+10,2,32,orange);
            };
            production_desk::shot_ui::draw(x,y+47,rightEdge,H-22,selectedSceneReport(),selectedReadiness(),
                selectedProductionBinding(),productionBindingNotice,productionWorker.running(),productionShot,productionShotScroll,
                {CloseShotReadiness,CheckVideoReadiness,ChooseReviewedInputs,ClearReviewedInputs,ProductionShotPrev,ProductionShotNext,videoShotBase},
                heading,txt,supportRect,divider,plated,button,row);
            Graphics screen(dc);screen.DrawImage(&canvas,0,0,w,h);return;
        }
        if(assetsPane||productionPane){
            const bool detached=productionPane&&!supportsAssets();
            const bool galleryDraft=detached&&currentProject==projects::legacy;
            const bool inlineLook=productionPane&&!sceneInputsPane&&!sceneStyleForm;
            const auto chosen=selectedWorksheet();
            const auto report=selectedSceneReport();
            if(productionPane){
                const auto title=report&&report->ready()?report->title:
                    chosen?fs::path(chosen->name).stem().native():wstring(L"Production");
                eyebrow(x,y+5,contentWidth-188,detached?L"PLANNING":chosen?L"PRODUCTION":L"WORKSPACE");
                txt(x-2,y+27,contentWidth-(detached?190:477),59,title,46,paper,true);
                productionProjectPicker(y+91,true);
                if(!detached&&!productionWorksheets().empty()){
                    button(OpenProductionScript,rightEdge-312,y+20,145,L"Script & audio",!sceneStyleForm&&!productionLengthEdit);
                    button(ProductionAssets,rightEdge-158,y+20,158,L"Project Assets",!sceneStyleForm);
                }
                if(!detached)button(OpenAutoProduction,rightEdge-(productionWorksheets().empty()?150:474),y+20,150,
                    autoWorker.running()&&autoWorker.owner==currentProject?L"Auto producing…":L"Auto produce",
                    workspaceAssetsReady&&!sceneStyleForm&&!productionLengthEdit,true);
                divider(x,y+139,rightEdge);
            }else{
            heading(x-2,y+2,L"Project Assets",46);
            button(CloseAssets,rightEdge-156,y+12,156,returnAssetsToProduction?L"Back to Production":L"Back to Projects",!sceneStyleForm);
            bodyHelp(x,y+64,contentWidth-156,34,L"Import recordings, scripts, and workflow references.");
            divider(x,y+105,rightEdge);
            button(ImportVoiceAsset,x,y+123,160,L"+  Import Voice",!sceneStyleForm,!selectedWorksheet());
            button(ImportScriptAsset,x+171,y+123,163,L"+  Import Script",!sceneStyleForm);
            button(ImportWorkflowAsset,x+346,y+123,184,L"+  Import Workflow",!sceneStyleForm);
            button(StageSavedDraft,x+542,y+123,162,draftStageWorker.running()?L"Staging…":L"Stage saved draft…",
                   !sceneStyleForm&&!draftStageWorker.running());
            if(draftStageResult&&draftStageResult->ready()&&draftStageResult->target.id==currentProject)
                button(CopyProductionDraftPath,x+715,y+123,139,L"Copy draft path",!draftStageWorker.running());
            bodyHelp(x,y+178,contentWidth,26,L"Workflow files stay as references. ODDTAKE does not run them.");
            if(!assetsStatus.empty())txt(x,y+205,contentWidth,37,assetsStatus,15,orange,true,true);
            }
            const int panelW=min(380,max(301,contentWidth*35/100)),panelX=rightEdge-panelW,listRight=panelX-18,listW=listRight-x;
            const int panelY=y+(inlineLook?307:productionPane?147:251),bottom=H-22,inner=panelX+15,innerW=panelW-30;
            const auto worksheets=productionPane?productionWorksheets():vector<size_t>{};
            const int listCount=int(productionPane?worksheets.size():projectAssets.size()),
                      listScroll=productionPane?productionScroll:assetScroll,
                      shownRows=productionPane?productionRows:assetRows,
                      listY=y+(productionPane?307:255), firstRow=listY+27;
            const auto& style=sceneChoice.visual_style;
            const auto* custom=sceneChoice.custom_style?&*sceneChoice.custom_style:nullptr;
            const auto styleNote=!sceneStyleSelectionNotice.empty()?sceneStyleSelectionNotice:
                !sceneStyleLibraryReady?sceneStyleStatus:
                custom?wstring(L"Planning only. ")+wstring(winrt::to_hstring(custom->direction)):
                       wstring(L"Planning only. ")+visual_style::note(style);
            if(productionPane){
                heading(x,y+152,inlineLook?L"Look and output":L"Output settings",25);
                const int gap=10,styleW=inlineLook?200:0,outputX=x+(inlineLook?styleW+gap:0),
                    outputRight=inlineLook?rightEdge:listRight,outputW=outputRight-outputX,
                    count=inlineLook?5:4,col=(outputW-(count-1)*gap)/count,pitch=col+gap,
                    fpsX=outputX+(inlineLook?2:1)*pitch,last=outputX+(count-1)*pitch;
                if(inlineLook){
                    eyebrow(x,y+196,styleW,L"Visual style");
                    button(ChooseVisualStyle,x,y+217,styleW,visual_style::label(style,custom)+L"  \u2304",
                           !sceneWorker.owned_by(currentProject)&&!productionLengthEdit);
                    supportRect(x,y+259,styleW,42,styleNote,12,true);
                }
                eyebrow(outputX,y+196,col,L"Working size");
                eyebrow(fpsX,y+196,col,L"Frame rate");
                eyebrow(fpsX+pitch,y+196,col,L"Quality");
                eyebrow(last,y+196,col,L"Target length");
                const auto& size=production_desk::dimensions(productionOutput);
                const bool adjustable=!sceneStyleForm&&!productionWorker.running()&&!productionLengthEdit;
                button(ProductionResolution,outputX,y+217,col,production_desk::resolutionText(size)+L"  \u2304",adjustable);
                if(inlineLook){
                    eyebrow(outputX+pitch,y+196,col,L"Delivery size");
                    button(ProductionDelivery,outputX+pitch,y+217,col,
                           production_desk::delivery::buttonText(productionOutput.deliverySize,size.width,size.height)+L"  \u2304",adjustable);
                }
                button(ProductionFps,fpsX,y+217,col,L"24 fps (native)  \u2304",adjustable);
                button(ProductionQuality,fpsX+pitch,y+217,col,L"Draft  \u2304",adjustable);
                if(productionLengthEdit){
                    plated(last,y+217,col,36,studio_chrome::field,rule,4.f);
                    productionLengthEditor.place(last+6,y+224,col-12,scale);
                    const int applyAt=last-44;
                    supportRect(outputX,y+265,applyAt-outputX-9,35,productionLengthStatus.empty()?
                                L"Enter whole seconds or minutes:seconds (e.g. 2:30).":productionLengthStatus,13,true);
                    button(ApplyProductionLength,applyAt,y+258,87,L"Set length",true,true);
                    button(CancelProductionLength,applyAt+91,y+258,75,L"Cancel");
                }else{
                    button(ProductionLength,last,y+217,col,production_duration_ui::title(productionTarget,detached)+L"  \u2304",adjustable);
                    const auto timing=report&&report->ready()?optional(production_duration_ui::Timing{report->frames,report->fps}):
                        productionAuthoredTiming;
                    const int split=inlineLook?max(305,outputW*54/100):0;
                    if(inlineLook)supportRect(outputX,y+259,split-12,39,
                        production_desk::delivery::note(productionOutput.deliverySize,size.width,size.height),13,true);
                    const auto timingNote=detached&&!productionTarget?L"Set a planning target, or leave timing open.":
                        production_duration_ui::worksheetNote(productionTarget,timing);
                    supportRect(outputX+split,y+259,outputW-split,18,timingNote,13,true);
                    if(productionTarget&&timing)
                        supportRect(outputX+split,y+277,outputW-split,18,production_duration_ui::budgetNote(*productionTarget),12);
                }
                divider(x,y+301,outputRight);
            }
            eyebrow(x,listY,listW,detached?L"GETTING STARTED":productionPane?L"SCENE WORKSHEETS":L"LOCAL COPIES");
            if(!listCount){
                divider(x,firstRow,listRight);
                if(detached){
                    const bool hasSession=productionScriptDraft&&productionScriptDraft->project==currentProject;
                    txt(x,firstRow+18,listW,32,galleryDraft?L"Good Company":hasSession?L"Your script draft":L"No script yet",24,paper,true);
                    supportRect(x,firstRow+54,listW,52,galleryDraft?
                        L"Review the built-in cut's recorded lines, or write a separate draft.":
                        hasSession?L"Your draft is ready to read. Next: add voice recordings in a saved project.":
                                   L"Write a short brief to create a draft. No saved project required.",16,true);

                }else if(productionPane){
                    txt(x,firstRow+18,listW,32,workspaceAssetsReady?L"No scene worksheet imported":L"Project assets unavailable",24,paper,true);
                    supportRect(x,firstRow+53,listW,45,workspaceAssetsReady?
                        L"Start with a worksheet JSON. Add its script and dry WAVs in Project Assets.":
                        L"Open Project Assets to check the local project folder.",16,true);
                    if(!productionWorksheetNotice.empty())
                        txt(x,firstRow+107,listW,50,productionWorksheetNotice,14,orange,true,true);
                }else{
                    txt(x,firstRow+18,listW,32,L"No imported assets yet",24,paper,true);
                    supportRect(x,firstRow+53,listW,52,L"Use an import button to add the first file to this project.",16,true);
                }
            }
            for(int i=listScroll;i<min(listCount,listScroll+shownRows);++i){
                const auto& item=projectAssets[productionPane?worksheets[size_t(i)]:size_t(i)];
                const int top=firstRow+(i-listScroll)*45;
                const bool workflow=item.stored_path.extension()==L".json",checked=chosen==&item;
                const int id=sceneWorksheetBase+i-listScroll;
                const bool enabled=workflow&&!sceneStyleForm&&!productionLengthEdit&&!sceneWorker.owned_by(currentProject);
                const bool over=enabled&&hit(id,x,top,listW,43);
                if(enabled)chromeActions.push_back(id);
                if(checked||over||chromeFocus==id)plated(x,top,listW,43,checked?studio_chrome::selection:studio_chrome::raised,
                                                         chromeFocus==id?orange:checked?studio_chrome::selectedEdge:rule,4.f);
                else divider(x,top,listRight);
                if(checked)box(x+1,top+8,2,27,orange);
                txt(x+9,top+4,listW-161,22,item.name,17,paper,true);
                supportRect(x+9,top+23,listW-161,17,to_wstring((item.bytes+1023)/1024)+L" KB   /   Stored in project",13);
                supportRect(listRight-151,top+11,144,24,checked?L"SELECTED":workflow?L"Workflow JSON":item.kind,13,false,true);
            }
            if(listCount>shownRows){
                const int paging=firstRow+shownRows*45+8;
                button(productionPane?WorksheetPrev:AssetBack,listRight-95,paging,42,L"<",listScroll>0);
                button(productionPane?WorksheetNext:AssetForward,listRight-42,paging,42,L">",listScroll+shownRows<listCount);
            }
            if(productionPane&&listCount){
                const int visibleRows=max(1,min(shownRows,listCount-listScroll));
                const int gap=listCount>shownRows?54:22;
                const int cardY=firstRow+visibleRows*45+gap,cardW=listW,padX=x+14,cardBottom=min(bottom,cardY+150);
                plated(x,cardY,cardW,cardBottom-cardY,studio_chrome::surface,rule,5.f);
                const bool matching=report&&report->ready()&&report->visual_style==sceneChoice.visual_style;
                const auto checked=selectedReadiness();
                const bool working=productionWorker.running(),creating=productionCreate.running(),ownCreate=thisCreateScene();
                const auto prerequisite=createPrerequisite();
                const bool idle=!working&&!creating&&!draftPreviewWorker.running()&&!sceneWorker.running()&&
                                !sceneStyleForm&&!sceneInputsPane&&!productionLengthEdit;
                wstring message=prerequisite.empty()?L"Ready to create draft shots. Each candidate will still need review.":prerequisite;
                const auto& job=productionCreate.event();
                using CreateState=production_desk::creation::Event::State;
                wstring title=L"Video readiness";
                if(creating){
                    title=L"Creating draft shots";
                    message=ownCreate?(!job.detail.empty()?job.detail:job.phase.empty()?L"Rechecking reviewed inputs.":job.phase):
                                      L"A video job is still running in another scene. You can keep working here.";
                }else if(working)message=L"Checking the scene receipt, input files and selected output settings.";
                else if(checked){
                    if(!checked->issue.empty())message=checked->issue;
                    else if(checked->blocked()&&checked->sceneBlocker.empty())message=to_wstring(checked->blocked())+L" of "+
                        to_wstring(checked->slotCount)+L" shots need inputs. Review shots to see what’s missing.";
                }else if(ownCreate&&job.state!=CreateState::none){
                    title=job.state==CreateState::needsReview?L"Draft shots need review":
                          job.state==CreateState::blocked?L"Create video blocked":L"Create video did not finish";
                    message=job.detail;
                }
                if(ownCreate&&!productionCreateNotice.empty())message=productionCreateNotice;
                txt(padX,cardY+12,cardW-28,28,title,22,paper,true);
                supportRect(padX,cardY+46,cardW-28,max(30,cardBottom-cardY-100),message,14,true);
                button(StartCreateVideo,padX,cardBottom-47,129,creating?L"Creating…":L"Create video",
                       idle&&prerequisite.empty(),prerequisite.empty());
                button(CheckVideoReadiness,padX+139,cardBottom-47,174,working?L"Checking…":L"Check video readiness",
                       matching&&idle,!prerequisite.empty()&&(!checked||checked->shots.empty()));
                if(checked&&!checked->shots.empty()&&!creating)
                    button(OpenShotReadiness,padX+323,cardBottom-47,112,L"Review shots",idle,!prerequisite.empty());
                if(creating||ownCreate)
                    button(OpenCreateQueue,padX+((checked&&!checked->shots.empty()&&!creating)?445:323),cardBottom-47,116,
                           L"View queue",!sceneStyleForm&&!productionLengthEdit,creating);
            }
            if(detached||(inlineLook&&!listCount)){
                const bool hasSession=productionScriptDraft&&productionScriptDraft->project==currentProject;
                plated(panelX,panelY,panelW,227,studio_chrome::surface,rule,5.f);
                eyebrow(inner,panelY+13,innerW,L"NEXT STEP");
                auto railAction=[&](int id,int at,const wchar_t* text,RailMark mark,bool primary){
                    const int top=panelY+39+at*50;
                    const bool hot=hit(id,inner,top,innerW,46);
                    if(!guardProjects)chromeActions.push_back(id);
                    railEntry(g,RectF(float(inner),float(top),float(innerW),46.f),text,mark,
                              {true,hot,chromePressed==id,chromeFocus==id,primary},scale);
                };
                if(detached&&!sceneStyleForm&&!productionLengthEdit){
                    if(galleryDraft){
                        railAction(OpenProductionScript,0,L"Script & audio",RailMark::production,true);
                        railAction(ProductionStartWrite,1,L"Start with a script",RailMark::dialogue,false);
                    }else if(hasSession){
                        railAction(OpenProductionScript,0,L"Script & audio",RailMark::production,true);
                        railAction(ProductionStartWrite,1,untitledWritingRoute?L"Return to script draft":L"Start with a script",RailMark::dialogue,false);
                        railAction(OpenSavedSessionDraft,2,L"Open saved draft",RailMark::folder,false);
                    }else{
                        railAction(ProductionStartWrite,0,L"Start with a script",RailMark::dialogue,true);
                        railAction(OpenSavedSessionDraft,1,L"Open saved draft",RailMark::folder,false);
                        railAction(OpenProductionScript,2,L"Script & audio",RailMark::production,false);
                    }
                }else if(!detached){
                    if(workspaceAssetsReady&&canSwitchProductionProject()){
                        if(hasSession){
                            railAction(OpenProductionScript,0,L"Script & audio",RailMark::dialogue,true);
                            railAction(ProductionStartImport,1,L"Import worksheet",RailMark::folder,false);
                        }else{
                            railAction(ProductionStartImport,0,L"Import worksheet",RailMark::folder,true);
                            railAction(OpenProductionScript,1,L"Script & audio",RailMark::dialogue,false);
                        }
                        railAction(ProductionAssets,2,L"Project Assets",RailMark::folder,false);
                    }else if(!workspaceAssetsReady&&!sceneStyleForm&&!productionLengthEdit){
                        railAction(ProductionAssets,0,L"Project Assets",RailMark::folder,true);
                    }
                }
                if(!productionScriptNotice.empty()&&detached)
                    supportRect(x,firstRow+113,listW,46,productionScriptNotice,14,true);
                Graphics screen(dc);screen.DrawImage(&canvas,0,0,w,h);return;
            }
            const int rightBottom=productionPane?min(bottom,panelY+411):bottom;
            plated(panelX,panelY,panelW,rightBottom-panelY,studio_chrome::surface,rule,5.f);
            eyebrow(inner,panelY+13,innerW,sceneStyleForm?L"PROJECT STYLE":L"REVIEW PACKAGE");
            heading(inner,panelY+29,sceneStyleForm?L"New visual style":sceneInputsPane?L"Scene inputs":L"Scene preparation",27);
            if(sceneStyleForm){
                supportRect(inner,panelY+70,innerW,46,L"Describe shapes and materials, lighting and colors, then texture and detail.",14,true);
                txt(inner,panelY+124,innerW,22,L"Style name",14,paper,true);
                plated(inner,panelY+149,innerW,30,studio_chrome::field,rule,3.f);
                txt(inner,panelY+193,innerW,22,L"Art direction",14,paper,true);
                plated(inner,panelY+218,innerW,103,studio_chrome::field,rule,3.f);
                sceneStyleEditor.place(inner+7,panelY+152,innerW-13,panelY+224,92,scale);
                const auto keepDraft=editorText(sceneStyleEditor.field(1)).empty();
                button(StyleExample,inner,panelY+335,111,L"Use example",keepDraft);
                button(CancelVisualStyle,rightEdge-161,panelY+335,63,L"Cancel");
                button(SaveVisualStyle,rightEdge-93,panelY+335,78,L"Save style",true,true);
                if(!sceneStyleStatus.empty())supportRect(inner,panelY+375,innerW,26,sceneStyleStatus,12,true);
            }else if(sceneInputsPane){
                button(CloseSceneInputs,rightEdge-99,panelY+15,85,L"Done");
                supportRect(inner,panelY+65,innerW,36,L"Check these files, then select Prepare scene.",14,true);
                for(int i=sceneInputScroll;i<min(int(sceneBindings.size()),sceneInputScroll+sceneInputRows);i++){
                    const auto& binding=sceneBindings[size_t(i)];
                    const int top=panelY+105+(i-sceneInputScroll)*49;
                    divider(inner,top,rightEdge-15);
                    txt(inner,top+5,innerW-78,21,binding.label,15,paper,true);
                    supportRect(inner,top+25,innerW-78,17,inputLabel(binding),12);
                    button(sceneInputBase+i-sceneInputScroll,rightEdge-82,top+6,67,L"Choose");
                }
                button(SceneInputsPrepare,inner,panelY+354,150,L"Prepare scene",
                       chosen&&!sceneWorker.running()&&!productionLengthEdit,true);
                if(int(sceneBindings.size())>sceneInputRows){
                    button(SceneInputsBack,rightEdge-105,panelY+354,39,L"<",sceneInputScroll>0);
                    button(SceneInputsNext,rightEdge-58,panelY+354,39,L">",sceneInputScroll+sceneInputRows<int(sceneBindings.size()));
                }
            }else{
                if(chosen)txt(inner,panelY+67,innerW,25,chosen->name,16,paper,true);
                else supportRect(inner,panelY+67,innerW,25,L"Select a worksheet from the list to prepare it.",14);
                if(!inlineLook){
                    txt(inner,panelY+107,86,24,L"Visual Style",14,paper,true);
                    button(ChooseVisualStyle,inner+90,panelY+95,innerW-90,visual_style::label(style,custom)+L"  \u2304",
                           !sceneWorker.owned_by(currentProject)&&!productionLengthEdit);
                    supportRect(inner,panelY+136,innerW,41,styleNote,13,true);
                }
                const int detailsY=panelY-(inlineLook?82:0);
                button(PrepareAssets,inner,detailsY+177,138,L"Prepare scene",chosen&&!sceneWorker.running()&&!productionLengthEdit,
                       !productionPane||!(report&&report->ready()&&report->visual_style==sceneChoice.visual_style));
                if(chosen)button(SceneInputs,inner+148,detailsY+177,90,L"Inputs",!sceneWorker.owned_by(currentProject)&&!productionLengthEdit);
                divider(inner,detailsY+229,rightEdge-15);
                if(sceneWorker.owned_by(currentProject)){
                    txt(inner,detailsY+240,innerW,23,L"Preparing the scene",16,paper,true);
                    supportRect(inner,detailsY+268,innerW,55,L"Checking the worksheet, script and dry voice tracks. No video or playback starts.",14,true);
                }else if(!sceneNotice.empty()){
                    txt(inner,detailsY+240,innerW,rightBottom-detailsY-248,sceneNotice,15,orange,true,true);
                }else if(report&&report->ready()){
                    txt(inner,detailsY+238,innerW,28,L"Prepared: "+report->title,17,paper,true);
                    supportRect(inner,detailsY+266,innerW,22,L"Planned style: "+wstring(winrt::to_hstring(report->visual_label)),14);
                    wchar_t duration[64]{};swprintf_s(duration,L"%.2f seconds · %llu fps",double(report->samples)/24000.0,
                                                    static_cast<unsigned long long>(report->fps));
                    supportRect(inner,detailsY+291,innerW,25,wstring(duration)+L" · "+to_wstring(report->frames)+L" frames",14,true);
                    supportRect(inner,detailsY+315,innerW,22,to_wstring(report->shots)+L" shots · "+to_wstring(report->cues)+
                                L" spoken cues · "+to_wstring(report->voices)+L" dry tracks",14,true);
                    button(CopyScenePath,inner,detailsY+348,142,L"Copy folder path");
                }else if(report){
                    txt(inner,detailsY+239,innerW,26,L"Not prepared",16,orange,true);
                    txt(inner,detailsY+269,innerW,66,report->issue,14,paper,false,true);
                    supportRect(inner,detailsY+337,innerW,56,L"Import the worksheet's Script TXT and dry WAVs, or choose Inputs to bind the files.",13,true);
                }else if(sceneWorker.running()){
                    supportRect(inner,detailsY+240,innerW,62,L"Preparation is still running in another project.",14,true);
                }else bodyHelp(inner,detailsY+242,innerW,82,
                    L"Choose a look. Preparing won\u2019t render video or change your files, cast, or cut.");
            }
            Graphics screen(dc);screen.DrawImage(&canvas,0,0,w,h);return;
        }

        if(creatingProject){
            const int fw=contentWidth*63/100;
            plated(x,y,fw,358,studio_chrome::rail,rule,7.f);
            const int fx=x+26,fy=y+20,formWidth=fw-52;
            heading(fx-2,fy+8,L"New project",46);
            supportRect(fx,fy+66,formWidth,34,L"Projects begin with no cast, dialogue or media.",16,true);
            txt(fx,fy+102,formWidth,24,L"Project name",16,paper,true);
            box(fx,fy+127,formWidth,39,active);placeEditors(fx,fy+31,formWidth,scale);
            button(SaveProject,fx,fy+190,158,L"Create project",true,true);
            button(CancelProject,fx+170,fy+190,100,L"Cancel");
            if(!projectStatus.empty())txt(fx,fy+242,formWidth,52,projectStatus,15,orange,true,true);
            Graphics screen(dc);screen.DrawImage(&canvas,0,0,w,h);return;
        }

        const bool opened=!currentProject.empty(),legacy=currentProject==projects::legacy;
        const int stageHeight=274, stageTextWidth=contentWidth*(legacy&&projectArt?39:64)/100-39;
        workspace_chrome::stage(g,RectF(float(x),float(y),float(contentWidth),float(stageHeight)),
                                legacy?projectArt.get():nullptr,scale);
        eyebrow(x+25,y+22,stageTextWidth,opened?L"PICK UP WHERE YOU LEFT OFF":L"NEW WORKSPACE");
        const auto title=opened?projectName:wstring(L"Start a production");
        txt(x+23,y+52,stageTextWidth,108,title,opened&&title.size()>24?38:55,paper,true,true);
        bodyHelp(x+26,y+164,stageTextWidth,46,opened?
            (legacy?L"Explore the built-in sample or open your own project.":L"Resume your current project or start a new one."):
            L"Create or open a project to keep your film and assets together.");
        if(opened){
            button(ReturnToProject,x+25,y+219,151,L"Resume project",true,true);
            button(BeginProject,x+188,y+219,136,L"+  New project",projectIndex.available);
        }else button(BeginProject,x+25,y+219,158,L"+  New project",projectIndex.available,true);
        if(legacy&&projectArt){
            plated(rightEdge-149,y+236,130,24,workspace_palette::translucent(workspace_palette::canvas,0xdd),0,4.f);
            txt(rightEdge-140,y+242,119,18,L"SCENE REFERENCE",11,paper,true);
        }

        const int split=x+(contentWidth-30)*61/100;
        const int stack=split+30,stackWidth=rightEdge-stack;
        const int section=y+300;
        divider(x,section,split);
        divider(stack,section,rightEdge);
        txt(x,section+14,split-x-193,39,L"Local projects",29,paper,true);
        button(OpenProjectFile,split-175,section+11,175,L"Open project file…",projectIndex.available);
        txt(stack,section+14,stackWidth,39,opened?L"In this project":L"Build it here",29,paper,true);

        const auto count=int(projectIndex.entries.size())+1;
        // Last selected appears first (the persisted active project). The
        // remaining manifests are ordered by registration, never by fake dates.
        vector<int> order;
        int currentRow=-1;
        if(legacy)currentRow=0;
        else for(int i=1;i<count;++i)if(projectIndex.entries[size_t(i-1)].id==currentProject)currentRow=i;
        if(currentRow>=0)order.push_back(currentRow);
        for(int i=count-1;i>=1;--i)if(i!=currentRow)order.push_back(i);
        if(!legacy)order.push_back(0);
        projectScroll=clamp(projectScroll,0,((count-1)/projectRows)*projectRows);
        const int shownEnd=min(count,projectScroll+projectRows);
        const int rowStart=section+59;
        for(int i=projectScroll;i<shownEnd;++i){
            const int slot=order[size_t(i)],id=projectRowBase+slot;
            const auto* entry=slot?&projectIndex.entries[size_t(slot-1)]:nullptr;
            const bool current=slot==currentRow;
            const int top=rowStart+(i-projectScroll)*40,rowW=split-x;
            const bool over=hit(id,x,top,rowW,38);
            chromeActions.push_back(id);
            const bool focused=chromeFocus==id;
            if(current||over||focused)plated(x,top,rowW,38,
                chromePressed==id?studio_chrome::surface:current?studio_chrome::selection:studio_chrome::surface,
                focused?orange:current?studio_chrome::selectedEdge:studio_chrome::edgeHot,5.f);
            else divider(x,top,split);
            workspace_chrome::railIcon(g,workspace_chrome::RailMark::folder,float(x+10),float(top+10),
                current?orange:muted,scale);
            txt(x+40,top+10,rowW-151,24,entry?entry->name:projects::legacyName,17,paper,true);
            if(current)txt(split-100,top+11,93,22,L"ACTIVE",11,orange,true);
            else supportRect(split-100,top+11,93,22,entry?L"LOCAL PROJECT":L"BUILT-IN GALLERY",11,false,true);
        }
        if(!projectStatus.empty()){
            txt(x,rowStart+min(6,shownEnd-projectScroll)*40+5,split-x-101,41,
                projectStatus,15,orange,true,true);
        }else if(count==1){
            supportRect(x+1,rowStart+51,split-x-1,39,L"Create a named project or open an existing project.json.",15,true);
        }
        if(count>projectRows){
            const int pagesY=rowStart+246;
            if(projectStatus.empty())supportRect(x+1,pagesY+9,split-x-113,28,
                to_wstring(projectScroll+1)+L"\u2013"+to_wstring(shownEnd)+L" of "+to_wstring(count),15);
            button(ProjectBack,split-95,pagesY,42,L"<",projectScroll>0);
            button(ProjectForward,split-42,pagesY,42,L">",shownEnd<count);
        }

        const int castSize=castCount()-firstCast();
        auto quantity=[](int n,const wchar_t* singular,const wchar_t* plural){return to_wstring(n)+L" "+(n==1?singular:plural);};
        const wstring castDetail=opened?(castSize?quantity(castSize,L"character",L"characters"):L"No characters yet"):
                                       L"Organize characters and their voices";
        const wstring dialogueDetail=opened?(!cues.empty()?quantity(cueCount(),L"recorded line",L"recorded lines"):
                                                               L"No recorded lines yet"):L"Keep the conversation in one place";
        const wstring assetDetail=!opened?L"Keep local copies of reference files":
            (legacy?L"Available in named projects":!workspaceAssetsReady?L"Asset list unavailable":
            projectAssets.empty()?L"No imported files yet":quantity(int(projectAssets.size()),L"imported file",L"imported files"));
        const std::pair<const wchar_t*,wstring> roles[]={{L"Cast",castDetail},{L"Dialogue",dialogueDetail},{L"Assets",assetDetail}};
        for(int i=0;i<3;i++){
            const int top=rowStart+i*54;
            divider(stack,top,rightEdge);
            txt(stack,top+6,stackWidth,22,roles[i].first,18,paper,true);
            supportRect(stack,top+27,stackWidth-(i==2&&supportsAssets()?129:0),22,roles[i].second,15);
            if(i==2&&supportsAssets())button(OpenAssets,rightEdge-118,top+10,118,L"Open Assets");
        }
        divider(stack,rowStart+162,rightEdge);
        Graphics screen(dc);screen.DrawImage(&canvas,0,0,w,h);return;
    }

    if(!tab){
        const auto c=caststudio::Geometry::make(W,H);
        x=c.x;y=c.y;right=min(c.right,W-18);width=right-x;
        // The workflow navigation above this roster belongs to the shell.
        label(26,390,L"PROJECT CAST",12,muted,true);
        const int start=castPageStart(castScroll),end=min(castCount(),start+castRows);
        for(int a=start;a<end;a++){
            const int top=414+(a-start)*54;
            const int id=castRowId(a);
            const bool rosterEnabled=!castArchivePane&&pendingCastRemoval.empty();
            const bool over=rosterEnabled&&hit(id,17,top,185,48),selectedActor=actor==a;
            if(!guardProjects&&rosterEnabled)chromeActions.push_back(id);
            if(selectedActor||over)plated(17,top,185,48,selectedActor?studio_chrome::selection:studio_chrome::raised,
                                          selectedActor?studio_chrome::selectedEdge:rule,4.f);
            if(chromeFocus==id)studio_chrome::outline(g,RectF(17.f,float(top),185.f,48.f),4,
                                                      studio_chrome::hairline(scale),orange);
            const auto name=actorName(a);
            if(a<2&&still[a]){
                const int sx=preview.rebuilt?(a?224:246):(a?220:198);
                const int sy=preview.rebuilt?(a?74:48):18,side=preview.rebuilt?250:200;
                g.DrawImage(still[a].get(),Rect(25,top+8,32,32),sx,sy,side,side,UnitPixel);
            }else{
                box(25,top+8,32,32,studio_chrome::field);
                write(25,top+8,32,32,actorInitial(name),18,paper,true,1);
            }
            write(65,top,129,48,name,16,paper,selectedActor);
        }
        if(castCount()-firstCast()>castRows&&!castArchivePane&&pendingCastRemoval.empty()){
            constexpr int pagerY=414+castRows*54+7;
            button(ScrollCastUp,17,pagerY,54,L"Prev",start>firstCast());
            write(71,pagerY,77,36,to_wstring(start-firstCast()+1)+L"\u2013"+to_wstring(end-firstCast())+
                  L" / "+to_wstring(castCount()-firstCast()),13,muted,false,1);
            button(ScrollCastDown,148,pagerY,54,L"Next",end<castCount());
        }
        if(designer&&castLibrary.available)button(NewCharacter,17,741,185,L"+ New character");
        const auto drawCast=[&](){Graphics screen(dc);screen.DrawImage(&canvas,0,0,w,h);};
        Bitmap* reference=hasActor()?(actor<2?still[actor].get():activeSheet.get()):nullptr;
        if(creatingCharacter){
            heading(x-2,y+5,L"New character",42);
            button(CancelCharacter,right-96,y+7,96,L"Cancel");
            label(x,y+64,L"Character name",15,paper,true);
            box(x,y+99,width,35,studio_chrome::field);placeEditors(x,y,width,scale);
            label(x,y+155,L"CHARACTER SHEET  /  OPTIONAL",12,orange,true);
            button(PickSheet,x,y+180,164,sheetPreview?L"Change sheet...":L"Choose sheet...");
            if(sheetPreview)button(ClearSheet,x+175,y+180,96,L"Remove");
            imageFit(sheetPreview.get(),x,y+230,width,275);
            studio_chrome::outline(g,RectF(float(x),float(y+230),float(width),275.f),3.f,studio_chrome::hairline(scale),rule);
            if(!sheetPreview)label(x+18,y+361,L"No sheet selected",18,muted);
            bodyHelp(x,y+515,width,27,L"Use a PNG or JPEG as the character's visual reference.");
            button(CreateCharacter,x,y+550,206,L"Create & design voice",true,true);
            if(!guardProjects&&!castStatus.empty())label(x,y+597,castStatus,14,orange);
            drawGuard();drawCast();return;
        }
        if(designer){
            const auto* chosen=selectedVoice();
            const auto* current=voices.active(actorKey(actor));
            const auto& rows=voices.character(actorKey(actor)).profiles;
            const auto baseVoice=actor<2?L"Established voice":L"No voice selected";
            const bool alreadyDefault=chosen?(current&&current->id==chosen->id):!current;
            const bool busy=provider.running(),loop=voicePreview.running();
            const bool anyDraft=!draftSamples.empty(),fileDraft=anyDraft&&!draftPath.empty();
            const auto loadedSource=voiceSource(chosen);
            const auto playSource=voiceSource(chosen,true);
            const bool sourceReady=loop||playSource.available();
            const bool canPlay=loop||(!busy&&(anyDraft||sourceReady));
            const bool showDraft=anyDraft&&(!loop||playingDraft);
            Bitmap* art=reference;
            if(actor<2){
                if(!studioArtTried[actor]){
                    studioArtTried[actor]=true;
                    try{studioArt[actor]=caststudio::heroArt(actor);}catch(...){}
                }
                if(studioArt[actor])art=studioArt[actor].get();
            }
            caststudio::hero(g,RectF(float(x),float(y),float(width),float(c.hero)),art,actor,
                             actor<2&&studioArt[actor]!=nullptr,scale);
            const int titleSize=c.hero>242?74:69;
            heading(x+21,y+12,L"VOICE",titleSize);
            heading(x+21,y+titleSize-1,L"DESIGNER",titleSize);
            box(x+24,y+titleSize*2+10,23,2,orange);
            label(x+55,y+titleSize*2-2,shortened(actorName(actor),28),19,paper,true);
            button(CloseVoice,right-128,y+12,116,L"Back to Cast");

            const int savedY=c.saved;
            label(x,savedY+2,L"PREVIEW DEFAULT",10,muted,true);
            label(x,savedY+15,shortened(current?current->name:baseVoice,22),15,paper,true);
            const int savedControls=alreadyDefault?right-192:right-128-104-42-42-12;
            const int selectedX=min(x+255,savedControls-154);
            if(!alreadyDefault){
                label(selectedX,savedY+2,L"SELECTED VOICE",10,muted,true);
                label(selectedX,savedY+15,shortened(chosen?chosen->name:baseVoice,22),15,paper,true);
            }
            if(!rows.empty()){
                button(VoicePrev,savedControls,savedY,36,L"<");
                button(VoiceNext,savedControls+43,savedY,36,L">");
            }
            if(anyDraft&&playSource.kind!=VoiceSource::Kind::Missing)
                button(PlayVoice,alreadyDefault?right-102:right-239,savedY,102,L"Loop voice",!loop&&!busy&&sourceReady);
            if(!alreadyDefault)button(SetVoice,right-128,savedY,128,L"Use as default",voices.ready(actorKey(actor))&&!busy);

            const int ts=c.transport;
            plated(x,ts,width,66,studio_chrome::raised,rule,4.f);
            const int sourceInset=x+13;
            const auto sourceType=showDraft?(fileDraft?L"LOADED AUDITION":L"READ-ONLY VOICE"):
                playSource.kind==VoiceSource::Kind::SelectedSaved?L"SELECTED VOICE":L"CURRENT VOICE";
            const auto sourceName=showDraft?(fileDraft?draftPath.filename().native():readOnlyVoiceName):playSource.name();
            label(sourceInset,ts+8,sourceType,10,muted,true);
            label(sourceInset,ts+22,shortened(sourceName,30),14,paper,true);
            if(showDraft)supportRect(sourceInset,ts+43,228,17,L"24 kHz mono   /   "+timecode(int(draftSamples.size())),12);
            else supportRect(sourceInset,ts+43,228,17,sourceReady?L"No description or words needed.":
                playSource.profile?L"Recording missing. Load a WAV.":L"Load a WAV for this character.",12);
            const int playX=right-119,loadX=playX-106,testX=loadX-151;
            const bool playHot=canPlay&&hit(PlayDraft,playX,ts+15,106,36);
            if(canPlay&&!guardProjects)chromeActions.push_back(PlayDraft);
            caststudio::play(g,RectF(float(playX),float(ts+15),106.f,36.f),loop,
                {canPlay,playHot,chromePressed==PlayDraft,chromeFocus==PlayDraft,false},scale);
            button(ImportVoice,loadX,ts+15,98,L"Load WAV");
            if(loadedSource.kind!=VoiceSource::Kind::Missing)
                button(LoadTestVoice,testX,ts+15,142,
                       loadedSource.kind==VoiceSource::Kind::SelectedSaved?L"Load saved clip":L"Load current voice",
                       canLoadTestVoice()&&loadedSource.available());
            const int waveX=x+250,waveW=max(10,testX-waveX-17);
            if(showDraft)draftWave.draw(g,RectF(float(waveX),float(ts+15),float(waveW),35.f),draftSamples,draftRevision);
            if(loop){
                box(waveX,ts+55,waveW,3,rule);
                box(waveX,ts+55,int(double(waveW)*voicePreview.peak()/voiceeq::fullScale),3,orange);
            }
            if(!guardProjects){
                const wstring useful=audioError?L"Windows audio output is unavailable. Try Play loop again.":
                    (loop?L"":voiceStatus);
                if(!useful.empty()){
                    if(audioError)label(x,ts+69,shortened(useful,115),13,orange);
                    else supportRect(x,ts+69,width,20,useful,13);
                }
            }

            const int panelH=max(12,c.bottom-c.panels);
            plated(x,c.panels,c.genW,panelH,studio_chrome::surface,rule,4.f);
            plated(c.fxX,c.panels,c.fxW,panelH,voiceeq::ui::surface,rule,4.f);
            const int form=x+13,inner=c.genW-26;
            const auto voiceEntry=c.voiceRow();
            const int cueX=form+voiceEntry.name+voiceEntry.words+20,intensityX=form+inner-85;
            heading(form,c.genHeader,L"Direction & audition",23);
            if(!engineReady)support(x+c.genW-165,c.genHeader+8,L"Local engine unavailable",11);
            label(form,c.fieldLabels,L"Profile name",12,paper,true);
            label(form+voiceEntry.name+10,c.fieldLabels,L"Audition words",12,paper,true);
            label(cueX,c.fieldLabels,L"Line delivery",12,paper,true);
            support(cueX+91,c.fieldLabels+1,L"Next take",10);
            plated(form,c.fieldTop,voiceEntry.name,29,studio_chrome::field,rule,3.f);
            plated(form+voiceEntry.name+10,c.fieldTop,voiceEntry.words,29,studio_chrome::field,rule,3.f);
            label(form,c.promptLabel,L"Describe the voice",12,paper,true);
            if(voiceLine.value().cue)label(intensityX-62,c.promptLabel,L"Intensity",11,muted);
            if(!guardProjects)voiceLine.place(cueX,c.fieldTop,voiceEntry.preset,intensityX,c.promptLabel-7,85,scale,engineReady&&!busy);
            else voiceLine.hide();
            plated(form,c.promptTop,inner,49,studio_chrome::field,rule,3.f);
            placeEditors(x,y,width,scale,&c);
            label(form,c.deliveryHead,L"DELIVERY",10,muted,true);
            support(x+c.genW-147,c.deliveryHead,L"Next generated take",11);
            const auto directions=voiceDelivery.values();
            const int col=inner/int(voice::delivery::axes.size());
            for(size_t i=0;i<voice::delivery::axes.size();++i){
                const int left=form+int(i)*col;
                label(left,c.deliveryLabel,voice::delivery::axes[i].name,12,muted);
                label(left,c.deliveryValue,voice::delivery::direction(i,directions[i]).name,12,directions[i]?orange:paper,true);
            }
            if(!guardProjects){
                voiceDelivery.place(form,c.deliveryTracks,inner+14,scale,engineReady&&!busy);
                button(GenerateVoice,form,c.actions,155,busy?L"Generating...":L"Generate audition",engineReady&&!busy);
                button(SaveVoice,form+166,c.actions,116,L"Save profile",voices.ready(actorKey(actor))&&fileDraft&&!busy,fileDraft);
                if(chosen&&!chosen->description.empty())button(UseSavedDescription,form+292,c.actions,151,L"Use saved description",canUseSavedDescription(chosen));
            }else voiceDelivery.hide();

            const int fx=c.fxX+13,floor=c.fxX+c.fxW-13;
            heading(fx,c.genHeader,L"Live EQ & level",23);
            voiceEqGraph.layout(RectF(float(fx),float(c.fxGraph),float(floor-fx),float(c.fxGraphHeight)),scale,!guardProjects);
            voiceEqGraph.draw(g,voiceEq);
            if(!guardProjects)supportRect(fx,c.fxGraph-15,floor-fx,14,voiceEqGraph.caption(voiceEq),11);
            const auto vals=voiceeq::ui::Controls::values(voiceEq);
            for(size_t i=0;i<vals.size();++i){
                const int row=c.fxRows+int(i)*c.fxStep;
                if(i||guardProjects)label(fx,row+2,i==4?L"Level":voiceeq::ui::labels[i],13,paper);
                const auto val=voiceeq::ui::Controls::valueText(i,vals[i]);
                supportRect(floor-60,row,58,19,val,12,false,false,true);
            }
            if(!guardProjects){
                voiceEqControls.place(fx+72,c.fxRows,floor-fx-141,c.fxStep,floor-105,c.genHeader-1,
                                      floor-80,c.actions+4,scale,true,voiceEq);
                support(fx,c.actions+9,voiceeq::ui::Controls::guide(voiceEq),11);
            }else voiceEqControls.hide();
            drawGuard();drawCast();return;
        }
        if(!pendingCastRemoval.empty()){
            const auto candidate=find_if(castLibrary.members.begin(),castLibrary.members.end(),[](const auto& m){return m.id==pendingCastRemoval;});
            const int panelW=min(width,640),cardY=y+124;
            chromeActions.clear(); // Tab/F6 cycle Keep and Remove only while reviewing.
            label(x,y+14,L"CAST  /  REMOVE CHARACTER",11,orange,true);
            heading(x-2,y+34,L"Remove from Cast?",42);
            plated(x,cardY,panelW,185,studio_chrome::surface,rule,4.f);
            workspace_chrome::type(g,RectF(float(x+17),float(cardY+14),float(panelW-34),34.f),
                                   candidate==castLibrary.members.end()?L"This character":candidate->name,24.f,paper,true);
            supportRect(x+17,cardY+57,panelW-34,43,
                L"Hide the character from this project's Cast. Their sheet, voices, and earlier scenes are kept.",15,true);
            supportRect(x+17,cardY+105,panelW-34,22,L"You can bring them back from Archived cast.",14);
            button(CancelCastRemoval,x+17,cardY+137,136,L"Keep character");
            button(ConfirmCastRemoval,x+165,cardY+137,149,L"Remove from Cast",candidate!=castLibrary.members.end(),true);
            if(!castArchiveStatus.empty())supportRect(x,cardY+197,panelW,30,castArchiveStatus,14,true);
            drawCast();return;
        }
        if(castArchivePane){
            const auto& archived=castLibrary.archived();
            heading(x-2,y+4,L"Archived cast",42);
            support(x,y+58,L"Restore a character to this project without re-importing their media.",15);
            button(CloseCastArchive,right-135,y+12,135,L"Back to Cast");
            const int panelY=y+103,shown=min(castArchiveRows,int(archived.size())-castArchiveScroll);
            if(archived.empty()){
                plated(x,panelY,width,112,studio_chrome::surface,rule,4.f);
                label(x+17,panelY+20,L"No archived characters",22,paper,true);
                supportRect(x+17,panelY+63,width-34,27,L"Characters removed from this project appear here.",15);
            }else{
                plated(x,panelY,width,49+shown*54,studio_chrome::surface,rule,4.f);
                label(x+17,panelY+16,L"CHARACTER",11,muted,true);
                const auto counter=to_wstring(castArchiveScroll+1)+L"\u2013"+to_wstring(castArchiveScroll+shown)+
                    L" of "+to_wstring(archived.size());
                write(right-250,panelY+9,122,36,counter,14,muted,false,1);
                if(int(archived.size())>castArchiveRows){
                    button(CastArchiveBack,right-111,panelY+9,37,L"<",castArchiveScroll>0);
                    button(CastArchiveNext,right-67,panelY+9,37,L">",castArchiveScroll+shown<int(archived.size()));
                }
                for(int row=0;row<shown;++row){
                    const auto& member=archived[size_t(castArchiveScroll+row)];
                    const int top=panelY+47+row*54;
                    box(x+17,top,width-34,1,rule);
                    workspace_chrome::type(g,RectF(float(x+17),float(top+7),float(width-166),33.f),member.name,17.f,paper,true);
                    button(castRestoreBase+row,right-118,top+10,100,L"Restore");
                }
            }
            if(!castArchiveStatus.empty())supportRect(x,panelY+(archived.empty()?121:61+shown*54),width,26,castArchiveStatus,14,true);
            drawCast();return;
        }
        heading(x-2,y+4,L"Cast",42);
        bodyHelp(x,y+60,width,32,L"Add characters, choose their look and preview their voices.");
        const auto archivedCount=castLibrary.archived().size();
        button(OpenCastArchive,right-313,y+12,145,archivedCount?L"Archived cast ("+to_wstring(archivedCount)+L")":L"Archived cast",castLibrary.available);
        button(NewCharacter,right-155,y+12,155,L"+ New character",castLibrary.available,true);
        if(!hasActor()){
            plated(x,y+101,width,126,studio_chrome::surface,rule,4.f);
            label(x+16,y+124,currentProject==projects::legacy?L"Good Company media is unavailable.":L"No characters in this project",22,paper,true);
            bodyHelp(x+17,y+165,width-34,34,L"Select New character to get started.");
            if(!castArchiveStatus.empty())supportRect(x,y+242,width,28,castArchiveStatus,14,true);
            drawCast();return;
        }
        const int workY=y+103, workH=min(440,max(304,H-workY-147));
        const int artW=width*63/100, infoX=x+artW+15, infoW=right-infoX;
        imageFit(reference,x,workY,artW,workH);
        studio_chrome::outline(g,RectF(float(x),float(workY),float(artW),float(workH)),3.f,studio_chrome::hairline(scale),rule);
        if(!reference)label(x+19,workY+workH/2-9,L"No character sheet",20,muted);
        plated(infoX,workY,infoW,workH,studio_chrome::surface,rule,4.f);
        const int txt=infoX+15;
        label(txt,workY+16,L"CHARACTER",11,orange,true);
        workspace_chrome::type(g,RectF(float(txt),float(workY+34),float(infoW-30),62.f),
                               actorName(actor),27.f,paper,true,true);
        write(txt,workY+97,infoW-30,21,actor<2?details[actor]:L"Project character",15,muted);
        button(OpenVoice,txt,workY+122,143,L"Design a voice",true,true);
        box(txt,workY+181,infoW-30,1,rule);
        const Cue* cue=line()>=0?&cues[line()]:nullptr;
        const auto* saved=voices.active(actorKey(actor));
        label(txt,workY+196,L"PREVIEW VOICE",11,orange,true);
        write(txt,workY+218,infoW-30,28,saved?saved->name:(cue?L"Established voice":L"No default voice"),19,paper,true);
        if(audioError)label(txt,workY+252,L"Windows audio output unavailable",13,orange);
        else if(cue&&!saved)supportRect(txt,workY+252,infoW-30,24,shortened(cue->words,29),15);
        else if(saved)supportRect(txt,workY+252,infoW-30,24,defaultSamples.empty()?L"Saved audition unavailable":L"Saved preview audition",14);
        if(cue||saved){
            button(4,txt,workY+280,110,device?L"Stop":L"Play voice",saved?!defaultSamples.empty():cue!=nullptr);
            if(cue&&!saved){
                button(5,txt+120,workY+280,36,L"<");
                button(6,txt+163,workY+280,36,L">");
            }
            if(device){
                box(txt,workY+332,infoW-30,3,rule);
                box(txt,workY+332,int(float(infoW-30)*progress()),3,orange);
            }
        }
        if(actor>=2)button(ReviewCastRemoval,txt,workY+workH-44,143,L"Remove from Cast",castLibrary.available);
        else supportRect(txt,workY+workH-41,infoW-30,29,L"Built-in character used by Good Company's scenes.",13,true);
        if(!castArchiveStatus.empty())supportRect(x,workY+workH+12,width,28,castArchiveStatus,14,true);
        drawCast();return;

    }else{
        // Production Desk keeps all dialogue work to the right of the persistent rail.
        x=contentX;y=contentY;right=W-inset;width=right-x;
        const int contentBottom=H-18;
        const bool legacy=currentProject==projects::legacy;
        const bool busy=scriptWorker.running(),hasDraft=scriptResult.status==ScriptStatus::draft;
        auto words=[&](int px,int py,int pw,int ph,const wstring& text,float font,DWORD ink,bool heavy=false,bool wrap=true){
            dialogue_workspace::text(g,Rect(px,py,pw,ph),text,font,ink,heavy,L"Segoe UI",wrap);
        };
        auto accentBar=[&](int px,int py){box(px,py,22,2,orange);};
        auto panelTitle=[&](int px,int py,const wchar_t* overline,const wchar_t* title){
            label(px,py,overline,11,muted,true);heading(px,py+16,title,24);
        };
        if(scriptPane){
            // Brief and review are independent; using the writer never changes the current cut.
            plated(x,y,width,107,studio_chrome::surface,rule,5.f);
            label(x+17,y+14,currentProject.empty()?L"UNTITLED  /  WRITING":L"DIALOGUE  /  WRITING",11,orange,true);
            heading(x+16,y+29,L"Script draft",40);
            const bool selectWritingCast=currentProject.empty()&&untitledWritingRoute&&!untitledWriterCast;
            bodyHelp(x+18,y+78,width-(selectWritingCast?232:190),25,
                supportsAssets()?L"Write for your cast without changing the current cut.":
                                 L"Write a draft without changing the current cut.");
            if(selectWritingCast)button(ChooseUntitledWritingCast,right-209,y+63,193,L"Use Leon and Mara",true,true);
            button(CloseScript,right-156,y+16,140,currentProject.empty()?L"Back to Production":L"Back to Dialogue");
            const int top=y+122,bottom=guardProjects?H-92:contentBottom;
            const int briefWidth=min(350,max(278,width/3));
            const int reviewX=x+briefWidth+14,reviewW=right-reviewX;
            const int inner=reviewX+16,innerW=reviewW-32;
            const int fieldY=top+115,fieldBottom=bottom-57;
            const bool showReview=GetWindowTextLengthW(scriptReview)>0;
            const bool showVisual=GetWindowTextLengthW(scriptVisual)>0;
            plated(x,top,briefWidth,bottom-top,studio_chrome::surface,rule,4.f);
            plated(reviewX,top,reviewW,bottom-top,studio_chrome::surface,rule,4.f);
            const auto brief=scriptInput();
            panelTitle(x+15,top+14,L"WRITER INPUT",L"Scene brief");
            supportRect(x+15,top+64,briefWidth-28,32,supportsAssets()?
                L"A few words or a full brief for this project's cast.":
                L"A few words or a full brief for Leon and Mara.",13,true);
            const int premiseTop=top+91,premiseH=clamp(bottom-top-396,78,122);
            plated(x+14,premiseTop,briefWidth-28,premiseH,studio_chrome::field,GetFocus()==scriptPremise?orange:rule,4.f);
            if(!guardProjects)chromeActions.push_back(scriptPremiseFocus);
            const int ideaX=x+14,ideaY=premiseTop+premiseH+30,ideaW=briefWidth-28;
            const auto count=scriptCount(brief.briefCount)+L" / 2,000 brief"+
                (brief.explicitNotes?L"   ·   "+scriptCount(brief.noteCount)+L" / 1,600 notes":L" characters");
            const bool invalid=brief.issue!=dialogue_brief::Issue::none&&brief.issue!=dialogue_brief::Issue::empty;
            words(ideaX,premiseTop+premiseH+6,ideaW,18,count,12,invalid?orange:muted,false,false);
            label(ideaX,ideaY,L"Editing direction · optional",13,paper,true);
            const bool canSelectIdeas=!guardProjects&&!busy&&!brief.explicitNotes;
            const int selectY=ideaY+21;
            const bool selectHot=canSelectIdeas&&hit(ToggleIdeas,ideaX,selectY,ideaW,36);
            if(canSelectIdeas)chromeActions.push_back(ToggleIdeas);
            const auto selectTone=studio_chrome::colors(studio_chrome::Role::secondary,
                {canSelectIdeas,selectHot,ideaMenu,chromeFocus==ToggleIdeas,scriptIdea>0});
            plated(ideaX,selectY,ideaW,36,selectTone.fill,
                   chromeFocus==ToggleIdeas?orange:selectTone.line,4.f);
            label(ideaX+10,selectY+8,brief.explicitNotes?L"Written in your brief":scene_ideas::choices[scriptIdea].name,
                  15,brief.explicitNotes?paper:selectTone.text,true);
            const int arrowX=ideaX+ideaW-19,arrowY=selectY+16;
            const PointF caret[]={{float(arrowX-4),float(arrowY)},{float(arrowX+4),float(arrowY)},
                                 {float(arrowX),float(arrowY+(ideaMenu?-4:4))}};
            if(!brief.explicitNotes){SolidBrush caretInk(selectTone.text);g.FillPolygon(&caretInk,caret,3);}
            if(ideaMenu&&canSelectIdeas){
                constexpr int optionH=28;
                const int listY=selectY+39;
                plated(ideaX,listY,ideaW,6+int(scene_ideas::choices.size())*optionH,studio_chrome::field,rule,5.f);
                for(size_t i=0;i<scene_ideas::choices.size();++i){
                    const int id=ideaOptionBase+int(i),optionY=listY+3+int(i)*optionH;
                    const bool hot=hit(id,ideaX+3,optionY,ideaW-6,optionH);
                    chromeActions.push_back(id);
                    if(hot||chromeFocus==id||scriptIdea==i)plated(ideaX+3,optionY,ideaW-6,optionH-1,
                        scriptIdea==i?studio_chrome::selection:studio_chrome::surface,chromeFocus==id?orange:0,4.f);
                    label(ideaX+10,optionY+4,scene_ideas::choices[i].name,14,scriptIdea==i?orange:paper,scriptIdea==i);
                    if(scriptIdea==i)label(ideaX+ideaW-27,optionY+3,L"\u2713",14,orange,true);
                }
            }else{
                const bool previewIdea=scriptIdea&&!brief.explicitNotes;
                const int writeY=selectY+(previewIdea?132:brief.explicitNotes?88:49);
                if(brief.explicitNotes){
                    supportRect(ideaX,selectY+42,ideaW,42,
                       L"Only the notes you wrote will guide the draft.",13,true);
                }else if(previewIdea){
                    supportRect(ideaX,selectY+40,ideaW,44,scene_ideas::choices[scriptIdea].note,13,true);
                    button(EditIdeaInPremise,ideaX,selectY+87,146,L"Edit in brief",canSelectIdeas);
                }
                if(busy)button(CancelScript,x+14,writeY,145,L"Cancel writing");
                else button(GenerateScript,x+14,writeY,145,L"Generate script",
                            !selectWritingCast&&!draftStageWorker.running()&&scriptRuntime.ready()&&(!hasDraft||scriptSaved),!hasDraft&&!selectWritingCast);
                box(x+15,writeY+44,briefWidth-30,1,rule);
                label(x+14,writeY+53,busy?L"WORKING":L"STATUS",11,busy?orange:muted,true);
                words(x+15,writeY+71,briefWidth-30,max(27,bottom-writeY-83),
                      invalid&&!scriptValidation?dialogue_brief::problem(brief.issue):scriptStatus,14,invalid?orange:paper);
            }
            const bool staged=hasDraft&&draftStageResult&&draftStageResult->ready()&&scriptStagedHere(*draftStageResult);
            const wchar_t* state=hasDraft?(staged?L"STAGED DRAFT":scriptSaved?L"SAVED DRAFT":L"UNAPPROVED DRAFT"):
                busy?L"WRITING":scriptResult.status==ScriptStatus::rejected?L"REJECTED":
                showReview?L"NOT SAVED":L"WRITING ONLY";
            const bool issue=showReview&&!hasDraft;
            label(inner,top+14,state,11,hasDraft||busy||issue?orange:muted,true);
            if(hasDraft||scriptResult.requestedSeconds)words(inner+130,top+13,innerW-130,20,
                             dialogue_workspace::runtime_summary(scriptResult),12,muted,false,false);
            if(hasDraft)words(inner,top+34,innerW,38,scriptResult.title,27,paper,true,false);
            else heading(inner,top+32,issue?L"Writer notes":L"Draft review",27);
            box(inner,top+78,innerW,1,rule);
            const int gap=14,leftW=hasDraft?(innerW-gap)*59/100:innerW;
            const int visualX=inner+leftW+gap,visualW=innerW-leftW-gap;
            if(hasDraft||showReview){
                label(inner,top+89,hasDraft?(scriptResult.lineTiming?L"SPOKEN WORDS  /  TEXT ESTIMATES":L"SPOKEN WORDS"):
                      L"RESULT DETAILS",11,muted,true);
                plated(inner,fieldY,leftW,fieldBottom-fieldY,studio_chrome::field,GetFocus()==scriptReview?orange:rule,3.f);
                if(!guardProjects&&showReview)chromeActions.push_back(scriptReviewFocus);
            }else{
                accentBar(inner,fieldY+5);
                heading(inner,fieldY+23,busy?L"Writing the draft":L"No draft to review yet",29);
                supportRect(inner,fieldY+68,innerW-24,72,busy?L"The previous cut stays available. You can cancel this writing pass.":
                      L"Start with a hint like “a suspicious parking ticket,” or paste a full brief. Spoken words and stage directions appear separately.",16,true);
            }
            if(hasDraft){
                label(visualX,top+89,L"STAGE DIRECTIONS",11,muted,true);
                plated(visualX,fieldY,visualW,fieldBottom-fieldY,showVisual?studio_chrome::field:studio_chrome::surface,
                       GetFocus()==scriptVisual?orange:rule,3.f);
                if(showVisual){if(!guardProjects)chromeActions.push_back(scriptVisualFocus);}
                else supportRect(visualX+12,fieldY+12,visualW-24,68,L"This draft contains no shot notes.",15,true);
                const bool staging=draftStageWorker.running();
                if(staged)button(CopyScriptDraftPath,inner,bottom-45,139,L"Copy draft path",!staging,true);
                else if(scriptSaved&&savedDialogueSource){
                    if(currentProject.empty()&&untitledWritingRoute)
                        button(ContinueUntitledScript,inner,bottom-45,184,L"Continue in Production",!staging,true);
                    else button(SendScriptDraft,inner,bottom-45,171,staging?L"Staging…":L"Send to Production",!staging,true);
                }
                button(DiscardScript,right-286,bottom-45,119,L"Discard draft",!busy&&!staging);
                button(SaveScript,right-155,bottom-45,139,scriptSaved?L"Save another copy":L"Save new draft",!busy&&!staging,!scriptSaved);
            }
            placeScriptEditors(Rect(x+22,premiseTop+8,briefWidth-44,premiseH-16),
                               Rect(inner+9,fieldY+8,leftW-18,fieldBottom-fieldY-16),
                               Rect(visualX+9,fieldY+8,max(1,visualW-18),fieldBottom-fieldY-16),scale);
            drawGuard();Graphics screen(dc);screen.DrawImage(&canvas,0,0,w,h);return;
        }

        // Real gallery imagery and cue audio, not a fictional production timeline.
        const Cue* selectedCue=line()>=0?&cues[line()]:nullptr;
        constexpr int heroH=154,stripH=60;
        const int stripY=y+heroH+12,deskY=stripY+stripH+14;
        plated(x,y,width,heroH,studio_chrome::surface,rule,5.f);
        if(selectedCue&&still[size_t(selectedCue->actor)]){
            auto* portrait=still[size_t(selectedCue->actor)].get();
            const int imageW=min(width/2,519);
            const Rect dst(right-imageW-1,y+1,imageW,heroH-2);
            const float sw=float(portrait->GetWidth()),sh=float(portrait->GetHeight());
            if(sw>1&&sh>1){
                const auto keepH=min(sh,sw*dst.Height/dst.Width);
                g.DrawImage(portrait,dst,0,int((sh-keepH)*.34f),int(sw),int(keepH),UnitPixel);
                const RectF fade(float(dst.X)-3.f,float(dst.Y),float(dst.Width)+3.f,float(dst.Height));
                LinearGradientBrush shade(PointF(fade.X,fade.Y),PointF(fade.GetRight(),fade.Y),
                                           Color(studio_chrome::surface),Color(workspace_palette::translucent(studio_chrome::surface,0)));
                const Color tones[]={Color(studio_chrome::surface),Color(studio_chrome::surface),Color(workspace_palette::translucent(studio_chrome::surface,0))};
                const REAL stops[]={0.f,.04f,1.f};
                shade.SetInterpolationColors(tones,stops,3);
                g.FillRectangle(&shade,fade);
                studio_chrome::badge(g,RectF(float(right-135),float(y+124),119.f,19.f),L"REFERENCE FRAME",false,scale);
            }
        }
        label(x+18,y+17,L"WRITING & AUDIO",11,muted,true);
        heading(x+16,y+34,L"Dialogue",46);
        accentBar(x+18,y+105);
        bodyHelp(x+52,y+96,width-90,31,L"Write a script or review recorded lines.");
        if(legacy)button(OpenScript,right-179,y+16,160,unsavedScript()?L"Open script draft":L"Generate script",true,true);
        if(!selectedCue){
            const bool namedProject=supportsAssets();
            plated(x,stripY,width,155,studio_chrome::surface,rule,4.f);
            panelTitle(x+17,stripY+17,L"CURRENT CUT",L"No recorded dialogue");
            bodyHelp(x+18,stripY+75,namedProject?width-232:width-36,58,legacy?
                  L"Generate a draft without changing the current cut.":
                  namedProject?L"Draft a script here, then send it to Production.":
                  L"Open a named project to write a script.");
            if(namedProject)button(OpenScript,right-186,stripY+80,168,L"Open Script",true,true);
            Graphics screen(dc);screen.DrawImage(&canvas,0,0,w,h);return;
        }
        const int length=selectedCue->end-selectedCue->start;
        plated(x,stripY,width,stripH,studio_chrome::raised,rule,4.f);
        label(x+14,stripY+8,L"CURRENT AUDIO",10,muted,true);
        words(x+14,stripY+26,153,25,actorName(selectedCue->actor)+L" · line "+to_wstring(line()+1),15,paper,true,false);
        dialogue_workspace::waveform(g,Rect(x+160,stripY+12,max(24,width-395),34),
                                      samples.data()+selectedCue->start,length,progress());
        label(right-220,stripY+22,timecode(length),13,muted,false,L"Consolas");
        button(4,right-137,stripY+12,123,device?L"Stop line":L"Play line",true,true);

        const int infoW=min(333,max(243,width*30/100)),tableW=width-infoW-14,infoX=x+tableW+14;
        plated(x,deskY,tableW,contentBottom-deskY,studio_chrome::surface,rule,4.f);
        plated(infoX,deskY,infoW,contentBottom-deskY,studio_chrome::surface,rule,4.f);
        panelTitle(x+15,deskY+13,L"CURRENT CUT",L"Spoken lines");
        supportRect(x+tableW-69,deskY+18,62,20,to_wstring(cueCount())+L" lines",13);
        const int headerY=deskY+65,rowsY=headerY+26;
        box(x+13,headerY-5,tableW-26,1,rule);
        label(x+15,headerY,L"IN",11,muted,true);label(x+102,headerY,L"CAST",11,muted,true);
        label(x+195,headerY,L"SPOKEN WORDS",11,muted,true);
        const int rowH=min(66,max(44,(contentBottom-rowsY-16)/cueCount()));
        for(int i=0;i<cueCount();i++){
            const auto& cue=cues[i];
            const int rowY=rowsY+i*rowH,id=i+10;
            const bool activeLine=i==line(),over=hit(id,x+9,rowY,tableW-18,rowH);
            chromeActions.push_back(id);
            if(activeLine||over||chromeFocus==id)
                plated(x+9,rowY,tableW-18,rowH-2,activeLine?studio_chrome::selection:studio_chrome::field,
                       chromeFocus==id?orange:activeLine?studio_chrome::selectedEdge:rule,3.f);
            else box(x+13,rowY+rowH-2,tableW-26,1,rule);
            if(activeLine)box(x+9,rowY+8,2,rowH-18,orange);
            dialogue_workspace::text(g,Rect(x+16,rowY,80,rowH-2),timecode(cue.start),13,activeLine?orange:muted,false,L"Consolas",false,true);
            dialogue_workspace::text(g,Rect(x+102,rowY,82,rowH-2),names[cue.actor],16,paper,true,L"Segoe UI",false,true);
            dialogue_workspace::text(g,Rect(x+195,rowY+2,tableW-241,rowH-6),cue.words,18,paper,false,L"Segoe UI",true,true);
            icon(x+tableW-28,rowY+rowH/2,activeLine?orange:muted,activeLine&&device);
        }
        panelTitle(infoX+14,deskY+13,L"SELECTED LINE",names[selectedCue->actor]);
        box(infoX+14,deskY+60,infoW-28,1,rule);
        words(infoX+14,deskY+73,infoW-28,93,selectedCue->words,23,paper,true);
        label(infoX+13,deskY+178,L"IN  "+timecode(selectedCue->start),13,muted,false,L"Consolas");
        label(infoX+13,deskY+200,L"OUT "+timecode(selectedCue->end),13,muted,false,L"Consolas");
        button(5,infoX+14,deskY+233,37,L"‹");
        button(6,infoX+58,deskY+233,37,L"›");
        supportRect(infoX+107,deskY+240,infoW-117,40,L"Same speaker",13,true);
        if(audioError)words(infoX+14,deskY+287,infoW-28,45,L"Windows audio output is unavailable.",14,orange);
        else supportRect(infoX+14,deskY+287,infoW-28,53,L"Space plays or stops. Up and Down move between lines.",14,true);
        Graphics screen(dc);screen.DrawImage(&canvas,0,0,w,h);return;
    }
}

int target(LPARAM l){
    for(auto& h:hits)if(h.box.Contains(int(GET_X_LPARAM(l)/scale),int(GET_Y_LPARAM(l)/scale)))return h.id;
    return -1;
}
wstring singleLine(wstring value){
    for(auto& c:value)if(c>=9&&c<=13)c=L' ';
    return voice::trim(value);
}
bool requestField(const wstring& value,size_t bytes){
    return !value.empty()&&none_of(value.begin(),value.end(),[](wchar_t c){return c<32||c==127;})&&winrt::to_string(value).size()<=bytes;
}
wstring auditionDirection(wstring_view description){
    return voice::line_presets::append(voice::delivery::description(description,voiceDelivery.values()),voiceLine.value());
}
void updateAuditionReadiness(){
    if(!draftDesigned)return;
    const auto fresh=auditionDirection(singleLine(editorText(voicePrompt)))==providerDescription&&
                     singleLine(editorText(voiceTranscript))==draftTranscript;
    voiceStatus=fresh?L"Audition ready. Play loop to listen, then Save profile if you like it.":
                      L"Direction or words changed. Generate again to hear or save the new take.";
}
bool playDesignerSaved(const voice::Profile* chosen){
    const auto source=voiceSource(chosen,true);
    if(source.kind==VoiceSource::Kind::Missing){
        voiceStatus=L"No saved voice for this character. Load WAV or generate an audition.";
        return false;
    }
    try{
        const auto pcm=source.pcm();
        const auto playing=startVoiceLoop(pcm.data(),pcm.size(),false);
        if(playing)voiceStatus.clear();
        return playing;
    }catch(...){
        voiceStatus=L"The selected voice WAV is missing or unreadable. Load WAV to try another recording.";
        return false;
    }
}
void voiceAction(int id){
    audioError=false;
    const auto* chosen=selectedVoice();
    switch(id){
    case OpenVoice: openDesigner();break;
    case CloseVoice: abandonDesigner();break;
    case VoicePrev: case VoiceNext:{
        stop();const int n=int(voices.character(actorKey(actor)).profiles.size())+1;
        voiceIndex=(voiceIndex+n+(id==VoicePrev?-1:1))%n;
        if(!readOnlyVoiceName.empty()){clearDraft();voiceStatus.clear();}
        break;
    }
    case PlayVoice:
        if(!voicePreview.running()&&!provider.running())(void)playDesignerSaved(chosen);
        break;
    case SetVoice:
        try {
            stop();voices.select(actorKey(actor),chosen?chosen->id:voice::originalSelection(actorKey(actor)));refreshVoice();
            voiceStatus=L"Preview default updated. Rendered Dialogue and production casting are unchanged.";
        }catch(const voice::ProfileCapacity&){voiceStatus=L"Voice profile storage is full. The current default was kept.";}
        catch(...) {voiceStatus=L"Could not update the default. The current voice was kept.";}
        break;
    case GenerateVoice:{
        if(!engineReady){voiceStatus=L"No local Voice Designer engine is configured.";break;}
        if(provider.running())break;
        auto description=singleLine(editorText(voicePrompt));
        auto text=singleLine(editorText(voiceTranscript));
        if(description.empty()||text.empty()){voiceStatus=L"Enter a voice description and audition words above. Saving is not required.";break;}
        try {
            if(!requestField(description,800)){voiceStatus=L"Shorten the voice description to 800 UTF-8 bytes of plain text.";break;}
            if(!requestField(text,220)){voiceStatus=L"Shorten the audition words to 220 UTF-8 bytes of plain text.";break;}
            auto directed=auditionDirection(description);
            if(!requestField(directed,800)){voiceStatus=L"Shorten the description to make room for the delivery directions (800 UTF-8 bytes total).";break;}
            stop();clearDraft();providerDescription=std::move(directed);draftTranscript=text;
            provider.start(actorKey(actor),providerDescription,draftTranscript);
            voiceStatus=L"Generating a local audition. It can take a moment; nothing is saved or switched.";
            SetTimer(window,2,100,nullptr);
        }catch(...){voiceStatus=L"Could not start the local voice engine.";}
        break;
    }
    case ImportVoice:{
        const auto choice=voice::chooseWav(window);
        if(choice.dialogError)voiceStatus=L"Windows could not open the WAV picker (error "+to_wstring(choice.dialogError)+L").";
        else if(!choice.file.empty())(void)importDraft(choice.file);
        break;
    }
    case LoadTestVoice: loadTestVoice(chosen);break;
    case UseSavedDescription: useSavedDescription(chosen);break;
    case PlayDraft:
        if(voicePreview.running())stop();
        else if(!provider.running()){
            if(!draftSamples.empty())(void)startVoiceLoop(draftSamples.data(),draftSamples.size(),true);
            else (void)playDesignerSaved(chosen);
        }
        break;
    case SaveVoice:{
        const auto label=editorText(voiceName), description=editorText(voicePrompt);
        const auto transcript=editorText(voiceTranscript);
        if(label.empty()||description.empty()||transcript.empty()){voiceStatus=L"Enter a profile name, description and exact transcript before saving.";break;}
        if(draftDesigned&&(auditionDirection(singleLine(description))!=providerDescription||
                            singleLine(transcript)!=draftTranscript)){
            voiceStatus=L"The description, delivery or words changed. Generate a new audition before saving.";break;
        }
        try {
            if(draftSamples.empty()||draftPath.empty())break;
            stop();voices.save(actorKey(actor),label,draftDesigned?providerDescription:description,draftPath,draftDesigned,
                               draftDesigned?draftTranscript:transcript,&draftSamples);
            voiceIndex=int(voices.character(actorKey(actor)).profiles.size());
            clearDraft();provider.clear();
            savedName=label;savedPrompt=description;savedWords=transcript;savedDelivery=voiceDelivery.values();savedLine=voiceLine.value();
            voiceStatus=L"Profile saved. Choose Use as default to switch this character.";
        }catch(const voice::AuditionChanged&){voiceStatus=L"The recording changed. Load or generate it again before saving.";}
        catch(const voice::ProfileCapacity&){voiceStatus=L"Voice profile storage is full. Nothing was saved.";}
        catch(...){voiceStatus=L"Could not save this audition. The current default was kept.";}
        break;
    }
    }
}
void selectCast(int next){
    if(next<firstCast()||next>=castCount()||next==actor)return;
    const bool reopen=designer;
    if(creatingCharacter)closeCreate();
    if(reopen)abandonDesigner();else stop();
    actor=castActor=next;
    castScroll=min(castScroll,next);
    if(next>=castScroll+castRows)castScroll=next-castRows+1;
    refreshSheet();refreshVoice();if(reopen)openDesigner();
}
void focusCastRoster(int candidate){
    const int first=firstCast(),end=castCount();
    actor=castActor=end>first?clamp(candidate,first,end-1):-1;
    castScroll=castPageStart(castScroll);
    if(hasActor()){
        castScroll=min(castScroll,actor);
        if(actor>=castScroll+castRows)castScroll=actor-castRows+1;
    }
    audioError=false;refreshSheet();refreshVoice();
}
void castArchiveAction(int id){
    if(tab||projectsPane||designer||creatingCharacter||guardProjects||!castLibrary.available)return;
    const auto& archived=castLibrary.archived();
    switch(id){
    case OpenCastArchive:
        if(!pendingCastRemoval.empty())return;
        stop();castArchivePane=true;castArchiveScroll=0;castArchiveStatus.clear();break;
    case CloseCastArchive:
        castArchivePane=false;castArchiveStatus.clear();chromeFocus=OpenCastArchive;break;
    case ReviewCastRemoval:
        if(!hasActor()||actor<2||castArchivePane)return;
        stop();pendingCastRemoval=actorKey(actor);castArchiveStatus.clear();
        chromeFocus=CancelCastRemoval;
        SetFocus(window);break;
    case CancelCastRemoval:
        pendingCastRemoval.clear();castArchiveStatus.clear();
        chromeFocus=ReviewCastRemoval;break;
    case ConfirmCastRemoval:{
        if(pendingCastRemoval.empty()||castArchivePane||!hasActor()||actor<2||
           actorKey(actor)!=pendingCastRemoval)return;
        const auto name=actorName(actor);
        try{
            if(!castLibrary.archive(pendingCastRemoval))return;
        }catch(const cast::StaleLibrary& e){castArchiveStatus=scene_ui::problem(e);chromeFocus=CancelCastRemoval;break;}
        catch(...){castArchiveStatus=L"Could not update Archived cast. Nothing was saved.";chromeFocus=CancelCastRemoval;break;}
        const int oldSlot=actor;
        pendingCastRemoval.clear();stop();focusCastRoster(oldSlot);
        castArchiveStatus=name+L" was removed from Cast. Restore them from Archived cast.";
        chromeFocus=OpenCastArchive;break;
    }
    case CastArchiveBack:
        if(castArchivePane)castArchiveScroll=max(0,castArchiveScroll-castArchiveRows);
        break;
    case CastArchiveNext:
        if(castArchivePane&&castArchiveScroll+castArchiveRows<int(archived.size()))castArchiveScroll+=castArchiveRows;
        break;
    default:
        if(castArchivePane&&id>=castRestoreBase&&id<castRestoreBase+castArchiveRows){
            const int row=castArchiveScroll+id-castRestoreBase;
            if(row>=int(archived.size()))return;
            const auto member=archived[size_t(row)];
            try{
                if(!castLibrary.restore(member.id))return;
            }catch(const cast::StaleLibrary& e){castArchiveStatus=scene_ui::problem(e);return;}
            catch(...){castArchiveStatus=L"Could not restore the character. Nothing was saved.";return;}
            const auto i=find_if(castLibrary.members.begin(),castLibrary.members.end(),[&](const auto& m){return m.id==member.id;});
            castArchivePane=false;stop();focusCastRoster(2+int(i-castLibrary.members.begin()));
            castArchiveStatus=member.name+L" was restored to Cast.";
            chromeFocus=OpenCastArchive;
        }
        break;
    }
}

void chooseExistingProjectFile(const fs::path& file){
    if(file.empty())return;
    try {projectIndex.registerFile(file);activateProject(projectIndex.active);projectStatus.clear();}
    catch(...) {projectStatus=L"Could not open that project. Check the local project.json and its unique name.";}
}
void openWorkspaceTab(int id,bool discardCast=false);
void projectAction(int id){
    if(id==ShowProjects||id==ShowProduction){
        const bool toProduction=id==ShowProduction;
        if(toProduction?productionPane||creatingProject:projectsPane&&!assetsPane)return;
        if(sceneStyleForm)return;
        if(needsDraftGuard()){
            if(!designer&&!creatingCharacter&&unsavedScript()){
                if(!tab){castActor=actor;tab=1;actor=cues.empty()?-1:dialogueActor;}
                openScript();
            }
            guardProjects=true;guardProduction=toProduction;
        }else if(toProduction)showProduction();else showProjects();
        return;
    }
    if(id==KeepDraft){guardProjects=guardProduction=false;guardWorkspaceTab=-1;return;}
    if(id==DiscardDraft){
        if(guardWorkspaceTab==1){
            guardProjects=guardProduction=false;guardWorkspaceTab=-1;openWorkspaceTab(1,true);
        }else if(guardProduction)showProduction();else showProjects();
        return;
    }
    if(!projectsPane)return;
    switch(id){
    case ReturnToProject:if(!currentProject.empty()){if(creatingProject)finishProjectForm();assetsPane=false;projectsPane=false;}break;
    case BeginProject:
        if(projectIndex.available){creatingProject=true;projectStatus.clear();SetWindowTextW(voiceName,L"");
            ShowWindow(voiceName,SW_SHOWNA);SetFocus(voiceName);}
        break;
    case CancelProject:{
        const bool fromProduction=createFromProduction;
        createFromProduction=false;finishProjectForm();projectStatus.clear();
        if(fromProduction)showProduction();
        break;
    }
    case SaveProject:{
        const auto name=editorText(voiceName);
        if(!cast::validName(name)){projectStatus=L"Enter a project name first.";break;}
        try{
            const bool fromProduction=createFromProduction;
            projectIndex.create(name);createFromProduction=false;finishProjectForm();activateProject(projectIndex.active);
            if(fromProduction){restoreProductionDraft();showProduction();}
        }
        catch(...){projectStatus=L"Could not create project. Use a unique name and a writable local folder.";}
        break;
    }
    case OpenProjectFile:if(projectIndex.available)chooseExistingProjectFile(projects::choose(window));break;
    case ProjectBack:projectScroll=max(0,projectScroll-projectRows);break;
    case ProjectForward:projectScroll=min((int(projectIndex.entries.size())/projectRows)*projectRows,projectScroll+projectRows);break;
    default:
        if(id>=projectRowBase&&id-projectRowBase<=int(projectIndex.entries.size())){
            const auto row=id-projectRowBase;
            const wstring choice=row?projectIndex.entries[size_t(row-1)].id:projects::legacy;
            if(choice==currentProject){projectAction(ReturnToProject);break;}
            try{if(projectIndex.available)projectIndex.select(choice);else if(row)break;activateProject(choice);}
            catch(...){projectStatus=L"That project is missing or invalid. Choose another or locate its project.json.";}
        }
    }
}
void assetAction(int id){
    if(!projectsPane||!supportsAssets())return;
    using oddtake::assets::AssetKind;
    switch(id){
    case OpenAssets:assetsPane=true;assetsStatus.clear();assetScroll=0;sceneInputsPane=false;readAssets();readVisualStyles();break;
    case StageSavedDraft:promptStageSavedDraft();break;
    case CopyProductionDraftPath:copyStagedDraftPath(false);break;
    case CloseAssets:
        if(returnAssetsToProduction)showProduction();
        else {closeVisualStyle();assetsPane=false;sceneInputsPane=false;}
        break;
    case AssetBack:assetScroll=max(0,assetScroll-1);break;
    case AssetForward:assetScroll=min(int(projectAssets.size())-assetRows,assetScroll+1);break;
    case ImportVoiceAsset: case ImportScriptAsset: case ImportWorkflowAsset:{
        const auto kind=id==ImportVoiceAsset?AssetKind::voice:(id==ImportScriptAsset?AssetKind::script:AssetKind::workflow);
        auto file=pickAsset(kind);
        if(!file.empty()){
            assetsStatus=L"Copying and verifying the local file…";InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);
            importChosenAsset(file,kind);
        }
        break;
    }
    }
}
UINT productionMenuChoice(int id,HMENU menu);
void chooseSceneInput(int id,const scene_ui::Binding& binding){
    vector<const oddtake::assets::AssetRecord*> candidates;
    const auto suffix=binding.script?L".txt":L".wav";
    for(const auto& item:projectAssets)if(item.stored_path.extension()==suffix)candidates.push_back(&item);
    const auto pickedHash=inputHash(binding);
    auto menu=CreatePopupMenu();if(!menu)return;
    auto escape=[](wstring text){
        for(size_t at=0;(at=text.find(L'&',at))!=wstring::npos;at+=2)text.insert(at,1,L'&');
        return text;
    };
    AppendMenuW(menu,MF_STRING|(pickedHash?0:MF_CHECKED),1,escape(L"Use worksheet name: "+binding.wanted).c_str());
    if(!candidates.empty())AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    for(size_t i=0;i<candidates.size();i++){
        const auto* item=candidates[i];
        const auto label=escape(item->name+L"  ["+oddtake::assets::detail::widen_ascii(item->sha256.substr(0,8))+L"]");
        AppendMenuW(menu,MF_STRING|(pickedHash&&*pickedHash==item->sha256?MF_CHECKED:0),UINT_PTR(i+2),label.c_str());
    }
    const auto pick=productionMenuChoice(id,menu);
    DestroyMenu(menu);
    if(pick==1)setSceneInput(binding,nullopt);
    else if(pick>=2&&size_t(pick-2)<candidates.size())setSceneInput(binding,candidates[size_t(pick-2)]->sha256);
}
bool copyScenePath(const wstring& text){
    auto memory=GlobalAlloc(GMEM_MOVEABLE,(text.size()+1)*sizeof(wchar_t));if(!memory)return false;
    auto* out=static_cast<wchar_t*>(GlobalLock(memory));
    if(!out){GlobalFree(memory);return false;}
    std::copy(text.cbegin(),text.cend(),out);out[text.size()]=L'\0';GlobalUnlock(memory);
    if(!OpenClipboard(window)){GlobalFree(memory);return false;}
    const bool saved=EmptyClipboard()&&SetClipboardData(CF_UNICODETEXT,memory)!=nullptr;
    CloseClipboard();if(!saved)GlobalFree(memory);
    return saved;
}
void saveCustomVisualPreview(){
    if(!supportsAssets()||!sceneChoice.custom_style)return;
    const auto chosen=visual_style::preview::pick(window);
    if(chosen.empty())return;
    try{
        visual_style::preview::saveCustom(projectFolder,currentProject,*sceneChoice.custom_style,chosen);
        sceneNotice=L"Custom style preview saved. It will not be used in rendering.";
    }catch(const std::exception& e){sceneNotice=scene_ui::problem(e);}
    catch(...){sceneNotice=L"Could not read the PNG or JPEG preview. Any previous preview was kept.";}
}
void applyVisualStyleMenu(UINT chosen){
    std::string id;
    if(visual_style::apply(chosen,id))(void)setVisualStyle({std::move(id),{}});
    else if(chosen==visual_style::newStyle&&supportsAssets())openVisualStyle();
    else if(chosen==visual_style::savePreview)saveCustomVisualPreview();
    else if(chosen>=visual_style::customFirst&&size_t(chosen-visual_style::customFirst)<sceneCustomStyles.size()){
        const auto& custom=sceneCustomStyles[chosen-visual_style::customFirst];
        (void)setVisualStyle({custom.id,custom});
    }
}
void chooseVisualStyle(){
    if(visualStylePicker.view()){visualStylePicker.close(true);return;}
    const auto hit=find_if(hits.begin(),hits.end(),[](const Hit& item){return item.id==ChooseVisualStyle;});
    if(hit==hits.end())return;
    POINT points[]={{LONG(hit->box.X*scale),LONG(hit->box.Y*scale)},
                    {LONG(hit->box.GetRight()*scale),LONG(hit->box.GetBottom()*scale)}};
    ClientToScreen(window,&points[0]);ClientToScreen(window,&points[1]);
    const RECT anchor={points[0].x,points[0].y,points[1].x,points[1].y};
    const auto current=sceneChoice.custom_style?&*sceneChoice.custom_style:nullptr;
    auto rows=visual_style::picker::items(sceneChoice.visual_style,sceneCustomStyles,
        supportsAssets()&&sceneStyleLibraryReady&&sceneCustomStyles.size()<visual_style::library::maxStyles);
    (void)visualStylePicker.open(window,anchor,GetDpiForWindow(window),std::move(rows),
        sceneChoice.visual_style,visual_style::label(sceneChoice.visual_style,current),projectFolder,currentProject);
}
bool isSceneAction(int id){
    return (id>=PrepareAssets&&id<=SceneInputsPrepare)||(id>=sceneWorksheetBase&&id<sceneWorksheetBase+assetRows)||
           (id>=sceneInputBase&&id<sceneInputBase+sceneInputRows);
}
void sceneAction(int id){
    if(!(productionPane||(projectsPane&&assetsPane))||productionLengthEdit)return;
    if(!supportsAssets()){
        if(productionPane&&id==ChooseVisualStyle&&!productionShotPane)chooseVisualStyle();
        return;
    }
    if(sceneStyleForm){
        if(id==SaveVisualStyle)saveVisualStyle();
        else if(id==CancelVisualStyle)closeVisualStyle();
        else if(id==StyleExample&&editorText(sceneStyleEditor.field(1)).empty()){
            SetWindowTextW(sceneStyleEditor.field(1),visual_style::example);SetFocus(sceneStyleEditor.field(1));
        }
        return;
    }
    if(id>=sceneWorksheetBase&&id<sceneWorksheetBase+assetRows){
        const int row=(productionPane?productionScroll:assetScroll)+id-sceneWorksheetBase;
        const auto rows=productionPane?productionWorksheets():vector<size_t>{};
        if(row>=int(productionPane?rows.size():projectAssets.size())||sceneWorker.owned_by(currentProject))return;
        const auto& item=projectAssets[productionPane?rows[size_t(row)]:size_t(row)];
        if(item.stored_path.extension()==L".json"&&item.sha256!=sceneChoice.worksheet){
            auto style=std::move(sceneChoice.visual_style);auto custom=std::move(sceneChoice.custom_style);
            clearSceneSelection();sceneChoice.worksheet=item.sha256;sceneChoice.visual_style=std::move(style);
            sceneChoice.custom_style=std::move(custom);
            try{productionAuthoredTiming=production_duration_ui::authored(projectFolder,currentProject,sceneChoice.worksheet);}
            catch(...){productionAuthoredTiming.reset();}
        }
        return;
    }
    if(id==ChooseVisualStyle){
        if(!sceneInputsPane&&!sceneWorker.owned_by(currentProject))chooseVisualStyle();
        return;
    }
    if(!selectedWorksheet())return;
    if(id>=sceneInputBase&&id<sceneInputBase+sceneInputRows){
        const int row=sceneInputScroll+id-sceneInputBase;
        if(sceneInputsPane&&!sceneWorker.owned_by(currentProject)&&row<int(sceneBindings.size()))chooseSceneInput(id,sceneBindings[size_t(row)]);
        return;
    }
    switch(id){
    case SceneInputs:
        if(sceneWorker.owned_by(currentProject))break;
        try{
            sceneBindings=scene_ui::inputs(projectFolder,currentProject,sceneChoice.worksheet);
            sceneNotice.clear();sceneInputsPane=true;sceneInputScroll=0;
        }catch(const winrt::hresult_error& e){sceneNotice=L"Could not read the worksheet inputs: "+wstring(e.message()).substr(0,300);}
        catch(const std::exception& e){sceneNotice=scene_ui::problem(e);}
        break;
    case SceneInputsPrepare:
        if(!sceneInputsPane||sceneWorker.running())break;
        sceneInputsPane=false;sceneAction(PrepareAssets);break;
    case CloseSceneInputs:sceneInputsPane=false;break;
    case SceneInputsBack:sceneInputScroll=max(0,sceneInputScroll-1);break;
    case SceneInputsNext:sceneInputScroll=min(max(0,int(sceneBindings.size())-sceneInputRows),sceneInputScroll+1);break;
    case PrepareAssets:
        if(sceneWorker.running()||sceneInputsPane)break;
        if(!sceneStyleSelectionNotice.empty()){
            sceneNotice=L"Choose a Visual style that can be saved before preparing this project.";break;
        }
        if(!SetTimer(window,5,80,nullptr)){sceneNotice=L"Could not start scene preparation. Try again.";break;}
        try{
            sceneWorker.start(projectFolder,currentProject,sceneChoice);
            if(selectedSceneReport())sceneReport.reset();
            productionBinding.reset();productionBindingNotice.clear();productionReadiness.reset();productionShotPane=false;
            sceneNotice.clear();assetsStatus.clear();
        }catch(const std::exception& e){KillTimer(window,5);sceneNotice=scene_ui::problem(e);}
        break;
    case CopyScenePath:
        if(const auto report=selectedSceneReport();report&&report->ready()){
            assetsStatus=copyScenePath(scene_ui::package_folder(projectFolder,*report).native())?L"Prepared folder path copied.":L"Could not copy the path. Try again.";
        }
        break;
    }
}
void scriptAction(int id){
    if(!scriptWritingScope()||tab!=1||projectsPane)return;
    switch(id){
    case OpenScript:openScript();break;
    case ContinueUntitledScript:
    case CloseScript:
        ideaMenu=false;scriptPane=false;scriptEditors(false);SetFocus(window);
        if(currentProject.empty()&&untitledWritingRoute){productionPane=true;refreshProductionScript();}
        break;
    case ToggleIdeas:
        if(!scriptPane||scriptWorker.running()||scriptInput().explicitNotes)break;
        ideaMenu=!ideaMenu;
        SetFocus(window);chromeFocus=ideaMenu?ideaOptionBase+int(scriptIdea):ToggleIdeas;
        break;
    case EditIdeaInPremise:{
        if(!scriptPane||scriptWorker.running()||ideaMenu||!scriptIdea)break;
        const auto brief=scriptInput();
        if(brief.explicitNotes||!checkScriptInput(brief))break;
        wstring addition=L"\r\n\r\n";
        addition+=dialogue_brief::marker;addition+=L" ";addition+=brief.direction;
        SetFocus(scriptPremise);
        const auto end=GetWindowTextLengthW(scriptPremise);
        SendMessageW(scriptPremise,EM_SETSEL,WPARAM(end),LPARAM(end));
        SendMessageW(scriptPremise,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(addition.c_str()));
        scriptIdea=0;scriptValidation=false;
        scriptStatus=L"Edit the notes in your brief. No script has been generated.";
        break;
    }
    case ChooseUntitledWritingCast:
        if(scriptPane&&currentProject.empty()&&untitledWritingRoute&&!untitledWriterCast){
            untitledWriterCast=true;scriptStatus=scriptRuntime.ready()?L"Leon and Mara selected. Enter a scene brief.":scriptRuntime.missing;
            SetFocus(scriptPremise);
        }
        break;
    case GenerateScript:{
        if(!scriptPane||(currentProject.empty()&&!untitledWriterCast)||ideaMenu||scriptWorker.running()||draftStageWorker.running()||
           (scriptResult.status==ScriptStatus::draft&&!scriptSaved))break;
        auto brief=scriptInput();
        if(!checkScriptInput(brief))break;
        wstring scopeIssue;
        auto namedScope=dialogueWritingScope(scopeIssue);
        if(!scopeIssue.empty()){scriptStatus=scopeIssue;break;}
        scriptValidation=false;
        scriptRuntime=dialogue_script::find_runtime();
        if(!scriptRuntime.ready()){scriptStatus=scriptRuntime.missing;break;}
        if(!modelPrefs.allow(model_roles::Role::writer,scriptStatus,&scriptRuntime.writerChoice))break;
        try{
            scriptWorker.start(scriptRuntime,brief,namedScope?&*namedScope:nullptr);
            if(!SetTimer(window,3,100,nullptr))throw runtime_error("Could not monitor the writing job");
            submittedPremise=std::move(brief.authored);submittedIdea=brief.explicitNotes?0:scriptIdea;
            scriptResult={};scriptSaved=false;savedDialogueSource.reset();
            SetWindowTextW(scriptReview,L"");SetWindowTextW(scriptVisual,L"");scriptEditors(true);
            scriptStatus=L"Writing locally. No voices or video are generated.";
        }catch(...){
            scriptWorker.clear();
            scriptStatus=L"Could not start the local writer. Check its installation and try again. Your brief was kept.";
            if(scriptResult.status!=ScriptStatus::draft){
                scriptResult={ScriptStatus::error,L"",scriptStatus,dialogue_script::JsonObject{nullptr}};
                SetWindowTextW(scriptReview,scriptResult.body.c_str());SetWindowTextW(scriptVisual,L"");scriptEditors(true);
            }
        }
        break;
    }
    case CancelScript:
        if(scriptWorker.running()){
            scriptWorker.clear();KillTimer(window,3);scriptResult={};scriptResult.status=ScriptStatus::cancelled;
            scriptStatus=L"Writing canceled. No draft was saved.";
            SetWindowTextW(scriptReview,L"");SetWindowTextW(scriptVisual,L"");scriptEditors(true);
        }
        break;
    case SaveScript:
        if(!draftStageWorker.running()&&scriptResult.status==ScriptStatus::draft)(void)saveScriptTo(dialogue_script::choose_save(window));
        break;
    case SendScriptDraft:promptSendDialogue();break;
    case CopyScriptDraftPath:copyStagedDraftPath(true);break;
    case DiscardScript:
        if(!draftStageWorker.running()&&scriptResult.status==ScriptStatus::draft){
            scriptWorker.clear();scriptResult={};scriptSaved=false;savedDialogueSource.reset();
            if(sessionScriptDraft&&sessionScriptDraft->project==currentProject)sessionScriptDraft.reset();
            scriptStatus=L"Draft cleared from this view.";
            SetWindowTextW(scriptReview,L"");SetWindowTextW(scriptVisual,L"");scriptEditors(true);
        }break;
    }
}
void pickReviewedInputs(const scene_ui::Report& report){
    wchar_t result[32768]{};
    OPENFILENAMEW dialog{};dialog.lStructSize=sizeof(dialog);dialog.hwndOwner=window;
    dialog.lpstrFilter=L"Reviewed inputs JSON (*.json)\0*.json\0";
    dialog.lpstrInitialDir=projectFolder.c_str();dialog.lpstrTitle=L"Choose reviewed inputs from the active project";
    dialog.lpstrFile=result;dialog.nMaxFile=DWORD(std::size(result));
    dialog.Flags=OFN_EXPLORER|OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_DONTADDTORECENT;
    if(!GetOpenFileNameW(&dialog)){
        if(CommDlgExtendedError())productionBindingNotice=L"Could not open the file chooser.";
        return;
    }
    try{
        productionBinding=production_desk::bridge::choose(projectFolder,report,fs::path(result));
        productionBindingNotice=L"File selected. Check inputs to verify it.";
    }catch(const std::exception& e){productionBindingNotice=scene_ui::problem(e);}
    catch(...){productionBindingNotice=L"That is not a reviewed inputs file for this scene.";}
}
bool setProductionLength(const wstring& text){
    try{
        productionTarget=production_duration_ui::budget::plan(production_duration_ui::budget::parse(text));
        closeProductionLength();return true;
    }catch(const std::exception& e){productionLengthStatus=scene_ui::problem(e);}
    catch(...){productionLengthStatus=L"Use whole seconds or minutes:seconds.";}
    return false;
}
void applyProductionLengthChoice(UINT choice){
    if(choice==production_duration_ui::custom){
        productionLengthEdit=true;productionLengthEditor.begin(productionTarget);
    }else (void)production_duration_ui::apply(choice,productionTarget);
}
void action(int id);
#if defined(ODDTAKE_TEST_PRODUCTION_START)
UINT (*productionStartTestMenu)(int,HMENU)=nullptr;
fs::path (*productionStartTestWorksheet)()=nullptr;
fs::path (*productionStartTestSavedDraft)()=nullptr;
int (*productionQualityTestConfirm)(const wstring&,UINT)=nullptr;
int (*productionArchiveTestConfirm)(const wstring&,UINT)=nullptr;
#endif
UINT productionMenuChoice(int id,HMENU menu){
#if defined(ODDTAKE_TEST_PRODUCTION_START)
    if(productionStartTestMenu)return productionStartTestMenu(id,menu);
#endif
    POINT point{};GetCursorPos(&point);
    RECT anchor{point.x,point.y,point.x+1,point.y+1};
    if(const auto control=find_if(hits.begin(),hits.end(),[&](const Hit& item){return item.id==id;});control!=hits.end()){
        POINT origin{LONG(control->box.X*scale),LONG(control->box.Y*scale)};
        POINT corner{LONG(control->box.GetRight()*scale),LONG(control->box.GetBottom()*scale)};
        ClientToScreen(window,&origin);ClientToScreen(window,&corner);
        anchor={origin.x,origin.y,corner.x,corner.y};
    }
    const wchar_t* title=L"Choose an option";
    if(id==model_hub::Category)title=L"Model type";
    else if(id==model_hub::Filter)title=L"Filter models";
    else if(id==model_hub::Sort)title=L"Sort models";
    else if(id==ProductionProjects)title=L"Switch project";
    else if(id==PickAutoShot)title=L"All shots for this script";
    else if(id==PickAutoScriptSource)title=L"Choose script source";
    else if(id==ArchiveAutoProduction)title=L"Archive a production or final film";
    else if(id==RestoreAutoProduction)title=L"Restore a production or final film";
    else if(id==ProductionDelivery)title=L"Delivery size";
    else if(id==ProductionLength)title=L"Scene length";
    else if(id==ProductionResolution)title=L"Working resolution";
    else if(id==ProductionFps)title=L"Frame rate";
    else if(id==ProductionQuality)title=L"Render quality";
    else if(id==SendScriptDraft||id==StageSavedDraft)title=L"Copy draft to project";
    else if(id==DeskPickCast)title=L"Project cast";
    else if(id>=DeskNamedPreset&&id<DeskNamedPreset+5)title=L"Installed local voices";
    return studio_popup::Popup::run(window,anchor,title,studio_popup::menuItems(menu));
}
HMENU savedDraftDestinationMenu(){
    const auto menu=CreatePopupMenu();
    if(!menu)return nullptr;
    bool ok=AppendMenuW(menu,MF_STRING|MF_GRAYED,0,L"Stage a copy in…")&&AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    for(size_t i=0;i<projectIndex.entries.size()&&ok;++i)
        ok=AppendMenuW(menu,MF_STRING,production_start::firstNamed+UINT(i),
                       production_start::menuLabel(projectIndex.entries[i].name).c_str())!=FALSE;
    if(!ok){DestroyMenu(menu);return nullptr;}
    return menu;
}
bool beginDraftStaging(const wstring& destination,const production_draft_stage::Source& source,bool fromDialogue){
    auto& notice=fromDialogue?scriptStatus:assetsStatus;
    if(draftStageWorker.running()||source.file.empty())return false;
    try{
        const auto entry=projectIndex.find(destination);
        if(!entry)throw runtime_error("Choose a named project. Built-in and Untitled workspaces cannot receive drafts.");
        production_draft_stage::Target target{projectIndex.location(destination),entry->id,entry->name};
        if(!SetTimer(window,8,90,nullptr))throw runtime_error("Could not monitor the native draft staging job.");
        draftStageWorker.start(target,source);
        autoStageProjectInFlight=destination;draftStageFromDialogue=fromDialogue;
        notice=L"Staging a copy in "+target.name+L". The saved source stays unchanged.";
        return true;
    }catch(const std::exception& e){KillTimer(window,8);notice=scene_ui::problem(e);}
    catch(...){KillTimer(window,8);notice=L"Could not stage the draft. The saved source is unchanged.";}
    return false;
}
void promptSendDialogue(){
    if(!scriptPane||!scriptSaved||!savedDialogueSource||draftStageWorker.running())return;
    if(!projectIndex.available||projectIndex.entries.empty()){
        scriptStatus=L"Create a named project first. Then use Project Assets → Stage saved draft.";
        return;
    }
    const auto menu=savedDraftDestinationMenu();
    if(!menu){scriptStatus=L"Could not open the project chooser.";return;}
    const auto choice=productionMenuChoice(SendScriptDraft,menu);
    DestroyMenu(menu);
    if(choice<production_start::firstNamed||size_t(choice-production_start::firstNamed)>=projectIndex.entries.size())return;
    const auto id=projectIndex.entries[choice-production_start::firstNamed].id;
    (void)beginDraftStaging(id,*savedDialogueSource,true);
}
void promptStageSavedDraft(){
    if((!assetsPane&&!productionScriptReview)||!supportsAssets()||draftStageWorker.running()||sceneStyleForm)return;
    const auto path=production_draft_stage::choose(window,projectFolder);
    if(!path.empty()){
        (void)beginDraftStaging(currentProject,{path,{}},false);
        if(productionScriptReview)productionScriptNotice=assetsStatus;
    }
}
void copyStagedDraftPath(bool fromDialogue){
    if(draftStageWorker.running()||!draftStageResult||!draftStageResult->ready())return;
    if(fromDialogue?!scriptPane||!scriptStagedHere(*draftStageResult):
        !assetsPane||currentProject!=draftStageResult->target.id)return;
    auto& status=fromDialogue?scriptStatus:assetsStatus;
    status=copyScenePath(draftStageResult->directory.native())?
        L"Draft path copied. Next: add voice recordings in Project Assets.":
        L"Could not copy the path. The Production draft is unchanged.";
}
void switchProductionProject(UINT command){
    if(!canSwitchProductionProject()||!command)return;
    if(command==production_start::untitled){
        if(currentProject.empty())return;
        clearProject();restoreProductionDraft();showProduction();
        SetWindowTextW(window,L"Untitled  -  ODDTAKE");
        return;
    }
    wstring choice;
    if(command==production_start::builtIn)choice=projects::legacy;
    else if(projectIndex.available&&command>=production_start::firstNamed&&
            size_t(command-production_start::firstNamed)<projectIndex.entries.size())
        choice=projectIndex.entries[command-production_start::firstNamed].id;
    if(choice.empty()||choice==currentProject)return;
    try{
        if(projectIndex.available)projectIndex.select(choice);
        activateProject(choice);showProduction();
    }catch(...){productionProjectNotice=L"Could not open that project. Use Projects to locate its project.json.";}
}
void importFirstProductionWorksheet(){
    if(!supportsAssets()||!workspaceAssetsReady||!canSwitchProductionProject()||!productionWorksheets().empty())return;
#if defined(ODDTAKE_TEST_PRODUCTION_START)
    const auto file=productionStartTestWorksheet?productionStartTestWorksheet():pickAsset(oddtake::assets::AssetKind::workflow,true);
#else
    const auto file=pickAsset(oddtake::assets::AssetKind::workflow,true);
#endif
    if(file.empty())return;
    try{
        const auto result=production_start::importWorksheet(projectIndex.location(currentProject),file);
        if(!readAssets()){productionWorksheetNotice=assetsStatus;return;}
        productionWorksheetNotice.clear();
        sceneChoice.worksheet=result.asset.sha256;
        productionAuthoredTiming=production_duration_ui::authored(projectFolder,currentProject,sceneChoice.worksheet);
    }catch(const winrt::hresult_error& e){productionWorksheetNotice=L"Invalid worksheet: "+wstring(e.message()).substr(0,170);}
    catch(const std::exception& e){productionWorksheetNotice=scene_ui::problem(e).substr(0,210);}
}
void openSavedSessionDraft(){
    if(!productionPane||!currentProject.empty()||sceneStyleForm||productionLengthEdit)return;
    const auto pick=[](){
#if defined(ODDTAKE_TEST_PRODUCTION_START)
        if(productionStartTestSavedDraft)return productionStartTestSavedDraft();
#endif
        return production_draft_stage::choose(window,{});
    }();
    if(pick.empty())return;
    try{
        namespace a=oddtake::assets::detail;
        const auto file=a::local_path(pick,false);
        if(!a::equal(file.extension().native(),L".json"))a::fail("Select a saved Dialogue draft JSON file.");
        const auto parents=a::pin_chain(file.parent_path());
        const auto read=a::read_file(file,true);
        (void)scene_ui::native::film::checked_json(read,1024*1024,"Invalid saved Dialogue draft JSON");
        const auto result=dialogue_script::read_result(file,0);
        auto draft=makeSessionScript(result);
        if(!draft)a::fail("Choose a saved, unapproved v1 Dialogue draft with the supported writing cast.");
        sessionScriptDraft=std::move(draft);
        refreshProductionScript();
        stop();productionShowStaged=true;productionScriptReview=true;
        productionScriptNotice=L"Opened for this session. The source file is unchanged.";
    }catch(...){productionScriptNotice=L"Could not open that file. Choose a saved, unapproved Dialogue draft JSON.";}
}
void productionScriptAction(int id){
    if(!productionPane||sceneStyleForm||productionLengthEdit)return;
    if(id==OpenSavedSessionDraft){openSavedSessionDraft();return;}
    if(id==OpenProductionScript){
        stop();productionScriptReview=true;productionShowStaged=false;refreshProductionScript();
        if(currentProject==projects::legacy&&!cues.empty()&&!samples.empty()){
            production_review::Draft cut{};
            cut.project=projects::legacy;cut.title=L"Good Company";cut.prepared=true;
            for(const auto& cue:cues)cut.lines.push_back(std::wstring(names[size_t(cue.actor)])+L": "+cue.words);
            productionPreparedScript=std::move(cut);
        }else if(const auto scene=selectedSceneReport();scene&&scene->ready()){
            try{productionPreparedScript=production_review::prepared_script(projectFolder,*scene);}
            catch(...){productionScriptNotice=L"Could not verify the selected worksheet’s script.";}
        }
        return;
    }
    if(!productionScriptReview&&id!=PlayProductionReview)return;
    switch(id){
    case CloseProductionScript:
        stop();productionScriptReview=false;return;
    case StageProductionScript:
        if(supportsAssets())promptStageSavedDraft();return;
    case CopyProductionScript:
        if(supportsAssets()&&productionScriptDraft&&productionScriptDraft->project==currentProject){
            try{
                const auto checked=production_review::read_draft(oddtake::assets::detail::Project(projectFolder),
                                                                 productionScriptDraft->directory.filename().native());
                productionScriptNotice=copyScenePath(checked.directory.native())?L"Draft path copied.":L"Could not copy the path.";
            }catch(...){productionScriptNotice=L"This project’s draft can no longer be verified.";}
        }
        return;
    case ProductionScriptPrev:
        productionScriptPage=std::max(0,productionScriptPage-productionScriptRows);return;
    case ProductionScriptNext:
        if(const auto script=scriptForProductionReview();script&&productionScriptPage+productionScriptRows<int(script->lines.size()))
            productionScriptPage+=productionScriptRows;
        return;
    case ToggleProductionScript:
        stop();productionShowStaged=!productionShowStaged;productionScriptPage=0;return;
    case PlayProductionReview:{
        if(onDesk()&&currentProject==projects::legacy){
            deskPlayback(deskPosition(),!productionReviewPlaying);return;
        }
        if(productionReviewPlaying){stop();return;}
        if(currentProject==projects::legacy){
            if(samples.empty()||cues.empty())return;
            productionReviewOutput(samples);productionReviewPlaying=device&&!audioError;
            productionScriptNotice=productionReviewPlaying?L"":L"Windows audio output is unavailable.";
            return;
        }
        const auto scene=selectedSceneReport();
        if(!scene||!scene->ready())return;
        try{
            stop();auto pcm=production_review::audio(projectFolder,*scene);productionReviewPcm=std::move(pcm);
            productionReviewOutput(productionReviewPcm);productionReviewPlaying=device&&!audioError;
            productionScriptNotice=productionReviewPlaying?L"":L"Windows audio output is unavailable.";
        }catch(const std::exception& e){productionScriptNotice=scene_ui::problem(e);}
        catch(...){productionScriptNotice=L"Could not verify this project’s audio.";}
        return;
    }
    case ProductionScriptRecordings:
        if(!supportsAssets())return;
        stop();showProjects();assetAction(OpenAssets);returnAssetsToProduction=true;
        assetAction(ImportVoiceAsset);return;
    }
}
void actionDraftPreview(int id){
    namespace draft=production_desk::draft_preview;
    if(!productionPane||!productionQueuePane)return;
    if(id==GenerateDraftPreview){
        if(!canGenerateDraftPreview()||!SetTimer(window,9,180,nullptr))return;
        try{
            auto source=draft::from_queue(*productionCreate.spec(),productionCreate.event());
            draftPreviewWorker.start(source);
            draftPreviewPending=std::move(source);draftPreviewNotice.clear();
        }catch(const std::exception& e){KillTimer(window,9);draftPreviewNotice=scene_ui::problem(e);}
        catch(...){KillTimer(window,9);draftPreviewNotice=L"Could not start the local draft preview builder.";}
    }else if(id==OpenDraftPreview&&draftPreviewResult&&sameDraftPreviewQueue(draftPreviewResult->source)){
        try{
            draftPreviewNotice=draft::open(window,*draftPreviewResult)?
                L"Opened the unapproved draft in your default video player.":L"Windows could not open this MP4.";
        }catch(const std::exception& e){draftPreviewNotice=scene_ui::problem(e);}
        catch(...){draftPreviewNotice=L"Could not verify or open the draft MP4.";}
    }
}
fs::path pickFinalJson(const wchar_t* title){
    wchar_t result[32768]{};OPENFILENAMEW dialog{};
    dialog.lStructSize=sizeof(dialog);dialog.hwndOwner=window;
    dialog.lpstrFilter=L"Project JSON (*.json)\0*.json\0";
    dialog.lpstrInitialDir=projectFolder.c_str();dialog.lpstrTitle=title;
    dialog.lpstrFile=result;dialog.nMaxFile=DWORD(std::size(result));
    dialog.Flags=OFN_EXPLORER|OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_DONTADDTORECENT;
    return GetOpenFileNameW(&dialog)?fs::path(result):fs::path{};
}
void actionFinalExport(){
    namespace final=production_desk::final_export;
    namespace draft=production_desk::draft_preview;
    if(!productionPane||!finalExportControls().enabled)return;
    try{
        std::optional<final::Source> source;
        bool publish=false;
        if(finalExportResult&&selectedFinalQueue(finalExportResult->source.queue)){
            if(finalExportResult->state==final::State::published){
                if(!final::open(window,*finalExportResult))
                    finalExportNotice=L"Windows could not open the verified final video.";
                return;
            }
            if(finalExportResult->state==final::State::checked){
                source=finalExportResult->source;publish=true;
            }
        }
        if(!source){
            draft::Source queue;
            if(thisCreateScene()&&productionCreate.event().state==production_desk::creation::Event::State::needsReview){
                queue=draft::from_queue(*productionCreate.spec(),productionCreate.event());
                if(!selectedFinalQueue(queue))final::a::fail("The reviewed inputs differ from this queue. Choose their original ledger.");
            }else{
                const auto receipt=pickFinalJson(L"Choose the completed production queue's job.json");
                if(receipt.empty())return;
                const auto scene=selectedSceneReport();
                const auto inputs=selectedProductionBinding();
                if(!scene||!inputs||!scene->ready())final::a::fail("Prepare and bind the selected scene first.");
                queue=final::saved_queue(projectFolder,*scene,*inputs,receipt);
            }
            const auto review=pickFinalJson(L"Choose the final review for these exact shots and soundtrack");
            if(review.empty())return;
            source=final::Source{std::move(queue),review,{}};
        }
        if(!SetTimer(window,12,120,nullptr))throw runtime_error("Could not monitor final export.");
        finalExportWorker.start(std::move(*source),publish);
        finalExportResult.reset();finalExportNotice.clear();
    }catch(const std::exception& e){KillTimer(window,12);finalExportNotice=scene_ui::problem(e);}
    catch(...){KillTimer(window,12);finalExportNotice=L"Could not start the verified final export.";}
}
bool beginUntitledWriter(){
    if(!productionPane||!currentProject.empty()||sceneStyleForm||productionLengthEdit)return false;
    untitledWritingRoute=true;productionPane=productionScriptReview=false;
    tab=1;openScript();
    if(!untitledWriterCast)scriptStatus=L"Choose the supported writing cast to continue.";
    return scriptPane;
}
void productionAction(int id){
    if(id==OpenCreateQueue||id==CloseCreateQueue||id==ProductionQueuePrev||id==ProductionQueueNext||id==CopyCreateReceipt){
        if(!productionPane||!productionCreate.spec())return;
        namespace queue=production_desk::creation::queue_ui;
        if(id==OpenCreateQueue){productionQueuePane=true;productionQueueScroll=0;productionCreateNotice.clear();}
        else if(id==CloseCreateQueue)productionQueuePane=false;
        else if(id==ProductionQueuePrev)productionQueueScroll=max(0,productionQueueScroll-queue::rows);
        else if(id==ProductionQueueNext)productionQueueScroll=min(max(0,int(productionCreate.timeline().size())-queue::rows),
                                                                 productionQueueScroll+queue::rows);
        else if(productionQueuePane&&!productionCreate.running()){
            const auto& job=productionCreate.event();
            if(production_desk::creation::safeReceipt(job.jobReceipt)){
                const auto directory=(productionCreate.spec()->directory/fs::path(job.jobReceipt)).parent_path();
                productionCreateNotice=copyScenePath(directory.native())?L"Review folder path copied.":L"Could not copy the path.";
            }
        }
        return;
    }
    if(id==ShowProduction){autoPanel=false;projectAction(ShowProduction);return;}
    if(id==ProductionAssets){
        if(!supportsAssets()||assetsPane||sceneStyleForm||creatingProject||needsDraftGuard())return;
        const bool fromProduction=productionPane;
        showProjects();assetAction(OpenAssets);returnAssetsToProduction=fromProduction;
        return;
    }
    if(!productionPane)return;
    if(id==ProductionProjects){
        if(!canSwitchProductionProject())return;
        if(const auto menu=production_start::projectMenu(projectIndex,currentProject)){
            const auto chosen=productionMenuChoice(id,menu);DestroyMenu(menu);switchProductionProject(chosen);
        }
        return;
    }
    if(id==ProductionStartCreate){
        if(!supportsAssets()&&projectIndex.available&&canSwitchProductionProject()){
            showProjects();createFromProduction=true;projectAction(BeginProject);
        }
        return;
    }
    if(id==ProductionStartWrite){
        if(currentProject==projects::legacy&&canSwitchProductionProject()){action(1);openScript();}
        else if(currentProject.empty())(void)beginUntitledWriter();
        return;
    }
    if(id==ProductionStartImport){importFirstProductionWorksheet();return;}
    if(sceneStyleForm)return;
    if(id==ProductionDelivery){
        if(productionLengthEdit||sceneInputsPane||productionShotPane||productionQueuePane||productionWorker.running())return;
        const auto& d=production_desk::dimensions(productionOutput);
        auto proposal=productionOutput.deliverySize;
        if(const auto menu=production_desk::delivery::menu(proposal,d.width,d.height)){
            const auto chosen=productionMenuChoice(id,menu);DestroyMenu(menu);
            if(production_desk::delivery::apply(chosen,proposal,d.width,d.height)&&proposal!=productionOutput.deliverySize){
                productionOutput.deliverySize=proposal;
                productionReadiness.reset();
            }
        }
        return;
    }
    const bool outputOption=id>=ProductionResolution&&id<=ProductionQuality;
    const bool durationOption=id>=ProductionLength&&id<=CancelProductionLength;
    if(!supportsAssets()&&!outputOption&&!durationOption)return;
    if(productionLengthEdit){
        if(id==ApplyProductionLength)(void)setProductionLength(editorText(productionLengthEditor.field()));
        else if(id==CancelProductionLength)closeProductionLength();
        return;
    }
    if(id==ProductionLength&&!productionShotPane&&!productionWorker.running()){
        const auto menu=production_duration_ui::menu(productionTarget,!supportsAssets());
        if(!menu)return;
        const auto chosen=productionMenuChoice(id,menu);
        DestroyMenu(menu);
        applyProductionLengthChoice(chosen);
        return;
    }
    if(id==StartCreateVideo){
        if(finalExportWorker.running())return;
        if(!productionPane||productionShotPane||productionCreate.running()||draftPreviewWorker.running()||
           productionWorker.running()||sceneWorker.running()||
           sceneStyleForm||sceneInputsPane||productionLengthEdit)return;
        const auto missing=createPrerequisite();
        if(!missing.empty())return;
        const auto scene=selectedSceneReport();
        const auto ledger=selectedProductionBinding();
        const auto checked=selectedReadiness();
        if(!scene||!ledger||!checked)return;
        if(!modelPrefs.allow(model_roles::Role::video,productionCreateNotice))return;
        if(!SetTimer(window,7,150,nullptr)){productionCreateNotice=L"Could not monitor a local video job.";return;}
        try{
            productionCreateNotice.clear();
            productionCreate.start(createEndpoint(),{projectFolder,*scene,productionOutput,*ledger,checked->shots,{},projectName});
            productionQueuePane=true;productionQueueScroll=0;
        }catch(const std::exception& e){KillTimer(window,7);productionCreateNotice=scene_ui::problem(e);}
        catch(...){KillTimer(window,7);productionCreateNotice=L"Could not start the local Create video worker.";}
    }else if(id==WorksheetPrev)productionScroll=max(0,productionScroll-1);
    else if(id==WorksheetNext)productionScroll=min(max(0,int(productionWorksheets().size())-productionRows),productionScroll+1);
    else if(id==OpenShotReadiness){
        if(const auto checked=selectedReadiness();checked&&!checked->shots.empty()){
            const auto first=std::find_if(checked->shots.begin(),checked->shots.end(),
                                        [](const auto& shot){return shot.status==production_desk::ShotStatus::blocked;});
            productionShot=first!=checked->shots.end()?int(first-checked->shots.begin()):0;
            productionShotScroll=min(productionShot,max(0,int(checked->shots.size())-videoShotRows));
            productionShotPane=true;
        }
    }else if(id==CloseShotReadiness){productionShotPane=false;}
    else if(productionShotPane&&(id==ChooseReviewedInputs||id==ClearReviewedInputs)){
        const auto report=selectedSceneReport();
        if(report&&report->ready()&&!productionWorker.running()){
            if(id==ChooseReviewedInputs)pickReviewedInputs(*report);
            else {productionBinding.reset();productionBindingNotice=L"Selection cleared; no project files changed.";}
        }
    }else if(productionShotPane&&(id==ProductionShotPrev||id==ProductionShotNext||
                                 (id>=videoShotBase&&id<videoShotBase+videoShotRows))){
        if(const auto checked=selectedReadiness();checked&&!checked->shots.empty()){
            if(id==ProductionShotPrev)productionShotScroll=max(0,productionShotScroll-videoShotRows);
            else if(id==ProductionShotNext)
                productionShotScroll=min(max(0,int(checked->shots.size())-videoShotRows),productionShotScroll+videoShotRows);
            else productionShot=min(int(checked->shots.size())-1,productionShotScroll+id-videoShotBase);
        }
    }else if(id==CheckVideoReadiness){
        if(productionCreate.running())return;
        productionCreateNotice.clear();
        const auto report=selectedSceneReport();
        if(!report||!report->ready()||report->visual_style!=sceneChoice.visual_style||productionWorker.running()||sceneInputsPane)return;
        if(!SetTimer(window,6,80,nullptr))return;
        try{
            productionReadiness.reset();productionBindingNotice.clear();
            const auto binding=selectedProductionBinding();
            productionWorker.start(projectFolder,*report,productionOutput,binding?
                                   optional<production_desk::bridge::BindingFile>(*binding):nullopt);
        }catch(...){
            KillTimer(window,6);
            productionReadiness.emplace();
            productionReadiness->project=currentProject;productionReadiness->package=report->package;
            productionReadiness->issue=L"Could not start checks. Try again.";
            productionReadiness->style=report->visual_style;productionReadiness->output=productionOutput;
            productionReadiness->receiptHash=report->receiptHash;
            if(const auto binding=selectedProductionBinding())productionReadiness->bindingsHash=binding->hash;
        }
    }else if(outputOption&&!productionShotPane&&!productionWorker.running()){
        const auto pick=id==ProductionFps?production_desk::Picker::fps:
                        id==ProductionQuality?production_desk::Picker::quality:production_desk::Picker::resolution;
        const auto menu=production_desk::menu(pick,productionOutput);
        if(!menu)return;
        const auto chosen=productionMenuChoice(id,menu);
        DestroyMenu(menu);
        if(pick==production_desk::Picker::resolution&&production_desk::applyResolution(chosen,productionOutput))
            productionReadiness.reset();
    }
}
void openWorkspaceTab(int id,bool discardCast){
    if(!canEnterWorkspaceTab())return;
    if(sceneStyleForm){
        sceneStyleStatus=id==0?L"Save or cancel the style before opening Cast.":
                               L"Save or cancel the style before opening Dialogue.";
        SetFocus(sceneStyleEditor.field(0));return;
    }
    if(!projectsPane&&!productionPane){
        if(tab==id)return;
        if(id==1&&!discardCast&&unsavedCastWork()){
            guardProjects=true;guardProduction=false;guardWorkspaceTab=1;
            SetFocus(window);return;
        }
    }
    if(projectsPane)projectAction(ReturnToProject);
    if(productionPane){
        closeProductionLength();
        productionPane=productionShotPane=productionQueuePane=productionScriptReview=false;
        sceneInputsPane=false;
    }
    if(designer)abandonDesigner();
    if(creatingCharacter)closeCreate();
    stop();audioError=false;
    if(tab!=id){
        if(id==1){castActor=actor;if(actor>=0&&actor<2)dialogueActor=actor;actor=cues.empty()?-1:dialogueActor;}
        else {if(actor>=0)dialogueActor=actor;actor=castActor;}
        tab=id;refreshSheet();refreshVoice();
    }
    scriptEditors(tab==1&&scriptPane);
}
bool currentTimingPreview(){
    const auto scene=selectedSceneReport();
    return scene&&timingResult&&timingResult->ready()&&timingResult->source.project==currentProject&&
        timingResult->source.package==scene->package&&timingResult->source.receiptHash==scene->receiptHash&&
        projects::equal(timingResult->directory.native(),projectFolder.native());
}
void timingAction(){
    if(timingWorker.running()||productionCreate.running()||deskWriter.running()||draftPreviewWorker.running()||finalExportWorker.running()||deskVoiceWorker.running())return;
    try{
        if(currentTimingPreview()){
            timingNotice=production_desk::timing_preview::open(window,*timingResult)?
                L"Opened timing preview. No generated picture.":L"Windows could not open this MP4.";
            return;
        }
        const auto report=selectedSceneReport();
        if(!report||!report->ready()){timingNotice=L"Prepare the selected scene before making a timing preview.";return;}
        if(!SetTimer(window,11,120,nullptr))throw runtime_error("Could not monitor timing preview.");
        timingWorker.start(projectFolder,*report);
        timingNotice=L"Building timing cards with the prepared dialogue. No shots are being generated.";
    }catch(const std::exception& e){KillTimer(window,11);timingNotice=scene_ui::problem(e);}
}
bool collectTimingPreview(){
    return oddtake::ui::apply_completed_worker([&]{return timingWorker.poll();},[&](auto complete){
        KillTimer(window,11);
        timingResult=std::move(complete);
        timingNotice=timingResult->ready()?L"Timing preview ready. Click Open to play it.":timingResult->notice;
    });
}

void openDeskNamedVoices(){
    if(!supportsAssets()||draftStageWorker.running()||deskWriter.running()||deskVoiceWorker.running())return;
    if(!productionScriptDraft||productionScriptDraft->project!=currentProject)return;
    if(!productionScriptDraft->voiceCues.empty()){
        deskDraft().notice=L"Use Auto Produce with the staged script for custom timing. Manual worksheets use separate timing.";
        return;
    }
    if(!deskCastMatches(*productionScriptDraft)){
        deskDraft().notice=L"The speaking cast changed. Use my dialogue to stage those roles again.";
        return;
    }
    if(!deskScriptMatches(*productionScriptDraft,deskDraft().script)){
        deskDraft().notice=L"These lines are not the saved draft. Use my dialogue to stage the current text first.";
        return;
    }
    try{
        auto latest=named_voice::read(*productionScriptDraft,currentProject,projectFolder);
        if(!deskVoiceSetup||deskVoiceSetup->project!=latest.project||deskVoiceSetup->draft!=latest.draft||
           deskVoiceSetup->scriptHash!=latest.scriptHash){
            auto brief=dialogue_brief::normalize(deskDraft().premise);
            for(auto& ch:brief)if(ch==L'\n'||ch==L'\t')ch=L' ';
            latest.setting=dialogue_brief::trimmed(brief);
            deskVoiceSetup=std::move(latest);deskVoiceBundle.reset();
        }else deskVoiceSetup->options=std::move(latest.options);
        deskVoiceNotice=deskVoiceBundle?L"Complete dry recordings are saved. Prepare to review the timed dialogue.":
            L"Choose a distinct local voice for every actor. No voice is assigned automatically.";
    }catch(const winrt::hresult_error& e){deskVoiceSetup.reset();deskVoiceBundle.reset();deskVoiceNotice=wstring(e.message()).substr(0,250);}
     catch(const std::exception& e){deskVoiceSetup.reset();deskVoiceBundle.reset();deskVoiceNotice=scene_ui::problem(e);}
    deskVoicePane=true;deskGuide=1;SetFocus(window);
}
void chooseDeskNamedPreset(int id){
    if(!deskVoiceActive()||!deskVoiceSetup||deskVoiceWorker.running())return;
    const auto row=size_t(id-DeskNamedPreset);
    if(row>=deskVoiceSetup->actors.size())return;
    auto& edit=*deskVoiceSetup;
    const auto menu=CreatePopupMenu();if(!menu)return;
    AppendMenuW(menu,MF_STRING|MF_GRAYED,0,L"Choose an installed local voice");
    for(size_t i=0;i<edit.options.size();++i){
        const auto& preset=edit.options[i];
        const bool current=edit.actors[row].preset==preset.key;
        const bool used=std::any_of(edit.actors.begin(),edit.actors.end(),[&](const auto& actor){
            if(&actor==&edit.actors[row]||actor.preset.empty())return false;
            return std::any_of(edit.options.begin(),edit.options.end(),[&](const auto& p){
                return p.key==actor.preset&&p.token==preset.token;
            });
        });
        auto label=production_desk::creation::wide(preset.key);
        if(used)label+=L" (assigned)";
        AppendMenuW(menu,MF_STRING|(current?MF_CHECKED:0)|(used?MF_GRAYED:0),UINT_PTR(i+1),label.c_str());
    }
    const auto pick=productionMenuChoice(id,menu);DestroyMenu(menu);
    if(!pick||pick>edit.options.size())return;
    const auto old=edit.actors[row].preset;
    edit.actors[row].preset=edit.options[pick-1].key;
    for(size_t i=0;i<edit.actors.size();++i)if(i!=row&&!edit.actors[i].preset.empty()){
        const auto other=std::find_if(edit.options.begin(),edit.options.end(),[&](const auto& p){return p.key==edit.actors[i].preset;});
        if(other!=edit.options.end()&&other->token==edit.options[pick-1].token){
            edit.actors[row].preset=old;return;
        }
    }
    if(old!=edit.actors[row].preset){
        deskVoiceBundle.reset();deskVoiceNotice=L"Voice selection updated. Generate to create a new candidate.";
    }
}
void startDeskNamedVoice(bool prepare){
    if(!deskVoiceActive()||!deskVoiceSetup||deskVoiceWorker.running()||sceneWorker.running()||productionWorker.running()||
       productionCreate.running()||timingWorker.running()||draftPreviewWorker.running()||deskWriter.running()||scriptWorker.running()||provider.running()||finalExportWorker.running())return;
    try{
        if(!deskVoiceSettingReady())throw runtime_error("Choose a distinct voice for every actor and enter the scene setting.");
        if(prepare&&(!deskVoiceBundle||sceneChoice.custom_style||!sceneStyleSelectionNotice.empty()))
            throw runtime_error("Choose a built-in visual style and generate complete voices first.");
        auto scope=*deskVoiceSetup;
        scope.setting=wstring(dialogue_brief::trimmed(scope.setting));
        if(!prepare&&!modelPrefs.allow(model_roles::Role::dialogue,deskVoiceNotice))return;
        if(!SetTimer(window,13,150,nullptr))throw runtime_error("Could not monitor the local voice worker.");
        deskVoiceWorker.start(std::move(scope),prepare?deskVoiceBundle:nullopt,prepare?sceneChoice.visual_style:string{});
        deskVoiceNotice=prepare?L"Verifying complete recordings and preparing exact scene timing.":
            L"Generating selected voices locally on the CPU. No picture is being generated.";
        SetFocus(window);
    }catch(const std::exception& e){if(!deskVoiceWorker.running())KillTimer(window,13);deskVoiceNotice=scene_ui::problem(e);}
}
void collectDeskNamedVoice(){
    auto completed=deskVoiceWorker.poll();if(!completed)return;
    KillTimer(window,13);
    if(!deskVoiceSetup||completed->project!=currentProject||completed->draft!=deskVoiceSetup->draft||
       !projects::equal(completed->directory.native(),projectFolder.native()))return;
    if(!completed->issue.empty()){deskVoiceNotice=std::move(completed->issue);return;}
    if(completed->bundle){
        deskVoiceBundle=std::move(completed->bundle);
        deskVoiceNotice=L"Local recordings saved. Prepare to review dialogue and timing. Not approved.";
        return;
    }
    if(!completed->scene)return;
    auto& [report,selection]=*completed->scene;
    if(report.visual_style!=sceneChoice.visual_style||sceneChoice.custom_style||!readAssets()){
        deskVoiceNotice=L"The scene was saved, but the active style or project assets changed. Review before selecting it.";
        return;
    }
    clearSceneSelection(true);
    sceneChoice.worksheet=std::move(selection.worksheet);sceneChoice.script=std::move(selection.script);
    sceneChoice.voices=std::move(selection.voices);
    productionBinding.reset();productionBindingNotice.clear();productionReadiness.reset();
    sceneReport=std::move(report);timingResult.reset();timingNotice.clear();
    deskVoiceNotice=L"Scene prepared. Open Preview & Produce to make the dialogue timing board.";
    if(onDesk()&&deskVoiceActive())deskGuide=3;
}

#if defined(ODDTAKE_TEST_PRODUCTION_START)
fs::path (*productionDeskTestCastReference)()=nullptr;
#endif
constexpr UINT deskBuiltinReference=300;
void stageDeskBuiltinReference(size_t index){
    if(index>=gallery::names.size()||!supportsAssets()||!workspaceAssetsReady||draftStageWorker.running()||
       deskWriter.running()||deskVoiceWorker.running())return;
    fs::path chosen;
#if defined(ODDTAKE_TEST_PRODUCTION_START)
    if(productionDeskTestCastReference)chosen=productionDeskTestCastReference();
    else
#endif
    chosen=cast::chooseSheet(window);
    if(chosen.empty())return;
    auto& d=deskDraft();
    try{
        const oddtake::assets::detail::Project project(projectFolder);
        if(project.id!=currentProject)throw runtime_error("The selected project changed.");
        const auto staged=cast::pending_builtin::stage(project,voice::ids[index],chosen);
        d.notice=wstring(gallery::names[index])+(staged.reused?L"'s reference is already staged.":L"'s reference was staged.")+
                 L" Cast and voice are unchanged.";
    }catch(const std::exception& e){d.notice=scene_ui::problem(e);}
    catch(...){d.notice=L"Could not stage this character reference. Cast and voice are unchanged.";}
}
constexpr UINT deskBuiltinActivate=320;
void activateDeskBuiltin(size_t index){
    if(index>=std::size(cast::builtin_identity::entries)||!supportsAssets()||!workspaceAssetsReady||
       draftStageWorker.running()||deskWriter.running()||deskVoiceWorker.running())return;
    auto& d=deskDraft();
    const auto& entry=cast::builtin_identity::entries[index];
    try{
        const oddtake::assets::detail::Project project(projectFolder);
        if(project.id!=currentProject)throw runtime_error("The selected project changed.");
        const auto member=castLibrary.activateBuiltin(project,entry.key);
        d.notice=member.name+L" added to project Cast. Select them to use their lines. No voice was chosen.";
    }catch(const std::exception& e){d.notice=scene_ui::problem(e);}
    catch(...){d.notice=L"Could not activate this reference. No voice was changed.";}
}
void chooseDeskCast(){
    auto& draft=deskDraft();
    auto menu=CreatePopupMenu();if(!menu)return;
    AppendMenuW(menu,MF_STRING|MF_GRAYED,0,L"Select up to five characters");
    for(size_t i=0;i<castLibrary.members.size()&&i<200;i++){
        const auto& member=castLibrary.members[i];
        const bool included=std::find(draft.cast.begin(),draft.cast.end(),member.id)!=draft.cast.end();
        wstring label;
        for(auto c:member.name){label+=c;if(c==L'&')label+=c;}
        AppendMenuW(menu,MF_STRING|(included?MF_CHECKED:0)|(!included&&draft.cast.size()>=5?MF_GRAYED:0),
            UINT_PTR(1+i),label.c_str());
    }
    if(workspaceAssetsReady){
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        for(size_t i=0;i<gallery::names.size();++i){
            const auto label=L"Stage approved reference for built-in "+wstring(gallery::names[i])+L"...";
            AppendMenuW(menu,MF_STRING,deskBuiltinReference+i,label.c_str());
            const auto activate=L"Activate staged "+wstring(gallery::names[i])+L" in this project";
            AppendMenuW(menu,MF_STRING,deskBuiltinActivate+i,activate.c_str());
        }
    }
    const auto pick=productionMenuChoice(DeskPickCast,menu);DestroyMenu(menu);
    if(pick>=deskBuiltinReference&&pick<deskBuiltinReference+gallery::names.size()){
        stageDeskBuiltinReference(pick-deskBuiltinReference);
    }else if(pick>=deskBuiltinActivate&&pick<deskBuiltinActivate+gallery::names.size()){
        activateDeskBuiltin(pick-deskBuiltinActivate);
    }else if(pick>0&&pick<=castLibrary.members.size()){
        const auto& id=castLibrary.members[pick-1].id;
        const auto found=std::find(draft.cast.begin(),draft.cast.end(),id);
        if(found!=draft.cast.end())draft.cast.erase(found);
        else if(draft.cast.size()<5)draft.cast.push_back(id);
        draft.notice.clear();
        if(!draft.voiceCues.empty()){
            draft.voiceCues.clear();draft.requireNewPreview();
            draft.notice=L"Cast changed. Set voice times again for these speakers.";
        }
    }
}
wstring deskCastLabel(){
    const auto& cast=deskDraft().cast;
    return cast.empty()?L"Choose cast":to_wstring(cast.size())+L" selected";
}
void startDeskWriter(bool surprise=false){
    if(deskWriter.running()||scriptWorker.running()||draftStageWorker.running()||deskVoiceWorker.running()||!supportsAssets())return;
    auto& draft=deskDraft();
    if(draft.cast.empty()){draft.notice=L"Choose the characters for this story first.";return;}
    if(!draft.script.empty()&&MessageBoxW(window,L"Replace this script if the writer returns an editable draft? Rough drafts will be marked for review.",
        L"Generate script",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES)return;
    const bool automaticScene=surprise&&dialogue_brief::trimmed(draft.premise).empty();
    const auto brief=dialogue_brief::prepare(automaticScene?wstring(L"Surprise me."):draft.premise);
    if(!brief.ready()){
        draft.notice=brief.issue==dialogue_brief::Issue::empty?
            L"Describe the scene first, or choose Let AI Decide.":dialogue_brief::problem(brief.issue);
        return;
    }
    dialogue_script::Scope scope{projectFolder,currentProject};
    for(const auto& id:draft.cast){
        const auto member=std::find_if(castLibrary.members.begin(),castLibrary.members.end(),
            [&](const auto& m){return m.id==id;});
        if(member==castLibrary.members.end()){draft.notice=L"The cast changed. Select the characters again.";return;}
        scope.cast.emplace_back(member->id,member->name);
    }
    auto runtime=dialogue_script::find_runtime();
    if(!runtime.ready()){draft.notice=runtime.missing;return;}
    if(!modelPrefs.allow(model_roles::Role::writer,draft.notice,&runtime.writerChoice))return;
    try{
        deskWriter.start(runtime,brief,&scope,&draft.types,automaticScene);
        if(!SetTimer(window,10,120,nullptr))throw runtime_error("Could not monitor named-project writer");
        deskWritingScope=std::move(scope);deskWritingOriginal=draft.script;
        draft.notice=L"Writing locally. Your current text stays until an editable draft is ready.";
        deskGuide=1;
    }catch(...){deskWriter.clear();deskWritingScope.reset();draft.notice=L"Could not start the local writer.";}
}
void updateDeskWriter(){
    if(!deskWriter.running())return;
    auto result=deskWriter.poll();
    if(result.status==ScriptStatus::waiting)return;
    KillTimer(window,10);
    auto scope=std::move(deskWritingScope);deskWritingScope.reset();deskWriter.clear();
    if(!scope||currentProject!=scope->project||!projects::equal(projectFolder.native(),scope->folder.native()))return;
    auto& draft=deskDraft();
    const bool ready=result.status==ScriptStatus::draft;
    auto script=dialogue_script::editor_dialogue(result);
    if(script.empty()){
        draft.notice=result.body.empty()?L"The writer returned no editable dialogue. Your script is unchanged.":result.body;
        return;
    }
    if(draft.script!=deskWritingOriginal){
        draft.notice=L"Kept your edits. Generate again when you want to replace them.";return;
    }
    if(script.size()>16000){draft.notice=L"The draft is too large for this editor. No script was replaced.";return;}
    draft.script=script;
    draft.voiceCues.clear();
    draft.lineChange.reset();
    if(ready){
        draft.generatedText=std::move(script);
        draft.generated=std::move(result);
        draft.roughText.clear();
        draft.roughFeedback.reset();
        draft.notice=L"Draft ready to edit. Stage draft to keep its shot notes and choose voices.";
    }else{
        draft.roughText=std::move(script);
        draft.generatedText.clear();
        draft.generated.reset(); // Rough dialogue can be saved, not staged as a checked scene.
        draft.roughFeedback=rough_draft_feedback::fromWriter(result);
        draft.notice=L"Rough draft kept in the editor.";
    }
    if(onDesk()&&deskGuide==1&&deskEditStep==1){
        deskBriefSync=true;SetWindowTextW(deskBrief,draft.script.c_str());deskBriefSync=false;
    }
}

void importDeskScript(){
    if(!onDesk()||deskGuide!=1||deskVoiceActive()||!supportsAssets()||!workspaceAssetsReady)return;
    const auto path=pickAsset(oddtake::assets::AssetKind::script);
    if(path.empty())return;
    auto& d=deskDraft();
    const auto imported=importChosenAsset(path,oddtake::assets::AssetKind::script);
    if(!imported){d.notice=assetsStatus;return;}
    if(d.script.find_first_not_of(L" \r\n\t")!=wstring::npos){
        d.notice=L"Script in Project Assets. Your open text was kept.";
        return;
    }
    const auto& row=imported->asset;
    try{
        namespace a=oddtake::assets::detail;
        const a::Project project(projectIndex.location(currentProject));
        const auto stored=project.root/row.stored_path;
        const auto parents=a::pin_chain(stored.parent_path());
        const auto file=a::read_file(stored,true);
        if(row.bytes>65536){
            d.notice=L"Script saved in Project Assets, but it does not fit in the editor.";
            return;
        }
        if(a::length(file)!=row.bytes||a::digest(file,row.bytes)!=row.sha256){
            d.notice=L"The saved script could not be verified. No editor text was changed.";
            return;
        }
        const auto text=a::text(file,65536);
        wstring editor;
        for(size_t i=0;i<text.size();++i){
            if(text[i]==L'\r'||text[i]==L'\n'){
                if(text[i]==L'\r'&&i+1<text.size()&&text[i+1]==L'\n')++i;
                editor+=L"\r\n";
            }else editor+=text[i];
        }
        if(editor.size()>16000){
            d.notice=L"Script saved in Project Assets, but it does not fit in the editor.";
            return;
        }
        d.script=std::move(editor);
        d.voiceCues.clear();
        d.lineChange.reset();
        d.generated.reset();
        d.generatedText.clear();
        d.roughText.clear();
        d.roughFeedback.reset();
        if(deskBrief&&deskEditStep==1){
            deskBriefSync=true;SetWindowTextW(deskBrief,d.script.c_str());deskBriefSync=false;
        }
        d.notice=L"Script loaded in the editor. The original is in Project Assets.";
    }catch(const std::exception&){
        d.notice=L"Script saved in Project Assets, but could not be loaded in the editor.";
    }
}

void stageDeskAuthored(){
    if(!onDesk()||deskGuide!=1||deskVoiceActive()||!supportsAssets()||draftStageWorker.running()||
       deskWriter.running()||deskVoiceWorker.running())return;
    auto& d=deskDraft();
    const auto parsed=parseDeskAuthored(d.script);
    if(parsed.bad){d.notice=L"Check line "+std::to_wstring(parsed.bad)+L": use Name: words, up to 24 lines of 500 characters.";return;}
    if(parsed.lines.empty()){d.notice=L"Add one dialogue line per speaker turn.";return;}
    for(const auto& line:parsed.lines){
        const bool galleryName=std::any_of(gallery::names.begin(),gallery::names.end(),
            [&](const auto name){return oddtake::assets::detail::equal(line.speaker,name);});
        if(galleryName&&std::none_of(castLibrary.members.begin(),castLibrary.members.end(),
            [&](const auto& member){return member.name==line.speaker;})){
            d.notice=L"Line "+std::to_wstring(line.number)+L": "+wstring(line.speaker)+
                L" is gallery-only here. Your text is safe; use a project cast or an existing scene package.";
            return;
        }
    }
    if(d.cast.empty()){d.notice=L"Choose the speaking characters in Cast on the left first.";return;}
    namespace a=oddtake::assets::detail;
    using namespace winrt::Windows::Data::Json;
    JsonObject result;
    a::json_string(result,L"schema",L"oddtake-authored-dialogue");
    result.SetNamedValue(L"version",JsonValue::CreateNumberValue(1));
    a::json_string(result,L"project_id",currentProject);
    a::json_string(result,L"title",L"Authored dialogue");
    JsonArray identities,turns;
    vector<pair<wstring,wstring>> actors;
    for(const auto& id:d.cast){
        const auto member=std::find_if(castLibrary.members.begin(),castLibrary.members.end(),[&](const auto& m){return m.id==id;});
        if(member==castLibrary.members.end()){d.notice=L"The cast changed. Choose the active speakers again.";return;}
        JsonObject identity;
        a::json_string(identity,L"id",id);a::json_string(identity,L"name",member->name);
        a::json_string(identity,L"role",actors.empty()?L"lead":actors.size()==1?L"counterpart":L"support");
        actors.emplace_back(id,member->name);identities.Append(identity);
    }
    std::set<wstring> used;
    for(const auto& line:parsed.lines){
        const auto match=std::find_if(actors.begin(),actors.end(),[&](const auto& m){return m.second==line.speaker;});
        if(match==actors.end()){
            d.notice=L"Line "+std::to_wstring(line.number)+L": "+wstring(line.speaker)+
                L" isn't in the selected cast. Use the exact active Cast name.";
            return;
        }
        JsonObject turn;
        a::json_string(turn,L"speaker",match->second);a::json_string(turn,L"speaker_id",match->first);
        a::json_string(turn,L"say",wstring(line.speech));turns.Append(turn);
        used.insert(match->first);
    }
    const bool directedPair=actors.size()==2&&used.size()==1&&oddtake::scene_preparation::draft::directed_listener(d.voiceCues);
    for(const auto& missing:actors)if(!used.contains(missing.first)&&!directedPair){
        d.notice=actors.size()==2?L"For a silent listener choose a camera view under Timing, then stage again.":
            missing.second+L" has no lines. Remove them from the speaking cast or give them a line.";
        return;
    }
    result.SetNamedValue(L"cast",identities);result.SetNamedValue(L"turns",turns);
    fs::path directory;
    try{
        directory=fs::temp_directory_path()/(L"oddtake-production-source-"+voice::tag());
        if(!fs::create_directory(directory))throw runtime_error("Could not make a local draft staging folder.");
        const auto source=directory/L"draft.json";
        if(d.fromAutoPreview||!d.roughText.empty())d.requireNewPreview();
        script_voice::attach(result,d.voiceCues);
        voice::writeJson(source,result);
        if(beginDraftStaging(currentProject,{source,{}},false)){
            deskStageSource=source;deskStageProject=currentProject;deskStageAuthored=true;
            d.notice=L"Staging your exact lines without the scriptwriter.";
            return;
        }
        d.notice=assetsStatus;
    }catch(const std::exception& e){d.notice=scene_ui::problem(e);}
    if(!directory.empty()){DeleteFileW((directory/L"draft.json").c_str());RemoveDirectoryW(directory.c_str());}
}

void editAutoDraft(const production_auto::retake::Index& review){
    if(!review.editable()||currentProject!=review.owner||projectFolder!=review.project)return;
    wstring exact;
    std::vector<wstring> ids;
    for(const auto& [id,name]:review.editorCast){
        const auto member=std::find_if(castLibrary.members.begin(),castLibrary.members.end(),[&](const auto& actor){
            return actor.id==id&&actor.name==name;
        });
        if(member==castLibrary.members.end()){autoMessage=L"The draft's original Cast changed. Its text is still available.";return;}
        ids.push_back(id);
    }
    for(size_t n=0;n<review.lines.size();++n){
        if(!exact.empty())exact+=L"\r\n";
        exact+=review.lineSpeakers[n]+L": "+review.lines[n];
    }
    if(exact.size()>16000){autoMessage=L"The saved draft is too large for the script editor.";return;}
    auto& edit=deskDraft();
    if(!edit.script.empty()&&dialogue_brief::normalize(edit.script)!=dialogue_brief::normalize(exact)&&
       MessageBoxW(window,L"Replace the current editable script with this draft? The saved preview and staged scripts stay unchanged.",
                   L"Edit draft",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES)return;
    script_voice::VoiceCues edits;
    optional<dialogue_script::Result> generated;
    if(review.stagedScript){
        try{
            const auto prior=production_review::read_draft(oddtake::assets::detail::Project(projectFolder),review.stagedScript->id);
            if(prior.metadataHash!=review.stagedScript->metadataHash||prior.textChanged||prior.castIds!=ids)
                throw runtime_error("Staged voice times changed.");
            edits=prior.voiceCues;
            if(!prior.authored)generated=script_voice::reopen(prior);
        }catch(...){autoMessage=L"Cannot verify the original staged lines. Open the saved script instead.";return;}
    }
    edit.script=exact;edit.cast=std::move(ids);edit.generated=std::move(generated);edit.generatedText=edit.generated?exact:L"";
    edit.voiceCues=std::move(edits);
    edit.fromAutoPreview=true;
    edit.lineChange.reset();
    if(!review.scriptWarning.empty())edit.requireNewPreview();
    edit.roughText=review.scriptWarning.empty()?wstring{}:exact;
    edit.roughFeedback.reset();
    if(!review.scriptWarning.empty())edit.roughFeedback=rough_draft_feedback::fromAuto(review.scriptWarning);
    edit.notice=review.scriptWarning.empty()?L"Saved draft copied for editing. Stage your lines before previewing them.":
        L"Rough draft: "+review.scriptWarning;
    closeAutoPlayer();autoPanel=false;deskGuide=1;deskVoicePane=false;deskFocus=false;deskEditStep=-1;
    ShowWindow(autoPremise,SW_HIDE);SetFocus(window);
}
// An export and the scene preview it came from are separate jobs. Let the
// user pick one and confirm that exact ID; never infer it from the last worker.
void changeAutoArchive(bool restore){
    const auto project=projectFolder;
    const auto owner=currentProject;
    const auto available=[&]{
        return autoVisible()&&projectFolder==project&&currentProject==owner&&!viewingEarlierReview()&&
               !autoWorker.running()&&!autoTakes[owner].pending();
    };
    if(!available())return;
    try{
        const auto entries=production_auto::archive::list(project,owner,restore);
        if(entries.empty()){
            autoMessage=restore?L"No archived productions or films in this project.":
                                L"No finished or failed productions to archive.";
            return;
        }
        // Keep each page within the native popup's 512-item limit.
        constexpr size_t pageSize=100;
        size_t offset=0;
        UINT pickedId=0;
        do{
            const auto menu=CreatePopupMenu();
            if(!menu)throw runtime_error("menu");
            const auto stop=min(entries.size(),offset+pageSize);
            if(offset)AppendMenuW(menu,MF_STRING,501,L"Newer productions");
            for(size_t n=offset;n<stop;++n){
                const auto& item=entries[n];
                wstring label=item.kind()+L"  "+item.shortId();
                if(!restore&&item.folder==autoTakes[owner].index.base)label+=L"  (current)";
                if(!restore&&item.folder==autoFilm.parent_path())label+=L"  (latest film)";
                if(!item.reviewId.empty())label+=L"  from "+item.reviewId.substr(0,8);
                label+=L"  "+item.localTime();
                if(!item.title.empty())label+=L"  /  "+item.title;
                AppendMenuW(menu,MF_STRING,UINT(n-offset+1),label.c_str());
            }
            if(stop<entries.size())AppendMenuW(menu,MF_STRING,502,L"Older productions");
            pickedId=productionMenuChoice(restore?RestoreAutoProduction:ArchiveAutoProduction,menu);
            DestroyMenu(menu);
            if(!available()||!pickedId)return;
            if(pickedId==501&&offset)offset-=pageSize;
            else if(pickedId==502&&stop<entries.size())offset+=pageSize;
            else if(pickedId>stop-offset)return;
            else break;
        }while(true);
        const auto& item=entries[offset+pickedId-1];
        const wstring question=wstring(restore?L"Restore ":L"Archive ")+(item.film()?L"this final film?":L"this production?");
        wstring body=question+L"\n\n"+projectName+L"  /  "+item.kind();
        body+=L"  /  "+item.localTime();
        if(!item.title.empty())body+=L"\n"+item.title;
        body+=L"\nRun: "+item.folder.filename().native();
        if(!item.reviewId.empty())body+=L"\nFrom production: "+item.reviewId;
        if(!restore){
            body+=item.film()?L"\n\nOnly this film is hidden. Its production stays unchanged.":
                              L"\n\nOnly this production is hidden. Its exported films stay unchanged.";
            body+=L"\nNo files are deleted. Use Restore archived to bring it back.";
        }else body+=L"\n\nNewer work stays current.";
        constexpr UINT flags=MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2;
#if defined(ODDTAKE_TEST_PRODUCTION_START)
        const int choice=productionArchiveTestConfirm?productionArchiveTestConfirm(body,flags):
#else
        const int choice=
#endif
            MessageBoxW(window,body.c_str(),question.c_str(),flags);
        if(choice!=IDYES||!available())return;
        production_auto::archive::toggle(project,owner,dialogue_script::find_runtime().checkout,item);
        if(autoWorker.owner==owner&&autoWorker.jobFolder()==item.folder){
            autoWorker.owner.clear();autoWorker.message.clear();
        }
        closeAutoPlayer();autoViewingScript=false;autoScriptPage=0;
        refreshAutoFilm();
        chromeFocus=restore?ArchiveAutoProduction:RestoreAutoProduction;
        autoMessage=item.film()?L"Final film ":L"Production ";
        autoMessage+=restore?L"restored. Newer work stays current.":L"archived. No files were deleted.";
    }catch(...){
        autoMessage=L"Could not update the archive. Wait for any jobs to finish, then reopen Auto produce and try again.";
    }
}
void autoProductionAction(int id){
    if(id==OpenAutoProduction){
        if(!productionPane||!supportsAssets()||!workspaceAssetsReady)return;
        autoMessage.clear();
        if(autoFormProject!=currentProject){
            autoFormProject=currentProject;autoCast={};
            autoScriptSource=AutoScriptSource::choose;autoStagedPicked.reset();
            const auto& draft=deskDraft();
            if(draft.cast.size()==2&&autoCastMember(draft.cast[0])&&autoCastMember(draft.cast[1]))
                std::copy_n(draft.cast.begin(),2,autoCast.begin());
            const auto chosenStyle=sceneChoice.visual_style;
            autoStyle=std::any_of(visual_style::choices().begin(),visual_style::choices().end(),
                [&](const auto& look){return look.id==chosenStyle;})?chosenStyle:"random";
            SetWindowTextW(autoPremise,draft.premise.c_str());
            autoPremiseFromDesk=rawEditorText(autoPremise);
        }else if(!autoWorker.running()&&rawEditorText(autoPremise)==autoPremiseFromDesk){
            // Carry a revised idea across, but never overwrite an edit in Auto produce.
            SetWindowTextW(autoPremise,deskDraft().premise.c_str());
            autoPremiseFromDesk=rawEditorText(autoPremise);
        }
        if(!autoWorker.running()&&!autoCastReady()){
            vector<wstring> withSheets;
            for(const auto& member:castLibrary.members)
                if(!castLibrary.sheetPath(member).empty())withSheets.push_back(member.id);
            for(auto& memberId:autoCast)if(!autoCastMember(memberId))memberId.clear();
            if(withSheets.size()==2){
                if(autoCast[0].empty())autoCast[0]=projects::equal(autoCast[1],withSheets[0])?withSheets[1]:withSheets[0];
                if(autoCast[1].empty())autoCast[1]=projects::equal(autoCast[0],withSheets[0])?withSheets[1]:withSheets[0];
            }
        }
        closeAutoPlayer();autoViewingScript=false;autoScriptPage=0;
        refreshAutoStaged();refreshAutoFilm();
        const auto& current=deskDraft();
        if(current.lineChange&&current.needsStagedPreviews&&autoTakes[currentProject].reviewable()&&
           !autoReviewScriptCurrent(autoTakes[currentProject]))
            autoMessage=L"Out of date: the script changed. Existing previews still play. Stage the edited script for a new preview.";
        autoPanel=true;
        return;
    }
    if(id==OpenProductionReferences){
        if(!supportsAssets()||autoWorker.running()||!workspaceAssetsReady||(autoVisible()&&viewingEarlierReview()))return;
        try{
            refreshAutoStaged();
            auto stage=autoScriptSource==AutoScriptSource::useStaged?autoStagedPicked:autoStagedOffer;
            const bool other=approvedFrames&&approvedFrames->matches(stage);
            if(production_references::show(window,projectIndex.location(currentProject),stage,other)){
                readAssets();
                if(autoVisible())autoMessage=L"References saved. Pictures only apply to the reviewed shot; video is for review.";
            }
        }catch(const std::exception& e){
            const auto message=scene_ui::problem(e);
            MessageBoxW(window,message.c_str(),L"Production References",MB_OK|MB_ICONWARNING);
        }
        return;
    }
    if(!autoVisible())return;
    if(id==CloseAutoProduction){
        closeAutoPlayer();autoViewingEarlierReview=false;autoPanel=false;
        ShowWindow(autoPremise,SW_HIDE);SetFocus(window);
        return;
    }
    if(id==ToggleEarlierAutoReview){
        if(autoWorker.running())return;
        const bool wasEarlier=viewingEarlierReview();
        closeAutoPlayer();autoViewingScript=false;autoScriptPage=0;autoMessage.clear();
        refreshAutoFilm();
        if(!wasEarlier){
            autoViewingEarlierReview=autoEarlierReview.available();
            if(!autoViewingEarlierReview)autoMessage=L"No previous complete preview is available.";
        }
        return;
    }
    const bool earlier=viewingEarlierReview();
    if(earlier&&id!=OpenAutoFilm&&id!=CloseAutoPlayer&&id!=ShowAutoScript&&
       id!=AutoScriptPrev&&id!=AutoScriptNext&&id!=PickAutoShot&&id!=PlayAutoShot&&
       !(id>=AutoShotsPrev&&id<=AutoShotRowThree))return;
    if(id==AutoUseCastPortraits){
        if(autoWorker.running()||!autoStagedPicked||autoStagedPicked->requiresFrames)return;
        approvedFrames.reset();
        autoMessage=L"Using standard Cast portraits for this preview. Any saved frames stay intact.";
        return;
    }
    if(id==AutoChooseFrames){
        if(autoWorker.running()||autoScriptSource!=AutoScriptSource::useStaged||!autoScriptReady()||!autoStagedPicked->canReviewFrames())return;
        const auto stage=*autoStagedPicked;
        const auto folder=projectFolder;
        const auto owner=currentProject;
        const std::array<fs::path,2> sheets={castLibrary.sheetPath(*autoCastMember(stage.cast[0])),castLibrary.sheetPath(*autoCastMember(stage.cast[1]))};
        try{
            const auto chosen=coverage_review::approve(folder,owner,stage,sheets,
                [&](const auto& title){return coverage_review::choose(window,title);},
                [&](const auto& title,const auto& reason,const auto& bytes){return coverage_review::confirm(window,title,reason,bytes);},
                [&](const auto& options){return coverage_review::chooseVisible(window,options);},
                [&](const auto& title,const auto& reason,const auto& bytes,const auto& prior){
                    return coverage_review::confirmVisible(window,title,reason,bytes,prior);
                });
            if(!autoVisible()||currentProject!=owner||projectFolder!=folder||!autoScriptReady()||autoStagedPicked!=stage)return;
            if(chosen)approvedFrames=chosen;
            autoMessage=chosen?L"Frames ready. Preview scenes when you choose.":L"No new frame set was approved. No preview started.";
        }catch(const std::exception& e){autoMessage=scene_ui::problem(e);}
         catch(...){autoMessage=L"Cannot verify the selected reference. Check the staged script and PNG files.";}
        return;
    }
    if(id==ArchiveAutoProduction||id==RestoreAutoProduction){
        changeAutoArchive(id==RestoreAutoProduction);return;
    }
    if(id==OpenAutoFilm){
        closeAutoPlayer();
        autoFilm=production_auto::latestFilm(projectFolder);
        if(autoFilm.empty())autoMessage=L"The last final film is no longer available in this project.";
        else if(reinterpret_cast<INT_PTR>(ShellExecuteW(window,L"open",autoFilm.c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32)
            autoMessage=L"Windows could not open the completed film.";
        else autoMessage.clear();
        return;
    }
    if(id==OpenAutoJobFolder){
        const auto folder=autoWorker.owner==currentProject?autoWorker.jobFolder():fs::path{};
        if(folder.empty()||reinterpret_cast<INT_PTR>(ShellExecuteW(window,L"open",folder.c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32)
            autoMessage=L"Windows could not open the production job folder.";
        else autoMessage.clear();
        return;
    }
    if(id==CloseAutoPlayer){closeAutoPlayer();return;}
    if(id==ShowAutoScript){
        closeAutoPlayer();autoViewingScript=!autoViewingScript;autoScriptPage=0;return;
    }
    if(id==AutoScriptPrev||id==AutoScriptNext){
        const auto& review=shownAutoReview();
        if(review.reviewable()&&(autoViewingScript||!review.available())){
            if(id==AutoScriptNext)++autoScriptPage;
            else if(autoScriptPage)--autoScriptPage;
        }
        return;
    }
    if(id==CancelAutoTake){
        if(autoWorker.owner==currentProject&&autoWorker.canCancel()){
            autoMessage.clear();
            autoWorker.cancelRetake();
        }
        return;
    }
    if(autoWorker.running())return;
    auto& takes=shownAutoReview();
    if(id==EditAutoDraft){editAutoDraft(takes.index);return;}
    if(id==KeepAutoTake){
        if(takes.pending()){
            closeAutoPlayer();takes.keep();autoMessage=L"Kept the selected shot.";
        }
        return;
    }
    if(id>=AutoShotsPrev&&id<=AutoShotRowThree){
        if(!takes.reviewable()||takes.pending()||autoWorker.running())return;
        constexpr int perPage=3;
        const auto start=takes.browseStart(perPage);
        const auto page=(start-1)/perPage;
        if(id==AutoShotsPrev||id==AutoShotsNext){
            const auto last=(takes.index.expectedShots-1)/perPage;
            takes.browsePage=std::clamp(page+(id==AutoShotsNext?1:-1),0,last);
        }else{
            const int number=start+id-AutoShotRowOne;
            if(number>takes.index.expectedShots)return;
            closeAutoPlayer();takes.selectNumber(number);autoViewingScript=false;autoMessage.clear();
        }
        return;
    }
    if(id==PickAutoShot){
        if(takes.pending()||autoWorker.running()||!takes.reviewable())return;
        const auto project=currentProject,hash=production_auto::retake::a::widen_ascii(takes.index.hash);
        const auto menu=CreatePopupMenu();
        if(!menu)return;
        for(int n=1;n<=takes.index.expectedShots;++n){
            const auto label=production_start::menuLabel(L"Shot "+to_wstring(n)+L"  /  "+
                production_auto::retake::shotStateText(takes.shotState(n)));
            AppendMenuW(menu,MF_STRING|(n==takes.selectedNumber()?MF_CHECKED:0),UINT(n),label.c_str());
        }
        const auto picked=productionMenuChoice(id,menu);
        DestroyMenu(menu);
        if(autoVisible()&&project==currentProject&&!autoWorker.running()&&viewingEarlierReview()==earlier){
            auto& current=shownAutoReview();
            if(picked&&picked<=UINT(current.index.expectedShots)&&!current.pending()&&
               production_auto::retake::a::widen_ascii(current.index.hash)==hash){
                closeAutoPlayer();current.selectNumber(int(picked));autoViewingScript=false;autoMessage.clear();
            }
        }
        return;
    }
    if(id==PlayAutoShot||id==PreviewAutoTake){
        try{
            const auto fresh=earlier?production_auto::previousCompleteReviewIndex(
                projectFolder,currentProject,autoTakes[currentProject].index.base):
                production_auto::latestReviewIndex(projectFolder,currentProject);
            takes.requireDiscovered(projectFolder,currentProject,fresh);
            const bool candidate=id==PreviewAutoTake;
            fs::path media;
            if(candidate)media=takes.checkedPreview();
            else{
                try{media=takes.currentShot();}
                catch(...){
                    takes.unavailable[takes.selectedNumber()]=L"The saved preview file is missing, unreadable or has changed.";
                    throw;
                }
            }
            closeAutoPlayer();autoViewingScript=false;
            if(!autoPlayer.open(window,media)||!SetTimer(window,16,80,nullptr)){
                closeAutoPlayer();autoMessage=L"ODDTAKE could not play this shot on this PC.";
            }else{
                autoPlayerCandidate=candidate;autoPlayerWaiting=true;
                autoMessage=L"Opening shot preview...";
            }
        }catch(const std::exception& e){autoMessage=scene_ui::problem(e);}
        catch(...){autoMessage=L"The requested shot is no longer available.";}
        return;
    }
    if(id==AutoPremiseFocus){if(autoScriptSource==AutoScriptSource::writeNew)SetFocus(autoPremise);return;}
    if(id==PickAutoScriptSource){
        refreshAutoStaged();
        const auto menu=CreatePopupMenu();
        if(!menu)return;
        AppendMenuW(menu,MF_STRING|(autoScriptSource==AutoScriptSource::writeNew?MF_CHECKED:0),1,L"Write a new script");
        const auto title=autoStagedOffer?L"Use staged: "+production_start::menuLabel(autoStagedOffer->title):L"No usable staged script";
        AppendMenuW(menu,MF_STRING|(autoStagedOffer?0:MF_GRAYED)|
            (autoScriptSource==AutoScriptSource::useStaged&&autoStagedOffer&&autoStagedOffer==autoStagedPicked?MF_CHECKED:0),2,title.c_str());
        const auto selectedSource=productionMenuChoice(id,menu);
        DestroyMenu(menu);
        if(selectedSource==1){
            autoScriptSource=AutoScriptSource::writeNew;autoStagedPicked.reset();autoMessage.clear();
        }else if(selectedSource==2&&autoStagedOffer){
            autoStagedPicked=autoStagedOffer;autoScriptSource=AutoScriptSource::useStaged;autoMessage.clear();
        }
        return;
    }
    if(id==AutoLead||id==AutoPartner||id==AutoStyle){
        if(id!=AutoStyle&&autoScriptSource==AutoScriptSource::useStaged)return;
        const auto menu=CreatePopupMenu();
        if(!menu)return;
        const auto slot=id==AutoLead?0u:1u;
        if(id==AutoStyle){
            AppendMenuW(menu,MF_STRING|(autoStyle=="random"?MF_CHECKED:0),1,L"Random");
            for(size_t n=0;n<visual_style::choices().size();++n){
                const auto& look=visual_style::choices()[n];
                AppendMenuW(menu,MF_STRING|(autoStyle==look.id?MF_CHECKED:0),n+2,visual_style::widen(look.label).c_str());
            }
        }else for(size_t n=0;n<castLibrary.members.size()&&n<200;++n){
            const auto& member=castLibrary.members[n];
            if(castLibrary.sheetPath(member).empty())continue;
            wstring label;
            for(auto letter:member.name){label+=letter;if(letter==L'&')label+=letter;}
            AppendMenuW(menu,MF_STRING|(projects::equal(member.id,autoCast[slot])?MF_CHECKED:0)|
                (projects::equal(member.id,autoCast[1-slot])?MF_GRAYED:0),n+1,label.c_str());
        }
        const auto picked=productionMenuChoice(id,menu);
        DestroyMenu(menu);
        if(!picked)return;
        if(id==AutoStyle){
            if(picked==1)autoStyle="random";
            else if(picked-2<visual_style::choices().size())autoStyle=visual_style::choices()[picked-2].id;
        }else if(picked<=castLibrary.members.size()&&autoCastMember(castLibrary.members[picked-1].id)&&
                !projects::equal(castLibrary.members[picked-1].id,autoCast[1-slot])){
            autoCast[slot]=castLibrary.members[picked-1].id;
        }
        autoMessage.clear();
        return;
    }
    if(id==RunAutoProduction||id==GenerateAutoTake||id==ApproveAutoTake||id==ProduceAutoFilm){
        bool confirmedNotes=false;
        optional<production_auto::PictureReference> requestPicture;
        if(id==GenerateAutoTake){
            refreshAutoStaged();
            if(!takes.available()||takes.index.partial||!autoReviewScriptCurrent(takes)){
                autoMessage=L"Retake needs a verified shot and its exact saved script. No other shot was changed.";
                return;
            }
        }
        if(id==ProduceAutoFilm){
            refreshAutoStaged();
            if(!autoReviewScriptCurrent(takes)){
                autoMessage=L"Preview updated script before producing this cut.";return;
            }
            const auto availability=production_auto::preview_availability::beforeProduce(takes);
            if(!availability.complete){
                autoMessage=production_auto::preview_availability::blocked(availability);
                return;
            }
        }
        if((id==RunAutoProduction||id==ProduceAutoFilm)&&takes.pending()){
            autoMessage=L"Use the new take or keep the current shot first.";return;
        }
        if(id==RunAutoProduction){
            if(autoScriptSource==AutoScriptSource::useStaged)refreshAutoStaged();
            if(autoScriptSource==AutoScriptSource::useStaged&&autoStagedPicked&&autoStagedPicked->canReviewFrames()){
                const bool approved=approvedFrames&&approvedFrames->matches(autoStagedPicked);
                if(autoStagedPicked->requiresFrames&&!approved){autoMessage=L"Choose and approve the required shot frames first.";return;}
                if(approved&&!approvedFrames->intact(projectFolder)){
                    autoMessage=L"The approved frame set changed. Review it again before previewing.";
                    return;
                }
            }
            if(!autoScriptReady()){
                autoMessage=autoScriptSource==AutoScriptSource::choose?L"Choose a script source first.":
                    autoScriptSource==AutoScriptSource::useStaged?
                        (autoStagedIssue.empty()?L"The staged draft changed. Select it again.":autoStagedIssue):
                        L"Select two active characters with reference sheets in this project's Cast.";
                return;
            }
            try{
                const auto staged=autoScriptSource==AutoScriptSource::useStaged?autoStagedPicked:nullopt;
                requestPicture=production_references::request(projectFolder,staged,approvedFrames&&approvedFrames->matches(staged));
            }catch(const std::exception& e){autoMessage=scene_ui::problem(e);return;}
            catch(...){autoMessage=L"Reopen Production References before previewing.";return;}
        }
        if(productionCreate.running()||deskWriter.running()||scriptWorker.running()||scriptLineWriter.running()||
           deskVoiceWorker.running()||provider.running()||draftPreviewWorker.running()||finalExportWorker.running()){
            autoMessage=L"Wait for the current local model job to finish.";
            return;
        }
        auto runtime=dialogue_script::find_runtime();
        if(!runtime.ready()){autoMessage=runtime.missing;return;}
        // Selecting an existing take and exporting it never require inference.
        if(id==RunAutoProduction){
            if(autoScriptSource==AutoScriptSource::writeNew&&
               !modelPrefs.allow(model_roles::Role::writer,autoMessage,&runtime.writerChoice))return;
            if(!modelPrefs.allow(model_roles::Role::dialogue,autoMessage))return;
        }
        if((id==RunAutoProduction||id==GenerateAutoTake)&&!modelPrefs.allow(model_roles::Role::video,autoMessage))return;
        if(id==ProduceAutoFilm&&!takes.index.partial&&!takes.index.scriptWarning.empty()){
            autoMessage=L"Edit and preview the script before producing the final film.";return;
        }
        if(id==ProduceAutoFilm&&!takes.index.partial&&!takes.qualityNotes().empty()){
            wstring shots;
            for(const auto& shot:takes.index.shots)if(shot.qualityNote()&&!shot.qualityConfirmed){
                if(!shots.empty())shots+=L", ";
                shots+=to_wstring(shot.number);
            }
            const auto question=L"Automatic motion review left notes on shots "+shots+
                L". Keep these takes as-is and produce the film?\n\nChoose No to keep reviewing. No shot will be regenerated.";
            constexpr UINT flags=MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2;
#if defined(ODDTAKE_TEST_PRODUCTION_START)
            if(productionQualityTestConfirm)confirmedNotes=productionQualityTestConfirm(question,flags)==IDYES;
            else
#endif
                confirmedNotes=MessageBoxW(window,question.c_str(),L"Use the selected takes?",flags)==IDYES;
            if(!confirmedNotes)return;
        }
        if(!SetTimer(window,15,400,nullptr)){
            autoMessage=L"Could not monitor automatic production. Try again.";
            return;
        }
        try{
            closeAutoPlayer();
            if(id==RunAutoProduction){
                const bool usingStaged=autoScriptSource==AutoScriptSource::useStaged;
                autoWorker.start(runtime,{projectFolder,currentProject,usingStaged?L"":editorText(autoPremise),
                    autoSelectedCast(),autoStyle,usingStaged?autoStagedPicked:nullopt,deskDraft().types,
                    usingStaged?deskDraft().premise:wstring{},
                    usingStaged&&approvedFrames&&approvedFrames->matches(autoStagedPicked)?approvedFrames->hash:string{},requestPicture});
            }
            else autoWorker.startRetake(runtime,projectFolder,currentProject,takes,
                id==ProduceAutoFilm?production_auto::Task::produce:
                id==ApproveAutoTake?production_auto::Task::approve:production_auto::Task::generate,confirmedNotes);
            autoMessage.clear();
        }catch(const std::exception& e){
            KillTimer(window,15);
            autoMessage=scene_ui::problem(e);
        }catch(...){
            KillTimer(window,15);
            autoMessage=L"The selected film is unavailable. Reopen Auto produce.";
        }
    }
}

void hubAction(int id){
    namespace mh=model_hub;
    hub.notice.clear();
    if(id==mh::ToggleRole&&hub.selected>=0&&hub.selected<int(hub.inventory.rows.size())){
        using Action=mh::Record::Action;
        const auto shown=hub.inventory.rows[size_t(hub.selected)];
        const auto roleAction=shown.action(hub.installedOnly);
        if(!hub.match(shown)||roleAction==Action::none)return;
        refreshHub();
        const auto& row=hub.inventory.rows[size_t(hub.selected)];
        if(row.pack!=shown.pack||!hub.match(row)||row.action(hub.installedOnly)!=roleAction){
            hub.selected=-1;hub.notice=L"Model or engine changed. Please select it again.";return;
        }
        const auto name=row.name;
        if(!modelPrefs.save(row.job(),roleAction==Action::disable?L"off":row.key())){
            hub.notice=L"Could not verify this choice. Check Model Hub before starting a job.";refreshHub();return;
        }
        refreshHub();
        const auto& saved=hub.inventory.rows[size_t(hub.selected)];
        if(!hub.match(saved))hub.selected=-1;
        hub.notice=name+(roleAction==Action::disable?L" disabled for new jobs. Saved work is unchanged.":
            !saved.selectable?L" restored as default. ODDTAKE still checks its local files and engine before use.":
            L" selected for new jobs.");
        return;
    }
    if(id==mh::Source&&hub.selected>=0&&hub.selected<int(hub.inventory.rows.size())){
        const auto page=mh::linkFor(hub.inventory.rows[size_t(hub.selected)].pack).page;
        if(page&&INT_PTR(ShellExecuteW(window,L"open",page,nullptr,nullptr,SW_SHOWNORMAL))<=32)
            hub.notice=L"Could not open Hugging Face. Check your default browser.";
        return;
    }
    if(id==mh::Search){
        ShowWindow(hub.edit,SW_SHOWNA);SetFocus(hub.edit);return;
    }
    SetFocus(window);
    if(id==mh::Clear){SetWindowTextW(hub.edit,L"");return;}
    if(id==mh::Refresh){refreshHub();return;}
    if(id==mh::Reset){hub.reset();return;}
    if(id==mh::Installed||id==mh::Local){
        hub.reset();hub.installedOnly=id==mh::Installed;return;
    }
    if(id>=mh::Row&&id<mh::Row+int(hub.inventory.rows.size())){
        hub.selected=hub.selected==id-mh::Row?-1:id-mh::Row;return;
    }
    const auto pick=[&](int& value,const auto& options){
        auto menu=CreatePopupMenu();
        if(!menu)return;
        for(int i=0;i<int(std::size(options));++i)
            AppendMenuW(menu,MF_STRING|(value==i?MF_CHECKED:0),i+1,options[i]);
        const UINT choice=productionMenuChoice(id,menu);
        DestroyMenu(menu);
        if(choice&&choice<=std::size(options))value=int(choice)-1;
    };
    if(id>=mh::Writers&&id<=mh::Images)hub.category=hub.category==id-mh::Local?0:id-mh::Local;
    else if(id==mh::Category)pick(hub.category,mh::categories);
    else if(id==mh::Filter)pick(hub.filter,mh::filters);
    else if(id==mh::Sort)pick(hub.sort,mh::sorting);
    hub.selected=-1;
}
void action(int id){
    if(id<0||(id==StartCreateVideo&&deskVoiceWorker.running()))return;
    if(id!=ChooseVisualStyle&&visualStylePicker.view())visualStylePicker.close(false);
    if(id>=OpenAutoProduction&&id<=OpenProductionReferences){autoProductionAction(id);return;}
    if(id>=DeskMin&&id<=DeskClose){
        if(id==DeskClose)PostMessageW(window,WM_CLOSE,0,0);
        else if(id==DeskMin)PostMessageW(window,WM_SYSCOMMAND,SC_MINIMIZE,0);
        else ShowWindow(window,IsZoomed(window)?SW_RESTORE:SW_MAXIMIZE);
        return;
    }
    if(id==model_hub::Open){
        if(!settingsPage&&!canOpenSettings())return;
        showSettings(true);hub.active=true;refreshHub();return;
    }
    if(id==DeskSettings){
        if(hub.active){leaveHub();SetFocus(window);}
        if(!settingsPage&&canOpenSettings())showSettings(true);
        return;
    }
    if(hub.active&&id>=model_hub::Open){hubAction(id);return;}
    if(settingsPage){
        using namespace desktop_settings;
        auto next=desktopPrefs.options;
        if(id==SettingsExit)next&=~closeToTray;
        else if(id==SettingsTray)next|=closeToTray;
        else if(id==SettingsMinimize)next^=minimizeToTray;
        else if(id==SettingsMaximized)next^=startMaximized;
        else{
            if(id==ShowProduction||id==ShowProjects||id==0||id==1||id==ProductionAssets){
                const bool resume=id==ShowProduction&&onDesk();
                showSettings(false);
                if(!resume)action(id);
            }
            return;
        }
        if(next!=desktopPrefs.options)
            desktopNotice=desktopPrefs.save(next)?L"Saved on this PC.":L"Could not save your preference. Nothing changed.";
        return;
    }
    if(id==ScriptOpenStaged){openStagedEditor();return;}
    if(id>=ScriptTimingBase&&id<ScriptTimingBase+scriptRewriteRows){
        editVoiceTiming(size_t(scriptRewritePage+id-ScriptTimingBase));return;
    }
    if(onDesk()&&deskGuide==1&&!deskVoiceActive()&&id>=ScriptEditBase&&id<ScriptEditBase+scriptRewriteRows){
        editScriptLine(size_t(scriptRewritePage+id-ScriptEditBase));return;
    }
    if(onDesk()&&deskGuide==1&&!deskVoiceActive()&&id==ScriptGoChangedScene){
        const auto changed=deskDraft().lineChange;
        if(!changed||!changed->playable||changed->project!=projectFolder||!deskDraft().needsStagedPreviews||
           autoWorker.running()||!workspaceAssetsReady)return;
        auto& current=autoTakes[currentProject];
        optional<production_auto::retake::Index> found;
        try{found=production_auto::latestReviewIndex(projectFolder,currentProject);}catch(...){}
        if(!found||found->base!=changed->review||found->hash!=changed->reviewHash||
           !sameReviewDialogue(*found,deskDraft(),changed->baseScript)){
            deskDraft().lineChange->playable=false;
            deskDraft().notice=L"The earlier scene preview changed. Open Auto produce to see what's available.";return;
        }
        autoProductionAction(OpenAutoProduction);
        if(!autoVisible()||current.index.base!=changed->review||current.index.hash!=changed->reviewHash)return;
        const auto it=std::find_if(current.index.shots.begin(),current.index.shots.end(),
                                     [&](const auto& row){return size_t(row.number)==changed->line;});
        if(it==current.index.shots.end())return;
        current.selected=size_t(it-current.index.shots.begin());
        autoViewingEarlierReview=false;autoViewingScript=false;
        autoMessage=L"Scene "+to_wstring(changed->line)+
            L" is out of date. You can play the old preview. No new render started.";
        return;
    }
    if(onDesk()&&deskGuide==1&&!deskVoiceActive()&&id>=ScriptRewriteBase&&id<=ScriptRewriteNext){
        if(id>=ScriptRewriteBase&&id<ScriptRewriteBase+scriptRewriteRows)startScriptRewrite(size_t(scriptRewritePage+id-ScriptRewriteBase));
        else if(id==KeepScriptRewrite)keepScriptRewrite();
        else if(id==UseScriptRewrite)reviewScriptRewrite();
        else if(id==ScriptRewritePrev)scriptRewritePage=max(0,scriptRewritePage-scriptRewriteRows);
        else if(id==ScriptRewriteNext&&scriptRewritePage+scriptRewriteRows<int(deskScriptLines().size()))scriptRewritePage+=scriptRewriteRows;
        return;
    }
    if(onDesk()&&id>=DeskInfo){
        if(id==DeskContinueProduction&&supportsAssets()&&!settingsPage&&!deskFocus&&!autoVisible()){
            using A=production_navigation::Action;
            switch(deskNext().action){
            case A::script: action(DeskGuide+1);break;
            case A::cast: action(DeskPickCast);break;
            case A::add_character: action(0);if(!productionPane&&!projectsPane&&!tab)action(NewCharacter);break;
            case A::write: action(DeskRunWriter);break;
            case A::surprise: action(DeskSurprise);break;
            case A::stage_draft: action(DeskStageGenerated);break;
            case A::stage_dialogue: action(DeskStageAuthored);break;
            case A::setup_previews:{
                const auto draftId=productionScriptDraft->directory.filename().native();
                action(OpenAutoProduction); // Navigates only. RunAutoProduction remains a separate click.
                if(!autoVisible()||autoWorker.running())break;
                const auto& picked=deskDraft().cast;
                const bool castMatches=picked.empty()||(autoStagedOffer&&picked.size()==2&&
                    std::equal(picked.begin(),picked.end(),autoStagedOffer->cast.begin(),
                        [](const auto& a,const auto& b){return projects::equal(a,b);}));
                if(autoStagedOffer&&projects::equal(autoStagedOffer->id,draftId)&&castMatches){
                    autoScriptSource=AutoScriptSource::useStaged;autoStagedPicked=autoStagedOffer;
                }else {
                    autoScriptSource=AutoScriptSource::choose;autoStagedPicked.reset();
                    autoMessage=autoStagedOffer&&!castMatches?L"The chosen Cast differs from the saved script. Return to Script to stage your changes.":
                        autoStagedIssue.empty()?L"This saved script couldn't be selected. Return to Script without replacing it.":autoStagedIssue;
                }
                SetFocus(window);break;
            }
            case A::open_previews: action(OpenAutoProduction);SetFocus(window);break;
            case A::back_to_script: action(DeskNamedVoiceBack);break;
            case A::generate_voices: action(DeskNamedVoiceGenerate);break;
            case A::prepare_voices: action(DeskNamedVoicePrepare);break;
            case A::prepare_worksheet: action(PrepareAssets);break;
            case A::check_worksheet: action(CheckVideoReadiness);break;
            case A::review_worksheet: action(OpenShotReadiness);break;
            case A::generate_worksheet: action(StartCreateVideo);break;
            case A::open_worksheet_queue: action(OpenCreateQueue);break;
            default: break;
            }
        }
        else if(id==DeskComposerModels){
            if(sceneComposerVisible()&&canOpenSettings())action(model_hub::Open);
        }
        else if(id==DeskRoughFeedback)reviewDeskRoughFeedback();
        else if(id==DeskBriefFocus)SetFocus(deskBrief);
        else if(id>=DeskGuide&&id<DeskGuide+4){
            deskGuide=id-DeskGuide;
            if(deskGuide==1)deskVoicePane=false;
            SetFocus(window);
        }
        else if(id>=DeskType&&id<DeskType+scene_types::optionCount&&sceneComposerVisible())deskDraft().types.toggle(id-DeskType);
        else if(id==DeskGuidePreview)deskGuide=3;
        else if(id==DeskTimingPreview)timingAction();
        else if(id==DeskNamedVoices)openDeskNamedVoices();
        else if(id==DeskNamedVoiceBack){deskVoicePane=false;SetFocus(window);}
        else if(id>=DeskNamedPreset&&id<DeskNamedPreset+5)chooseDeskNamedPreset(id);
        else if(id==DeskNamedVoiceGenerate)startDeskNamedVoice(false);
        else if(id==DeskNamedVoicePrepare)startDeskNamedVoice(true);
        else if(id==DeskNamedVoiceCancel){deskVoiceWorker.cancel();deskVoiceNotice=L"Canceling local voice generation...";}
        else if(id==DeskStageAuthored)stageDeskAuthored();
        else if(id==DeskStageGenerated&&supportsAssets()&&!draftStageWorker.running()){
            auto& d=deskDraft();
            if(!d.generated)return;
            if(d.script!=d.generatedText){
                d.notice=L"Your text was edited. Save script to keep those edits, or use the unchanged draft to stage checked shot notes.";
                return;
            }
            fs::path directory;
            try{
                directory=fs::temp_directory_path()/(L"oddtake-production-source-"+voice::tag());
                if(!fs::create_directory(directory))throw runtime_error("Could not make a local draft staging folder.");
                const auto source=directory/L"draft.json";
                auto saved=*d.generated;
                saved.data=winrt::Windows::Data::Json::JsonObject::Parse(d.generated->data.Stringify());
                script_voice::attach(saved.data,d.voiceCues);
                dialogue_script::save_draft(saved,source);
                if(beginDraftStaging(currentProject,{source,{}},false)){
                    deskStageSource=source;deskStageProject=currentProject;d.notice=L"Staging dialogue and shot notes in this project.";
                    return;
                }
                d.notice=assetsStatus;
            }catch(const std::exception& e){d.notice=scene_ui::problem(e);}
            if(!directory.empty()){DeleteFileW((directory/L"draft.json").c_str());RemoveDirectoryW(directory.c_str());}
        }
        else if(id==DeskPickCast&&supportsAssets()&&!deskWriter.running())chooseDeskCast();
        else if(id==DeskCancelWriter&&deskWriter.running()){
            deskWriter.clear();deskWritingScope.reset();KillTimer(window,10);
            deskDraft().notice=L"Writing canceled. Your existing script is unchanged.";
        }else if(id==DeskSceneUp)productionScroll=max(0,productionScroll-1);
        else if(id==DeskSceneDown)productionScroll=min(max(0,int(productionWorksheets().size())-3),productionScroll+1);
        else if(id==DeskSaveScript&&supportsAssets()&&workspaceAssetsReady){
            auto& d=deskDraft();
            if(d.script.find_first_not_of(L" \r\n\t")==wstring::npos){d.notice=L"Write or paste a script first.";return;}
            wchar_t name[MAX_PATH]=L"Scene script.txt";
            OPENFILENAMEW dialog{sizeof dialog};
            dialog.hwndOwner=window;dialog.lpstrFilter=L"Text script (*.txt)\0*.txt\0\0";
            dialog.lpstrFile=name;dialog.nMaxFile=MAX_PATH;dialog.lpstrDefExt=L"txt";
            dialog.lpstrTitle=L"Save script and add to this project";
            dialog.Flags=OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;
            if(GetSaveFileNameW(&dialog)){
                const auto bytes=winrt::to_string(winrt::hstring(d.script));
                const auto target=CreateFileW(name,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
                if(target==INVALID_HANDLE_VALUE){d.notice=L"Use a new writable filename. No file was overwritten.";return;}
                DWORD written=0;
                const bool ok=WriteFile(target,bytes.data(),DWORD(bytes.size()),&written,nullptr)&&written==bytes.size();
                CloseHandle(target);
                if(!ok){DeleteFileW(name);d.notice=L"Could not finish saving the script.";return;}
                const auto saved=fs::path(name);
                importChosenAsset(saved,oddtake::assets::AssetKind::script);
                d.notice=assetsStatus;
            }
        }
        else if(id==DeskImportScript)importDeskScript();
        else if(id==DeskRunWriter||id==DeskSurprise){
            auto& d=deskDraft();
            if(supportsAssets()){
                startDeskWriter(id==DeskSurprise);
            }else{
                const auto premise=d.types.writingPrompt(d.premise,id==DeskSurprise);
                action(ProductionStartWrite);
                if(scriptPane&&GetWindowTextLengthW(scriptPremise)==0&&!premise.empty()){
                    SetWindowTextW(scriptPremise,premise.c_str());
                    if(id==DeskSurprise&&currentProject==projects::legacy)scriptAction(GenerateScript);
                }
            }
        }else if(id==DeskInfo)deskInfo=!deskInfo;
        else if(id==DeskFullscreen)deskFocus=!deskFocus;
        else if(id==DeskBack)action(ShowProjects);
        else if(id==DeskReferences||id==DeskMedia)action(supportsAssets()?int(ProductionAssets):0);
        else if(id==DeskVoices)action(1);
        else if(id==DeskWrite)action(ProductionStartWrite);
        else if(id==DeskImport)action(ProductionStartImport);
        else if(id>=DeskTab&&id<DeskTab+5){deskTab=id-DeskTab;musicTimingNotice.clear();}
        else if(id==DeskMusicTiming&&deskTab==3&&!deskFocus&&!autoVisible()&&!productionLengthEdit)
            musicTimingNotice=music_timing::open(window);
        else if(id==DeskLess)deskZoom=max(1,deskZoom-1);
        else if(id==DeskMore)deskZoom=min(5,deskZoom+1);
        else if(id==DeskFit)deskZoom=1;
        else if(id==DeskVolume){deskMute=!deskMute;deskPlayback(deskPosition(),productionReviewPlaying,deskLimit);}
        else if(id>=DeskIsolate&&id<=DeskMark&&!cues.empty()){
            const auto& cue=cues[deskLine(deskPosition())];
            if(id==DeskIsolate)deskPlayback(cue.start,true,cue.end);
            if(id==DeskCrop){
                deskZoom=clamp(int(samples.size())/max(1,cue.end-cue.start),1,5);
                deskPlayback(cue.start+(cue.end-cue.start)/2,false);
            }
            if(id==DeskCenter)deskPlayback(cue.start,productionReviewPlaying);
            if(id==DeskMark){
                if(deskMark<0)deskMark=deskPosition();
                else{deskPlayback(deskMark,false);deskMark=-1;}
            }
        }
        else if(id==DeskPrevious||id==DeskNext){
            const int n=clamp(deskLine(deskPosition())+(id==DeskPrevious?-1:1),0,int(cues.size())-1);
            deskPlayback(cues[n].start,productionReviewPlaying);
        }else if(id>=DeskCue&&id-DeskCue<int(cues.size())){
            deskPlayback(cues[id-DeskCue].start,productionReviewPlaying);deskTab=0;
        }else if(id==DeskCopy&&!cues.empty())copyScenePath(cues[deskLine(deskPosition())].words);
        else if(id==DeskStage)deskGuide=1;
        else if(id==DeskStage+1)deskGuide=2;
        else if(id==DeskStage+2){deskGuide=2;if(selectedReadiness()&&!selectedReadiness()->shots.empty())action(OpenShotReadiness);}
        else if(id==DeskStage+3)deskGuide=3;
        else if(id==DeskStage+4){if(productionCreate.spec())action(OpenCreateQueue);else deskGuide=3;}
        return;
    }
    if(guardProjects&&id!=KeepDraft&&id!=DiscardDraft)return;
    if((!pendingCastRemoval.empty()||castArchivePane)&&!isCastArchiveAction(id)){
        if(id==ShowProjects||id==ShowProduction||id==0||id==1)closeCastArchivePane();else return;
    }
    if(id==0||id==1){
        openWorkspaceTab(id);
        InvalidateRect(window,nullptr,FALSE);return;
    }
    if(id==RunFinalExport)actionFinalExport();
    else if(id==GenerateDraftPreview||id==OpenDraftPreview)actionDraftPreview(id);
    else if(id==ChooseUntitledWritingCast||id==ContinueUntitledScript)scriptAction(id);
    else if(id>=OpenProductionScript&&id<=OpenSavedSessionDraft)productionScriptAction(id);
    else if((id>=ShowProduction&&id<=CancelProductionLength)||id==ProductionStartCreate||id==ProductionStartWrite||id==ProductionStartImport||id==ProductionDelivery||
       (id>=videoShotBase&&id<videoShotBase+videoShotRows)||
       (id>=StartCreateVideo&&id<=ProductionQueueNext))productionAction(id);
    else if(isCastArchiveAction(id))castArchiveAction(id);
    else if(isSceneAction(id))sceneAction(id);
    else if(ideaOption(id)){
        if(scriptPane&&ideaMenu&&!scriptWorker.running()){
            scriptIdea=size_t(id-ideaOptionBase);ideaMenu=false;
            if(scriptResult.status!=ScriptStatus::draft)
                scriptStatus=scriptIdea?L"This idea guides the next draft. No script has been generated.":
                    L"No editing idea selected. Only your premise will be used.";
            SetFocus(window);chromeFocus=ToggleIdeas;
        }
    }
    else if((id>=ShowProjects&&id<=ProjectForward)||id>=projectRowBase)projectAction(id);
    else if(id>=OpenAssets&&id<=CopyProductionDraftPath)assetAction(id);
    else if(id>=OpenScript&&id<=CopyScriptDraftPath)scriptAction(id);
    else if(projectsPane||productionPane)return;
    else if((id>=OpenVoice&&id<=SaveVoice)||((id==LoadTestVoice||id==UseSavedDescription)&&designer&&hasActor()))voiceAction(id);
    else if(id>=NewCharacter&&id<=ScrollCastDown){
        switch(id){
        case NewCharacter: if(castLibrary.available&&!creatingCharacter)openCreate();break;
        case CancelCharacter: closeCreate();break;
        case PickSheet: (void)stageSheet(cast::chooseSheet(window));break;
        case ClearSheet: pendingSheet.clear();sheetPreview.reset();castStatus.clear();break;
        case ScrollCastUp: case ScrollCastDown:{
            const int start=castPageStart(castScroll);
            const bool forward=id==ScrollCastDown;
            castScroll=castPageStart(start+(forward?1:-1));
            if(castScroll!=start)chromeFocus=castRowId(forward?castScroll+castRows-1:castScroll);
            break;
        }
        case CreateCharacter:{
            auto name=editorText(voiceName);
            if(!cast::validName(name)){castStatus=L"Enter a character name first.";break;}
            const auto trimmedName=voice::trim(name);
            if(any_of(castLibrary.archived().begin(),castLibrary.archived().end(),[&](const auto& m){return _wcsicmp(m.name.c_str(),trimmedName.c_str())==0;})){
                castStatus=L"This name is in Archived cast. Restore that character or choose a different name.";break;
            }
            try{
                (void)castLibrary.create(name,pendingSheet);closeCreate();
                selectCast(castCount()-1);openDesigner();
            }catch(const cast::StaleLibrary& e){castStatus=scene_ui::problem(e);}
            catch(...){castStatus=L"Could not add that character. Check for a duplicate name or invalid sheet.";}
            break;
        }
        }
    }else if(!tab&&(id==2||id==3||id>=castRowBase)){
        selectCast(id>=castRowBase?id-castRowBase:id-2);audioError=false;
    }else if(id==4||(tab&&id>=10&&id-10==line()&&device)){
        if(device)stop();
        else if(!tab&&hasActor()&&voices.active(actorKey(actor))){
            // An audition may have changed or disappeared while Cast was open.
            refreshVoice();
            if(!defaultSamples.empty())playClip(defaultSamples);
        }else play();
    }else{
        stop();audioError=false;
        if((id==5||id==6)&&line()>=0){
            int i=line();
            do{i=wrapCue(i,id==5?-1:1);}while(cues[i].actor!=actor);
            selected[actor]=i;
        }else if(tab&&id>=10&&id-10<cueCount()){
            int i=id-10;actor=dialogueActor=cues[i].actor;selected[actor]=i;refreshVoice();play();
        }
    }
    InvalidateRect(window,nullptr,FALSE);
}
LRESULT CALLBACK projectNameKeys(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR){
    if(creatingProject&&msg==WM_KEYDOWN){
        if(w==VK_RETURN||w==VK_ESCAPE){
            if(!(l&(1<<30)))action(w==VK_RETURN?SaveProject:CancelProject);
            return 0;
        }
        if(w==VK_F6)return SendMessageW(window,msg,w,l);
    }
    return DefSubclassProc(h,msg,w,l);
}
void scriptPasteTooLarge(){
    scriptValidation=true;
    scriptStatus=L"That paste is too large. Your previous brief was kept.";
    InvalidateRect(window,nullptr,FALSE);
}
LRESULT CALLBACK scriptEditorProc(HWND edit,UINT msg,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR){
    if(edit==deskBrief&&(sceneComposerVisible()||deskRoughFeedbackVisible()||(onDesk()&&deskGuide==1&&!deskVoiceActive()))){
        if(msg==WM_KEYDOWN&&w==VK_TAB)return SendMessageW(GetParent(edit),msg,w,l);
        if(msg==WM_CHAR&&w==VK_TAB)return 0;
    }
    if(edit==deskBrief&&sceneComposerVisible()){
        if(msg==WM_PAINT||msg==WM_PRINTCLIENT){
            const auto result=DefSubclassProc(edit,msg,w,l);
            const auto dc=msg==WM_PAINT?GetDC(edit):HDC(w);
            scene_composer::cue(edit,dc);
            if(msg==WM_PAINT&&dc)ReleaseDC(edit,dc);
            return result;
        }
        if(msg==WM_SETFOCUS||msg==WM_KILLFOCUS){
            const auto result=DefSubclassProc(edit,msg,w,l);
            InvalidateRect(edit,nullptr,TRUE);
            InvalidateRect(window,nullptr,FALSE);
            return result;
        }
    }
    if(edit==hub.edit){
        if(msg==WM_KEYDOWN&&w==VK_TAB)return SendMessageW(GetParent(edit),msg,w,l);
        if(msg==WM_CHAR&&(w==VK_TAB||w==VK_RETURN||w==VK_ESCAPE))return 0;
    }
    if(edit==scriptPremise&&msg==WM_PASTE&&OpenClipboard(edit)){
        // An EDIT can silently truncate a large paste at its storage ceiling.
        // Inspect only the text of the paste the user just requested; insert all or none.
        const auto memory=GetClipboardData(CF_UNICODETEXT);
        const auto source=memory?static_cast<const wchar_t*>(GlobalLock(memory)):nullptr;
        if(source){
            const auto capacity=min(GlobalSize(memory)/sizeof(wchar_t),dialogue_brief::editorBuffer+1);
            const auto end=std::char_traits<wchar_t>::find(source,capacity,L'\0');
            wstring copy;if(end)copy.assign(source,end);
            GlobalUnlock(memory);CloseClipboard();
            if(end)SendMessageW(edit,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(copy.c_str()));
            else scriptPasteTooLarge();
            return 0;
        }
        CloseClipboard();
    }
    if(edit==scriptPremise&&msg==EM_REPLACESEL&&l){
        DWORD a=0,b=0;SendMessageW(edit,EM_GETSEL,reinterpret_cast<WPARAM>(&a),reinterpret_cast<LPARAM>(&b));
        const auto retained=size_t(GetWindowTextLengthW(edit))-(b-a);
        if(retained+std::char_traits<wchar_t>::length(reinterpret_cast<const wchar_t*>(l))>dialogue_brief::editorBuffer){
            scriptPasteTooLarge();return 0;
        }
    }
    if(msg==WM_KEYDOWN&&(w==VK_F6||w==VK_ESCAPE))return SendMessageW(GetParent(edit),msg,w,l);
    if(msg==WM_NCDESTROY)RemoveWindowSubclass(edit,scriptEditorProc,id);
    return DefSubclassProc(edit,msg,w,l);
}
LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM w,LPARAM l){
    if(desktopTray.taskbarCreated&&msg==desktopTray.taskbarCreated&&desktopTray.active){
        if(!desktopTray.add(h))desktopTray.restore(h,false);
        return 0;
    }
    switch(msg){
    case desktop_settings::trayMessage:
        if(w==desktop_settings::trayId&&desktopTray.active){
            if(l==WM_LBUTTONUP||l==WM_LBUTTONDBLCLK)desktopTray.restore(h);
            else if(l==WM_RBUTTONUP||l==WM_CONTEXTMENU)desktopTray.menu(h);
        }
        return 0;
    case WM_SYSCOMMAND:
        if((w&0xfff0)==SC_MINIMIZE&&desktopPrefs.has(desktop_settings::minimizeToTray)&&desktopTray.hide(h))
            return 0;
        break;
    case WM_NCCALCSIZE:{
        // At window creation Win32 supplies a RECT (wParam == FALSE). Leaving
        // that form to DefWindowProc reserves a stock caption until first resize.
        RECT& client=w?reinterpret_cast<NCCALCSIZE_PARAMS*>(l)->rgrc[0]:*reinterpret_cast<RECT*>(l);
        if(IsZoomed(h)){
            MONITORINFO m{sizeof(m)};
            if(GetMonitorInfoW(MonitorFromWindow(h,MONITOR_DEFAULTTONEAREST),&m))client=m.rcWork;
        }
        return 0;
    }
    case WM_NCHITTEST:{
        POINT p{GET_X_LPARAM(l),GET_Y_LPARAM(l)};ScreenToClient(h,&p);
        RECT r{};GetClientRect(h,&r);
        if(!IsZoomed(h)){
            const bool a=p.x<6,b=p.x>=r.right-6;
            if(p.y<6)return a?HTTOPLEFT:b?HTTOPRIGHT:HTTOP;
            if(p.y>=r.bottom-6)return a?HTBOTTOMLEFT:b?HTBOTTOMRIGHT:HTBOTTOM;
            if(a||b)return a?HTLEFT:HTRIGHT;
        }
        return p.y<scale*workspace_chrome::captionHeight&&p.x<r.right-scale*(3*workspace_chrome::captionButtonWidth)?HTCAPTION:HTCLIENT;
    }
    case WM_GETMINMAXINFO: reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize={900,640};return 0;
    case WM_PAINT:{ PAINTSTRUCT ps;auto dc=BeginPaint(h,&ps);draw(dc);EndPaint(h,&ps);return 0; }
    case WM_SIZE: visualStylePicker.close(false);splitBar.finish(h);voiceEqGraph.finish(h);InvalidateRect(h,nullptr,FALSE);return 0;
    case WM_ERASEBKGND:return 1;
    case visual_style::picker::dismissed:
        chromeFocus=ChooseVisualStyle;
        SetFocus(h);
        if(w)applyVisualStyleMenu(UINT(w));
        InvalidateRect(h,nullptr,FALSE);
        return 0;
    case WM_CTLCOLORLISTBOX:
        if(voiceLine.ownsList(HWND(l))){SetBkColor(HDC(w),workspace_palette::native(workspace_palette::field));return LRESULT(editBrush);}
        break;
    case WM_CTLCOLORSTATIC:case WM_CTLCOLOREDIT:
        if((HWND(l)==deskBrief&&sceneComposerVisible())||(autoPremise&&HWND(l)==autoPremise))
            return scene_composer::brush(HDC(w));
        if((hub.edit&&HWND(l)==hub.edit)||(deskBrief&&HWND(l)==deskBrief)){
            SetTextColor(HDC(w),workspace_palette::native(workspace_palette::ink));
            SetBkColor(HDC(w),workspace_palette::native(workspace_palette::inset));
            return LRESULT(deskBriefBrush);
        }
        if(HWND(l)==voiceName||HWND(l)==voicePrompt||HWND(l)==voiceTranscript||HWND(l)==scriptPremise||
           HWND(l)==scriptReview||HWND(l)==scriptVisual||sceneStyleEditor.owns(HWND(l))||HWND(l)==productionLengthEditor.field()){
            SetTextColor(HDC(w),workspace_palette::native(workspace_palette::ink));
            SetBkColor(HDC(w),workspace_palette::native(workspace_palette::field));
            return LRESULT(editBrush);
        }break;
    case WM_COMMAND:
        if(hub.edit&&HWND(l)==hub.edit){
            if(HIWORD(w)==EN_CHANGE){hub.query=rawEditorText(hub.edit);hub.selected=-1;}
            InvalidateRect(h,nullptr,FALSE);return 0;
        }
        if(deskBrief&&HWND(l)==deskBrief&&HIWORD(w)==EN_CHANGE){
            if(!deskBriefSync&&onDesk()&&deskBriefOwner==currentProject){
                auto& draft=deskDraft();
                if(deskEditStep==5){
                    const auto text=editorText(deskBrief);
                    if(deskVoiceSetup&&!deskVoiceWorker.running()&&deskVoiceSetup->setting!=text){
                        deskVoiceSetup->setting=text;deskVoiceBundle.reset();
                        deskVoiceNotice=L"Scene setting updated. Generate to create a new candidate.";
                    }
                }
                else if(deskEditStep==1){
                    auto next=rawEditorText(deskBrief);
                    if(next!=draft.script){
                        if(draft.fromAutoPreview||draft.lineChange||!draft.voiceCues.empty())draft.requireNewPreview();
                        if(!draft.voiceCues.empty()){
                            const auto old=parseDeskAuthored(draft.script),edited=parseDeskAuthored(next);
                            if(edited.bad||edited.lines.size()!=old.lines.size()||
                               !std::equal(old.lines.begin(),old.lines.end(),edited.lines.begin(),
                                   [](const auto& x,const auto& y){return x.speaker==y.speaker;})){
                                draft.voiceCues.clear();
                                draft.notice=L"Line order or speaker changed. Set the voice times again.";
                            }
                        }
                        draft.lineChange.reset();
                    }
                    draft.script=std::move(next);
                }
                else draft.premise=editorText(deskBrief);
            }
            if(!deskBriefSync)InvalidateRect(h,nullptr,FALSE);
            return 0;
        }
        if(productionLengthEdit&&HWND(l)==productionLengthEditor.field()&&
           (LOWORD(w)==ApplyProductionLength||LOWORD(w)==CancelProductionLength)){
            action(LOWORD(w));return 0;
        }
        if(sceneStyleForm&&HIWORD(w)==EN_CHANGE&&sceneStyleEditor.owns(HWND(l))){
            sceneStyleStatus.clear();InvalidateRect(h,nullptr,FALSE);return 0;
        }
        if(scriptPane&&HWND(l)==scriptPremise&&HIWORD(w)==EN_CHANGE){
            if(scriptValidation){scriptValidation=false;scriptStatus=scriptRuntime.ready()?scriptStartMessage:scriptRuntime.missing;}
            if(ideaMenu&&scriptInput().explicitNotes){ideaMenu=false;chromeFocus=-1;}
            InvalidateRect(h,nullptr,FALSE);return 0;
        }
        if(ideaMenu&&scriptPane&&HWND(l)==scriptPremise&&HIWORD(w)==EN_SETFOCUS){
            ideaMenu=false;InvalidateRect(h,nullptr,FALSE);return 0;
        }
        if(designer&&!guardProjects&&HIWORD(w)==CBN_SELCHANGE&&voice::line_presets::Controls::id(LOWORD(w))&&
           HWND(l)==voiceLine.pick(LOWORD(w))){
            if(LOWORD(w)==voice::line_presets::cueId)voiceLine.newPreset();
            updateAuditionReadiness();InvalidateRect(h,nullptr,FALSE);return 0;
        }
        if(designer&&HIWORD(w)==EN_CHANGE&&(HWND(l)==voicePrompt||HWND(l)==voiceTranscript)){
            updateAuditionReadiness();InvalidateRect(h,nullptr,FALSE);return 0;
        }
        if(designer&&!guardProjects&&HIWORD(w)==BN_CLICKED&&voiceeq::ui::Controls::isButton(LOWORD(w))&&
           HWND(l)==voiceEqControls.mode(LOWORD(w))){
            voiceeq::ui::Controls::choose(LOWORD(w),voiceEq);voicePreview.set(voiceEq);InvalidateRect(h,nullptr,FALSE);return 0;
        }break;
    case WM_MEASUREITEM:{
        auto* item=reinterpret_cast<MEASUREITEMSTRUCT*>(l);
        if(item&&item->CtlType==ODT_COMBOBOX&&voice::line_presets::Controls::id(int(item->CtlID))){item->itemHeight=23;return TRUE;}
        break;
    }
    case WM_DRAWITEM:{
        const auto* item=reinterpret_cast<const DRAWITEMSTRUCT*>(l);
        if(item&&voiceLine.draw(*item))return TRUE;
        if(item&&voiceeq::ui::Controls::isButton(int(item->CtlID))){voiceEqControls.drawButton(*item);return TRUE;}
        break;
    }
    case WM_NOTIFY:{
        const auto* notice=reinterpret_cast<const NMHDR*>(l);
        if(notice&&notice->code==NM_CUSTOMDRAW&&voiceEqControls.owns(notice->hwndFrom))
            return voiceEqControls.paint(*reinterpret_cast<const NMCUSTOMDRAW*>(l));
        if(notice&&notice->code==NM_CUSTOMDRAW&&voiceDelivery.owns(notice->hwndFrom))
            return voiceDelivery.paint(*reinterpret_cast<const NMCUSTOMDRAW*>(l));
        break;
    }
    case WM_HSCROLL:
        if(designer&&!guardProjects&&voiceEqControls.owns(HWND(l))){
            if(voiceEqControls.slide(HWND(l),voiceEq)){
                voicePreview.set(voiceEq);InvalidateRect(h,nullptr,FALSE);
            }
            return 0;
        }
        if(voiceDelivery.owns(HWND(l))){
            if(LOWORD(w)!=TB_ENDTRACK)updateAuditionReadiness();
            InvalidateRect(h,nullptr,FALSE);return 0;
        }break;
    case WM_TIMER:
        if(w==15){
            if(!autoWorker.running()){KillTimer(h,15);return 0;}
            const auto before=autoWorker.message;
            autoWorker.poll();
            bool publishedDraft=false;
            if(autoWorker.running()&&autoWorker.owner==currentProject){
                auto& visible=autoTakes[currentProject];
                const auto draft=autoWorker.draftDuringWork();
                if(!draft.empty()&&draft!=visible.index.base){
                    auto loaded=visible;
                    loaded.attach(projectFolder,currentProject,draft);
                    if(loaded.reviewable()){
                        visible=std::move(loaded);
                        publishedDraft=true;
                    }
                }
            }
            if(!autoWorker.running()){
                KillTimer(h,15);
                auto& takes=autoTakes[autoWorker.owner];
                if(autoWorker.reviewing()){
                    try{takes.receive(autoWorker.jobFolder());}
                    catch(...){autoWorker.message=L"The replacement could not be verified. Your current film is unchanged.";}
                }else if(const auto review=autoWorker.review();!review.empty()){
                    const size_t previous=takes.selected;
                    takes.attach(review.parent_path().parent_path(),autoWorker.owner,review);
                    if(!takes.reviewable()){
                        takes.attach(review.parent_path().parent_path(),autoWorker.owner,
                                     production_auto::latestReview(review.parent_path().parent_path()));
                        autoWorker.message=L"Newest review could not be verified. Earlier valid previews are preserved.";
                    }else if(autoWorker.owner==currentProject&&takes.index.stagedScript&&!takes.index.partial&&
                             deskDraft().needsStagedPreviews){
                        refreshAutoStaged();
                        if(autoReviewScriptCurrent(takes)){
                            deskDraft().needsStagedPreviews=false;deskDraft().lineChange.reset();
                        }
                    }
                    if(autoWorker.owner==currentProject)refreshEarlierReview();
                    if(autoWorker.owner==currentProject&&!takes.index.scriptWarning.empty()){
                        autoViewingScript=true;autoScriptPage=0;
                    }
                    else if(autoWorker.approving()&&previous<takes.index.shots.size())takes.selected=previous;
                }else if(const auto film=autoWorker.film();!film.empty()&&autoWorker.owner==autoFormProject)autoFilm=film;
            }
            if(autoWorker.running()&&before==autoWorker.message&&!publishedDraft)return 0;
        }
        else if(w==16){
            if(!autoVisible()||!autoPlayerWaiting){closeAutoPlayer();return 0;}
            const auto state=autoPlayer.status();
            if(state==production_auto::review_player::Player::loading)return 0;
            KillTimer(h,16);autoPlayerWaiting=false;
            if(state==production_auto::review_player::Player::playing){
                if(autoPlayerCandidate)autoTakes[currentProject].previewed=true;
                autoMessage.clear();
            }else{
                closeAutoPlayer();autoMessage=L"ODDTAKE could not decode this preview.";
            }
        }
        else if(w==14){updateScriptRewrite();}
        else if(w==12){if(!collectFinalExport())return 0;}
        else if(w==13){collectDeskNamedVoice();}
        else if(w==11){if(!collectTimingPreview())return 0;}
        else if(w==10){updateDeskWriter();}
        else if(w==9){if(!collectDraftPreview())return 0;}
        else if(w==8){collectDraftStaging();}
        else if(w==7){collectCreateVideo();}
        else if(w==6){if(!collectVideoReadiness())return 0;}
        else if(w==5){if(!collectScenePreparation())return 0;}
        else if(w==4){
            if(!voicePreview.running()){
                KillTimer(h,4);playingDraft=false;
                if(voicePreview.state()==voiceeq::live::State::lost)audioError=true;
            }
        }
        else if(w==3){updateScriptJob();}
        else if(w==2){
            // A timer message already queued before a successful WAV import can
            // outlive KillTimer; it must not clear the new local draft.
            if(!provider.running())return 0;
            const auto outcome=provider.poll();
            if(!outcome)return 0;
            KillTimer(window,2);
            if(outcome<0){
                provider.clear();clearDraft();
                voiceStatus=outcome==-3?L"The local voice engine or model files are missing. You can load a WAV.":
                    (outcome==-2?L"The engine rejected the request. Use plain text and describe an original fictional voice.":
                                 L"Local engine failed. No audition was created.");
            }
            else try {
                draftPath=provider.result();draftSamples=gallery::readPcm(draftPath);++draftRevision;draftDesigned=true;
                updateAuditionReadiness();
            }catch(...){provider.clear();clearDraft();voiceStatus=L"The engine returned no valid PCM audition.";}
        } else if(device&&hdr.dwFlags&WHDR_DONE){
            if(productionReviewPlaying)deskSample=deskLimit=0;
            stop();
        }
        InvalidateRect(h,nullptr,FALSE);return 0;
    case WM_MOUSEMOVE:{
        const POINT pointer{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
        if(splitBar.dragging){
            if(!(w&MK_LBUTTON)||!onDesk())splitBar.finish(h);
            else{
                splitBar.offset=clamp(splitBar.base+int((pointer.y-splitBar.start)/scale),splitBar.lo,splitBar.hi);
                SetCursor(LoadCursor(nullptr,IDC_SIZENS));InvalidateRect(h,nullptr,FALSE);return 0;
            }
        }
        if(voiceEqGraph.held()>=0&&(!(w&MK_LBUTTON)||!designer||guardProjects))voiceEqGraph.finish(h);
        if(voiceEqGraph.held()>=0){
            if(voiceEqGraph.edit(pointer,voiceEq)){voicePreview.set(voiceEq);InvalidateRect(h,nullptr,FALSE);}
            SetCursor(LoadCursor(nullptr,voiceEqGraph.held()==0?IDC_SIZEWE:IDC_SIZENS));
            return 0;
        }
        const int node=designer&&!guardProjects?voiceEqGraph.hit(pointer,voiceEq.eq):-1;
        if(voiceEqGraph.over(node))InvalidateRect(h,nullptr,FALSE);
        if(!trackingLeave){TRACKMOUSEEVENT event{sizeof(TRACKMOUSEEVENT),TME_LEAVE,h,0};trackingLeave=TrackMouseEvent(&event)!=FALSE;}
        int id=target(l);
        if(hover!=id){hover=id;InvalidateRect(h,nullptr,FALSE);}
        SetCursor(LoadCursor(nullptr,node>=0?(node==0?IDC_SIZEWE:IDC_SIZENS):(id==DeskDivider?IDC_SIZENS:id>=0?IDC_HAND:IDC_ARROW)));
        return 0;
    }
    case WM_MOUSELEAVE:
        trackingLeave=false;hover=-1;chromePressed=-1;voiceEqGraph.over(-1);InvalidateRect(h,nullptr,FALSE);return 0;
    case WM_LBUTTONDOWN:{
        const POINT pointer{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
        if(designer&&!guardProjects&&voiceEqGraph.begin(h,pointer,voiceEq)){
            chromePressed=chromeFocus=-1;InvalidateRect(h,nullptr,FALSE);return 0;
        }
        voiceEqGraph.deselect();
        auto id=target(l);chromeFocus=-1;
        if(id==DeskSeek&&onDesk()){
            const double t=clamp((pointer.x/scale-deskScrub.X)/deskScrub.Width,0.f,1.f);
            deskPlayback(int(t*samples.size()),productionReviewPlaying);
            InvalidateRect(h,nullptr,FALSE);return 0;
        }
        if(id==DeskDivider&&onDesk()){
            splitBar.dragging=true;splitBar.start=pointer.y;splitBar.base=splitBar.offset;SetCapture(h);return 0;
        }
        if(ideaMenu&&scriptPane&&id!=ToggleIdeas&&!ideaOption(id))ideaMenu=false;
        chromePressed=find(chromeActions.begin(),chromeActions.end(),id)!=chromeActions.end()?id:-1;
        action(id);InvalidateRect(h,nullptr,FALSE);return 0;
    }
    case WM_LBUTTONUP: splitBar.finish(h);
        if(const int band=voiceEqGraph.held();band>=0){
            const POINT pointer{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
            if(designer&&!guardProjects&&voiceEqGraph.edit(pointer,voiceEq))voicePreview.set(voiceEq);
            voiceEqGraph.finish(h);
            voiceEqGraph.over(designer&&!guardProjects?voiceEqGraph.hit(pointer,voiceEq.eq):-1);
            if(designer&&!guardProjects){
                const auto track=voiceEqControls.track(static_cast<std::size_t>(band));
                if(IsWindowEnabled(track))SetFocus(track);
                else SetFocus(voiceEqControls.mode(voiceeq::ui::lowCutButton));
            }
            InvalidateRect(h,nullptr,FALSE);return 0;
        }
        if(chromePressed>=0){chromePressed=-1;InvalidateRect(h,nullptr,FALSE);}return 0;
    case WM_CAPTURECHANGED: splitBar.finish(h);
        if(voiceEqGraph.finish(h,false)){voiceEqGraph.over(-1);InvalidateRect(h,nullptr,FALSE);}
        break;
    case WM_CANCELMODE: splitBar.finish(h);
        if(voiceEqGraph.finish(h)){voiceEqGraph.over(-1);InvalidateRect(h,nullptr,FALSE);}
        if(chromePressed>=0){chromePressed=-1;InvalidateRect(h,nullptr,FALSE);}break;
    case WM_KILLFOCUS:
        if(chromeFocus>=0){chromeFocus=-1;InvalidateRect(h,nullptr,FALSE);}break;
    case WM_KEYDOWN:
        if(hub.active&&w==VK_ESCAPE&&!hub.query.empty()){
            SetWindowTextW(hub.edit,L"");InvalidateRect(h,nullptr,FALSE);return 0;
        }
        if(w==VK_ESCAPE&&settingsPage){showSettings(false);InvalidateRect(h,nullptr,FALSE);return 0;}
        if(w==VK_ESCAPE&&autoVisible()){action(CloseAutoProduction);InvalidateRect(h,nullptr,FALSE);return 0;}
        if(w==VK_ESCAPE&&onDesk()&&deskFocus){deskFocus=false;InvalidateRect(h,nullptr,FALSE);return 0;}
        if(w==VK_ESCAPE&&voiceEqGraph.held()>=0){
            if(voiceEqGraph.restore(voiceEq))voicePreview.set(voiceEq);
            voiceEqGraph.finish(h);voiceEqGraph.over(-1);InvalidateRect(h,nullptr,FALSE);return 0;
        }
        if((w==VK_F6||(w==VK_TAB&&(sceneComposerVisible()||deskRoughFeedbackVisible()||(onDesk()&&deskGuide==1&&!deskVoiceActive())||
                            settingsPage||castArchivePane||!pendingCastRemoval.empty())))&&!chromeActions.empty()){
            const auto focus=GetFocus();
            const int prior=focus==hub.edit?int(model_hub::Search):focus==autoPremise?AutoPremiseFocus:focus==deskBrief?DeskBriefFocus:
                focus==scriptPremise?scriptPremiseFocus:focus==scriptReview?scriptReviewFocus:
                focus==scriptVisual?scriptVisualFocus:chromeFocus;
            const auto at=find(chromeActions.begin(),chromeActions.end(),prior);
            const int count=int(chromeActions.size()),direction=(GetKeyState(VK_SHIFT)&0x8000)?-1:1;
            const int next=at==chromeActions.end()?(direction<0?count-1:0):(int(at-chromeActions.begin())+count+direction)%count;
            const int id=chromeActions[size_t(next)];
            if(id==model_hub::Search){chromeFocus=-1;hubAction(id);}
            else if(id==AutoPremiseFocus){chromeFocus=-1;SetFocus(autoPremise);}
            else if(id==DeskBriefFocus){chromeFocus=-1;SetFocus(deskBrief);}
            else if(id==scriptPremiseFocus||id==scriptReviewFocus||id==scriptVisualFocus){
                chromeFocus=-1;SetFocus(id==scriptPremiseFocus?scriptPremise:id==scriptReviewFocus?scriptReview:scriptVisual);
            }else{SetFocus(h);chromeFocus=id;}
            InvalidateRect(h,nullptr,FALSE);return 0;
        }
        if(const bool typeFocus=chromeFocus>=DeskType&&chromeFocus<DeskType+scene_types::optionCount&&sceneComposerVisible();
           (w==VK_RETURN||(w==VK_SPACE&&(typeFocus||chromeFocus==DeskRoughFeedback||
                (chromeFocus>=ScriptRewriteBase&&chromeFocus<=ScriptRewriteNext)||
                (chromeFocus>=ScriptEditBase&&chromeFocus<ScriptEditBase+scriptRewriteRows)||chromeFocus==ScriptGoChangedScene||
                (chromeFocus>=ScriptTimingBase&&chromeFocus<=ScriptOpenStaged))))&&chromeFocus>=0&&!(l&(1<<30))){
            const auto id=chromeFocus;
            if(!typeFocus)chromeFocus=-1;
            if(find(chromeActions.begin(),chromeActions.end(),id)!=chromeActions.end())action(id);
            InvalidateRect(h,nullptr,FALSE);return 0;
        }
        if(settingsPage)return 0;
        if(guardProjects){if(w==VK_ESCAPE)action(KeepDraft);return 0;}
        if(projectsPane||productionPane){
            if(w==VK_ESCAPE){
                if(productionPane)action(productionLengthEdit?CancelProductionLength:productionScriptReview?CloseProductionScript:
                                         productionQueuePane?CloseCreateQueue:
                                         productionShotPane?CloseShotReadiness:
                                         sceneStyleForm?CancelVisualStyle:sceneInputsPane?CloseSceneInputs:ShowProjects);
                else action(assetsPane?(sceneStyleForm?CancelVisualStyle:sceneInputsPane?CloseSceneInputs:CloseAssets):
                            (creatingProject?CancelProject:ReturnToProject));
            }
            return 0;
        }
        if(tab&&scriptPane){
            if(w==VK_ESCAPE){action(ideaMenu?ToggleIdeas:CloseScript);return 0;}
            if(ideaMenu&&(w==VK_UP||w==VK_DOWN)){
                const auto n=int(scene_ideas::choices.size());
                const auto current=ideaOption(chromeFocus)?chromeFocus-ideaOptionBase:int(scriptIdea);
                chromeFocus=ideaOptionBase+(current+(w==VK_UP?-1:1)+n)%n;
                InvalidateRect(h,nullptr,FALSE);return 0;
            }
        }
        if(!pendingCastRemoval.empty()||castArchivePane){
            if(w==VK_ESCAPE)action(!pendingCastRemoval.empty()?CancelCastRemoval:CloseCastArchive);
            return 0;
        }
        if(creatingCharacter){if(w==VK_ESCAPE)action(CancelCharacter);return 0;}
        if(designer){if(w==VK_ESCAPE)action(CloseVoice);else if(w==VK_TAB)SetFocus(voiceName);return 0;}
        if(w==VK_TAB){action(1-tab);chromeFocus=tab;}
        if(w==VK_SPACE&&!(l&(1<<30)))action(4);
        if(w==VK_UP||w==VK_DOWN){
            if(tab&&!cues.empty())action(10+wrapCue(line(),w==VK_UP?-1:1));
            else if(!tab&&hasActor()){
                const int start=firstCast(),n=castCount()-start;
                selectCast(start+(actor-start+n+(w==VK_UP?-1:1))%n);
                chromeFocus=castRowId(actor);
                InvalidateRect(h,nullptr,FALSE);
            }
        }
        if(w==VK_LEFT||w==VK_RIGHT)action(w==VK_LEFT?5:6);
        if(w==VK_ESCAPE){stop();InvalidateRect(h,nullptr,FALSE);}
        return 0;
    case WM_CLOSE:
        if(desktopPrefs.has(desktop_settings::closeToTray)){
            if(!desktopTray.hide(h))
                MessageBoxW(h,L"The Windows notification area is unavailable. ODDTAKE stayed open.",L"ODDTAKE",MB_OK|MB_ICONINFORMATION);
            return 0;
        }
        [[fallthrough]];
    case desktop_settings::exitMessage:
        if(desktopTray.active)desktopTray.restore(h);
        if(autoWorker.running()){
            MessageBoxW(h,L"Automatic production is in progress. You can switch workspaces and close ODDTAKE after the film finishes.",
                        L"ODDTAKE",MB_OK|MB_ICONINFORMATION);return 0;
        }
        if(finalExportWorker.running()){
            MessageBoxW(h,L"Final export is in progress. Close ODDTAKE after this job finishes.",
                        L"ODDTAKE",MB_OK|MB_ICONINFORMATION);return 0;
        }
        if(deskVoiceWorker.running()){
            if(!deskVoiceWorker.preparing())deskVoiceWorker.cancel();
            deskVoiceNotice=deskVoiceWorker.preparing()?L"Wait for scene preparation to finish.":L"Canceling local voices. Close after it stops.";
            InvalidateRect(h,nullptr,FALSE);return 0;
        }
        if(timingWorker.running()||draftPreviewWorker.running()||draftStageWorker.running()){
            MessageBoxW(h,L"The draft preview is still being built. You can switch workspaces; close ODDTAKE after this job finishes.",
                        L"ODDTAKE",MB_OK|MB_ICONINFORMATION);return 0;
        }
        if(productionCreate.running()){
            MessageBoxW(h,L"Video creation is still running. You can switch workspaces; close ODDTAKE after this job finishes.",
                        L"ODDTAKE",MB_OK|MB_ICONINFORMATION);return 0;
        }
        if(unsavedScript()&&MessageBoxW(h,L"A writing job or unsaved draft is open. Close without saving?",L"ODDTAKE",MB_YESNO|MB_DEFBUTTON2|MB_ICONQUESTION)!=IDYES)return 0;
        DestroyWindow(h);return 0;
    case WM_DESTROY:
        desktopTray.remove(h);closeAutoPlayer();
        visualStylePicker.close(false);
        stop();provider.clear();scriptWorker.clear();deskWriter.clear();scriptLineWriter.clear();
        if(deskBriefFont)DeleteObject(deskBriefFont);
        if(deskBriefBrush)DeleteObject(deskBriefBrush);
        if(hub.font)DeleteObject(hub.font);
        voiceDelivery.release();voiceEqControls.release();voiceLine.release();sceneStyleEditor.release();productionLengthEditor.release();if(editFont)DeleteObject(editFont);if(scriptFont)DeleteObject(scriptFont);
        if(editBrush)DeleteObject(editBrush);PostQuitMessage(0);return 0;
    }
    return DefWindowProc(h,msg,w,l);
}
#if defined(ODDTAKE_TEST_VOICE_DELIVERY)
#include "tests/voice_delivery_check.h"
#endif
#if defined(ODDTAKE_TEST_VOICE_SOURCE)
#include "tests/voice_source_check.h"
#endif
#include "tests/production_desk_check.h"
#if defined(ODDTAKE_TEST_PRODUCTION_START)
#include "tests/production_start_check.h"
#endif
#include "tests/scene_preparation_check.h"
#include "tests/draft_preview_check.h"
#include "tests/cast_archive_check.h"
#if defined(ODDTAKE_TEST_DESKTOP_SETTINGS)
#include "tests/desktop_settings_check.h"
#endif
#if defined(ODDTAKE_TEST_MODEL_HUB)
#include "tests/model_hub_check.h"
#endif
#include "tests/production_references_check.h"
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR args,int){
    SetProcessDPIAware();
#if defined(ODDTAKE_TEST_DESKTOP_SETTINGS)
    const bool settingsReopen=wcscmp(args,L"--check-desktop-settings-reopen")==0;
    const bool settingsTest=settingsReopen||wcscmp(args,L"--check-desktop-settings")==0;
#else
    constexpr bool settingsTest=false;
#endif
    bool voiceCheck=wcscmp(args,L"--check-voices")==0;
    bool chromeCheck=wcscmp(args,L"--check-visual-chrome")==0;
    const bool deskReopen=wcscmp(args,L"--check-production-desk-reopen")==0;
#if defined(ODDTAKE_TEST_MODEL_HUB)
    const bool hubCheck=wcscmp(args,L"--check-model-hub")==0;
#else
    constexpr bool hubCheck=false;
#endif
    const bool deskCheck=hubCheck||deskReopen||wcscmp(args,L"--check-production-desk")==0;
    if(deskCheck){
        const auto proof=voice::environment(L"ODDTAKE_DESK_PROOF");
        for(const auto* slot:{L"ODDTAKE_PROJECTS_DIR",L"ODDTAKE_PROJECT_ROOT",L"ODDTAKE_CAST_DIR",L"ODDTAKE_VOICE_PROFILE_DIR"}){
            const auto directory=voice::environment(slot);
            if(!proof.is_absolute()||!directory.is_absolute()||directory.parent_path()!=proof)return 200;
        }
    }
    bool reopenCheck=wcscmp(args,L"--check-voice-default")==0;
    bool castCheck=wcscmp(args,L"--check-new-character")==0;
    bool castReopen=wcscmp(args,L"--check-cast-reopen")==0;
    bool projectCheck=wcscmp(args,L"--check-projects")==0;
    bool projectReopen=wcscmp(args,L"--check-projects-reopen")==0;
    bool projectMissing=wcscmp(args,L"--check-projects-missing")==0;
    bool assetCheck=wcscmp(args,L"--check-project-assets")==0;
    bool assetReopen=wcscmp(args,L"--check-project-assets-reopen")==0;
    const bool previewTest=wcscmp(args,L"--check-draft-video-preview")==0;
    const bool prepCheck=wcscmp(args,L"--check-scene-preparation")==0;
    if(prepCheck&&!isolatedSceneFixture())return 250;
    const bool archiveReopen=wcscmp(args,L"--check-cast-archive-reopen")==0;
    const bool archiveCheck=archiveReopen||wcscmp(args,L"--check-cast-archive")==0;
    if(archiveCheck&&!isolatedCastArchiveFixture())return 159;
    bool scriptTest=wcscmp(args,L"--check-dialogue-script")==0;
    bool scriptMissing=wcscmp(args,L"--check-dialogue-script-missing")==0;
    const bool dialogueDeskCheck=wcscmp(args,L"--check-dialogue-desk")==0;
#if defined(ODDTAKE_TEST_VOICE_SOURCE)
    const bool sourceTest=voice::trim(args)==L"--check-voice-source";
    if(sourceTest&&!isolatedVoiceSourceStore())return 140;
#else
    constexpr bool sourceTest=false;
#endif
#if defined(ODDTAKE_TEST_PRODUCTION_START)
    const bool startTest=wcscmp(args,L"--check-production-start")==0;
    if(startTest&&!isolatedProductionStart())return 350;
#else
    constexpr bool startTest=false;
#endif
#if defined(ODDTAKE_TEST_PRODUCTION_REFERENCES)
    const bool referenceFixture=wcscmp(args,L"--check-production-references")==0;
    if(referenceFixture){
        const auto proof=voice::environment(L"ODDTAKE_REFERENCE_PROOF");
        if(!proof.is_absolute()||!fs::is_regular_file(proof/L"fixture.marker")||
           voice::environment(L"ODDTAKE_PROJECTS_DIR")!=proof/L"projects"||
           voice::environment(L"ODDTAKE_PROJECT_ROOT")!=proof/L"local"||
           voice::environment(L"ODDTAKE_VOICE_PROFILE_DIR")!=proof/L"voices")return 229;
    }
#else
    constexpr bool referenceFixture=false;
#endif
    struct TestDesktop {HDESK desk{};~TestDesktop(){if(desk)CloseDesktop(desk);}} testDesktop;
    if(referenceFixture||sourceTest||prepCheck||archiveCheck||startTest||scriptTest||scriptMissing||previewTest||deskCheck){
        const auto label=L"OddtakeIsolatedNativeTest-"+to_wstring(GetCurrentProcessId());
        testDesktop.desk=CreateDesktopW(label.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
        if(!testDesktop.desk||!SetThreadDesktop(testDesktop.desk))return 138;
        if(scriptTest||scriptMissing){
            // Fail before creating any window if not on this process's private desktop.
            wchar_t name[96]{};
            DWORD bytes{};
            const auto actual=GetThreadDesktop(GetCurrentThreadId());
            if(!actual||!GetUserObjectInformationW(actual,UOI_NAME,name,sizeof(name),&bytes)||
               label!=name)return 138;
        }
    }
#if defined(ODDTAKE_TEST_VOICE_DELIVERY)
    const bool deliveryTest=voice::trim(args)==L"--check-voice-delivery";
    if(deliveryTest){
        const auto root=voice::environment(L"ODDTAKE_PROJECTS_DIR");
        const auto proof=voice::environment(L"ODDTAKE_DELIVERY_PROOF");
        if(!root.is_absolute()||!proof.is_absolute()||root.parent_path()!=proof||fs::exists(root))return 120;
    }
#else
    constexpr bool deliveryTest=false;
#endif
    const bool projectTest=projectCheck||projectReopen||projectMissing||assetCheck||assetReopen||scriptTest||scriptMissing||deliveryTest||deskCheck||prepCheck||archiveCheck||startTest||referenceFixture;
    bool check=settingsTest||dialogueDeskCheck||chromeCheck||projectTest||sourceTest||castCheck||castReopen||voiceCheck||reopenCheck||wcscmp(args,L"--check")==0;
    const auto desktopRoot=voice::environment(L"LOCALAPPDATA");
#if defined(ODDTAKE_TEST_DESKTOP_SETTINGS)
    if(settingsTest){
        const auto fixture=voice::environment(L"ODDTAKE_DESKTOP_SETTINGS_TEST");
        if(!fixture.is_absolute()||!projects::local(fixture)||!fixture.filename().native().starts_with(L"oddtake-desktop-settings-"))return 600;
        desktopPrefs.file=fixture/L"desktop.ini";
        desktopPrefs.load();
    }
#endif
    if(!check)modelPrefs.directory=desktopRoot/L"ODDTAKE";
    if(!check&&!desktopRoot.empty()){
        desktopPrefs.file=desktopRoot/L"ODDTAKE"/L"desktop.ini";
        desktopPrefs.load();
    }
    if(previewTest){
        try{winrt::init_apartment(winrt::apartment_type::single_threaded);}
        catch(...){return 380;}
        const auto proof=checkDraftVideoPreview();winrt::uninit_apartment();return proof;
    }
    struct Apartment { ~Apartment(){winrt::uninit_apartment();} };
    try { winrt::init_apartment(winrt::apartment_type::single_threaded); }
    catch(...) {return 1;}
    Apartment apartment;
    GdiplusStartupInput init;ULONG_PTR token;
    if(GdiplusStartup(&token,&init,nullptr))return 1;
    auto shutdownGraphics=[&](){
        // Hidden checks can return early. GDI+ images must die before its
        // shutdown, not during static destruction after returning from WinMain.
        for(auto& image:still)image.reset();
        for(auto& art:studioArt)art.reset();
        projectArt.reset();activeSheet.reset();sheetPreview.reset();
        paintBuffer.reset();brandMark.reset();GdiplusShutdown(token);
    };
    brandMark=brand::mark(instance);
    if((dialogueDeskCheck||chromeCheck)&&(voice::environment(L"ODDTAKE_PROJECTS_DIR").empty()||voice::environment(L"ODDTAKE_CAST_DIR").empty()||
                    voice::environment(L"ODDTAKE_VOICE_PROFILE_DIR").empty()||voice::environment(L"ODDTAKE_PROJECT_ROOT").empty()))return 170;
    if((scriptTest||scriptMissing)&&(voice::environment(L"ODDTAKE_SCRIPT_TEST_ROOT").empty()||
        voice::environment(L"ODDTAKE_PROJECTS_DIR").empty()||voice::environment(L"ODDTAKE_VOICE_PROFILE_DIR").empty()||
        voice::environment(L"ODDTAKE_CAST_DIR").empty()))return 120;
    try {
        if(!settingsTest){
            projectIndex.open(projects::home());
            if((check&&!projectTest)||scriptTest||scriptMissing)activateProject(projects::legacy);
            else if(const auto last=projectIndex.startup();!last.empty())activateProject(last);
        }
    }catch(...){
        if(!projectIndex.available)projectIndex=projects::Index{};
        projectStatus=L"The most recent project could not be opened. Select another project.";projectsPane=true;
    }
    if(check&&!projectTest&&!settingsTest&&cues.empty()){shutdownGraphics();return 2;}
    WNDCLASSEXW wc{};wc.cbSize=sizeof(wc);wc.hInstance=instance;wc.lpszClassName=L"OddtakeCast";wc.lpfnWndProc=proc;
    wc.hCursor=LoadCursor(nullptr,IDC_ARROW);
    const int bigW=GetSystemMetrics(SM_CXICON),bigH=GetSystemMetrics(SM_CYICON);
    const int smallW=GetSystemMetrics(SM_CXSMICON),smallH=GetSystemMetrics(SM_CYSMICON);
    const brand::WindowIcon bigIcon(instance,bigW,bigH),smallIcon(instance,smallW,smallH);
    wc.hIcon=bigIcon.get();wc.hIconSm=smallIcon.get();
    if(!RegisterClassExW(&wc)){shutdownGraphics();return 3;}
    RECT area{};SystemParametersInfo(SPI_GETWORKAREA,0,&area,0);
    int height=min(910L,area.bottom-area.top-24);
    int width=min(int(area.right-area.left-24),int(height*1672./941.));
    const auto title=(projectName.empty()?L"Projects":projectName)+wstring(L"  -  ODDTAKE");
    window=CreateWindow(wc.lpszClassName,title.c_str(),WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
        (area.right+area.left-width)/2,(area.bottom+area.top-height)/2,width,height,nullptr,nullptr,instance,nullptr);
    if(!window){shutdownGraphics();return 3;}
    if(wc.hIcon)SendMessageW(window,WM_SETICON,ICON_BIG,reinterpret_cast<LPARAM>(wc.hIcon));
    if(wc.hIconSm)SendMessageW(window,WM_SETICON,ICON_SMALL,reinterpret_cast<LPARAM>(wc.hIconSm));
    editBrush=CreateSolidBrush(workspace_palette::native(workspace_palette::field));
    deskBriefBrush=CreateSolidBrush(workspace_palette::native(workspace_palette::inset));
    hub.edit=CreateWindowW(L"EDIT",nullptr,WS_CHILD|WS_TABSTOP|ES_AUTOHSCROLL,
        0,0,0,0,window,nullptr,instance,nullptr);
    if(!hub.edit||!SetWindowSubclass(hub.edit,scriptEditorProc,1,0))return 3;
    SendMessageW(hub.edit,EM_SETLIMITTEXT,96,0);
    deskBrief=CreateWindowW(L"EDIT",nullptr,WS_CHILD|WS_TABSTOP|ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN,
        0,0,0,0,window,nullptr,instance,nullptr);
    if(!deskBrief||!deskBriefBrush)return 3;
    autoPremise=CreateWindowW(L"EDIT",nullptr,WS_CHILD|WS_TABSTOP|ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN|WS_VSCROLL,
        0,0,0,0,window,nullptr,instance,nullptr);
    if(!autoPremise)return 3;
    SendMessageW(autoPremise,EM_SETLIMITTEXT,500,0);
    SendMessageW(autoPremise,WM_SETFONT,WPARAM(GetStockObject(DEFAULT_GUI_FONT)),FALSE);
    SetWindowSubclass(autoPremise,scriptEditorProc,1,0);
    SendMessageW(deskBrief,EM_SETLIMITTEXT,500,0);
    SetWindowSubclass(deskBrief,scriptEditorProc,1,0);
    voiceName=CreateWindowW(L"EDIT",nullptr,WS_CHILD|WS_TABSTOP|ES_AUTOHSCROLL,0,0,0,0,window,nullptr,instance,nullptr);
    voicePrompt=CreateWindowW(L"EDIT",nullptr,WS_CHILD|WS_TABSTOP|ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN|WS_VSCROLL,0,0,0,0,window,nullptr,instance,nullptr);
    voiceTranscript=CreateWindowW(L"EDIT",nullptr,WS_CHILD|WS_TABSTOP|ES_AUTOHSCROLL,0,0,0,0,window,nullptr,instance,nullptr);
    scriptPremise=CreateWindowW(L"EDIT",nullptr,WS_CHILD|WS_TABSTOP|ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN|WS_VSCROLL,0,0,0,0,window,nullptr,instance,nullptr);
    scriptReview=CreateWindowW(L"EDIT",nullptr,WS_CHILD|WS_TABSTOP|ES_MULTILINE|ES_AUTOVSCROLL|ES_READONLY|WS_VSCROLL,0,0,0,0,window,nullptr,instance,nullptr);
    scriptVisual=CreateWindowW(L"EDIT",nullptr,WS_CHILD|WS_TABSTOP|ES_MULTILINE|ES_AUTOVSCROLL|ES_READONLY|WS_VSCROLL,0,0,0,0,window,nullptr,instance,nullptr);
    if(!voiceName||!voicePrompt||!voiceTranscript||!scriptPremise||!scriptReview||!scriptVisual||
       !voiceDelivery.create(window,instance,{voiceName,voicePrompt,voiceTranscript})||
       !voiceEqControls.create(window,instance)||!voiceDelivery.attach(voiceEqControls.group())||
       !voiceLine.create(window,instance)||!voiceDelivery.attachPresets(voiceLine.group())||
       !sceneStyleEditor.create(window,instance)||
       !productionLengthEditor.create(window,instance,ApplyProductionLength,CancelProductionLength))return 3;
    if(!SetWindowSubclass(voiceName,projectNameKeys,713,0))return 3;
    for(const auto edit:{scriptPremise,scriptReview,scriptVisual})SetWindowSubclass(edit,scriptEditorProc,1,0);
    SendMessage(voiceName,EM_SETLIMITTEXT,48,0);SendMessage(voicePrompt,EM_SETLIMITTEXT,1500,0);
    SendMessage(voiceTranscript,EM_SETLIMITTEXT,500,0);
    SendMessage(scriptPremise,EM_SETLIMITTEXT,dialogue_brief::editorBuffer,0);
    if((!check||startTest||settingsTest||hubCheck)&&projectStatus.empty()){
        showProduction();
        if(projectName.empty())SetWindowTextW(window,L"Untitled  -  ODDTAKE");
    }
    BOOL dark=TRUE;DwmSetWindowAttribute(window,20,&dark,sizeof dark);
#if defined(ODDTAKE_TEST_VOICE_DELIVERY)
    if(deliveryTest)SetWindowPos(window,nullptr,-32000,-32000,0,0,SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOZORDER);
#endif
    if(settingsTest)SetWindowPos(window,nullptr,-32000,-32000,0,0,SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOZORDER);
    ShowWindow(window,(!check||settingsTest)&&desktopPrefs.has(desktop_settings::startMaximized)?
        SW_SHOWMAXIMIZED:check?SW_SHOWNOACTIVATE:SW_SHOWNORMAL);
    if((sourceTest||prepCheck||archiveCheck||startTest)&&!IsWindowVisible(window))ShowWindow(window,SW_SHOWNOACTIVATE);
#if defined(ODDTAKE_TEST_VOICE_DELIVERY)
    if(deliveryTest&&!IsWindowVisible(window))ShowWindow(window,SW_SHOWNOACTIVATE);
#endif
    UpdateWindow(window);
    if(check){
        auto click=[](int id){
            for(auto hit:hits)if(hit.id==id){
                int x=int((hit.box.X+hit.box.Width/2)*scale), y=int((hit.box.Y+hit.box.Height/2)*scale);
                SendMessage(window,WM_LBUTTONDOWN,0,MAKELPARAM(x,y));
                UpdateWindow(window);
                return;
            }
        };
        auto capture=[deliveryTest](const wchar_t* path,int pixelWidth=0,int pixelHeight=0){
            RECT r;GetClientRect(window,&r);
            Bitmap snap(pixelWidth?pixelWidth:r.right,pixelHeight?pixelHeight:r.bottom);
            {Graphics g(&snap);auto dc=g.GetHDC();draw(dc,pixelWidth,pixelHeight);
                if(designer||creatingCharacter||creatingProject||scriptPane||sceneStyleForm||productionLengthEdit||hub.active||onDesk())
                    for(auto edit:{hub.edit,voiceName,voicePrompt,voiceTranscript,scriptPremise,scriptReview,scriptVisual,deskBrief,
                                   sceneStyleEditor.field(0),sceneStyleEditor.field(1),productionLengthEditor.field()}){
                    if(!IsWindowVisible(edit))continue;
                    RECT child{};GetWindowRect(edit,&child);
                    POINT origin{child.left,child.top};ScreenToClient(window,&origin);
                    int old=SaveDC(dc);SetViewportOrgEx(dc,origin.x,origin.y,nullptr);
                    SendMessage(edit,WM_PRINTCLIENT,WPARAM(dc),PRF_CLIENT|PRF_ERASEBKGND);RestoreDC(dc,old);
                }
#if defined(ODDTAKE_TEST_VOICE_DELIVERY)
                if(deliveryTest&&designer)for(auto combo:voiceLine.group()){
                    if(!IsWindowVisible(combo))continue;
                    RECT bounds{};GetWindowRect(combo,&bounds);
                    POINT origin{bounds.left,bounds.top};ScreenToClient(window,&origin);
                    const int saved=SaveDC(dc);SetViewportOrgEx(dc,origin.x,origin.y,nullptr);
                    IntersectClipRect(dc,0,0,bounds.right-bounds.left,bounds.bottom-bounds.top);
                    SendMessageW(combo,WM_PRINTCLIENT,WPARAM(dc),PRF_CLIENT|PRF_ERASEBKGND);
                    RestoreDC(dc,saved);
                }
                if(deliveryTest&&designer)for(size_t i=0;i<voice::delivery::axes.size();++i){
                    const auto track=voiceDelivery.track(i);
                    RECT bounds{};GetWindowRect(track,&bounds);
                    POINT origin{bounds.left,bounds.top};ScreenToClient(window,&origin);
                    const int old=SaveDC(dc);SetViewportOrgEx(dc,origin.x,origin.y,nullptr);
                    IntersectClipRect(dc,0,0,bounds.right-bounds.left,bounds.bottom-bounds.top);
                    NMCUSTOMDRAW item{};item.hdr.hwndFrom=track;item.hdc=dc;item.dwDrawStage=CDDS_PREPAINT;
                    voiceDelivery.paint(item);RestoreDC(dc,old);
                }
#else
                (void)deliveryTest;
#endif
                g.ReleaseHDC(dc);}
            CLSID png={0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0x00,0x00,0xf8,0x1e,0xf3,0x2e}};
            return snap.Save(path,&png)==Ok;
        };
#if defined(ODDTAKE_TEST_DESKTOP_SETTINGS)
        if(settingsTest){
            const auto result=checkDesktopSettings(settingsReopen,click,capture);
            if(IsWindow(window))DestroyWindow(window);
            shutdownGraphics();
            return result;
        }
#endif
#if defined(ODDTAKE_TEST_VOICE_DELIVERY)
        if(deliveryTest){
            const int result=checkVoiceDelivery(click);
            if(result){DestroyWindow(window);shutdownGraphics();return result;}
            // Show different positions after provider tests; do not generate again.
            SendMessageW(voiceDelivery.track(0),TBM_SETPOS,TRUE,1);
            SendMessageW(voiceDelivery.track(1),TBM_SETPOS,TRUE,2);
            SendMessageW(voiceDelivery.track(2),TBM_SETPOS,TRUE,-1);
            if(!capture(L"voice-delivery-check.png",1440,900)||!capture(L"voice-delivery-laptop.png",900,640)){
                DestroyWindow(window);shutdownGraphics();return 137;
            }
            DestroyWindow(window);
        }else
#endif
#if defined(ODDTAKE_TEST_VOICE_SOURCE)
        if(sourceTest){
            const int result=checkVoiceSource(click);
            DestroyWindow(window);
            if(result){shutdownGraphics();return result;}
        }else
#endif
#if defined(ODDTAKE_TEST_PRODUCTION_START)
        if(startTest){
            const int result=checkProductionStart(click,capture);
            DestroyWindow(window);
            if(result){shutdownGraphics();return result;}
        }else
#endif
#if defined(ODDTAKE_TEST_PRODUCTION_REFERENCES)
        if(referenceFixture){
            const auto result=checkProductionReferences(click);
            if(IsWindow(window))DestroyWindow(window);
            shutdownGraphics();return result;
        }
#endif
        if(archiveCheck){
            const int result=checkCastArchive(archiveReopen,click,capture);
            DestroyWindow(window);
            if(result){shutdownGraphics();return result;}
        }else if(prepCheck){
            const int result=checkScenePreparation(click,capture);
            DestroyWindow(window);
            if(result){shutdownGraphics();return result;}
        }
#if defined(ODDTAKE_TEST_MODEL_HUB)
        else if(hubCheck){
            const int result=checkModelHub(click,capture);
            DestroyWindow(window);shutdownGraphics();return result;
        }
#endif
        else if(deskCheck){
            if(!brandMark||!bigIcon.sized(bigW,bigH)||!smallIcon.sized(smallW,smallH)||
               SendMessageW(window,WM_GETICON,ICON_BIG,0)!=reinterpret_cast<LRESULT>(wc.hIcon)||
               SendMessageW(window,WM_GETICON,ICON_SMALL,0)!=reinterpret_cast<LRESULT>(wc.hIconSm)){
                DestroyWindow(window);shutdownGraphics();return 230;
            }
            if(!deskReopen){
                ofstream iconProof("desk-window-icons.txt");
                iconProof<<"WM_GETICON returned both sizes: "<<bigW<<"x"<<bigH<<" and "<<smallW<<"x"<<smallH<<"\n";
            }
            const int result=checkProductionDesk(deskReopen,click,capture);
            DestroyWindow(window);
            if(result){shutdownGraphics();return result;}
        }else if(dialogueDeskCheck){
            auto refresh=[](){InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);};
            auto hitExists=[](int id){return any_of(hits.begin(),hits.end(),[&](const Hit& h){return h.id==id;});};
            click(1);
            if(!tab||cues.empty()||device||!hitExists(OpenScript)||!hitExists(4))return 182;
            for(const auto& [pixelWidth,pixelHeight]:{std::pair{900,630},std::pair{1440,900},std::pair{1350,945}}){
                const auto screenshot=L"dialogue-desk-"+to_wstring(pixelWidth)+L".png";
                if(!capture(screenshot.c_str(),pixelWidth,pixelHeight))return 183;
                for(int i=0;i<cueCount();i++){
                    const auto row=find_if(hits.begin(),hits.end(),[&](const Hit& h){return h.id==i+10;});
                    if(row==hits.end()||row->box.X<174||row->box.GetBottom()*scale>=pixelHeight||
                       find(chromeActions.begin(),chromeActions.end(),i+10)==chromeActions.end())return 184;
                }
            }
            refresh();
            for(int i=0;i<48&&chromeFocus!=OpenScript;i++){
                SendMessageW(window,WM_KEYDOWN,VK_F6,0);refresh();
            }
            if(chromeFocus!=OpenScript)return 185;
            SendMessageW(window,WM_KEYDOWN,VK_RETURN,0);refresh();
            if(!scriptPane||scriptWorker.running()||device||!capture(L"dialogue-desk-writer-empty.png",1440,900))return 186;
            refresh();click(CloseScript);click(ShowProjects);click(BeginProject);
            SetWindowTextW(voiceName,L"Dialogue Desk Layout Test");click(SaveProject);click(1);
            if(!tab||!cues.empty()||!hitExists(OpenScript)||scriptWorker.running()||device||
               !capture(L"dialogue-desk-named-empty.png",1440,900))return 187;
            const auto namedProject=currentProject;
            const auto namedCast=castLibrary.members.size();
            click(OpenScript);
            if(!scriptPane||currentProject!=namedProject||castLibrary.members.size()!=namedCast||
               scriptWorker.running()||device||!capture(L"dialogue-desk-named-writer.png",1440,900))return 187;
            SetWindowTextW(scriptPremise,L"A short scene for this project.");
            click(GenerateScript);
            if(scriptWorker.running()||currentProject!=namedProject||scriptStatus.find(L"Cast")==wstring::npos)return 189;
            click(CloseScript);
            ofstream evidence("dialogue-desk-check.txt");
            evidence<<"Timed cue rows and keyboard actions at 900x630, 1440x900 and 1350x945.\n"
                    <<"F6 + Enter opens writer only. Named project shows no timed audio; Open Script opens the same project's writer. No write, sound or model ran.\n";
            if(!evidence)return 188;
            DestroyWindow(window);
        }else if(chromeCheck){
            auto refresh=[](){InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);};
            if(!capture(L"cast-laptop.png",900,630))return 171;
            refresh();click(1);
            if(!capture(L"dialogue-laptop.png",900,630))return 172;
            refresh();click(0);click(3);click(OpenVoice);
            if(!designer||!engineReady||provider.running())return 173;
            ofstream geometry("chrome-geometry.tsv");
            geometry<<"density\twidth\theight\tscale\tgenerate_x\tgenerate_y\tgenerate_w\tgenerate_h\tload_x\tload_w\n";
            for(const auto& density:{100,125,150}){
                const int pixelWidth=900*density/100,pixelHeight=(630*density+50)/100;
                const auto name=L"voice-designer-"+to_wstring(density)+L".png";
                if(!capture(name.c_str(),pixelWidth,pixelHeight))return 174;
                const auto generate=find_if(hits.begin(),hits.end(),[](const Hit& h){return h.id==GenerateVoice;});
                const auto loadWav=find_if(hits.begin(),hits.end(),[](const Hit& h){return h.id==ImportVoice;});
                if(generate==hits.end()||loadWav==hits.end()||generate->box.Width!=151||loadWav->box.Width!=129||
                   loadWav->box.X-generate->box.X-generate->box.Width!=11)return 174;
                geometry<<density<<'\t'<<pixelWidth<<'\t'<<pixelHeight<<'\t'<<scale<<'\t'<<generate->box.X<<'\t'<<generate->box.Y
                        <<'\t'<<generate->box.Width<<'\t'<<generate->box.Height<<'\t'<<loadWav->box.X<<'\t'<<loadWav->box.Width<<'\n';
            }
            refresh();
            auto pointer=find_if(hits.begin(),hits.end(),[](const Hit& h){return h.id==GenerateVoice;});
            if(pointer==hits.end())return 180;
            SendMessageW(window,WM_MOUSEMOVE,0,MAKELPARAM(int((pointer->box.X+20)*scale),int((pointer->box.Y+10)*scale)));
            if(hover!=GenerateVoice||!capture(L"button-hover-laptop.png",900,630))return 180;
            SendMessageW(window,WM_MOUSELEAVE,0,0);
            if(hover!=-1)return 180;
            refresh();
            auto focus=[](int id){
                for(int i=0;i<48&&chromeFocus!=id;i++){
                    SendMessageW(window,WM_KEYDOWN,VK_F6,0);UpdateWindow(window);
                }
                return chromeFocus==id;
            };
            if(!focus(GenerateVoice)||!capture(L"button-focus-laptop.png",900,630))return 181;
            refresh();if(!focus(CloseVoice))return 181;
            SendMessageW(window,WM_KEYDOWN,VK_RETURN,0);UpdateWindow(window);
            if(designer||provider.running())return 181;
            click(ShowProjects);
            if(!capture(L"projects-laptop.png",900,630))return 175;
            refresh();click(BeginProject);SetWindowTextW(voiceName,L"Button QA Fixture");click(SaveProject);
            if(projectName!=L"Button QA Fixture")return 176;
            if(!capture(L"cast-empty-laptop.png",900,630))return 177;
            refresh();click(1);
            if(!capture(L"dialogue-empty-laptop.png",900,630))return 178;
            ofstream evidence("chrome-check.txt");
            evidence<<"Display DPI: "<<GetDpiForWindow(window)<<"\n900x630 laptop frame; 100%, 125%, 150% rendered raster sizes for Voice Designer.\n"
                    <<"Pointer hover releases on leave; F6 focuses actual enabled chrome and Enter activates Done without invoking Generate.\n"
                    <<"No voice generation, model or render.\n";
            if(!evidence)return 179;
            DestroyWindow(window);
        }else if(scriptTest||scriptMissing){
            const auto checkedRoot=fs::canonical(voice::environment(L"ODDTAKE_SCRIPT_TEST_ROOT"));
            click(1);click(OpenScript);
            if(!scriptPane||!tab||!projects::equal(scriptRuntime.checkout.native(),checkedRoot.native()))return 121;
            if(scriptMissing){
                if(scriptRuntime.ready()||scriptRuntime.missing.empty()||!capture(L"writing-runtime-missing.png"))return 122;
            }else{
                if(!scriptRuntime.ready())return 123;
                const auto before=cues.size(),audioSize=samples.size();
                const auto audio=cues.empty()?nullptr:samples.data();
                auto wait=[](ScriptStatus wanted){
                    const auto begin=GetTickCount64();
                    while(GetTickCount64()-begin<5000){
                        MSG msg;
                        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
                        if(!scriptWorker.running()&&scriptResult.status==wanted)return true;
                        if(!scriptWorker.running())return false;
                        Sleep(15);
                    }
                    return false;
                };
                click(GenerateScript);if(scriptWorker.running()||scriptStatus.find(L"scene hint")==wstring::npos)return 124;
                const wstring overlong(dialogue_brief::premiseLimit+1,L'a');
                SetWindowTextW(scriptPremise,overlong.c_str());click(GenerateScript);
                if(scriptWorker.running()||scriptStatus.find(L"2,000") ==wstring::npos||editorText(scriptPremise)!=overlong)return 125;
                for(const auto& [premise,status]:std::vector<std::pair<const wchar_t*,ScriptStatus>>{
                    {L"Rejected fixture",ScriptStatus::rejected},{L"Error fixture",ScriptStatus::error},
                    {L"Invalid fixture",ScriptStatus::invalid},{L"No result fixture",ScriptStatus::error}}){
                    SetWindowTextW(scriptPremise,premise);click(GenerateScript);
                    if(!wait(status))return 126;
                    if(status==ScriptStatus::rejected&&dialogue_workspace::runtime_summary(scriptResult)!=L"Target 3:00")return 126;
                }
                SetWindowTextW(scriptPremise,L"Malformed timing fixture");
                InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);click(GenerateScript);
                if(!wait(ScriptStatus::draft)||scriptResult.lineTiming||
                   editorText(scriptReview).find(L"Leon: Here's the old receipt.")==wstring::npos)return 243;
                click(DiscardScript);
                SetWindowTextW(scriptPremise,L"Cancel fixture");click(GenerateScript);
                if(!scriptWorker.running())return 127;
                const auto deadline=GetTickCount64()+4000;
                while(!fs::exists(checkedRoot/L"mock-child-ready")&&GetTickCount64()<deadline)Sleep(15);
                if(!fs::exists(checkedRoot/L"mock-child-ready"))return 127;
                click(CancelScript);if(scriptWorker.running()||scriptResult.status!=ScriptStatus::cancelled)return 128;
                // Default None, deliberate choices, an unchanged premise and no work until Generate.
                const wstring ideaPremise=L"The receipt makes the record-shop price suspicious.";
                SetWindowTextW(scriptPremise,ideaPremise.c_str());
                InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);
                if(scriptIdea||ideaMenu||scriptInput().premise!=ideaPremise||!scriptInput().direction.empty())return 231;
                click(ToggleIdeas);
                if(!ideaMenu||scriptWorker.running()||!capture(L"dialogue-ideas-menu-900.png",900,630))return 232;
                InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);
                SendMessageW(window,WM_KEYDOWN,VK_DOWN,0);UpdateWindow(window);
                SendMessageW(window,WM_KEYDOWN,VK_RETURN,0);UpdateWindow(window);
                if(ideaMenu||scriptIdea!=1||editorText(scriptPremise)!=ideaPremise||scriptWorker.running())return 232;
                for(size_t i=2;i<scene_ideas::choices.size();++i){
                    click(ToggleIdeas);click(ideaOptionBase+int(i));
                    if(scriptIdea!=i||ideaMenu||scriptWorker.running()||editorText(scriptPremise)!=ideaPremise)return 233;
                }
                if(!capture(L"dialogue-ideas-selected-900.png",900,630)||
                   !capture(L"dialogue-ideas-selected-1440.png",1440,900))return 234;
                InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);
                click(ToggleIdeas);SendMessageW(window,WM_KEYDOWN,VK_ESCAPE,0);UpdateWindow(window);
                if(!scriptPane||ideaMenu||scriptIdea!=5||scriptWorker.running())return 235;
                click(ToggleIdeas);click(ideaOptionBase);
                if(scriptIdea||ideaMenu||editorText(scriptPremise)!=ideaPremise||scriptWorker.running())return 235;
                click(ToggleIdeas);
                // Click outside the dropdown without selecting or launching anything.
                SendMessageW(window,WM_LBUTTONDOWN,0,MAKELPARAM(int(25*scale),int(45*scale)));UpdateWindow(window);
                if(ideaMenu||scriptIdea||scriptWorker.running())return 235;
                click(ToggleIdeas);click(ideaOptionBase+4);
                const auto withNotes=[](std::wstring_view first,std::wstring_view notes){
                    return wstring(first)+L"\r\n\r\n  eDiTiNg DiReCtIoN (OpTiOnAl): "+wstring(notes);
                };
                const wstring withinLimit(dialogue_brief::premiseLimit,L'a'),longNotes(dialogue_brief::notesLimit,L'n');
                const auto tooManyNotes=withNotes(withinLimit,longNotes+L"x");
                SetWindowTextW(scriptPremise,tooManyNotes.c_str());click(GenerateScript);
                if(scriptWorker.running()||editorText(scriptPremise)!=tooManyNotes||scriptStatus.find(L"1,600")==wstring::npos)return 236;
                const auto maximum=withNotes(withinLimit,longNotes);
                SetWindowTextW(scriptPremise,L"");SetFocus(scriptPremise);
                SendMessageW(scriptPremise,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(maximum.c_str()));
                if(editorText(scriptPremise)!=maximum||scriptWorker.running()||scriptInput().briefCount!=2000||
                   scriptInput().noteCount!=1600||!scriptInput().explicitNotes)return 236;
                click(GenerateScript);
                if(!wait(ScriptStatus::draft)||editorText(scriptPremise)!=maximum||!fs::exists(checkedRoot/L"mock-max-verified"))return 236;
                click(DiscardScript);
                {
                    wstring astral;astral.reserve(4000);
                    for(size_t i=0;i<dialogue_brief::premiseLimit;++i)astral+=L"\U0001f680";
                    SetWindowTextW(scriptPremise,astral.c_str());UpdateWindow(window);click(GenerateScript);
                    if(!wait(ScriptStatus::draft)||editorText(scriptPremise)!=astral||scriptInput().briefCount!=2000||
                       !fs::exists(checkedRoot/L"mock-unicode-verified"))return 236;
                    click(DiscardScript);
                }
                SetWindowTextW(scriptPremise,ideaPremise.c_str());UpdateWindow(window);
                click(EditIdeaInPremise);
                const auto explicitPremise=editorText(scriptPremise);
                if(scriptIdea||scriptWorker.running()||!explicitPremise.starts_with(ideaPremise)||
                   !scriptInput().explicitNotes||scriptInput().direction!=scene_ideas::choices[4].note)return 237;
                const auto hint=L"parking ticket";
                SetWindowTextW(scriptPremise,hint);
                const wstring oversized(dialogue_brief::editorBuffer+1,L'x');
                SendMessageW(scriptPremise,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(oversized.c_str()));
                if(editorText(scriptPremise)!=hint||scriptWorker.running()||scriptStatus.find(L"previous brief was kept")==wstring::npos)return 237;
                InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);click(GenerateScript);
                if(!wait(ScriptStatus::draft)||editorText(scriptPremise)!=hint||!fs::exists(checkedRoot/L"mock-hint-verified"))return 237;
                click(DiscardScript);
                SetWindowTextW(scriptPremise,ideaPremise.c_str());InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);
                click(ToggleIdeas);click(ideaOptionBase+5);
                click(GenerateScript);
                if(!wait(ScriptStatus::draft)||editorText(scriptPremise)!=ideaPremise||
                   !fs::exists(checkedRoot/L"mock-cold-open-verified")||
                   submittedPremise!=ideaPremise||submittedIdea!=5)return 238;
                click(DiscardScript);
                {
                    ifstream in(checkedRoot/L"pasted-brief.txt",std::ios::binary);
                    std::ostringstream bytes;bytes<<in.rdbuf();
                    if(!in||bytes.str().empty())return 239;
                    const auto normalized=dialogue_brief::normalize(winrt::to_hstring(bytes.str()));
                    wstring pasted;for(auto c:normalized){if(c==L'\n')pasted+=L'\r';pasted+=c;}
                    SetWindowTextW(scriptPremise,L"");SetFocus(scriptPremise);
                    SendMessageW(scriptPremise,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(pasted.c_str()));
                    if(scriptIdea!=5||editorText(scriptPremise)!=pasted||scriptWorker.running()||
                       !scriptInput().explicitNotes||!capture(L"dialogue-pasted-brief-laptop.png",900,630))return 239;
                    InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);
                    click(GenerateScript);
                    if(!wait(ScriptStatus::draft)||editorText(scriptPremise)!=pasted||submittedIdea||
                       !fs::exists(checkedRoot/L"mock-pasted-verified"))return 241;
                    if(!scriptResult.lineTiming)return 244;
                    if(fs::exists(checkedRoot/L"backend-car-result.json")){
                        if(scriptResult.lineTiming->rows.size()!=14||
                           scriptResult.lineTiming->rows[8].pause!=1050||
                           dialogue_workspace::runtime_summary(scriptResult)!=L"Target 0:45   /   Text estimate 0:42.9"||
                           editorText(scriptReview).find(L"Mara    0:00.4–0:03.2\r\nWe need lunch. Turn at the next sign.")==wstring::npos||
                           editorText(scriptVisual).find(L"bungalow number")==wstring::npos)return 244;
                    }else if(scriptResult.lineTiming->rows.size()!=2||
                           scriptResult.lineTiming->rows[1].pause!=600||
                           dialogue_workspace::runtime_summary(scriptResult)!=L"Target 0:45   /   Text estimate 0:04.4"||
                           editorText(scriptReview).find(L"Leon    0:00.2–0:01.3\r\nHere's the old receipt.")==wstring::npos||
                           editorText(scriptReview).find(L"Mara    0:01.9–0:03.1\r\nThat's last year's.")==wstring::npos||
                           editorText(scriptVisual).find(L"Hold on the date printed on the receipt.")==wstring::npos)return 244;
                    if(!capture(L"dialogue-timing-review-laptop.png",900,630))return 244;
                    InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);
                    // A second Generate must not discard an unsaved review or launch another worker.
                    click(GenerateScript);
                    if(scriptWorker.running()||scriptResult.status!=ScriptStatus::draft||editorText(scriptPremise)!=pasted)return 242;
                    click(DiscardScript);
                }
                SetWindowTextW(scriptPremise,ideaPremise.c_str());InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);
                click(ToggleIdeas);click(ideaOptionBase);
                if(scriptIdea||ideaMenu||scriptWorker.running())return 240;
                SetWindowTextW(scriptPremise,L"A \"quoted\" & unexecuted premise.");click(GenerateScript);
                if(!wait(ScriptStatus::draft)||scriptResult.title!=L"Mock Leon and Mara Draft"||editorText(scriptReview).empty()||
                   dialogue_workspace::estimated_runtime(scriptResult.estimatedSeconds)!=L"Estimated speaking time: 4 s"||
                   editorText(scriptVisual).find(L"Evidence insert  /  Before line 2")==wstring::npos||
                   editorText(scriptVisual).find(L"Hold on the date printed on the receipt.")==wstring::npos||
                   editorText(scriptReview).find(L"Hold on the date")!=wstring::npos)return 129;
                SendMessageW(window,WM_TIMER,3,0);
                if(scriptResult.status!=ScriptStatus::draft||editorText(scriptVisual).empty())return 129;
                InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);
                SetFocus(scriptPremise);
                for(int at=0;at<12&&GetFocus()!=scriptReview;++at){
                    SendMessageW(window,WM_KEYDOWN,VK_F6,0);UpdateWindow(window);
                }
                if(GetFocus()!=scriptReview)return 129;
                SendMessageW(scriptReview,WM_KEYDOWN,VK_F6,0);
                if(GetFocus()!=scriptVisual)return 129;
                if(!capture(L"dialogue-script-review.png"))return 130;
                if(!capture(L"dialogue-script-review-laptop.png",900,630)||
                   !capture(L"dialogue-script-review-150.png",1350,945))return 130;
                InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);
                const auto saved=fs::current_path()/L"test-unapproved-draft.json";
                if(fs::exists(saved)||!saveScriptTo(saved)||saveScriptTo(saved))return 131;
                if(voice::environment(L"ODDTAKE_SCRIPT_STAGE_TEST").native()==L"1"){
                    wchar_t desktop[128]{};DWORD needed=0;
                    if(!GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,desktop,sizeof desktop,&needed)||
                       !wstring_view(desktop).starts_with(L"OddtakeIsolatedNativeTest-"))return 245;
                    using namespace winrt::Windows::Data::Json;
                    namespace a=oddtake::assets::detail;
                    const auto checksum=[](const fs::path& path){const auto f=a::read_file(path,true);return a::digest(f,a::length(f));};
                    const auto stored=checksum(saved);
                    if(!savedDialogueSource||stored!=savedDialogueSource->hash||draftStageWorker.running()||draftStageResult)return 246;
                    projectIndex.create(L"Draft Destination");
                    const auto destination=projectIndex.active,originalProject=currentProject;
                    const auto named=projectIndex.location(destination);
                    projectIndex.create(L"Other Draft Destination");
                    const auto other=projectIndex.active;
                    projectIndex.select(projects::legacy);
                    const auto indexFile=projects::home()/L"projects.json";
                    const auto indexHash=checksum(indexFile);
                    const auto menu=savedDraftDestinationMenu();
                    if(!menu)return 246;
                    wchar_t first[64]{},second[64]{};
                    GetMenuStringW(menu,production_start::firstNamed,first,int(std::size(first)),MF_BYCOMMAND);
                    GetMenuStringW(menu,production_start::firstNamed+1,second,int(std::size(second)),MF_BYCOMMAND);
                    DestroyMenu(menu);
                    InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);
                    if(wstring_view(first)!=L"Draft Destination"||wstring_view(second)!=L"Other Draft Destination"||
                       none_of(hits.begin(),hits.end(),[](const Hit& h){return h.id==SendScriptDraft;})||
                       draftStageWorker.running()||fs::exists(named/L"production-drafts"))return 246;
                    auto finish=[](bool expected){
                        const auto end=GetTickCount64()+7000;
                        while(draftStageWorker.running()&&GetTickCount64()<end){
                            MSG msg;while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
                            Sleep(12);
                        }
                        return !draftStageWorker.running()&&draftStageResult&&draftStageResult->ready()==expected;
                    };
                    auto wrong=*savedDialogueSource;wrong.hash=std::string(64,'0');
                    if(!beginDraftStaging(other,wrong,true)||!finish(false)||
                       draftStageResult->issue.find(L"saved draft changed")==wstring::npos||
                       fs::exists(projectIndex.location(other)/L"production-drafts"))return 247;
                    if(!beginDraftStaging(destination,*savedDialogueSource,true)||!finish(true)||
                       draftStageResult->target.id!=destination||currentProject!=originalProject||
                       projectIndex.active!=projects::legacy||checksum(indexFile)!=indexHash||checksum(saved)!=stored)return 248;
                    auto folder=draftStageResult->directory;
                    const auto staged=voice::readJson(folder/L"draft.json");
                    if(staged.GetNamedBoolean(L"approved",true)||staged.GetNamedBoolean(L"ready",true)||
                       staged.GetNamedString(L"project_id",L"")!=destination||
                       a::text(a::read_file(folder/L"dialogue.txt"),8192)!=
                           L"Leon: Here's the old receipt.\nMara: That's last year's.\n"||
                       !fs::exists(folder/L"visual-notes.json")||fs::exists(named/L"prepared-scenes")||
                       fs::exists(named/L"assets")||scriptStatus.find(L"Next: add voice recordings")==wstring::npos||
                       !capture(L"dialogue-stage-success-private.png",900,630))return 249;
                    if(const auto timed=checkedRoot/L"timed-source.json";fs::is_regular_file(timed)){
                        const auto rawHash=checksum(timed);
                        const auto otherFolder=projectIndex.location(other);
                        if(!beginDraftStaging(other,{timed,{}},false)||!finish(true)||
                           draftStageResult->target.id!=other||draftStageResult->directory.parent_path().parent_path()!=otherFolder||
                           currentProject!=originalProject||checksum(indexFile)!=indexHash||checksum(timed)!=rawHash)return 249;
                        const auto path=draftStageResult->directory;
                        const auto copied=voice::readJson(path/L"draft.json");
                        if(copied.GetNamedBoolean(L"approved",true)||copied.GetNamedBoolean(L"ready",true)||
                           copied.GetNamedObject(L"estimated_timing").GetNamedNumber(L"estimated_duration_ms",0)!=42894||
                           copied.GetNamedObject(L"estimated_timing").GetNamedString(L"basis",L"")!=L"text-only"||
                           a::text(a::read_file(path/L"dialogue.txt"),8192).find(L"0:42.9")!=wstring::npos||
                           fs::exists(otherFolder/L"prepared-scenes"))return 249;
                    }
                    ofstream isolated("dialogue-stage-private-proof.txt");
                    isolated<<"Private Win32 desktop verified before action. Exact project destination, changed-source refusal, hashes unchanged,\n"
                              "normal editable spoken TXT and visual notes, no cut/audio/worksheet/approval. Timed fixture preserves metadata separately.\n";
                    if(!isolated)return 249;
                }
                if(cues.size()!=before||samples.size()!=audioSize||(audio&&samples.data()!=audio)||voice::environment(L"ODDTAKE_VOICE_PROFILE_DIR").empty())return 132;
                click(CloseScript);click(ShowProjects);click(BeginProject);SetWindowTextW(voiceName,L"Custom cast fixture");click(SaveProject);
                const auto customProject=currentProject;
                click(1);click(OpenScript);
                if(!scriptPane||currentProject!=customProject||currentProject==projects::legacy||!cues.empty()||
                   scriptWorker.running()||!capture(L"custom-writer-open-script.png"))return 133;
                SetWindowTextW(scriptPremise,L"A short scene for this project.");
                click(GenerateScript);
                if(scriptWorker.running()||currentProject!=customProject||scriptStatus.find(L"Cast")==wstring::npos)return 133;
            }
            ofstream proof(scriptTest?"dialogue-script-check.txt":"dialogue-script-missing-check.txt");
            proof<<"Private native desktop verified before window creation.\n";
            proof<<(scriptTest?"Native Windows view: premise validation, real mock subprocess, rejected, error, invalid, missing result, cancel, review, no-clobber save and named writer handoff without a cast; locked Dialogue unchanged\n":
                              "Native Windows view: missing local writing runtime shown without starting a subprocess\n");
            if(scriptTest)proof<<"Scene brief: exact 2,000 + 1,600 accepted, 2,001/1,601 rejected without truncation. Pasted notes win over selected ideas, short plain hint works, typed brief and unsaved review remain. No rendering, playback or inference ran.\n"
                <<"Review: requested target separate from text-only estimate; exact per-line spans visible and not spoken; malformed timing falls back to unchanged legacy dialogue.\n";
            if(!proof)return 134;
            DestroyWindow(window);
        }else if(assetCheck||assetReopen){
            if(voice::environment(L"ODDTAKE_PROJECTS_DIR").empty())return 100;
            const auto wav=voice::environment(L"ODDTAKE_ASSET_TEST_VOICE"), wav2=voice::environment(L"ODDTAKE_ASSET_TEST_VOICE_2"),
                       script=voice::environment(L"ODDTAKE_ASSET_TEST_SCRIPT"),workflow=voice::environment(L"ODDTAKE_ASSET_TEST_WORKFLOW");
            if(wav.empty()||script.empty()||workflow.empty())return 101;
            const auto expected=wav2.empty()?3u:4u;
            using oddtake::assets::AssetKind;
            if(assetCheck){
                if(!projectsPane||!currentProject.empty()||!projectIndex.entries.empty())return 102;
                click(BeginProject);SetWindowTextW(voiceName,L"Signed Copy Import Test");click(SaveProject);
                if(projectName!=L"Signed Copy Import Test"||!supportsAssets())return 103;
                click(ShowProjects);click(OpenAssets);
                if(!assetsPane||!projectAssets.empty())return 104;
                importChosenAsset(wav,AssetKind::voice);
                if(!wav2.empty())importChosenAsset(wav2,AssetKind::voice);
                importChosenAsset(script,AssetKind::script);importChosenAsset(workflow,AssetKind::workflow);
                if(projectAssets.size()!=expected||hasActor()||!cues.empty()||fs::exists(projectFolder/L"voice-profiles"))return 105;
                importChosenAsset(workflow,AssetKind::workflow);
                if(projectAssets.size()!=expected||assetsStatus.find(L"already")==wstring::npos)return 106;
                importChosenAsset(script,AssetKind::voice);
                if(projectAssets.size()!=expected||assetsStatus.find(L"already")!=wstring::npos)return 107;
                click(CloseAssets);click(BeginProject);SetWindowTextW(voiceName,L"Empty Control");click(SaveProject);
                click(ShowProjects);click(OpenAssets);
                if(projectName!=L"Empty Control"||!assetsPane||!projectAssets.empty()||fs::exists(projectFolder/L"assets"))return 108;
                click(CloseAssets);click(projectRowBase+1);click(ShowProjects);click(OpenAssets);
            }else{
                if(projectsPane||projectName!=L"Signed Copy Import Test")return 109;
                click(ShowProjects);click(OpenAssets);
            }
            if(!assetsPane||projectAssets.size()!=expected||hasActor()||!cues.empty()||fs::exists(projectFolder/L"voice-profiles"))return 110;
            if(!capture(assetCheck?L"project-assets-imported.png":L"project-assets-reopened.png"))return 111;
            ofstream proof(assetCheck?"project-assets-check.txt":"project-assets-reopen-check.txt");
            proof<<projectAssets.size()<<" local imported assets; no Cast profile writes or Dialogue media; workflow stored inert\n";
            if(!proof)return 112;
            DestroyWindow(window);
        }else if(projectTest){
            const auto testHome=voice::environment(L"ODDTAKE_PROJECTS_DIR"),testRoot=voice::environment(L"ODDTAKE_PROJECT_ROOT");
            if(testHome.empty()||testRoot.empty()||voice::environment(L"ODDTAKE_VOICE_PROFILE_DIR").empty()||
               voice::environment(L"ODDTAKE_CAST_DIR").empty())return 70;
            if(projectCheck){
                if(!projectsPane||!currentProject.empty()||!projectIndex.entries.empty())return 71;
                click(BeginProject);click(SaveProject);
                if(!creatingProject||projectStatus.empty())return 72;
                click(CancelProject);
                if(creatingProject||fs::exists(testHome/L"projects.json"))return 73;
                click(projectRowBase);
                if(currentProject!=projects::legacy||!hasActor()||cues.size()!=5)return 74;
                click(ShowProjects);click(BeginProject);SetWindowTextW(voiceName,L"North Window");click(SaveProject);
                if(projectsPane||projectName!=L"North Window"||hasActor()||!cues.empty()||!samples.empty()||still[0]||still[1])return 75;
                if(!capture(L"empty-project-cast.png"))return 76;
                click(1);if(!tab||!cues.empty()||hasActor()||!capture(L"empty-project-dialogue.png"))return 77;
                click(0);click(NewCharacter);SetWindowTextW(voiceName,L"Inez");click(CreateCharacter);
                if(!designer||actorName(actor)!=L"Inez"||editorText(voiceTranscript).empty())return 78;
                SetWindowTextW(voiceName,L"Local preview");SetWindowTextW(voicePrompt,L"Isolated draft description.");
                if(!importDraft(testRoot/L"runs"/L"gallery-rebuild"/L"audio"/L"line-3.wav"))return 79;
                SetWindowTextW(voiceTranscript,L"A real imported audition fixture.");
                click(ShowProjects);
                if(!guardProjects||projectsPane||!capture(L"project-draft-protection.png"))return 80;
                click(KeepDraft);
                if(guardProjects||projectsPane||editorText(voicePrompt)!=L"Isolated draft description."||draftSamples.empty())return 81;
                click(SaveVoice);click(SetVoice);
                if(!voices.active(actorKey(actor)))return 82;
                SetWindowTextW(voicePrompt,L"Unsaved edit after save.");click(ShowProjects);click(DiscardDraft);
                if(!projectsPane||designer)return 83;
                click(BeginProject);SetWindowTextW(voiceName,L"north window");click(SaveProject);
                if(!creatingProject||projectIndex.entries.size()!=1)return 84;
                SetWindowTextW(voiceName,L"Morning Market");click(SaveProject);
                if(projectName!=L"Morning Market"||hasActor()||!cues.empty()||!samples.empty())return 85;
                click(ShowProjects);chooseExistingProjectFile(testRoot/L"missing"/L"project.json");
                if(!projectsPane||projectName!=L"Morning Market"||projectStatus.empty())return 86;
                const auto external=voice::environment(L"ODDTAKE_PROJECT_TEST_FILE");
                if(external.empty())return 87;
                chooseExistingProjectFile(external);
                if(projectName!=L"Portable Test"||!cues.empty()||hasActor())return 88;
                InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);
                click(ShowProjects);if(!capture(L"projects-check.png"))return 89;
                click(projectRowBase);if(currentProject!=projects::legacy||cues.size()!=5)return 90;
                click(ShowProjects);click(projectRowBase+1);
                if(projectName!=L"North Window"||!hasActor()||actorName(actor)!=L"Inez"||!voices.active(actorKey(actor)))return 91;
            }else if(projectReopen){
                if(projectsPane||projectName!=L"North Window"||!hasActor()||actorName(actor)!=L"Inez"||
                   !voices.active(actorKey(actor))||!cues.empty()||!samples.empty())return 92;
                click(4);Sleep(400);
                if(progress()<=0||hdr.lpData!=reinterpret_cast<char*>(defaultSamples.data()))return 93;
            }else if(!projectsPane||!currentProject.empty()||!cues.empty()||projectStatus.empty())return 94;
            ofstream proof(projectCheck?"projects-check.txt":(projectReopen?"projects-reopen-check.txt":"projects-missing-check.txt"));
            proof<<(projectCheck?"Legacy choice; empty Cast and Dialogue; blank/cancel/duplicate; draft retained or discarded by choice; separate named project and portable project opened; first project data recovered\n":
                    (projectReopen?"Last selected project, its isolated cast/default and real audition reopened and played\n":
                     "Missing last project opens the picker without falling back to legacy or writing metadata\n"));
            if(!proof)return 95;
            DestroyWindow(window);
        }else if(castCheck||castReopen){
            const auto testCast=voice::environment(L"ODDTAKE_CAST_DIR"),testVoice=voice::environment(L"ODDTAKE_VOICE_PROFILE_DIR");
            if(testCast.empty()||testVoice.empty()||!castLibrary.available||!voices.available||!voices.customAvailable)return 40;
            const auto leon=voices.character(0).defaultId,mara=voices.character(1).defaultId;
            if(castCheck){
                if(castCount()!=2)return 41;
                click(NewCharacter);click(CreateCharacter);
                if(!creatingCharacter||castCount()!=2||castStatus.empty())return 42;
                if(stageSheet(preview.directory/L"final-mix.wav")||castCount()!=2)return 43;
                if(!stageSheet(preview.directory/L"keys.jpg")||cast::format(pendingSheet)!=L"sheet.jpg")return 44;
                click(CancelCharacter);if(creatingCharacter||castCount()!=2||fs::exists(testCast/L"cast.json"))return 45;
                click(NewCharacter);SetWindowTextW(voiceName,L"Leon");click(CreateCharacter);
                if(!creatingCharacter||castCount()!=2)return 46;
                SetWindowTextW(voiceName,L"Nora");if(!stageSheet(preview.portraits[1]))return 47;
                if(!capture(L"new-character-sheet-preview.png"))return 48;
                click(CreateCharacter);
                if(!designer||actorName(actor)!=L"Nora"||actor<2||!voice::validId(actorKey(actor))||
                   editorText(voiceTranscript).empty()||!activeSheet||activeSheet->GetWidth()!=768||
                   voices.active(actorKey(actor)))return 49;
                if(!capture(L"new-character-voice-designer.png"))return 50;
                SetWindowTextW(voiceName,L"Nora test audition");
                SetWindowTextW(voicePrompt,L"Proof-only local preview with a warm register.");
                if(!importDraft(preview.directory/L"audio"/L"line-3.wav"))return 51;
                SetWindowTextW(voiceTranscript,cues[2].words.c_str());
                InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);
                click(PlayDraft);Sleep(400);
                if(!voicePreview.running())return 52;
                click(SaveVoice);if(voices.active(actorKey(actor)))return 53;
                click(SetVoice);if(!voices.active(actorKey(actor)))return 54;
                click(CloseVoice);if(!capture(L"new-character-cast.png"))return 55;
            }else{
                if(actor<2||actorName(actor)!=L"Nora"||!activeSheet||!voices.active(actorKey(actor)))return 56;
                click(4);Sleep(400);
                if(progress()<=0||hdr.lpData!=reinterpret_cast<char*>(defaultSamples.data()))return 57;
                click(1);click(11);Sleep(400);
                if(tab!=1||actor!=0||progress()<=0||hdr.lpData!=reinterpret_cast<char*>(samples.data()+cues[1].start))return 58;
                click(0);if(tab||actorName(actor)!=L"Nora")return 59;
                click(NewCharacter);SetWindowTextW(voiceName,L"Rafi");click(CreateCharacter);
                if(!designer||actorName(actor)!=L"Rafi"||activeSheet||castCount()!=4)return 60;
            }
            if(voices.character(0).defaultId!=leon||voices.character(1).defaultId!=mara)return 61;
            ofstream proof(castCheck?"new-character-check.txt":"new-character-reopen-check.txt");
            proof<<(castCheck?"invalid, cancel, and duplicate rejected; sheet copied; correct new character selected; isolated voice audition played and saved after explicit default\n":
                "new character and sheet selected after restart; saved audition played; original Dialogue buffer retained; second character created without a sheet\n");
            proof<<"Leon and Mara defaults unchanged\n";
            if(!proof)return 62;
            DestroyWindow(window);
        }else if(voiceCheck||reopenCheck){
            // These integration paths refuse the real profile folder. Tests may
            // write only to an explicitly selected, isolated smoke-test store.
            if(voice::environment(L"ODDTAKE_VOICE_PROFILE_DIR").empty()||!voices.available)return 20;
            click(3);
            if(voiceCheck){
                if(voices.active(0)||voices.active(1)||!voices.character(1).profiles.empty())return 21;
                click(OpenVoice);
                if(!designer||engineReady)return 22;
                SetWindowTextW(voiceName,L"Mara alternate audition");
                SetWindowTextW(voicePrompt,L"Warm mid-register, conversational pace, clear articulation.");
                if(!importDraft(preview.directory/L"audio"/L"line-3.wav"))return 23;
                SetWindowTextW(voiceTranscript,cues[2].words.c_str());
                const auto loadedSamples=draftSamples;
                const auto loadedPath=draftPath;
                SendMessage(window,WM_TIMER,2,0); // A cancelled provider's late timer is harmless.
                if(importDraft(preview.portraits[1])||draftSamples!=loadedSamples||draftPath!=loadedPath||
                    editorText(voiceTranscript)!=cues[2].words)return 35;
                UpdateWindow(window);click(PlayDraft);Sleep(420);const auto played=voicePreview.running();
                if(!played||!capture(L"voice-designer-playing.png"))return 24;
                click(SaveVoice);
                if(voices.active(1)||voices.character(1).profiles.size()!=1)return 25;
                click(SetVoice);
                if(!voices.active(1)||voices.active(0))return 26;
                click(CloseVoice);
                click(4);Sleep(400);
                if(progress()<=0||hdr.lpData!=reinterpret_cast<char*>(defaultSamples.data()))return 27;
                click(1);click(12);Sleep(400);
                if(!tab||progress()<=0||hdr.lpData!=reinterpret_cast<char*>(samples.data()+cues[2].start))return 28;
                ofstream proof("voice-profile-check.txt");
                proof<<"real imported audition loop="<<played<<"\nsave retained established default=1\n"
                     <<"explicit Mara switch=1\nLeon unchanged=1\nlocked Dialogue buffer unchanged=1\n";
                if(!proof)return 29;
            }else{
                if(!voices.active(1)||voices.active(0)||defaultSamples.empty())return 30;
                click(4);Sleep(400);const auto played=progress();
                if(played<=0||hdr.lpData!=reinterpret_cast<char*>(defaultSamples.data()))return 31;
                click(OpenVoice);click(VoicePrev);click(SetVoice);
                if(voices.active(1)||voices.active(0))return 32;
                click(CloseVoice);click(4);Sleep(400);
                if(progress()<=0||hdr.lpData!=reinterpret_cast<char*>(samples.data()+cues[line()].start))return 33;
                ofstream proof("voice-profile-reopen-check.txt");
                proof<<"reopened default progress="<<played<<"\nrestored established preview=1\n";
                if(!proof)return 34;
            }
            DestroyWindow(window);
        }else{
        if(!capture(L"cast-check.png"))return 4;
        click(3);if(actor!=1)return 5;
        const auto firstMara=line();
        click(6);if(cues[line()].actor!=1||(count_if(cues.begin(),cues.end(),[](const Cue& c){return c.actor==1;})>1&&line()==firstMara))return 6;
        click(4);Sleep(460);auto castProgress=progress();if(!device||castProgress<=0)return 7;
        if(!capture(L"cast-mara-playing-check.png"))return 12;
        click(4);if(device)return 8;
        click(1);if(tab!=1)return 9;
        click(10+selected[0]);Sleep(470);auto dialogueProgress=progress();if(actor!=0||!device||dialogueProgress<=0)return 10;
        if(!capture(L"dialogue-playing-check.png"))return 13;
        click(0);if(tab||device)return 11;
        ofstream evidence("gallery-check.txt");
        const auto dir=preview.directory.u8string();
        evidence<<"rebuilt="<<preview.rebuilt<<"\ncues="<<cueCount()<<"\ncast_progress="<<castProgress
                <<"\ndialogue_progress="<<dialogueProgress<<"\nloaded=";
        evidence.write(reinterpret_cast<const char*>(dir.data()),dir.size());
        evidence<<'\n';
        if(!evidence)return 14;
        DestroyWindow(window);
        }
    }
    MSG msg;
    while(GetMessage(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessage(&msg);}
    shutdownGraphics();
    return 0;
}
