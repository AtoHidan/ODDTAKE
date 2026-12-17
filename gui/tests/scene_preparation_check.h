#include "production_create_check.h"

inline bool isolatedSceneFixture(){
    const auto proof=voice::environment(L"ODDTAKE_SCENE_TEST_ROOT");
    if(!proof.is_absolute()||!fs::is_regular_file(proof/L"scene-fixture.marker")||
       proof!=voice::environment(L"ODDTAKE_PROJECT_ROOT"))return false;
    for(const auto* slot:{L"ODDTAKE_PROJECTS_DIR",L"ODDTAKE_CAST_DIR",L"ODDTAKE_VOICE_PROFILE_DIR"}){
        const auto place=voice::environment(slot);
        if(place.parent_path()!=proof||fs::exists(place))return false;
    }
    return true;
}
inline int checkScenePreparation(const auto& click,const auto& capture){
    using oddtake::assets::AssetKind;
    namespace a=oddtake::assets::detail;
    const auto workflow=voice::environment(L"ODDTAKE_ASSET_TEST_WORKFLOW"),script=voice::environment(L"ODDTAKE_ASSET_TEST_SCRIPT"),
               leon=voice::environment(L"ODDTAKE_ASSET_TEST_VOICE"),mara=voice::environment(L"ODDTAKE_ASSET_TEST_VOICE_2");
    for(const auto& source:{workflow,script,leon,mara})if(!source.is_absolute()||!fs::is_regular_file(source))return 251;
    auto refresh=[](){InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);};
    auto enabled=[](int id){return any_of(hits.begin(),hits.end(),[&](const Hit& h){return h.id==id;});};
    auto wait=[](){
        const auto limit=GetTickCount64()+10000;
        while(GetTickCount64()<limit){
            MSG msg;while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
            if(!sceneWorker.running())return true;
            Sleep(15);
        }
        return false;
    };
    auto checksum=[](const fs::path& path){const auto f=a::read_file(path,true);return a::digest(f,a::length(f));};
    auto worksheetClick=[&](){
        const auto at=find_if(projectAssets.begin(),projectAssets.end(),[](const auto& item){return item.stored_path.extension()==L".json";});
        if(at==projectAssets.end())return false;
        click(sceneWorksheetBase+int(at-projectAssets.begin())-assetScroll);return selectedWorksheet()!=nullptr;
    };
    const auto original=std::array{checksum(workflow),checksum(script),checksum(leon),checksum(mara)};
    if(!projectsPane||!currentProject.empty()||!projectIndex.entries.empty())return 252;
    if(chromeActions.empty()||chromeActions.front()!=ShowProduction)return 303;
    click(ShowProduction);
    if(!productionPane||projectsPane||!enabled(ProductionProjects)||enabled(CheckVideoReadiness)||
       !capture(L"production-no-project.png",900,630))return 304;
    refresh();click(ShowProjects);
    if(!projectsPane||productionPane||!currentProject.empty())return 305;
    click(BeginProject);SetWindowTextW(voiceName,L"Signed Copy Scene Test");click(SaveProject);
    if(!supportsAssets()||projectName!=L"Signed Copy Scene Test")return 253;
    const auto first=projectFolder,packageRoot=first/L"prepared-scenes";
    const auto firstId=currentProject;
    click(ShowProjects);click(OpenAssets);
    if(!assetsPane||enabled(PrepareAssets)||!enabled(ChooseVisualStyle)||
       sceneChoice.visual_style!="ps2-cutscene")return 254;
    const auto rows=visual_style::picker::items(sceneChoice.visual_style);
    const auto preference=first/visual_style::selection::filename;
    const std::array<std::wstring_view,4> families{L"Realism & 3D",L"Illustration & Print",L"Light, Mood & World",
                                                   L"Pixels, Perspective & Physical Media"};
    std::set<std::string> ids;
    if(rows.size()!=30||fs::exists(preference)||sceneWorker.running()||fs::exists(packageRoot))return 275;
    for(size_t n=0;n<rows.size();++n){
        const auto& row=rows[n];
        const auto& look=oddtake::render_settings::look(row.id);
        std::string choice;
        if(!visual_style::apply(row.command,choice)||choice!=row.id||row.name!=visual_style::widen(look.label)||
           !ids.insert(choice).second)return 275;
        if(n<24&&(row.number!=n+1||row.group!=families[n/6]))return 275;
        if(n>=24&&(row.number!=0||row.group!=visual_style::originalsHeading))return 275;
    }
    const auto cinematic=rows[1].command;
    const auto& cinematicId=rows[1].id;
    applyVisualStyleMenu(visual_style::first+4);
    if(!fs::exists(preference)||sceneChoice.visual_style!="ink-halftone"||sceneWorker.running())return 276;
    importChosenAsset(workflow,AssetKind::workflow);refresh();
    if(projectAssets.size()!=1||enabled(PrepareAssets)||sceneWorker.running()||fs::exists(packageRoot))return 255;
    if(!worksheetClick()||!enabled(PrepareAssets)||sceneWorker.running()||fs::exists(packageRoot))return 256;
    click(PrepareAssets);
    if(!wait()||!selectedSceneReport()||selectedSceneReport()->ready()||
       selectedSceneReport()->issue.find(L"missing")==wstring::npos||fs::exists(packageRoot))return 257;
    refresh();if(!capture(L"scene-preparation-missing.png",900,630))return 258;
    refresh();importChosenAsset(script,AssetKind::script);importChosenAsset(leon,AssetKind::voice);importChosenAsset(mara,AssetKind::voice);
    refresh();if(projectAssets.size()!=4||!enabled(PrepareAssets))return 259;
    for(const auto& row:projectAssets)if(row.sha256!=checksum(first/row.stored_path)||
        find(original.begin(),original.end(),row.sha256)==original.end())return 260;
    click(SceneInputs);
    if(!sceneInputsPane||sceneBindings.size()!=3||!sceneBindings[0].script||sceneBindings[1].id!=L"leon"||
       sceneBindings[2].id!=L"mara"||!enabled(sceneInputBase+1)||enabled(PrepareAssets))return 261;
    setSceneInput(sceneBindings[1],string(64,'0'));
    if(!sceneChoice.voices.empty())return 262;
    setSceneInput(sceneBindings[0],original[1]);setSceneInput(sceneBindings[1],original[2]);setSceneInput(sceneBindings[2],original[3]);
    if(sceneChoice.voices.size()!=2||sceneChoice.script!=original[1])return 263;
    refresh();if(!capture(L"scene-preparation-inputs.png",1440,900))return 263;
    refresh();if(!enabled(SceneInputsPrepare))return 264;click(SceneInputsPrepare);
    if(!wait()||!selectedSceneReport()||!selectedSceneReport()->ready())return 264;
    const auto report=*selectedSceneReport();
    if(report.project!=firstId||report.worksheet!=original[0]||report.title!=L"Signed Copy"||report.frames!=288||
       report.fps!=24||report.samples!=288000||report.shots!=5||report.cues!=3||report.voices!=2||
       report.visual_style!="ink-halftone")return 265;
    const auto package=scene_ui::package_folder(first,report);
    const auto plan=package/L"scene-plan.json",review=package/L"review.wav",receipt=package/L"provenance.json";
    const auto immutable=std::array{checksum(plan),checksum(review),checksum(receipt)};
    const auto receiptDoc=voice::readJson(receipt),planDoc=voice::readJson(plan);
    const auto recorded=receiptDoc.GetNamedObject(L"inputs");
    if(receiptDoc.GetNamedObject(L"style").GetNamedString(L"scene")!=L"ink-halftone"||
       planDoc.GetNamedObject(L"style").GetNamedString(L"scene")!=L"ink-halftone")return 277;
    if(winrt::to_string(recorded.GetNamedObject(L"worksheet").GetNamedString(L"sha256"))!=original[0]||
       winrt::to_string(recorded.GetNamedObject(L"script").GetNamedString(L"sha256"))!=original[1]||
       winrt::to_string(recorded.GetNamedObject(L"cast_wavs").GetNamedObject(L"leon").GetNamedString(L"sha256"))!=original[2]||
       winrt::to_string(recorded.GetNamedObject(L"cast_wavs").GetNamedObject(L"mara").GetNamedString(L"sha256"))!=original[3])return 266;
    refresh();if(!capture(L"scene-preparation-prepared.png",1440,900)||!capture(L"scene-preparation-laptop.png",900,630))return 267;
    applyVisualStyleMenu(cinematic);
    if(sceneChoice.visual_style!=cinematicId||!selectedSceneReport()||
       selectedSceneReport()->visual_style!="ink-halftone")return 278;
    refresh();click(PrepareAssets);
    if(!wait()||!selectedSceneReport()||!selectedSceneReport()->ready()||selectedSceneReport()->package==report.package||
       immutable!=std::array{checksum(plan),checksum(review),checksum(receipt)})return 268;
    const auto secondPackage=scene_ui::package_folder(first,*selectedSceneReport());
    if(selectedSceneReport()->visual_style!=cinematicId||
       voice::readJson(secondPackage/L"scene-plan.json").GetNamedObject(L"style").GetNamedString(L"scene")!=visual_style::widen(cinematicId)||
       checksum(secondPackage/L"review.wav")!=immutable[1])return 279;
    // Prove the same readiness/Create settings reach the actual native renderer plan.
    const auto request=production_desk::settings_document(productionOutput);
    const auto checkedPlan=oddtake::scene_preparation::film::qualify(a::Project(first),secondPackage.filename().native(),
        checksum(secondPackage/L"provenance.json"),winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(oddtake::dump(request))));
    const auto generated=checkedPlan.GetNamedObject(L"generation_settings");
    const auto shot=generated.GetNamedArray(L"shots").GetObjectAt(1);
    const auto recipe=shot.GetNamedObject(L"style_recipe");
    if(generated.GetNamedNumber(L"style_atlas_version",0)!=1||shot.GetNamedString(L"style")!=visual_style::widen(cinematicId)||
       recipe.GetNamedString(L"id")!=visual_style::widen(cinematicId)||recipe.GetNamedNumber(L"atlas_number",0)!=2||
       recipe.GetNamedString(L"motion",L"").empty())return 308;
    refresh();click(ShowProduction);
    if(!productionPane||projectsPane||sceneChoice.visual_style!=cinematicId||!enabled(ChooseVisualStyle))return 321;
    if(voice::environment(L"ODDTAKE_TIMING_PREVIEW_TEST").native()==L"1"){
        click(DeskGuide+3);
        if(deskGuide!=3||!enabled(DeskTimingPreview))return 374;
        click(DeskTimingPreview);
        if(!timingWorker.running()||productionCreate.running())return 375;
        const auto limit=GetTickCount64()+22000;
        while(timingWorker.running()&&GetTickCount64()<limit){
            MSG msg;while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
            Sleep(15);
        }
        ofstream trace("production-timing-preview-proof.txt");
        trace<<winrt::to_string(winrt::hstring(timingNotice))<<"\n";
        if(timingWorker.running()||!currentTimingPreview()||!timingResult||!timingResult->ready()||
           timingResult->source.frames!=288||timingResult->source.samples!=288000||
           productionCreate.running()||checksum(secondPackage/L"review.wav")!=immutable[1])return 376;
        trace<<"Click through native Production Step 4 generated 288-frame pinned timing preview. No player launched, source audio unchanged.\n";
        if(!capture(L"production-timing-preview-ready.png",1440,900))return 377;
        refresh();click(DeskGuide);
    }
    const auto customRows=visual_style::picker::items(sceneChoice.visual_style,sceneCustomStyles,true);
    if(customRows.size()!=31||customRows.back().command!=visual_style::newStyle||
       customRows.back().name!=L"New custom style\u2026")return 281;
    const auto stylesDirectory=first/L"visual-styles";
    if(fs::exists(stylesDirectory)||!sceneCustomStyles.empty())return 282;
    applyVisualStyleMenu(visual_style::newStyle);refresh();
    if(!sceneStyleForm||!sceneStyleEditor.visible()||!enabled(SaveVisualStyle)||enabled(PrepareAssets))return 283;
    click(SaveVisualStyle);
    if(!sceneStyleForm||sceneStyleStatus.empty()||fs::exists(stylesDirectory))return 284;
    SetWindowTextW(sceneStyleEditor.field(1),L"Keep the author's unfinished direction.");
    refresh();
    if(enabled(StyleExample))return 285;
    sceneAction(StyleExample);
    if(editorText(sceneStyleEditor.field(1))!=L"Keep the author's unfinished direction.")return 286;
    click(CancelVisualStyle);
    if(sceneStyleForm||sceneStyleEditor.visible()||fs::exists(stylesDirectory)||sceneChoice.visual_style!=cinematicId)return 287;
    applyVisualStyleMenu(visual_style::newStyle);refresh();
    const auto name=L"Sun-baked Miniatures";
    SetWindowTextW(sceneStyleEditor.field(0),name);refresh();
    click(StyleExample);
    if(editorText(sceneStyleEditor.field(0))!=name||editorText(sceneStyleEditor.field(1))!=visual_style::example)return 288;
    if(!capture(L"visual-style-creation-1440.png",1440,900)||
       !capture(L"visual-style-creation-laptop.png",900,630))return 289;
    refresh();
    const auto direction=L"Angular low-poly figures, sun-baked colors, hard midday shadows and simple painted textures. No grain or blur. Brass accents.";
    SetWindowTextW(sceneStyleEditor.field(1),direction);refresh();click(SaveVisualStyle);
    if(sceneStyleForm||sceneStyleEditor.visible()||!sceneChoice.custom_style||sceneCustomStyles.size()!=1||
       sceneChoice.custom_style->name!="Sun-baked Miniatures"||winrt::to_hstring(sceneChoice.custom_style->direction)!=direction||
       selectedSceneReport()->visual_style!=cinematicId)return 290;
    const auto custom=*sceneChoice.custom_style;
    const auto customFile=stylesDirectory/(wstring(winrt::to_hstring(custom.id))+L".json");
    const auto savedStyleHash=checksum(customFile);
    if(!oddtake::render_settings::custom_style_id(custom.id)||sceneChoice.visual_style!=custom.id||
       visual_style::library::load(first,firstId)!=std::vector{custom})return 291;
    // The safe reader uses project identity and bounded immutable files.
    try{
        (void)visual_style::library::load(first,L"not-the-current-project");
        return 292;
    }catch(const std::exception&){}
    click(PrepareAssets);
    if(!wait()||!selectedSceneReport()||!selectedSceneReport()->ready()||
       selectedSceneReport()->visual_style!=custom.id||selectedSceneReport()->visual_label!=custom.name)return 293;
    const auto customPackage=scene_ui::package_folder(first,*selectedSceneReport());
    for(const auto* proof:{L"scene-plan.json",L"provenance.json"}){
        const auto style=voice::readJson(customPackage/proof).GetNamedObject(L"style");
        const auto definitions=style.GetNamedArray(L"custom");
        if(winrt::to_string(style.GetNamedString(L"scene"))!=custom.id||definitions.Size()!=1||
           visual_style::library::decode(definitions.GetObjectAt(0))!=custom)return 294;
    }
    if(checksum(customPackage/L"review.wav")!=immutable[1]||checksum(customFile)!=savedStyleHash||
       checksum(plan)!=immutable[0]||checksum(receipt)!=immutable[2])return 295;
    refresh();if(!capture(L"visual-style-prepared.png",1440,900))return 296;

    // Production is a real workspace; it reuses the same selected worksheet,
    // reviewed package and style library, rather than a second Assets copy.
    refresh();click(ShowProduction);
    if(!productionPane||projectsPane||assetsPane||!selectedWorksheet()||
       selectedSceneReport()->visual_style!=custom.id||!enabled(ProductionResolution)||!enabled(ProductionFps)||
       !enabled(ProductionQuality)||!enabled(ProductionLength)||productionTarget||
       !enabled(ChooseVisualStyle)||!enabled(CheckVideoReadiness))return 306;
    click(DeskGuide+2);
    if(deskGuide!=2)return 307;
    auto hitY=[](int id){
        const auto i=find_if(hits.cbegin(),hits.cend(),[&](const Hit& item){return item.id==id;});
        return i==hits.cend()?INT_MAX:i->box.Y;
    };
    if(!(hitY(ShowProjects)<hitY(0)&&hitY(0)<hitY(1)&&hitY(ChooseVisualStyle)<hitY(ProductionFps)&&
         hitY(ProductionFps)<hitY(ProductionLength)&&enabled(PrepareAssets)))return 307;
    for(const auto dims:std::array<std::pair<int,int>,3>{{{900,630},{1167,744},{1440,900}}}){
        if(!capture((L"production-scene-"+to_wstring(dims.first)+L".png").c_str(),dims.first,dims.second))return 308;
        // The studio desk has intentionally nested preview/track hits; only the Visual style target is in scope here.
        const auto styleHit=find_if(hits.cbegin(),hits.cend(),[](const Hit& item){return item.id==ChooseVisualStyle;});
        if(styleHit==hits.cend()||any_of(hits.cbegin(),hits.cend(),[&](const Hit& item){
            return item.id!=ChooseVisualStyle&&item.box.IntersectsWith(styleHit->box);
        }))return 309;
    }
    refresh();
    namespace lens=production_duration_ui;
    if(!productionAuthoredTiming||productionAuthoredTiming->frames!=288||productionAuthoredTiming->fps!=24)return 336;
    const auto targetMenu=lens::menu(productionTarget);
    if(!targetMenu)return 337;
    const auto count=GetMenuItemCount(targetMenu);
    wchar_t fiveMinutes[40]{},customEntry[32]{};
    GetMenuStringW(targetMenu,lens::first+5,fiveMinutes,int(std::size(fiveMinutes)),MF_BYCOMMAND);
    GetMenuStringW(targetMenu,lens::custom,customEntry,int(std::size(customEntry)),MF_BYCOMMAND);
    const auto defaultState=GetMenuState(targetMenu,lens::first,MF_BYCOMMAND);
    DestroyMenu(targetMenu);
    if(count!=8||wstring_view(fiveMinutes)!=L"5 minutes"||wstring_view(customEntry)!=L"Custom length…"||
       !(defaultState&MF_CHECKED))return 338;
    const auto productionSelectedStyle=sceneChoice.visual_style;
    const auto productionSelectedOutput=productionOutput;
    applyProductionLengthChoice(lens::first+5);refresh();
    if(!productionTarget||productionTarget->seconds!=300||productionTarget->target_frames!=7200||
       !productionTarget->needs_scene_boundaries||productionTarget->minimum_prepared_scenes!=2||
       lens::worksheetNote(productionTarget,productionAuthoredTiming).find(L"12.000 s")==wstring::npos||
       lens::worksheetNote(productionTarget,productionAuthoredTiming).find(L"Differs from target")==wstring::npos||
       !enabled(CheckVideoReadiness)||sceneChoice.visual_style!=productionSelectedStyle||
       productionOutput!=productionSelectedOutput)return 339;
    if(!capture(L"production-target-5-minutes-laptop.png",900,630))return 340;
    refresh();applyProductionLengthChoice(lens::custom);refresh();
    if(!productionLengthEdit||!IsWindowVisible(productionLengthEditor.field())||!enabled(ApplyProductionLength)||
       enabled(PrepareAssets)||enabled(CheckVideoReadiness))return 341;
    SetWindowTextW(productionLengthEditor.field(),L"1:75");click(ApplyProductionLength);
    if(!productionLengthEdit||productionLengthStatus.empty()||productionTarget->seconds!=300)return 342;
    click(CancelProductionLength);
    if(productionLengthEdit||IsWindowVisible(productionLengthEditor.field())||productionTarget->seconds!=300)return 343;
    applyProductionLengthChoice(lens::custom);refresh();
    SetWindowTextW(productionLengthEditor.field(),L"2:30");
    if(!capture(L"production-target-custom-1440.png",1440,900))return 344;
    refresh();SendMessageW(productionLengthEditor.field(),WM_KEYDOWN,VK_RETURN,0);
    MSG message;
    while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}
    refresh();
    if(productionLengthEdit||productionTarget->seconds!=150||productionTarget->target_frames!=3600)return 345;
    applyProductionLengthChoice(lens::custom);refresh();SetWindowTextW(productionLengthEditor.field(),L"12");
    click(ApplyProductionLength);
    if(!productionTarget||productionTarget->seconds!=12||!lens::budget::compare(productionTarget->seconds,288,24).matches||
       lens::budget::compare(productionTarget->seconds,289,24).matches)return 346;
    applyProductionLengthChoice(lens::first+1);refresh();
    if(!productionTarget||productionTarget->seconds!=3||productionTarget->target_frames!=72||
       selectedSceneReport()->frames!=288||selectedSceneReport()->samples!=288000||
       sceneChoice.visual_style!=productionSelectedStyle||productionOutput!=productionSelectedOutput)return 347;
    for(const auto pick:{production_desk::Picker::resolution,production_desk::Picker::fps,production_desk::Picker::quality}){
        const auto outputMenu=production_desk::menu(pick,productionOutput);
        if(!outputMenu)return 310;
        const auto available=GetMenuState(outputMenu,pick==production_desk::Picker::resolution?2:1,MF_BYCOMMAND);
        const auto blocked=GetMenuState(outputMenu,101,MF_BYCOMMAND);
        const bool menuContract=pick==production_desk::Picker::resolution?
            blocked==UINT(-1)&&GetMenuItemCount(outputMenu)==3:
            blocked!=UINT(-1)&&(blocked&MF_GRAYED);
        const bool real=available!=UINT(-1)&&(available&MF_CHECKED)&&!(available&MF_GRAYED)&&
            menuContract;
        DestroyMenu(outputMenu);
        if(!real)return 311;
    }
    if(productionOutput.resolution!=production_desk::default_resolution||
       production_desk::applyResolution(104,productionOutput))return 312;
    auto waitVideo=[](){
        const auto limit=GetTickCount64()+10000;
        while(GetTickCount64()<limit){
            MSG msg;while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
            if(!productionWorker.running())return true;
            Sleep(15);
        }
        return false;
    };
    const auto customProof=std::array{checksum(customPackage/L"scene-plan.json"),checksum(customPackage/L"provenance.json"),
                                      checksum(customPackage/L"review.wav")};
    // Native output validator consumes all three selectable real shapes.
    for(const UINT cmd:{2u,1u,3u}){
        if(!production_desk::applyResolution(cmd,productionOutput))return 313;
        refresh();click(CheckVideoReadiness);
        if(!waitVideo())return 314;
        const auto check=selectedReadiness();
        if(!check||!check->verified||!check->settingsBound||check->slotCount!=5||!check->issue.empty()||
           check->style!=custom.id||check->output!=productionOutput)return 315;
    }
    refresh();if(!capture(L"production-readiness-900.png",900,630)||
                  !capture(L"production-readiness-1440.png",1440,900))return 316;

    // Exercise the Production desk's real per-shot view and a scoped review
    // file, without invoking a model, using physical audio, or copying media.
    refresh();
    const auto checked=selectedReadiness();
    const bool requireChecker=voice::environment(L"ODDTAKE_REQUIRE_SHOT_CHECKER").native()==L"1";
    if(!checked||checked->shots.size()!=5||(requireChecker&&!checked->launcherVerified))return 322;
    if(checked->launcherVerified&&(
       checked->shots[0].code!=L"opening_reference_required"||checked->shots[1].code!=L"speaker_reference_required"||
       checked->shots[3].code!=L"evidence_review_required"))return 323;
    click(OpenShotReadiness);
    if(!productionShotPane||productionShot!=0||!enabled(ChooseReviewedInputs)||
       !enabled(CloseShotReadiness)||!enabled(videoShotBase+3))return 324;
    click(videoShotBase+3);
    if(productionShot!=3||checked->shots[3].kind!=L"insert"||checked->shots[3].end-checked->shots[3].begin!=57)return 325;
    if(!capture(L"production-shot-readiness-laptop.png",900,630)||
       !capture(L"production-shot-readiness.png",1440,900))return 326;
    refresh();click(videoShotBase+1);
    if(productionShot!=1||checked->shots[1].speaker!=L"Mara")return 327;
    const auto authored=*selectedSceneReport();
    namespace bridge=production_desk::bridge;
    const auto ledger=projectFolder/L"Reviewed Input Fixture.json";
    {
        winrt::Windows::Data::Json::JsonObject doc;
        a::json_string(doc,L"schema",L"oddtake-production-bindings");
        scene_ui::native::set_number(doc,L"version",1);
        a::json_string(doc,L"project_id",authored.project);
        a::json_string(doc,L"package_id",bridge::packageId(authored));
        scene_ui::native::set_text(doc,L"provenance_sha256",authored.receiptHash);
        voice::writeJson(ledger,doc);
    }
    const auto ledgerHash=checksum(ledger);
    // The safe acceptance path is the same one used immediately after the
    // native file chooser. It does not mark the file approved, copy it or check it.
    try{
        (void)bridge::choose(projectFolder,authored,workflow);
        return 328;
    }catch(const std::exception&){}
    productionBinding=bridge::choose(projectFolder,authored,ledger);
    if(productionBinding->hash!=ledgerHash||selectedReadiness())return 329;
    refresh();click(CheckVideoReadiness);
    if(!waitVideo())return 330;
    const auto pinned=selectedReadiness();
    if(!pinned||pinned->bindingsHash!=ledgerHash||pinned->blocked()!=5||
       (requireChecker&&!pinned->launcherVerified)||checksum(ledger)!=ledgerHash)return 331;
    refresh();if(!capture(L"production-shot-with-inputs.png",900,630))return 332;
    refresh();click(ClearReviewedInputs);
    if(selectedProductionBinding()||selectedReadiness()||checksum(ledger)!=ledgerHash)return 333;
    refresh();click(CheckVideoReadiness);
    if(!waitVideo()||!selectedReadiness()||(requireChecker&&!selectedReadiness()->launcherVerified))return 334;
    refresh();SendMessageW(window,WM_KEYDOWN,VK_ESCAPE,0);refresh();
    if(productionShotPane||!productionPane||!selectedReadiness())return 335;

    applyVisualStyleMenu(visual_style::first);refresh();
    if(enabled(CheckVideoReadiness)||selectedReadiness())return 317;
    applyVisualStyleMenu(visual_style::customFirst);refresh();
    if(!enabled(CheckVideoReadiness)||!selectedReadiness())return 318;
    click(ProductionAssets);
    if(!projectsPane||productionPane||!assetsPane||!returnAssetsToProduction)return 319;
    click(CloseAssets);
    if(!productionPane||projectsPane||assetsPane||!selectedReadiness()||
       customProof!=std::array{checksum(customPackage/L"scene-plan.json"),checksum(customPackage/L"provenance.json"),
                               checksum(customPackage/L"review.wav")})return 320;

    const auto reviewFixture=voice::environment(L"ODDTAKE_REVIEW_TEXT_FIXTURE");
    if(!reviewFixture.empty()){
        wchar_t desktop[128]{};DWORD written=0;
        if(!GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,desktop,sizeof desktop,&written)||
           !wstring_view(desktop).starts_with(L"OddtakeIsolatedNativeTest-")||reviewFixture.parent_path()!=fs::current_path())return 365;
        const auto srcHash=checksum(reviewFixture);
        if(!beginDraftStaging(currentProject,{reviewFixture,{}},false))return 366;
        const auto limit=GetTickCount64()+9000;
        while(draftStageWorker.running()&&GetTickCount64()<limit){
            MSG msg;while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
            Sleep(15);
        }
        if(draftStageWorker.running()||!draftStageResult||!draftStageResult->ready()||
           draftStageResult->source.hash!=srcHash||checksum(reviewFixture)!=srcHash)return 367;
        refresh();click(OpenProductionScript);
        if(!productionPreparedScript||!scriptForProductionReview()||!scriptForProductionReview()->prepared||
           productionPreparedScript->lines.size()!=3||!enabled(ToggleProductionScript))return 368;
        click(ToggleProductionScript);
        if(!productionScriptReview||!productionShowStaged||!productionScriptDraft||productionScriptDraft->project!=currentProject||
           productionScriptDraft->textChanged||productionScriptDraft->title!=L"The Shortcut"||
           productionScriptDraft->lines.size()!=14||!enabled(PlayProductionReview)||!enabled(ProductionScriptNext)||
           !capture(L"production-project-script-review-private.png",900,630))return 368;
        refresh();click(ProductionScriptNext);
        if(productionScriptPage!=6)return 369;
        click(ProductionScriptPrev);
        if(productionScriptPage)return 369;
        click(ToggleProductionScript);
        if(!scriptForProductionReview()||!scriptForProductionReview()->prepared)return 369;
        static size_t delivered=0;
        delivered=0;
        productionReviewOutput=[](vector<short>& pcm){delivered=pcm.size();};
        click(PlayProductionReview);
        productionReviewOutput=playClip;
        if(device||voicePreview.running()||productionReviewPlaying||delivered!=288000||
           productionReviewPcm!=gallery::readPcm(customPackage/L"review.wav"))return 370;
        auto stale=*selectedSceneReport();stale.receiptHash=std::string(64,'0');
        try{(void)production_review::audio(projectFolder,stale);return 371;}catch(const std::exception&){}
        try{(void)production_review::latest(projectFolder,L"another-workspace");return 371;}catch(const std::exception&){}
        {
            auto path=productionScriptDraft->directory/L"dialogue.txt";
            ofstream revise(path,ios::binary|ios::app);
            revise<<"Leon: Edited for this private fixture.\n";
        }
        refreshProductionScript();
        if(!productionScriptDraft||!productionScriptDraft->textChanged||productionScriptDraft->estimatedSeconds!=0||
           productionScriptDraft->lines.size()!=15)return 372;
        refresh();SendMessageW(window,WM_KEYDOWN,VK_ESCAPE,0);refresh();
        if(productionScriptReview||!productionPane||device||checksum(customPackage/L"review.wav")!=customProof[2])return 373;
    }
    if(const auto created=checkProductionCreate(ledger,enabled,click,refresh,capture);created)return created;
    refresh();click(ShowProjects);click(BeginProject);SetWindowTextW(voiceName,L"Independent Scene Test");click(SaveProject);
    if(currentProject==firstId||projectFolder==first||!sceneChoice.worksheet.empty()||selectedSceneReport()||
       sceneChoice.visual_style!="ps2-cutscene"||sceneChoice.custom_style||!sceneCustomStyles.empty()||
       productionOutput.resolution!=production_desk::default_resolution||selectedReadiness()||
       productionTarget||productionAuthoredTiming)return 269;
    click(ShowProjects);click(OpenAssets);
    if(!sceneCustomStyles.empty()||fs::exists(projectFolder/L"visual-styles"))return 297;
    importChosenAsset(workflow,AssetKind::workflow);refresh();
    if(!worksheetClick()||selectedSceneReport())return 270;
    click(PrepareAssets);
    if(!wait()||!selectedSceneReport()||selectedSceneReport()->ready()||fs::exists(projectFolder/L"prepared-scenes"))return 271;
    refresh();click(CloseAssets);click(1);
    if(device||voicePreview.running()||provider.running()||scriptWorker.running()||!cues.empty()||!samples.empty()||hasActor()||
       immutable!=std::array{checksum(plan),checksum(review),checksum(receipt)}||
       original!=std::array{checksum(workflow),checksum(script),checksum(leon),checksum(mara)})return 272;
    click(ShowProjects);click(projectRowBase+1);
    if(currentProject!=firstId||sceneCustomStyles!=std::vector{custom}||sceneChoice.visual_style!=custom.id||
       sceneChoice.custom_style!=custom)return 298;
    click(ShowProjects);click(OpenAssets);
    if(!assetsPane||sceneCustomStyles!=std::vector{custom}||checksum(customFile)!=savedStyleHash||!enabled(ChooseVisualStyle))
        return 299;
    const auto reopenedRows=visual_style::picker::items(sceneChoice.visual_style,sceneCustomStyles,true);
    if(reopenedRows.size()!=33||reopenedRows[30].name!=name||reopenedRows[30].id!=custom.id||
       reopenedRows[30].command!=visual_style::customFirst||reopenedRows.back().command!=visual_style::savePreview)return 301;
    applyVisualStyleMenu(visual_style::customFirst);refresh();
    if(!sceneChoice.custom_style||*sceneChoice.custom_style!=custom||sceneChoice.visual_style!=custom.id||
       sceneWorker.running()||selectedSceneReport())return 302;
    ofstream evidence("scene-preparation-check.txt");
    evidence<<"Native Projects > Assets, real Signed Copy: select explicitly, report missing companions, verify and bind imported inputs.\n"
              "Two different packages; prior files and all input hashes unchanged. Same worksheet in a second project cannot use the first project's inputs.\n"
              "24 numbered Atlas looks, six ODDTAKE Originals and a checked default verified. Ink & Halftone then Cinematic Realism reach only new plan and receipt; dry review audio unchanged. Next project defaults to PS2 Cutscene.\n"
              "Custom art direction: required fields, no overwrite from example, Cancel is inert, explicit save gives reusable stable ID and exact name/direction snapshot.\n"
              "Opening another project hides the custom style; reopening the original project reloads it into the native menu. All dry PCM/source bytes unchanged.\n"
              "Production is first and uses the existing Scene preparation, Visual Style and Assets. Real output validation accepts 864x480, 1024x576 and 1280x704 at 24 native FPS, Draft only.\n"
              "Readiness verified the exact custom-style package, recorded sources, dry audio and selected dimensions without writing media or starting a model or render.\n"
              "Five ordered shot actions, first blocked focus, per-shot speaker/range, safe explicit project-only bindings selection, new check and non-destructive clear passed.\n"
              "Production Target length menu and native custom entry verified 3s, 5 min, 2:30 and initially-authored length; exact match/mismatch checked while locked 288 frames/288000 samples and source bytes stayed unchanged.\n";
    if(voice::environment(L"ODDTAKE_MOCK_CREATE_TEST").native()==L"1")
        evidence<<"Create video direct process verified: blocked stale/storage gate, exact args, visible advancing CPU fixture queue, comparable-shot elapsed/ETA, and terminal review hold. Malformed publish claim rejected.\n";
    if(!reviewFixture.empty())
        evidence<<"Production Script & audio verified on a private desktop: exact project text, pages, stale estimate suppression, and actual 288,000-sample WAV through silent capture. No playback device, waveform writes, or rendering.\n";
    evidence<<"Readiness launcher required for this pass: "<<(requireChecker?"yes":"no")<<".\n";
    return evidence?0:273;
}
