inline bool isolatedProductionStart(){
    const auto proof=voice::environment(L"ODDTAKE_START_PROOF");
    if(!proof.is_absolute()||proof!=fs::current_path()||!fs::is_regular_file(proof/L"production-start.marker"))return false;
    for(const auto* slot:{L"ODDTAKE_PROJECTS_DIR",L"ODDTAKE_CAST_DIR",L"ODDTAKE_VOICE_PROFILE_DIR",L"ODDTAKE_PROJECT_ROOT"}){
        const auto place=voice::environment(slot);
        if(place.parent_path()!=proof)return false;
        if(wcscmp(slot,L"ODDTAKE_PROJECT_ROOT")!=0&&fs::exists(place))return false;
    }
    return true;
}

namespace start_fixture {
inline UINT wanted=0,checked=0;
inline int actionId=-1,menuCalls=0;
inline bool menuOk=false;
inline fs::path file;
inline UINT choose(int id,HMENU menu){
    ++menuCalls;
    const auto state=GetMenuState(menu,checked,MF_BYCOMMAND);
    menuOk=id==actionId&&(!wanted||GetMenuState(menu,wanted,MF_BYCOMMAND)!=UINT(-1))&&
        (!checked||(state!=UINT(-1)&&(state&MF_CHECKED)!=0));
    if(id==ProductionDelivery){
        namespace d=production_desk::delivery;
        const auto& raster=production_desk::dimensions(productionOutput);
        const bool compatible=d::compatible(raster.width,raster.height);
        for(UINT n=d::first;n<d::first+d::spec::presets.size();++n){
            const auto flags=GetMenuState(menu,n,MF_BYCOMMAND);
            menuOk=menuOk&&(compatible?(flags!=UINT(-1)&&!(flags&MF_GRAYED)):flags==UINT(-1));
        }
        if(!compatible){
            wchar_t label[128]{};
            const auto got=GetMenuStringW(menu,99,label,int(std::size(label)),MF_BYCOMMAND);
            menuOk=menuOk&&got&&wstring_view(label).find(L"1024")!=wstring_view::npos;
        }
    }
    if(id==ProductionProjects&&projectIndex.entries.size()>1){
        wchar_t label[80]{};
        const auto length=GetMenuStringW(menu,production_start::firstNamed+1,label,int(std::size(label)),MF_BYCOMMAND);
        menuOk=menuOk&&length&&wstring_view(label)==L"Glass && Brass";
    }
    return menuOk?wanted:0;
}
inline fs::path worksheet(){return file;}
inline fs::path savedDraft(){return fs::current_path()/L"untitled-draft-test.json";}
inline string checksum(const fs::path& path){
    namespace a=oddtake::assets::detail;
    const auto f=a::read_file(path);
    return a::digest(f,a::length(f));
}
}

