// Called only by --check-production-desk with fully isolated local stores.
#include "named_voice_desk_check.h"
namespace style_popup_fixture {
inline bool capturePicker(const wchar_t* name,const wchar_t* scene=nullptr,const wchar_t* context=nullptr){
    RECT bounds{};
    const auto frame=visualStylePicker.view(),list=visualStylePicker.list();
    if(!frame||!list||!GetClientRect(frame,&bounds))return false;
    Bitmap image(bounds.right,bounds.bottom,PixelFormat24bppRGB);
    {
        Graphics painter(&image);
        const auto dc=painter.GetHDC();
        SendMessageW(frame,WM_PRINTCLIENT,WPARAM(dc),0);
        POINT offset{0,0};MapWindowPoints(list,frame,&offset,1);
        const auto restore=SaveDC(dc);
        SetViewportOrgEx(dc,offset.x,offset.y,nullptr);
        SendMessageW(list,WM_PRINTCLIENT,WPARAM(dc),PRF_CLIENT);
        RestoreDC(dc,restore);painter.ReleaseHDC(dc);
    }
    const CLSID png={0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0x00,0x00,0xf8,0x1e,0xf3,0x2e}};
    if(image.Save(name,&png)!=Ok)return false;
    if(!scene||!context)return true;
    Bitmap owner(scene);
    if(owner.GetLastStatus()!=Ok)return false;
    POINT offset{0,0};MapWindowPoints(frame,window,&offset,1);
    const int width=int(owner.GetWidth()),height=int(owner.GetHeight());
    const int left=(std::min)(0,int(offset.x)),top=(std::min)(0,int(offset.y));
    const int right=(std::max)(width,int(offset.x+bounds.right)),bottom=(std::max)(height,int(offset.y+bounds.bottom));
    Bitmap combined(right-left,bottom-top,PixelFormat24bppRGB);
    {
        Graphics painter(&combined);painter.Clear(Color(0xff0b141c));
        painter.DrawImage(&owner,-left,-top,width,height);
        painter.DrawImage(&image,int(offset.x)-left,int(offset.y)-top,bounds.right,bounds.bottom);
    }
    return combined.Save(context,&png)==Ok;
}
inline bool geometry(){
    for(const RECT work:{RECT{0,0,900,630},RECT{-1440,-200,0,700}}){
        for(const UINT dpi:{96u,120u,144u}){
            const RECT field{work.right-126,work.bottom-105,work.right-19,work.bottom-77};
            const auto view=visual_style::picker::geometry(field,work,dpi);
            if(view.screen.left<work.left||view.screen.top<work.top||view.screen.right>work.right||
               view.screen.bottom>work.bottom||view.rowPx<=0||
               int(float(visual_style::picker::Geometry::listY)*view.scale)+5*view.rowPx>=view.heightPx)return false;
        }
    }
    return true;
}
}
template<class Click,class Capture>
int checkProductionDesk(bool reopening,Click click,Capture capture){
    auto refresh=[](){InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);};
    // This profile deliberately imports a script during the guided check.
    // Later checks must verify it survives cancel/reopen, not expect no assets.
    const auto originalGuidedAssets=[](){
#if defined(ODDTAKE_TEST_PRODUCTION_START)
        namespace a=oddtake::assets::detail;
        if(projectAssets.size()!=1)return false;
        const auto& row=projectAssets.front();
        // Independently pin the fixture's exact bytes, including newlines.
        constexpr auto expected="6c84f2378e088dd8d3fe1f09363c6c293f324e90acddc9958ff4b26c60ab97ba";
        if(row.kind!=L"Script/prompt"||row.name!=L"Dialogue import fixture.txt"||
           row.bytes!=46||row.sha256!=expected)return false;
        try{
            const auto original=a::read_file(voice::environment(L"ODDTAKE_DESK_PROOF")/row.name);
            const auto stored=a::read_file(projectFolder/row.stored_path,true);
            return a::length(original)==row.bytes&&a::length(stored)==row.bytes&&
                   a::digest(original,row.bytes)==expected&&a::digest(stored,row.bytes)==expected;
        }catch(...){return false;}
#else
        return projectAssets.empty();
#endif
    };
    auto pair=[&](const wstring& stem){
        const bool ok=capture((stem+L"-900.png").c_str(),900,630)&&
                      capture((stem+L"-1440.png").c_str(),1440,900);
        refresh();return ok;
    };
#if defined(ODDTAKE_TEST_PRODUCTION_START)
    if(!reopening&&!voice::environment(L"ODDTAKE_NAMED_VOICE_PROOF").empty())
        return checkNamedVoiceDesk(click,capture);
#endif
    if(reopening){
        if(projectsPane||projectName!=L"North Window"||hasActor()||!cues.empty()||projectArt)return 217;
        if(visual_style::label(sceneChoice.visual_style)!=L"Photorealism"||sceneChoice.custom_style||!sceneStyleSelectionNotice.empty())return 231;
        if(sceneCustomStyles.size()!=1)return 236;
        try{
            const auto card=visual_style::preview::custom(projectFolder,currentProject,sceneCustomStyles.front().id);
            if(!card||card->GetWidth()!=128||card->GetHeight()!=72)return 236;
        }catch(...){return 236;}
        click(ShowProduction);
        if(!productionPane||visual_style::label(sceneChoice.visual_style)!=L"Photorealism"||
           !pair(L"desk-style-persisted"))return 232;
        click(ShowProjects);
        if(!projectsPane||currentProject==projects::legacy||!workspaceAssetsReady||!originalGuidedAssets()||
           !capture(L"desk-named-reopened.png",1440,900))return 218;

        const auto priorAssetCount=projectAssets.size();
        // Isolated fixture for the actual three wording states in the Projects
        // working set. Read no live projects and keep the import paths real.
        const auto evidence=voice::environment(L"ODDTAKE_DESK_PROOF");
        try {
            castLibrary.create(L"Inez",{});
            castLibrary.create(L"Owen",{});
            const auto script=evidence/L"Contents test script.txt";
            const auto workflow=evidence/L"Contents test workflow.json";
            {ofstream out(script);out<<"An isolated project script fixture.";}
            {ofstream out(workflow);out<<R"({"name":"isolated reference"})";}
            importChosenAsset(script,oddtake::assets::AssetKind::script);
            importChosenAsset(workflow,oddtake::assets::AssetKind::workflow);
        }catch(...){return 220;}
        if(castCount()-firstCast()!=2||!cues.empty()||projectAssets.size()!=priorAssetCount+2||!pair(L"desk-contents"))return 221;
        click(OpenAssets);
        if(!assetsPane||projectAssets.size()!=priorAssetCount+2||!pair(L"desk-type-assets"))return 222;
        return 0;
    }
    if(!projectsPane||!currentProject.empty()||!projectIndex.entries.empty()||!projectIndex.startup().empty())return 201;
    projects::Index sampleOnly;sampleOnly.active=projects::legacy;
    if(!sampleOnly.startup().empty())return 247;
    auto keyboard=[](int id){
        for(int i=0;i<32&&chromeFocus!=id;++i){
            SendMessageW(window,WM_KEYDOWN,VK_F6,0);
            UpdateWindow(window);
        }
        if(chromeFocus!=id)return false;
        SendMessageW(window,WM_KEYDOWN,VK_RETURN,0);UpdateWindow(window);
        return true;
    };
    for(int density:{100,125,150}){
        const int px=900*density/100,py=(630*density+50)/100;
        const auto output=L"desk-start-"+to_wstring(density)+L".png";
        if(!capture(output.c_str(),px,py)||
           none_of(hits.begin(),hits.end(),[](const Hit& h){return h.id==BeginProject&&h.box.Width>0;}))return 202;
        for(size_t a=0;a<hits.size();++a)for(size_t b=a+1;b<hits.size();++b)
            if(hits[a].box.IntersectsWith(hits[b].box))return 203;
    }
    refresh();
    SendMessageW(window,WM_KEYDOWN,VK_F6,0);UpdateWindow(window);
    if(chromeFocus!=ShowProduction||!capture(L"desk-keyboard-focus.png",900,630))return 204;
    refresh();SendMessageW(window,WM_KEYDOWN,VK_RETURN,0);UpdateWindow(window);
    if(!productionPane||projectsPane||!currentProject.empty())return 224;
    click(ShowProjects);
    if(!projectsPane||productionPane||!keyboard(BeginProject)||!creatingProject)return 205;
    SendMessageW(voiceName,WM_KEYDOWN,VK_RETURN,0);UpdateWindow(window);
    if(!creatingProject||projectStatus.empty())return 206;
    SendMessageW(voiceName,WM_KEYDOWN,VK_ESCAPE,0);UpdateWindow(window);
    if(creatingProject||fs::exists(voice::environment(L"ODDTAKE_PROJECTS_DIR")/L"projects.json"))return 207;
    click(projectRowBase);
    if(currentProject!=projects::legacy||!projectArt||cues.size()!=5)return 208;
    if(!pair(L"desk-type-cast"))return 223;
    click(3);click(OpenVoice);
    if(!designer)return 224;
    const auto wav=voice::environment(L"ODDTAKE_DESK_METADATA_WAV");
    if(!wav.empty()&&!importDraft(wav))return 225;
    if(provider.running()||device||!pair(L"desk-type-voice"))return 225;
    const auto voiceBack=find_if(hits.begin(),hits.end(),[](const Hit& item){return item.id==CloseVoice;});
    if(voiceBack==hits.end()||voiceBack->box.Y<workspace_chrome::captionHeight)return 649;
    click(CloseVoice);click(1);
    if(!tab||device||!pair(L"desk-type-dialogue"))return 226;
    click(OpenScript);
    if(!scriptPane||scriptWorker.running()||!pair(L"desk-type-writer"))return 227;
    click(CloseScript);click(ShowProjects);
    if(!projectsPane||!capture(L"desk-resume-1440.png",1440,900)||!capture(L"desk-resume-900.png",900,630))return 209;
    refresh();
    if(!keyboard(ReturnToProject)||projectsPane||currentProject!=projects::legacy)return 210;
    click(ShowProduction);
    if(!onDesk())return 248;
    if(!pair(L"produce-good-company"))return 249;
    if(splitBar.grip.Y<660||splitBar.lo>=splitBar.hi)return 249;
#if defined(ODDTAKE_TEST_PRODUCTION_START)
    // Drive the real project dropdown via its keyboard messages (no mocked menu choice).
    studio_popup::afterOpen=[](HWND popup,HWND list){
        RECT frame{};GetClientRect(popup,&frame);
        Bitmap snap(frame.right,frame.bottom);
        {Graphics g(&snap);const auto dc=g.GetHDC();
            SendMessageW(popup,WM_PRINTCLIENT,WPARAM(dc),0);
            RECT child{};GetWindowRect(list,&child);POINT origin{child.left,child.top};ScreenToClient(popup,&origin);
            const auto prior=SaveDC(dc);SetViewportOrgEx(dc,origin.x,origin.y,nullptr);
            SendMessageW(list,WM_PRINTCLIENT,WPARAM(dc),PRF_CLIENT|PRF_ERASEBKGND);
            RestoreDC(dc,prior);g.ReleaseHDC(dc);}
        CLSID png{};if(CLSIDFromString(L"{557cf406-1a04-11d3-9a73-0000f81ef32e}",&png)==S_OK)
            snap.Save(L"ODDTAKE Project Dropdown.png",&png,nullptr);
        PostMessageW(list,WM_KEYDOWN,VK_ESCAPE,0);
    };
    click(ProductionProjects);
    studio_popup::afterOpen=nullptr;
    if(!fs::exists(L"ODDTAKE Project Dropdown.png")||currentProject!=projects::legacy||!onDesk())return 661;

    studio_popup::afterOpen=[](HWND,HWND list){
        PostMessageW(list,WM_KEYDOWN,VK_HOME,0); // Keep the first enabled resolution.
        PostMessageW(list,WM_KEYDOWN,VK_RETURN,0);
    };
    const auto previousSize=productionOutput;
    click(ProductionResolution);
    studio_popup::afterOpen=nullptr;
    if(productionOutput.resolution!=0)return 662;
    productionOutput=previousSize;refresh();

    const RECT popupAnchor{120,120,240,153},screenArea{0,0,800,550};
    const auto bounds=studio_popup::geometry(popupAnchor,screenArea,144,200,600);
    if(bounds.count<1||bounds.count>8||bounds.rect.bottom>screenArea.bottom||bounds.rect.right>screenArea.right)return 663;