int checkProductionStart(const auto& click,const auto& capture){
    using namespace start_fixture;
    using production_start::untitled;
    using production_start::builtIn;
    using production_start::firstNamed;
    auto refresh=[](){InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);};
    auto enabled=[](int id){return any_of(hits.begin(),hits.end(),[&](const Hit& h){return h.id==id;});};
    auto select=[&](int id,UINT cmd,UINT old){
        const auto before=menuCalls;
        actionId=id;wanted=cmd;checked=old;menuOk=false;
        click(id);return menuCalls==before+1&&menuOk;
    };
    auto railMouse=[&](int slot){
        // Use the physical rail geometry, not an action ID or current hit table.
        // The private desktop is never made visible to the user.
        const auto point=MAKELPARAM(int(69*scale),int((onDesk()?123+slot*59:68+slot*44+19)*scale));
        SendMessageW(window,WM_MOUSEMOVE,0,point);
        SendMessageW(window,WM_LBUTTONDOWN,MK_LBUTTON,point);
        SendMessageW(window,WM_LBUTTONUP,0,point);
        refresh();
    };
    auto railKey=[&](int id){
        for(size_t n=0;n<chromeActions.size()+1&&chromeFocus!=id;++n){
            SendMessageW(window,WM_KEYDOWN,VK_F6,0);refresh();
        }
        if(chromeFocus!=id)return false;
        SendMessageW(window,WM_KEYDOWN,VK_RETURN,0);refresh();return true;
    };
    auto railWorks=[&](const wstring& project,bool castByMouse){
        if(!productionPane||currentProject!=project||hasActor()||!cues.empty()||
           !enabled(0)||!enabled(1))return false;
        // A simulated preview-state flag, not actual audio. Entering the
        // underlying already-selected Cast tab still has to clear it.
        productionReviewPlaying=true;
        if(castByMouse)railMouse(2);else if(!railKey(0))return false;
        if(productionPane||projectsPane||tab!=0||currentProject!=project||hasActor()||productionReviewPlaying)return false;
        railMouse(0);
        if(!productionPane||currentProject!=project)return false;
        if(castByMouse){if(!railKey(1))return false;}else railMouse(3);
        if(productionPane||projectsPane||tab!=1||currentProject!=project||!cues.empty()||device)return false;
        railMouse(0);
        return productionPane&&currentProject==project;
    };
    auto snapshot=[&](const wstring& stem){
        const auto spot=[](int id){return find_if(hits.begin(),hits.end(),[&](const Hit& h){return h.id==id;});};
        for(const auto& [w,h]:{std::pair{1366,768},std::pair{1672,941}}){
            if(!SetWindowPos(window,nullptr,0,0,w,h,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE))return false;
            RECT client{};GetClientRect(window,&client);
            if(client.right!=w||client.bottom!=h)return false;
            refresh();
            const auto leaf=stem+L"-"+to_wstring(w)+L".png";
            if(!capture(leaf.c_str(),w,h))return false;
            const auto pick=spot(ProductionProjects),style=spot(ChooseVisualStyle),resolution=spot(ProductionResolution),delivery=spot(ProductionDelivery);
            if(pick==hits.end()||style==hits.end()||resolution==hits.end()||delivery==hits.end()||
               pick->box.GetBottom()>=style->box.Y||style->box.X!=resolution->box.X||
               resolution->box.Y<=style->box.GetBottom()||delivery->box.Y<=resolution->box.GetBottom()||
               splitBar.grip.Width<480)return false;
            if(stem==L"start-untitled-script"){
                const auto start=spot(DeskRunWriter),saved=spot(OpenSavedSessionDraft),review=spot(OpenProductionScript);
                if(start==hits.end()||saved==hits.end()||review==hits.end()||
                   start->box.Width<90||start->box.Height<34||saved->box.Y!=start->box.Y||
                   review->box.Y!=start->box.Y||saved->box.X<start->box.GetRight()||
                   review->box.X<saved->box.GetRight())return false;
            }
            if(stem==L"start-good-company"||stem==L"start-untitled"){
                const int neutralGrip=splitBar.grip.Y-splitBar.offset;
                const auto drag=[&](int dy,int expected){
                    const int x=int((splitBar.grip.X+splitBar.grip.Width/2)*scale),y=int((splitBar.grip.Y+6)*scale);
                    SendMessageW(window,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,y));
                    if(!splitBar.dragging||GetCapture()!=window)return false;
                    SendMessageW(window,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(x,y+dy));
                    SendMessageW(window,WM_LBUTTONUP,0,MAKELPARAM(x,y+dy));
                    if(splitBar.dragging||GetCapture()==window||splitBar.offset!=expected)return false;
                    auto proof=stem+L"-"+to_wstring(w)+(dy>0?L"-high.png":L"-low.png");
                    return capture(proof.c_str(),w,h)&&splitBar.grip.Y==neutralGrip+expected&&
                        spot(ProductionLength)!=hits.end()&&spot(DeskTab+4)!=hits.end();
                };
                if(!drag(-400,splitBar.lo)||!drag(400,splitBar.hi))return false;
                splitBar.offset=0;
                if(!capture(leaf.c_str(),w,h))return false;
            }
            if(any_of(hits.begin(),hits.end(),[&](const Hit& hit){
                return hit.box.X<0||hit.box.Y<0||hit.box.GetRight()*scale>w+.001f||hit.box.GetBottom()*scale>h+.001f;
            }))return false;
        }
        refresh();return true;
    };
    auto ready=[&](){return productionPane&&!projectsPane&&enabled(ProductionProjects)&&
        enabled(ProductionResolution)&&enabled(ProductionFps)&&enabled(ProductionQuality)&&
        enabled(ProductionLength)&&enabled(ChooseVisualStyle)&&!productionWorker.running()&&!sceneWorker.running();};
    auto draft=[&](){return productionOutput.resolution==2&&productionTarget&&productionTarget->seconds==30&&
        sceneChoice.visual_style=="live-action";};
    const auto root=voice::environment(L"ODDTAKE_START_PROOF");
    const auto indexFile=voice::environment(L"ODDTAKE_PROJECTS_DIR")/L"projects.json";
    const auto galleryRoot=voice::environment(L"ODDTAKE_PROJECT_ROOT")/L"runs"/L"gallery-rebuild";
    const array legacyFiles{galleryRoot/L"gallery-cues.json",galleryRoot/L"final-mix.wav",galleryRoot/L"leon.png",galleryRoot/L"mara.png"};
    vector<string> legacyBefore;
    for(const auto& path:legacyFiles)legacyBefore.push_back(checksum(path));
    productionStartTestMenu=choose;productionStartTestWorksheet=worksheet;productionStartTestSavedDraft=savedDraft;
    if(!onDesk()||!currentProject.empty()||projectIndex.active.size())return 351;
    if(!ready()||!currentProject.empty()||!projectFolder.empty()||enabled(ProductionStartImport)||enabled(PrepareAssets)||
       !snapshot(L"start-untitled"))return 352;
    click(DeskGuide+1);
    if(!snapshot(L"start-untitled-script")||enabled(StartCreateVideo)||enabled(PlayProductionReview)||
       scriptWorker.running()||productionScriptDraft||fs::exists(indexFile))return 381;
    click(OpenProductionScript);
    if(!productionScriptReview||scriptForProductionReview()||enabled(PlayProductionReview)||!enabled(ProductionStartWrite)||
       !capture(L"start-untitled-no-script-private.png",900,630))return 382;
    refresh();click(CloseProductionScript);click(DeskRunWriter);
    if(productionPane||projectsPane||tab!=1||!scriptPane||!currentProject.empty()||
       !enabled(ChooseUntitledWritingCast)||enabled(GenerateScript)||scriptWorker.running()||
       !capture(L"start-untitled-scripting-private.png",900,630))return 383;
    refresh();click(ChooseUntitledWritingCast);
    if(!untitledWriterCast||!scriptRuntime.ready()||!enabled(GenerateScript)||scriptWorker.running()||!currentProject.empty())return 384;
    SetWindowTextW(scriptPremise,L"parking ticket");refresh();click(GenerateScript);
    const auto deadline=GetTickCount64()+6000;
    while(scriptWorker.running()&&GetTickCount64()<deadline){
        MSG msg;while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
        Sleep(15);
    }
    if(scriptWorker.running()||scriptResult.status!=ScriptStatus::draft||scriptResult.title!=L"Meter Reader"||
       !saveScriptTo(savedDraft()))return 385;
    const auto savedHash=checksum(savedDraft());
    refresh();click(ContinueUntitledScript);
    if(!ready()||!currentProject.empty()||projectIndex.active.size()||fs::exists(indexFile)||
       !productionScriptDraft||productionScriptDraft->title!=L"Meter Reader")return 386;
    click(DeskGuide+1);
    if(!enabled(OpenSavedSessionDraft))return 404;
    click(OpenSavedSessionDraft);
    if(!productionScriptReview||!productionScriptDraft||productionScriptDraft->lines.size()!=2||
       productionScriptDraft->lines.front()!=L"Mara: You stayed under the time limit."||enabled(PlayProductionReview)||
       currentProject.size()||checksum(savedDraft())!=savedHash||fs::exists(indexFile)||
       !capture(L"start-untitled-open-draft-private.png",1440,900))return 387;
    refresh();click(CloseProductionScript);
    namespace d=production_desk::delivery;
    if(production_desk::settings_document(productionOutput).has("delivery")||
       !select(ProductionDelivery,d::first+4,d::working)||
       productionOutput.resolution!=production_desk::default_resolution||
       productionOutput.deliverySize!=d::Preset::p2160||
       !snapshot(L"delivery-4k-planned"))return 376;
    const auto request=production_desk::settings_document(productionOutput);
    if(request.get("delivery").get("preset").text!="4k"||request.get("output").get("width").text!="1024"||
       !select(ProductionResolution,3,2)||productionOutput.resolution!=production_desk::default_resolution||
       !select(ProductionDelivery,d::working,d::first+4)||production_desk::settings_document(productionOutput).has("delivery"))return 377;
    if(!select(ProductionResolution,3,2))return 353;
    click(ChooseVisualStyle);
    if(!visualStylePicker.list()||SendMessageW(visualStylePicker.list(),LB_GETCOUNT,0,0)!=30)return 353;
    SendMessageW(visualStylePicker.list(),WM_KEYDOWN,VK_END,0);
    for(int n=0;n<4;++n)SendMessageW(visualStylePicker.list(),WM_KEYDOWN,VK_UP,0);
    if(visualStylePicker.highlighted()!="live-action"||sceneChoice.visual_style!="ps2-cutscene")return 353;
    SendMessageW(visualStylePicker.list(),WM_KEYDOWN,VK_RETURN,0);refresh();
    if(visualStylePicker.view()||!select(ProductionLength,production_duration_ui::first+3,production_duration_ui::first)||
       !draft()||fs::exists(indexFile))return 353;
    if(!select(ProductionDelivery,0,d::working)||productionOutput.deliverySize!=d::Preset::working||
       !snapshot(L"delivery-working-aspect-hint"))return 378;
    if(!select(ProductionLength,production_duration_ui::custom,production_duration_ui::first+3)||
       !productionLengthEdit||enabled(ProductionProjects))return 354;
    switchProductionProject(builtIn);
    if(!currentProject.empty()||!productionLengthEdit)return 355;
    click(CancelProductionLength);
    click(ProductionStartCreate);
    if(!creatingProject||!createFromProduction)return 356;
    SendMessageW(voiceName,WM_KEYDOWN,VK_RETURN,0);refresh();
    if(!creatingProject||projectStatus.empty())return 357;
    SendMessageW(voiceName,WM_KEYDOWN,VK_ESCAPE,0);refresh();
    if(!ready()||!currentProject.empty()||!draft()||fs::exists(indexFile))return 358;
    actionId=ProductionProjects;wanted=builtIn;checked=untitled;menuOk=false;
    for(size_t n=0;n<chromeActions.size()+1&&chromeFocus!=ProductionProjects;++n){
        SendMessageW(window,WM_KEYDOWN,VK_F6,0);refresh();
    }
    if(chromeFocus!=ProductionProjects)return 359;
    SendMessageW(window,WM_KEYDOWN,VK_RETURN,0);refresh();
    if(!menuOk||!ready()||currentProject!=projects::legacy||supportsAssets()||
       !draft()||cues.empty()||!enabled(ProductionStartWrite)||!snapshot(L"start-good-company"))return 359;
    if(enabled(StartCreateVideo)||enabled(OpenCreateQueue)||enabled(GenerateDraftPreview)||!enabled(PlayProductionReview))return 393;
    click(DeskVolume);if(!deskMute)return 400;
    click(DeskVolume);if(deskMute)return 401;
    click(DeskCue+1);
    if(deskSample!=cues[1].start||deskLine(deskPosition())!=1)return 394;
    click(DeskMore);
    if(deskZoom!=2)return 395;
    click(DeskPrevious);click(DeskFit);
    if(deskLine(deskPosition())!=0||deskZoom!=1)return 396;
    click(DeskFullscreen);
    if(!deskFocus||enabled(DeskDivider)||enabled(ProductionResolution))return 397;
    click(DeskFullscreen);
    if(deskFocus||!enabled(DeskDivider)||!enabled(ProductionResolution))return 398;
    static bool overviewReplay=false;
    productionReviewOutput=[](vector<short>& pcm){overviewReplay=pcm.size()==samples.size()-cues.front().start&&pcm.front()==samples[cues.front().start];};
    click(PlayProductionReview);productionReviewOutput=playClip;
    if(!overviewReplay||device)return 399;
    static bool isolatedLine=false;
    productionReviewOutput=[](vector<short>& pcm){isolatedLine=pcm.size()==size_t(cues[0].end-cues[0].start);};
    click(DeskIsolate);productionReviewOutput=playClip;
    if(!isolatedLine||device)return 402;
    click(DeskCrop);click(DeskCenter);click(DeskMark);click(DeskNext);click(DeskMark);click(DeskFit);
    if(deskZoom!=1||deskMark!=-1||deskSample!=cues[0].start)return 403;
    click(DeskGuide+1);
    if(!enabled(OpenProductionScript))return 405;
    click(OpenProductionScript);
    if(!productionScriptReview||!scriptForProductionReview()||
       scriptForProductionReview()->lines.front()!=std::wstring(names[size_t(cues.front().actor)])+L": "+cues.front().words||
       !enabled(PlayProductionReview)||!capture(L"start-good-company-script-audio-private.png",900,630))return 388;
    refresh();
    static bool replayed=false;
    productionReviewOutput=[](vector<short>& pcm){replayed=pcm.data()==samples.data()&&pcm.size()==samples.size();};
    click(PlayProductionReview);productionReviewOutput=playClip;
    if(!replayed||device||voicePreview.running()||currentProject!=projects::legacy||
       checksum(legacyFiles[0])!=legacyBefore[0]||checksum(legacyFiles[1])!=legacyBefore[1])return 389;
    click(CloseProductionScript);click(ProductionStartWrite);
    if(productionPane||projectsPane||tab!=1||!scriptPane||scriptWorker.running()||device)return 360;
    SetWindowTextW(scriptPremise,L"An unsaved test premise.");refresh();
    click(ShowProduction);
    if(!guardProjects||!scriptPane||editorText(scriptPremise)!=L"An unsaved test premise.")return 361;
    click(KeepDraft);
    if(guardProjects||!scriptPane||editorText(scriptPremise)!=L"An unsaved test premise.")return 362;
    SetWindowTextW(scriptPremise,L"");refresh();click(ShowProduction);
    if(!ready()||currentProject!=projects::legacy||!draft())return 363;
    click(ProductionStartCreate);
    SetWindowTextW(voiceName,L"North Window");
    SendMessageW(voiceName,WM_KEYDOWN,VK_RETURN,0);refresh();
    click(DeskGuide+2);
    if(!ready()||!supportsAssets()||projectName!=L"North Window"||!draft()||!workspaceAssetsReady||
       !projectAssets.empty()||cues.size()||hasActor()||!enabled(ProductionStartImport)||!snapshot(L"start-named-empty"))return 364;
    const auto firstId=currentProject,firstFolder=projectFolder.native();
    click(ProductionStartImport);
    if(!projectAssets.empty()||fs::exists(projectFolder/L"assets"))return 365;
    file=root/L"workflow.json";click(ProductionStartImport);
    if(!ready()||!projectAssets.empty()||productionWorksheetNotice.find(L"not a workflow graph")==wstring::npos||
       fs::exists(projectFolder/L"assets"))return 366;
    file=root/L"worksheet.json";const auto originalWorksheet=checksum(file);click(ProductionStartImport);
    if(!ready()||projectAssets.size()!=1||!selectedWorksheet()||!enabled(PrepareAssets)||enabled(ProductionStartImport)||
       checksum(file)!=originalWorksheet||checksum(projectFolder/selectedWorksheet()->stored_path)!=originalWorksheet||
       !productionAuthoredTiming||productionAuthoredTiming->frames!=60||!snapshot(L"start-named-imported"))return 367;
    projectIndex.create(L"Glass & Brass");
    const auto secondId=projectIndex.active,secondFolder=projectIndex.location(secondId).native();
    const auto protectedFile=fs::path(secondFolder)/L"media"/L"keep.txt";
    {ofstream seed(protectedFile,std::ios::binary);seed<<"Original second-project context; keep untouched.";}
    const array preserved{fs::path(firstFolder)/L"project.json",fs::path(firstFolder)/L"assets"/L"catalog.json",
                          fs::path(firstFolder)/selectedWorksheet()->stored_path,fs::path(secondFolder)/L"project.json",protectedFile};
    vector<string> before;
    for(const auto& path:preserved)before.push_back(checksum(path));
    // Built-in -> named -> named; both actual project actions keep Production.
    if(!select(ProductionProjects,builtIn,firstNamed)||!ready()||currentProject!=projects::legacy||!draft())return 368;
    if(!select(ProductionProjects,firstNamed,builtIn)||!ready()||currentProject!=firstId||projectAssets.size()!=1||!cues.empty()||
       selectedWorksheet()||productionTarget||productionOutput.resolution!=production_desk::default_resolution)return 369;
    if(!railWorks(firstId,true))return 381;
    if(!select(ProductionProjects,firstNamed+1,firstNamed)||!ready()||currentProject!=secondId||projectFolder!=secondFolder||
       !projectAssets.empty())return 370;
    click(DeskGuide+2);
    if(!enabled(ProductionStartImport))return 406;
    const auto persisted=checksum(indexFile);
    if(!select(ProductionProjects,untitled,firstNamed+1)||!ready()||!currentProject.empty()||!projectFolder.empty()||
       projectIndex.active!=secondId||checksum(indexFile)!=persisted||!draft()||!projectAssets.empty()||enabled(ProductionStartImport))return 371;
    if(!select(ProductionProjects,firstNamed+1,untitled)||!railWorks(secondId,false))return 382;
    applyVisualStyleMenu(visual_style::newStyle);refresh();
    if(!sceneStyleForm||!enabled(0)||!enabled(1))return 384;
    SetWindowTextW(sceneStyleEditor.field(0),L"Keep the typed style");
    SetWindowTextW(sceneStyleEditor.field(1),L"The typed direction must not be discarded.");
    railMouse(2);
    if(!sceneStyleForm||!productionPane||sceneStyleStatus.find(L"before opening Cast")==wstring::npos||
       editorText(sceneStyleEditor.field(0))!=L"Keep the typed style"||
       editorText(sceneStyleEditor.field(1))!=L"The typed direction must not be discarded.")return 385;
    if(!railKey(1)||!sceneStyleForm||sceneStyleStatus.find(L"before opening Dialogue")==wstring::npos)return 386;
    click(CancelVisualStyle);
    if(sceneStyleForm||fs::exists(projectFolder/L"visual-styles"))return 387;
    if(!select(ProductionProjects,untitled,firstNamed+1)||!ready()||!currentProject.empty()||
       checksum(indexFile)!=persisted)return 383;
    for(size_t i=0;i<legacyFiles.size();++i)if(checksum(legacyFiles[i])!=legacyBefore[i])return 372;
    for(size_t i=0;i<preserved.size();++i)if(checksum(preserved[i])!=before[i])return 373;
    if(scriptWorker.running()||device||selectedSceneReport()||fs::exists(fs::path(firstFolder)/L"prepared-scenes"))return 374;
    // A real unsaved Cast editor cannot be erased by the sibling rail tab.
    if(!select(ProductionProjects,firstNamed+1,untitled))return 388;
    railMouse(2);
    (void)castLibrary.create(L"Navigation voice fixture",{});
    focusCastRoster(firstCast());refresh();click(OpenVoice);
    if(!designer)return 389;
    SetWindowTextW(voicePrompt,L"Keep this unsaved audition direction.");refresh();railMouse(3);
    if(!designer||tab!=0||!guardProjects||guardWorkspaceTab!=1)return 390;
    click(KeepDraft);
    if(!designer||guardProjects||editorText(voicePrompt)!=L"Keep this unsaved audition direction.")return 391;
    railMouse(3);click(DiscardDraft);
    if(designer||guardProjects||tab!=1||currentProject!=secondId||provider.running()||device)return 392;
    ofstream evidence(root/L"production-start-check.txt");
    evidence<<"Preview/timeline captured drags to both limits on Untitled and Good Company at 1366x768 and 1672x941. "
              "Line selection, previous cue, zoom, fit, expand and restore passed. Preview routed selected PCM to an isolated sink. "
              "Generate and Render remained gated for the reference project.\n"
              "Untitled Script shows non-overlapping Generate script, Open saved draft and Review script at both sizes.\n";
    evidence<<"Native buttons, populated dropdown commands, detached look/output/length, project name field, "
               "Untitled script route, explicit cast, two-word hint, exact draft save/reopen, Good Company replay, and named import passed. "
              "Original built-in and named bytes remained unchanged. One CPU mock writer ran; no model, synthesis, render or physical playback.\n"
              "Delivery menu exposes 480p to 4K over 1024x576. 4K keeps working dimensions and writes a separate preset. "
              "Incompatible working size does not silently change while a delivery preset is selected.\n"
              "Global rail raw mouse coordinates and F6/Enter reached Cast and Dialogue after Good Company and Untitled "
              "both switched to named projects, including a named project with no cast or worksheets.\n"
              "Cast entry cleared staged playback state. Mouse and keyboard showed save/cancel during modal style editing, "
              "keeping all typed words. Dirty Voice Designer prompted before moving to Dialogue.\n";
    return evidence?0:375;
}