#endif

    click(ShowProjects);click(BeginProject);
    SetWindowTextW(voiceName,L"North Window");
    SendMessageW(voiceName,WM_KEYDOWN,VK_RETURN,0);UpdateWindow(window);
    if(projectName!=L"North Window"||projectsPane||projectArt||hasActor()||!cues.empty())return 211;
    const auto realProject=currentProject;
    projectIndex.select(projects::legacy);
    if(projectIndex.startup()!=realProject)return 247;
    projects::Index persisted;persisted.open(projects::home());
    if(persisted.active!=projects::legacy||persisted.startup()!=realProject)return 247;
    projectIndex.select(realProject);
    // All named-project workspaces share one rail and preserve their existing view actions.
    const auto sharedRail=[](int pixels){
        using namespace workspace_chrome;
        constexpr int ids[]={ShowProduction,ShowProjects,0,1,ProductionAssets,DeskSettings,model_hub::Open};
        constexpr int order[]={0,1,2,3,4,6,5};
        const int height=max(minHeight,int(pixels/scale));
        int bottom=captionHeight;
        auto tabOrder=chromeActions.begin();
        for(const int i:order){
            const auto id=ids[i];
            const auto button=find_if(hits.begin(),hits.end(),[id](const Hit& item){return item.id==id;});
            tabOrder=find(tabOrder,chromeActions.end(),id);
            if(button==hits.end()||tabOrder==chromeActions.end()||button->box.X!=railEntryX||
               button->box.Y!=railY(i,height)||button->box.Width!=railEntryWidth||
               button->box.Height!=railEntryHeight||button->box.Y<bottom||button->box.GetBottom()>height||
               button->box.GetRight()>railWidth)return false;
            bottom=button->box.GetBottom();++tabOrder;
        }
        return true;
    };
    const auto workspaceSnapshot=[&](const wchar_t* name){
        const auto image=wstring(L"Workspace - ")+name;
        const bool ok=capture((image+L".png").c_str(),1440,900)&&sharedRail(900)&&
                      capture((image+L" - laptop.png").c_str(),900,630)&&sharedRail(630);
        refresh();return ok;
    };
    click(ShowProjects);
    if(!projectsPane||assetsPane||!workspaceSnapshot(L"Projects"))return 641;
    click(0);
    if(projectsPane||productionPane||tab!=0||!workspaceSnapshot(L"Cast"))return 642;
    click(1);
    if(projectsPane||productionPane||tab!=1||!workspaceSnapshot(L"Dialogue"))return 643;
    click(ProductionAssets);
    if(!projectsPane||!assetsPane||!workspaceSnapshot(L"Assets"))return 644;
    click(ShowProjects);
    if(!projectsPane||assetsPane||currentProject!=realProject)return 647;
    click(ProductionAssets);
    if(!projectsPane||!assetsPane)return 648;
    click(DeskSettings);
    if(!settingsPage||!workspaceSnapshot(L"Settings"))return 645;
    SendMessageW(window,WM_KEYDOWN,VK_ESCAPE,0);refresh();
    if(settingsPage||!assetsPane||currentProject!=realProject)return 646;
    click(ShowProduction);
    if(!onDesk()||none_of(hits.begin(),hits.end(),[](const Hit& h){return h.id==ChooseVisualStyle;}))return 233;
    if(!workspaceSnapshot(L"Production"))return 649;
    if(!IsWindowVisible(deskBrief)||!pair(L"produce-describe"))return 241;
    {ofstream trace("guided-desk-trace.txt",ios::app);trace<<"describe\n";}
    SendMessageW(deskBrief,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(L"The archivist follows the light."));
    {ofstream trace("guided-desk-trace.txt",ios::app);trace<<"edit-premise\n";}
    UpdateWindow(window);
    if(deskDraft().premise!=L"The archivist follows the light.")return 242;
    click(DeskType+2);
    {ofstream trace("guided-desk-trace.txt",ios::app);trace<<"type\n";}
    if(deskDraft().types.count()!=1||!deskDraft().types.selected(2))return 242;
    click(DeskType);
    click(DeskType+1);
    if(deskDraft().types.labels()!=L"Dialogue, Action, Cinematic"||
       editorText(deskBrief)!=L"The archivist follows the light.")return 242;
    SetFocus(window);chromeFocus=DeskType;
    SendMessageW(window,WM_KEYDOWN,VK_SPACE,0);refresh();
    if(chromeFocus!=DeskType||deskDraft().types.labels()!=L"Action, Cinematic")return 242;
    SendMessageW(window,WM_KEYDOWN,VK_TAB,0);refresh();
    if(chromeFocus!=DeskType+1)return 242;
    SendMessageW(window,WM_KEYDOWN,VK_RETURN,0);refresh();
    if(chromeFocus!=DeskType+1||deskDraft().types.labels()!=L"Cinematic")return 242;
    click(DeskType+2);
    if(deskDraft().types.count())return 242;
    click(DeskType+2);
    click(DeskGuide+1);
    {ofstream trace("guided-desk-trace.txt",ios::app);trace<<"script\n";}
    if(deskGuide!=1||!IsWindowVisible(deskBrief)||!editorText(deskBrief).empty())return 243;
    SendMessageW(deskBrief,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(L"INEZ: Is that the last ferry?"));
    UpdateWindow(window);
    if(deskDraft().script!=L"INEZ: Is that the last ferry?"||!pair(L"produce-script"))return 243;
            if(GetEnvironmentVariableW(L"ODDTAKE_AUTO_FIXTURE",nullptr,0)){
                const auto one=castLibrary.create(L"Inez",{});
                const auto two=castLibrary.create(L"Owen",{});
                action(CloseProductionScript);refresh();
                action(ShowProduction);refresh();
                if(!capture(L"auto-entry.png",1440,900))return 771;
                if(none_of(hits.begin(),hits.end(),[](const Hit& h){return h.id==OpenAutoProduction;}))return 772;
                action(OpenAutoProduction);refresh();
                if(!autoVisible()||!autoPremise)return 773;
                const auto hasAutoAction=[](int id){
                    return any_of(hits.begin(),hits.end(),[&](const Hit& h){return h.id==id;});
                };
                if(autoCastReady()||hasAutoAction(RunAutoProduction))return 778;
                action(RunAutoProduction);
                if(autoWorker.running()||autoMessage.find(L"sheet")==wstring::npos)return 780;

                // A direct worker call still has to reject both sheetless IDs.
                production_auto::Worker sheetless;
                sheetless.start(dialogue_script::find_runtime(),{projectFolder,currentProject,L"",{one.id,two.id},"random"});
                for(int step=0;step<180&&sheetless.running();++step){
                    Sleep(100);sheetless.poll();
                }
                if(sheetless.running()||!sheetless.film().empty()||sheetless.jobFolder().empty())return 781;
                if(sheetless.message.find(L"sheet")==wstring::npos)return 782;
                {ofstream trace("auto-worker.txt");trace<<winrt::to_string(winrt::hstring(sheetless.message));}

                action(CloseAutoProduction);refresh();
                if(autoVisible())return 777;
                const CLSID png={0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0x00,0x00,0xf8,0x1e,0xf3,0x2e}};
                const auto makeSheet=[&](const wchar_t* name,Color color){
                    Bitmap image(96,64,PixelFormat24bppRGB);
                    {Graphics painter(&image);painter.Clear(color);}
                    return image.Save(name,&png)==Ok;
                };
                if(!makeSheet(L"auto-sheet-one.png",Color(0xff3f5672))||
                   !makeSheet(L"auto-sheet-two.png",Color(0xff724e42)))return 783;
                const auto lead=castLibrary.create(L"Elena",fs::absolute(L"auto-sheet-one.png"));
                const auto partner=castLibrary.create(L"Nikos",fs::absolute(L"auto-sheet-two.png"));
                action(OpenAutoProduction);refresh();
                autoStyle="random";
                if(!autoCastReady()||autoCast!=array<wstring,2>{lead.id,partner.id})return 784;
                SetWindowTextW(autoPremise,L"");refresh();
                if(!capture(L"auto-form.png",1440,900))return 774;
                if(!hasAutoAction(RunAutoProduction))return 775;
                production_auto::Request payload{projectFolder,currentProject,L"",autoCast,autoStyle};
                if(!payload.ready()||payload.json().GetNamedArray(L"cast").Size()!=2)return 776;

                // Reopen a completed result from disk without starting models or a player.
                const auto parent=projectFolder/L"automatic-production";
                const auto complete=parent/voice::tag(),interrupted=parent/voice::tag();
                const auto makeResult=[](const fs::path& directory,const wstring& status){
                    fs::create_directory(directory);
                    voice::JsonObject progress,receipt;
                    voice::jsonString(progress,L"status",status);
                    voice::writeJson(directory/L"progress.json",progress);
                    voice::writeJson(directory/L"receipt.json",receipt);
                    ofstream(directory/L"film.mp4",ios::binary)<<"fixture only";
                };
                makeResult(complete,L"complete");
                makeResult(interrupted,L"working");
                SendMessageW(window,WM_KEYDOWN,VK_ESCAPE,0);refresh();
                if(autoVisible())return 785;
                action(OpenAutoProduction);refresh();
                return !autoWorker.running()&&autoFilm==complete/L"film.mp4"&&hasAutoAction(OpenAutoFilm)?0:786;
            }
#if defined(ODDTAKE_TEST_PRODUCTION_START)
    {
        const auto importPath=voice::environment(L"ODDTAKE_DESK_PROOF")/L"Dialogue import fixture.txt";
        const string importBytes="Inez: Wait: the ferry is early.\nOwen: I know.\n";
        {ofstream out(importPath,ios::binary);out<<importBytes;if(!out)return 250;}
        const auto original=deskDraft().script;
        const auto selection=sceneChoice.script;
        if(!SetEnvironmentVariableW(L"ODDTAKE_DESK_IMPORT_SCRIPT",importPath.c_str()))return 250;
        productionDeskTestScript=[](){return voice::environment(L"ODDTAKE_DESK_IMPORT_SCRIPT");};
        if(none_of(hits.begin(),hits.end(),[](const Hit& h){return h.id==DeskImportScript;}))return 250;
        {ofstream trace("guided-desk-trace.txt",ios::app);trace<<"import action\n";}
        click(DeskImportScript);
        {ofstream trace("guided-desk-trace.txt",ios::app);trace<<"stored\n";}
        if(projectsPane||!onDesk()||projectAssets.size()!=1||deskDraft().script!=original||
           sceneChoice.script!=selection||deskDraft().notice.find(L"kept") == wstring::npos)return 251;
        const auto& row=projectAssets.front();
        if(row.kind!=L"Script/prompt"||row.bytes!=importBytes.size()||row.name!=importPath.filename().native())return 252;
        namespace a=oddtake::assets::detail;
        {ofstream trace("guided-desk-trace.txt",ios::app);trace<<"hashes\n";}
        if(a::digest(a::read_file(projectFolder/row.stored_path,true),row.bytes)!=row.sha256||
           a::digest(a::read_file(importPath),row.bytes)!=row.sha256)return 252;
        {ofstream trace("guided-desk-trace.txt",ios::app);trace<<"clear editor\n";}
        SendMessageW(deskBrief,EM_SETSEL,0,-1);
        SendMessageW(deskBrief,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(L""));
        if(!deskDraft().script.empty())return 253;
        click(DeskImportScript);
        {ofstream trace("guided-desk-trace.txt",ios::app);trace<<"opened duplicate\n";}
        {ofstream trace("guided-desk-trace.txt",ios::app);trace<<winrt::to_string(winrt::hstring(deskDraft().notice))<<"\n";}
        const wstring expected=L"Inez: Wait: the ferry is early.\r\nOwen: I know.";
        if(projectAssets.size()!=1||dialogue_script::strip(deskDraft().script)!=expected||
           dialogue_script::strip(editorText(deskBrief))!=expected||
           sceneChoice.script!=selection||deskDraft().generated||productionScriptDraft||
           scriptWorker.running()||deskWriter.running()||deskVoiceWorker.running()||
           sceneWorker.running()||productionCreate.running())return 253;
        const auto notice=deskDraft().notice;
        SetEnvironmentVariableW(L"ODDTAKE_DESK_IMPORT_SCRIPT",nullptr);
        click(DeskImportScript);
        {ofstream trace("guided-desk-trace.txt",ios::app);trace<<"cancelled\n";}
        productionDeskTestScript=nullptr;
        if(deskDraft().notice!=notice||dialogue_script::strip(deskDraft().script)!=expected||
           projectAssets.size()!=1)return 254;

        production_review::Draft older;
        older.project=currentProject;
        older.lines={L"Inez: The ferry is late.",L"Owen: I know."};
        if(!deskScriptMatches(older,L"")||!deskScriptMatches(older,L" \r\nInez: The ferry is late.\n\nOwen: I know.\n")||
           deskScriptMatches(older,expected)||deskScriptMatches(older,L"Owen: I know.\nInez: The ferry is late."))return 257;
        productionScriptDraft=older;
        refresh();
        if(any_of(hits.begin(),hits.end(),[](const Hit& h){return h.id==DeskNamedVoices;}))return 258;
        action(DeskNamedVoices);
        if(deskVoiceActive()||deskVoiceWorker.running()||deskDraft().notice.find(L"not the saved draft")==wstring::npos)return 258;
        productionScriptDraft.reset();
        refresh();
        ofstream voiceProof("production-script-voice-guard-check.txt");
        voiceProof<<"Edited lines cannot start voice assignment for an older script. Matching and reordered controls checked.\n";
        if(!voiceProof)return 259;
        ofstream proof("production-script-import-check.txt");
        proof<<"Production import dispatched, matched stored bytes, preserved unsaved text, reopened duplicate, and handled cancel. No voice or render started.\n";
        if(!proof)return 255;
        if(GetEnvironmentVariableW(L"ODDTAKE_DESK_SCRIPT_ONLY",nullptr,0)){
            const auto one=castLibrary.create(L"Inez",{});
            const auto two=castLibrary.create(L"Owen",{});
            deskDraft().cast={one.id,two.id};
            auto edit=[&](const wchar_t* text){
                SendMessageW(deskBrief,EM_SETSEL,0,-1);
                SendMessageW(deskBrief,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(text));
                refresh();
            };
            const auto rewritePrefix=wstring(L"Inez: The ferry is early.\r\nOwen: We have time.\r\n\r\n"
                                             L"Inez: Let me see the timetable.\r\nOwen: Here.\r\n**Inez:** ");
            const auto rewriteSuffix=wstring(L"\r\nOwen: That's not what the sign says.  ");
            const auto rewriteSource=rewritePrefix+L"I guessed."+rewriteSuffix;
            const auto rewritten=rewritePrefix+L"I made an educated guess."+rewriteSuffix;
            edit(rewriteSource.c_str());
            click(ScriptRewriteNext);
            if(scriptRewritePage!=scriptRewriteRows||
               none_of(hits.begin(),hits.end(),[](const Hit& h){return h.id==ScriptRewriteBase+1;})||
               none_of(hits.begin(),hits.end(),[](const Hit& h){return h.id==ScriptEditBase+1;}))return 268;
            if(!capture(L"script-numbered-lines.png",1440,900))return 269;
            auto propose=[&](){
                scriptRewrite=ScriptRewrite{5,L"I guessed.",L"I made an educated guess.",
                                            currentProject,rewriteSource,deskDraft().cast};
                deskDraft().notice=L"Review the suggestion before replacing the line.";
                refresh();
            };
            propose();
            click(KeepScriptRewrite);
            if(deskDraft().script!=rewriteSource||scriptRewrite)return 270;
            propose();
            const auto concurrent=rewriteSource+L"\r\nInez: I edited while waiting.";
            edit(concurrent.c_str());
            action(UseScriptRewrite);
            if(deskDraft().script!=concurrent||scriptRewrite)return 271;
            edit(rewriteSource.c_str());
            propose();
            if(!capture(L"script-line-rewrite-review.png",1440,900))return 272;
            refresh();
            // The private line-tools smoke test clicks and confirms the comparison dialog.
            applyScriptRewrite();
            if(deskDraft().script!=rewritten||rawEditorText(deskBrief)!=rewritten||scriptRewrite||
               scriptLineWriter.running()){
                ofstream trace("line-rewrite-failure.txt");
                trace<<"script=["<<winrt::to_string(winrt::hstring(deskDraft().script))
                     <<"]\neditor=["<<winrt::to_string(winrt::hstring(rawEditorText(deskBrief)))
                     <<"]\nexpected=["<<winrt::to_string(winrt::hstring(rewritten))
                     <<"]\nnotice=["<<winrt::to_string(winrt::hstring(deskDraft().notice))<<"]\n";
                return 273;
            }
            ofstream rewriteProof("production-line-rewrite-check.txt");
            rewriteProof<<"Line 5 rewritten; prefix, other lines, whitespace, and stale-edit protection verified.\n";
            if(!rewriteProof)return 274;
            edit(L"**Leon:** Keep my original voice.\r\n**Mara:** Keep mine too.");
            const auto galleryText=deskDraft().script;
            click(DeskStageAuthored);
            if(draftStageWorker.running()||deskDraft().notice.find(L"gallery-only")==wstring::npos||
               deskDraft().script!=galleryText||deskDraft().cast!=vector<wstring>{one.id,two.id})return 267;
            edit(L"Inez: I can say this.\r\nWrong: Not my actor.");
            click(DeskStageAuthored);
            if(draftStageWorker.running()||deskDraft().notice.find(L"Line 2")==wstring::npos||
               deskDraft().notice.find(L"Wrong")==wstring::npos)return 260;
            edit(L"**Inez:** Wait: the ferry is early.\r\n\r\n**Owen**: I know.  ");
            const auto saved=deskDraft().script;
            const auto castIds=deskDraft().cast;
            click(DeskStageAuthored);
            if(!draftStageWorker.running())return 261;
            const auto deadline=GetTickCount64()+20000;
            while(draftStageWorker.running()&&GetTickCount64()<deadline){Sleep(20);collectDraftStaging();}
            refresh();
            if(draftStageWorker.running()||!productionScriptDraft||!productionScriptDraft->authored||
               productionScriptDraft->project!=currentProject||deskDraft().script!=saved||deskDraft().cast!=castIds||
               !deskScriptMatches(*productionScriptDraft,saved)||scriptWorker.running()||deskWriter.running()||
               deskVoiceWorker.running()||sceneWorker.running()||productionCreate.running())return 262;
            const auto lines=productionScriptDraft->lines;
            if(lines!=vector<wstring>{L"Inez: Wait: the ferry is early.",L"Owen: I know.  "}||
               none_of(hits.begin(),hits.end(),[](const Hit& h){return h.id==DeskNamedVoices;}))return 263;
            const oddtake::assets::detail::Project project(projectFolder);
            {
                const auto sealed=oddtake::scene_preparation::recordings::open(project,productionScriptDraft->directory.filename().native());
                if(!sealed.named||sealed.actors.size()!=2||sealed.actors[0].id!=one.id||sealed.actors[1].id!=two.id||
                   sealed.turns.size()!=2||sealed.turns[1].words!=L"I know.  ")return 264;
            }
            deskDraft().cast={two.id,one.id};
            refresh();
            action(DeskNamedVoices);
            if(deskVoiceActive()||deskDraft().notice.find(L"speaking cast changed")==wstring::npos||
               any_of(hits.begin(),hits.end(),[](const Hit& h){return h.id==DeskNamedVoices;}))return 266;
            deskDraft().cast=castIds;
            refresh();
            namespace pending=cast::pending_builtin;
            namespace asset=oddtake::assets::detail;
            const auto importedRef=voice::environment(L"ODDTAKE_PROJECT_ROOT")/L"runs"/L"gallery-rebuild"/L"leon.png";
            const auto otherRef=importedRef.parent_path()/L"mara.png";
            const auto castPath=projectFolder/L"cast-library"/L"cast.json";
            auto digestPath=[](const fs::path& path){const auto f=asset::read_file(path);return asset::digest(f,asset::length(f));};
            const auto rosterHash=digestPath(castPath),refHash=digestPath(importedRef);
            const auto latestDraft=productionScriptDraft->directory;
            productionDeskTestCastReference=[](){
                return voice::environment(L"ODDTAKE_PROJECT_ROOT")/L"runs"/L"gallery-rebuild"/L"leon.png";
            };
            productionStartTestMenu=[](int id,HMENU)->UINT{return id==DeskPickCast?deskBuiltinReference:0;};
            click(DeskPickCast);
            const auto expectedPending=projectFolder/pending::directory/voice::ids[0];
            {wofstream trace("pending-cast-status.txt");trace<<deskDraft().notice;}
            if(!fs::exists(expectedPending/pending::receipt))return 268;
            const auto first=pending::inspect(project,voice::ids[0],expectedPending,false);
            if(first.hash!=refHash||digestPath(first.file)!=refHash||deskDraft().notice.find(L"reference was staged")==wstring::npos)return 268;
            click(DeskPickCast);
            productionDeskTestCastReference=nullptr;productionStartTestMenu=nullptr;
            const auto repeat=pending::inspect(project,voice::ids[0],expectedPending,true);
            if(first.id!=repeat.id||deskDraft().notice.find(L"already staged")==wstring::npos)return 269;
            auto blocked=[](auto operation){try{operation();return false;}catch(...){return true;}};
            if(!blocked([&](){pending::stage(project,voice::ids[0],otherRef);})||
               !blocked([&](){pending::stage(project,L"not-a-catalog-entry",importedRef);}))return 270;
            const auto proofDir=voice::environment(L"ODDTAKE_DESK_PROOF");
            const auto badRef=proofDir/L"not-an-image.png", largeRef=proofDir/L"too-large.png";
            {ofstream f(badRef,ios::binary);f<<"Not an image.";}
            {ofstream f(largeRef,ios::binary);f.seekp(16u*1024u*1024u);f.put('\0');}
            const auto secondFolder=projectFolder/pending::directory/voice::ids[1];
            if(!blocked([&](){pending::stage(project,voice::ids[1],badRef);})||
               !blocked([&](){pending::stage(project,voice::ids[1],largeRef);})||fs::exists(secondFolder))return 275;
            productionDeskTestCastReference=[](){
                return voice::environment(L"ODDTAKE_PROJECT_ROOT")/L"runs"/L"gallery-rebuild"/L"mara.png";
            };
            productionStartTestMenu=[](int id,HMENU)->UINT{return id==DeskPickCast?deskBuiltinReference+1:0;};
            click(DeskPickCast);
            productionDeskTestCastReference=nullptr;productionStartTestMenu=nullptr;
            const auto second=pending::inspect(project,voice::ids[1],secondFolder,false);
            if(second.id==first.id||second.hash!=digestPath(otherRef)||
               pending::inspect(project,voice::ids[0],expectedPending,false).id!=first.id)return 276;
            const auto altered=second.file;
            {ofstream f(altered,ios::binary|ios::app);f.put('\0');}
            const bool rejectedTamper=blocked([&](){pending::inspect(project,voice::ids[1],secondFolder,false);});
            fs::copy_file(otherRef,altered,fs::copy_options::overwrite_existing);
            if(!rejectedTamper||pending::inspect(project,voice::ids[1],secondFolder,false).id!=second.id)return 277;
            if(digestPath(castPath)!=rosterHash||digestPath(first.file)!=refHash||
               castLibrary.members.size()!=2||deskDraft().cast!=castIds||deskDraft().script!=saved||
               !productionScriptDraft||productionScriptDraft->directory!=latestDraft||
               fs::exists(projectFolder/L"voice-profiles")||deskVoiceWorker.running()||productionCreate.running())return 271;
            projectIndex.create(L"Pending Reference Isolation Check");
            const asset::Project other(projectIndex.location(projectIndex.active));
            if(!blocked([&](){pending::inspect(other,voice::ids[0],expectedPending,false);}))return 272;
            const auto isolated=pending::stage(other,voice::ids[0],importedRef);
            if(isolated.id==first.id||isolated.hash!=first.hash||fs::exists(other.root/L"cast-library")||
               fs::exists(other.root/L"voice-profiles")||digestPath(importedRef)!=refHash)return 273;
            ofstream pendingProof("production-built-in-reference-check.txt");
            pendingProof<<"Explicit built-in catalog choice and approved-image picker staged exact bytes per project. Duplicate reused the UUID. Other project used its own UUID. Second actor staged separately. Invalid type, oversized source, tampering, conflicting input and crossed project were blocked without altering Cast, defaults, draft or source files.\n";
            if(!pendingProof)return 274;
            // The staged reference remains inactive until a second explicit
            // Cast menu action. Activation never assigns a speaker to this edit.
            projectIndex.select(currentProject);
            productionStartTestMenu=[](int id,HMENU)->UINT{return id==DeskPickCast?deskBuiltinActivate:0;};
            click(DeskPickCast);
            click(DeskPickCast);
            {wofstream status("built-in-activation-status.txt");
                status<<deskDraft().notice<<L" | cast="<<castLibrary.members.size()<<L" | "<<projectFolder.native();}
            if(castLibrary.members.size()!=3||castLibrary.members.back().id!=first.id||
               deskDraft().cast!=castIds||deskDraft().script!=saved||fs::exists(projectFolder/L"voice-profiles"))return 278;
            productionStartTestMenu=[](int id,HMENU)->UINT{return id==DeskPickCast?deskBuiltinActivate+1:0;};
            click(DeskPickCast);
            productionStartTestMenu=nullptr;
            if(castLibrary.members.size()!=4||castLibrary.members.back().id!=second.id||
               digestPath(castLibrary.sheetPath(castLibrary.members[2]))!=first.hash||
               digestPath(castLibrary.sheetPath(castLibrary.members[3]))!=second.hash||
               deskDraft().cast!=castIds||deskDraft().script!=saved)return 279;
            cast::Library reopened;
            reopened.open(projectFolder/L"cast-library");
            if(reopened.members.size()!=4||reopened.members[2].id!=first.id||reopened.members[3].id!=second.id||
               voices.active(first.id)||voices.active(second.id)||fs::exists(projectFolder/L"voice-profiles"))return 280;
            deskDraft().cast.clear();
            productionStartTestMenu=[](int id,HMENU)->UINT{return id==DeskPickCast?3:0;};
            click(DeskPickCast);
            productionStartTestMenu=[](int id,HMENU)->UINT{return id==DeskPickCast?4:0;};
            click(DeskPickCast);
            productionStartTestMenu=nullptr;
            edit(L"**Leon:** Keep my original voice.\r\n**Mara:** Keep mine too.");
            if(deskDraft().cast!=vector<wstring>{first.id,second.id})return 281;
            click(DeskStageAuthored);
            if(!draftStageWorker.running())return 282;
            const auto deadline2=GetTickCount64()+20000;
            while(draftStageWorker.running()&&GetTickCount64()<deadline2){Sleep(20);collectDraftStaging();}
            refresh();
            if(draftStageWorker.running()||!productionScriptDraft||productionScriptDraft->castIds!=deskDraft().cast||
               productionScriptDraft->lines!=vector<wstring>{L"Leon: Keep my original voice.",L"Mara: Keep mine too."}||
               none_of(hits.begin(),hits.end(),[](const Hit& h){return h.id==DeskNamedVoices;})||
               deskVoiceWorker.running()||scriptWorker.running()||sceneWorker.running()||productionCreate.running())return 283;
            ofstream activationProof("production-built-in-activation-check.txt");
            activationProof<<"Explicit Cast activation reused sealed project UUIDs and exact reference bytes, left edit/cast/voice untouched until selection, survived reopening, and staged exact Leon/Mara lines through native code with voice assignment still required.\n";
            if(!activationProof)return 284;
            ofstream authoredProof("production-script-authored-check.txt");
            authoredProof<<"Production Use my dialogue held unlinked gallery roles without remapping, rejected line 2's unknown actor, staged exact authored punctuation and spaces through native code, kept selected UUIDs, enabled Choose voices and closed it for changed cast. No writer, voice inference or render ran.\n";
            return authoredProof?0:265;
        }
    }
#endif
    click(DeskGuide+2);
    {ofstream trace("guided-desk-trace.txt",ios::app);trace<<"plan\n";}
    if(deskGuide!=2||IsWindowVisible(deskBrief)||!pair(L"produce-plan"))return 244;
    click(DeskGuide+3);
    {ofstream trace("guided-desk-trace.txt",ios::app);trace<<"preview\n";}
    if(deskGuide!=3||productionCreate.running()||!pair(L"produce-preview"))return 245;
    click(DeskGuide);
    if(deskGuide||editorText(deskBrief)!=L"The archivist follows the light."||deskDraft().types.labels()!=L"Cinematic")return 246;
    const auto look=std::find_if(visual_style::choices().begin(),visual_style::choices().end(),
                                [](const auto& item){return item.atlas_number&&item.label=="Photorealism";});
    if(look==visual_style::choices().end())return 234;
    const auto file=projectFolder/visual_style::selection::filename;
    if(fs::exists(file))return 234;
    applyVisualStyleMenu(visual_style::first+UINT(look-visual_style::choices().begin()));refresh();
    if(visual_style::label(sceneChoice.visual_style)!=L"Photorealism"||sceneWorker.running()||productionCreate.running()||
       !fs::exists(file)||!pair(L"desk-style-selected"))return 235;
    if(visual_style::label(sceneChoice.visual_style)!=L"Photorealism")return 235;
    namespace pv=visual_style::preview;
    const auto proofDir=voice::environment(L"ODDTAKE_DESK_PROOF");
    const CLSID png={0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0x00,0x00,0xf8,0x1e,0xf3,0x2e}};
    const auto photo=proofDir/L"fixture-style-preview.png";
    if(!style_popup_fixture::geometry())return 237;
    if(std::size(pv::tiles)>1){
        pv::Sheets previews;
        size_t reviewed=0;
        for(const auto& item:visual_style::choices())if(previews.lookup(item.id))++reviewed;
        if(reviewed!=visual_style::choices().size())return 237;
    }
    auto key=[&](WPARAM command){
        if(const auto child=visualStylePicker.list())SendMessageW(child,WM_KEYDOWN,command,0);
        refresh();
    };
    auto scroll=[&](short delta){
        if(const auto child=visualStylePicker.list())SendMessageW(child,WM_MOUSEWHEEL,MAKEWPARAM(0,WORD(delta)),0);
        refresh();
    };
    auto begin=[&](){click(ChooseVisualStyle);return visualStylePicker.view()!=nullptr;};
    const bool maximized=IsZoomed(window)!=FALSE;
    if(maximized)ShowWindow(window,SW_RESTORE);
    RECT normal{};GetWindowRect(window,&normal);
    auto place=[&](int width,int height){
        if(!SetWindowPos(window,nullptr,0,0,width,height,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE))return false;
        RECT client{};GetClientRect(window,&client);refresh();
        std::ofstream sizing("desk-style-native-sizes.txt",std::ios::app);
        sizing<<width<<"x"<<height<<" requested, "<<client.right<<"x"<<client.bottom<<" client\n";
        return client.right==width&&client.bottom==height;
    };
    if(!place(900,640)||!capture(L"desk-style-picker-anchor-900.png"))return 240;
    refresh();
    if(!begin()||visualStylePicker.firstVisible()!=0||visualStylePicker.highlighted()!="photorealism")return 240;
    RECT listBounds{};GetClientRect(visualStylePicker.list(),&listBounds);
    const auto row=visualStylePicker.layout().rowPx;
    if(listBounds.bottom!=5*row)return 240;
    SendMessageW(visualStylePicker.list(),WM_MOUSEMOVE,0,MAKELPARAM(30,row+row/2));
    if(visualStylePicker.highlighted()!="cinematic-realism"||sceneChoice.visual_style!="photorealism"||
       !style_popup_fixture::capturePicker(L"desk-style-picker-900.png",L"desk-style-picker-anchor-900.png",L"desk-style-workspace-900.png"))return 241;
    scroll(-60);
    if(visualStylePicker.firstVisible()!=0)return 242;
    scroll(-60);
    if(visualStylePicker.firstVisible()!=1)return 242;
    scroll(-120);
    if(visualStylePicker.firstVisible()!=2||visualStylePicker.highlighted()!="cinematic-realism")return 242;
    scroll(120);
    if(visualStylePicker.firstVisible()!=1)return 242;
    key(VK_HOME);
    if(visualStylePicker.firstVisible()!=0||visualStylePicker.highlighted()!="photorealism")return 243;
    for(int n=0;n<5;++n)key(VK_DOWN);
    if(visualStylePicker.firstVisible()!=1||visualStylePicker.highlighted()!="voxel-art"||
       sceneChoice.visual_style!="photorealism")return 243;
    key(VK_ESCAPE);
    if(visualStylePicker.view()||chromeFocus!=ChooseVisualStyle||sceneChoice.visual_style!="photorealism")return 244;
    if(!place(1440,900)||!capture(L"desk-style-picker-anchor-1440.png"))return 244;
    refresh();
    if(!begin())return 244;
    key(VK_DOWN);
    if(visualStylePicker.highlighted()!="cinematic-realism"||!style_popup_fixture::capturePicker(L"desk-style-picker-1440.png",L"desk-style-picker-anchor-1440.png",L"desk-style-workspace-1440.png"))return 244;
    key(VK_RETURN);
    if(visualStylePicker.view()||sceneChoice.visual_style!="cinematic-realism"||chromeFocus!=ChooseVisualStyle)return 245;
    if(!begin())return 245;
    key(VK_HOME);
    const int firstRow=visualStylePicker.layout().rowPx/2;
    SendMessageW(visualStylePicker.list(),WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(30,firstRow));
    SendMessageW(visualStylePicker.list(),WM_LBUTTONUP,0,MAKELPARAM(30,firstRow));
    if(visualStylePicker.view()||sceneChoice.visual_style!="photorealism"||chromeFocus!=ChooseVisualStyle)return 245;
    const auto at=find_if(hits.cbegin(),hits.cend(),[](const Hit& item){return item.id==ChooseVisualStyle;});
    if(at==hits.cend())return 246;
    POINT corner[]={{LONG(at->box.X*scale),LONG(at->box.Y*scale)},
                    {LONG(at->box.GetRight()*scale),LONG(at->box.GetBottom()*scale)}};
    ClientToScreen(window,&corner[0]);ClientToScreen(window,&corner[1]);
    const RECT anchor={corner[0].x,corner[0].y,corner[1].x,corner[1].y};
    for(const UINT density:{120u,144u}){
        auto rows=visual_style::picker::items(sceneChoice.visual_style,sceneCustomStyles,true);
        if(!visualStylePicker.open(window,anchor,density,std::move(rows),sceneChoice.visual_style,L"Photorealism",
                                   projectFolder,currentProject))return 246;
        RECT client{};GetClientRect(visualStylePicker.list(),&client);
        if(client.bottom!=5*visualStylePicker.layout().rowPx)return 246;
        key(VK_DOWN);
        if(visualStylePicker.highlighted()!="cinematic-realism"||
           !style_popup_fixture::capturePicker(density==120u?L"desk-style-picker-125dpi.png":L"desk-style-picker-150dpi.png"))
            return 246;
        key(VK_ESCAPE);
    }
    if(sceneChoice.visual_style!="photorealism"||visualStylePicker.view()||
       !place(int(normal.right-normal.left),int(normal.bottom-normal.top)))return 246;
    if(maximized){ShowWindow(window,SW_MAXIMIZE);refresh();}
    {
        Bitmap image(128,72,PixelFormat32bppARGB);
        {Graphics art(&image);art.Clear(Color(0xff6a908e));SolidBrush subject(0xff373f50);art.FillEllipse(&subject,36,14,55,47);}
        if(image.Save(photo.c_str(),&png)!=Ok)return 238;
    }
    applyVisualStyleMenu(visual_style::newStyle);refresh();
    if(!sceneStyleForm)return 238;
    SetWindowTextW(sceneStyleEditor.field(0),L"Lantern fixture");
    SetWindowTextW(sceneStyleEditor.field(1),L"Muted amber light and clean cloth with steady movement.");
    click(SaveVisualStyle);
    if(sceneStyleForm||!sceneChoice.custom_style)return 239;
    const auto saved=*sceneChoice.custom_style;
    const auto invalid=proofDir/L"invalid-style-preview.png";
    {ofstream invalidImage(invalid);invalidImage<<"Not a PNG or JPEG";}
    try{
        pv::saveCustom(projectFolder,currentProject,saved,photo);
        const auto target=pv::customPath(pv::a::Project(projectFolder),saved.id);
        auto hash=[](const fs::path& path){const auto opened=pv::a::read_file(path,true);return pv::a::digest(opened,pv::a::length(opened));};
        if(hash(photo)!=hash(target))return 239;
        bool rejected=false;
        try{pv::saveCustom(projectFolder,currentProject,saved,invalid);}catch(...){rejected=true;}
        refresh();
        if(!rejected||hash(photo)!=hash(target)||!begin()||visualStylePicker.highlighted()!=saved.id||
           !visualStylePicker.hasImage()||!style_popup_fixture::capturePicker(L"desk-style-custom-preview.png"))return 239;
        key(VK_ESCAPE);
    }catch(...){return 239;}
    applyVisualStyleMenu(visual_style::first+UINT(look-visual_style::choices().begin()));refresh();
    if(visual_style::label(sceneChoice.visual_style)!=L"Photorealism"||sceneWorker.running())return 239;
    click(ShowProjects);click(BeginProject);
    SetWindowTextW(voiceName,L"north window");
    SendMessageW(voiceName,WM_KEYDOWN,VK_RETURN,0);UpdateWindow(window);
    if(!creatingProject||projectIndex.entries.size()!=1||projectStatus.empty())return 212;
    if(!capture(L"desk-project-form.png",900,630))return 212;
    refresh();click(CancelProject);
    if(!projectsPane||!workspaceAssetsReady||!originalGuidedAssets()||projectArt||
       !capture(L"desk-named-900.png",900,630))return 213;
    refresh();
    for(int i=1;i<=7;++i)projectIndex.create(L"Desk test "+to_wstring(i));
    projectIndex.select(currentProject);
    refresh();
    if(!capture(L"desk-library-page-1.png",900,630))return 214;
    refresh();click(ProjectForward);
    if(projectScroll!=projectRows||!capture(L"desk-library-page-2.png",900,630))return 215;
    refresh();click(ProjectBack);
    if(projectScroll!=0)return 216;
    const studio_chrome::SupportingTextFamily selectedFace,missing(L"ODDTAKE nonexistent fixture face");
    wchar_t family[LF_FACESIZE]{},fallback[LF_FACESIZE]{};
    if(selectedFace.get()->GetFamilyName(family)!=Ok||missing.get()->GetFamilyName(fallback)!=Ok||
       (wcscmp(family,L"Corbel")!=0&&wcscmp(family,fallback)!=0))return 228;
    FontFamily system(L"Segoe UI");
    if(system.GetLastStatus()==Ok&&wcscmp(fallback,L"Segoe UI")!=0)return 228;
    Bitmap sample(360,48);Graphics sampleG(&sample);
    const StringFormat measure(StringFormat::GenericTypographic());
    for(const auto* chosen:{selectedFace.get(),missing.get()}){
        Font font(chosen,15,FontStyleRegular,UnitPixel);
        for(const auto* line:{L"2 characters",L"No recorded lines yet",L"2 imported files",
                              L"Keep local copies of reference files",L"Asset list unavailable"}){
            RectF measured;
            if(sampleG.MeasureString(line,-1,&font,PointF(0,0),&measure,&measured)!=Ok||
               measured.Width>=235||measured.Height>=22)return 229;
        }
    }
    ofstream proof("production-desk-check.txt");
    proof<<"No renderer or audio transport was started. Current DPI: "<<GetDpiForWindow(window)<<"\n"
         <<"Cold start, F6/Enter resume, native name field Enter/Escape, blank and duplicate protection, "
         <<"known-good legacy media only, named-project isolation, 6-row paging and raster hit separation passed. Guided Production fields, scene type, four step actions, and retained input verified.\n"
         <<"Supporting text: "<<winrt::to_string(winrt::hstring(family))<<"; unavailable-face fallback: "
         <<winrt::to_string(winrt::hstring(fallback))<<". Both fit the smallest contents row.\n";
    return proof?0:219;
}
