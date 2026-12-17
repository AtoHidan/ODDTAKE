// Production overview. All coordinates are client units at 1672 by 941.
// Only this view uses the reference grid. Existing tools keep their own layout.
namespace ui=studio_chrome;
const int left=237,top=208,end=W-9,foot=H-19,span=end-left;
const int lw=span*325/1428, rw=span*377/1428,rx=end-rw;
const int cx=left+lw+15,cw=rx-16-cx;
const auto chip=[&](int id,int xx,int yy,int ww,int hh,const wstring& s,bool available,bool primary=false){
    const bool hot=activate(id,xx,yy,ww,hh,available);
    plated(xx,yy,ww,hh,primary&&available?(hot?ui::paint::primaryHot:ui::accent):hot?ui::raised:ui::field,
        hot?ui::paint::focus:primary&&available?ui::selectedEdge:rule,8);
    write(xx+4,yy,ww-8,hh,s,17,available?(primary?ui::generateInk:paper):ui::quiet,true,1);
};
const auto deck=[&](int x,int y,int width,int height,float radius=12.f){
    tone(x,y,width,height,bayLight,bayDark,softEdge,radius);
};
const auto titleInk=[&](int x,int y,int width,int height,const wstring& text,int px){
    write(x,y,width,height,text,float(px),paper,true,0,false,L"Bahnschrift SemiCondensed");
};
if(settingsPage){
#include "desktop_settings_view.inl"
    Graphics screen(dc);screen.DrawImage(&canvas,0,0,w,h);return;
}
const bool named=supportsAssets(),gallery=currentProject==projects::legacy;
const auto worksheets=productionWorksheets();
const auto chosen=selectedWorksheet();
const auto report=selectedSceneReport();
const auto checked=selectedReadiness();
const bool prepared=report&&report->ready(),mixed=gallery&&!cues.empty()&&!samples.empty();
const bool staged=productionScriptDraft&&productionScriptDraft->project==currentProject;
const bool currentDraft=named&&deskHasCurrentDraft();
const bool pendingDraft=named&&deskDraft().script.find_first_not_of(L" \r\n\t")!=wstring::npos&&!currentDraft;
const bool draftWorkspace=named&&(staged||pendingDraft||deskGuide<2);
const bool showWorksheetMedia=chosen&&!draftWorkspace;
const bool script=mixed||prepared||staged,canChoose=canSwitchProductionProject();
const auto guided=named?deskNext():production_navigation::Next{};
const bool idle=!scriptLineWriter.running()&&!timingWorker.running()&&!deskWriter.running()&&!productionWorker.running()&&!productionCreate.running()&&!draftPreviewWorker.running()&&
                !sceneWorker.running()&&!productionLengthEdit&&!finalExportWorker.running()&&!deskVoiceWorker.running();
const bool reviewing=checked&&!checked->shots.empty(),queue=productionCreate.running()||thisCreateScene();
const bool generate=chosen&&idle&&createPrerequisite().empty();
const bool importing=named&&worksheets.empty()&&workspaceAssetsReady;
const bool writerAvailable=idle&&canChoose&&!deskWriter.running()&&!scriptWorker.running()&&(!named||!castLibrary.members.empty());
const bool needsPreparation=chosen&&(!prepared||report->visual_style!=sceneChoice.visual_style);
const bool needsCheck=chosen&&!needsPreparation&&(!checked||!checked->verified||
                                                  !checked->settingsBound||!checked->launcherVerified);
const bool needsReview=chosen&&!needsPreparation&&!needsCheck&&!generate&&reviewing;
const int nextAction=needsPreparation?int(PrepareAssets):needsCheck?int(CheckVideoReadiness):
                     needsReview?int(OpenShotReadiness):generate?int(StartCreateVideo):int(DeskGuidePreview);
const auto& size=production_desk::dimensions(productionOutput);
const auto resolution=production_desk::resolutionText(size);
const auto length=production_duration_ui::title(productionTarget,!named);
const auto clockText=[](double t){
    wchar_t result[30];swprintf_s(result,L"%d:%02d",int(t)/60,int(t)%60);return wstring(result);
};
const double duration=mixed?double(samples.size())/sampleRate:showWorksheetMedia&&prepared?double(report->samples)/24000.:
    !draftWorkspace&&productionAuthoredTiming?double(productionAuthoredTiming->frames)/24.:0.;
const wstring durationText=duration?clockText(duration+.5):productionTarget?L"~ "+length:L"\u2014";
const auto title=projectName.empty()?wstring(L"New Project"):projectName;
const bool backHot=activate(DeskBack,235,63,151,26);
glyph(235,64,21,26,L"\ue76b",12,backHot?ui::detail:paper);
write(256,64,150,26,L"PRODUCTION",14,paper);
Font titleFont(L"Bahnschrift SemiCondensed",36.f,FontStyleBold,UnitPixel);
RectF measured;g.MeasureString(title.c_str(),-1,&titleFont,PointF(),StringFormat::GenericTypographic(),&measured);
const int titleWidth=min(W-690,int(measured.Width)+8);
const bool pickHot=activate(ProductionProjects,238,88,titleWidth+37,45,canChoose);
write(239,86,titleWidth,47,title,36,pickHot?ui::detail:paper,true,0,false,L"Bahnschrift SemiCondensed");
glyph(239+titleWidth,88,31,45,L"\ue70d",17,canChoose?paper:ui::quiet);
if(!named){
    const bool edit=activate(ProductionStartWrite,295+titleWidth,88,40,43,canChoose);
    glyph(295+titleWidth,88,40,43,L"\ue70f",17,edit?ui::detail:paper);
}
plated(W-338,92,68,27,ui::raised,rule,6);
write(W-338,91,68,28,gallery?L"Built-in":L"Draft",14,paper,true,1);
if(named)chip(OpenAutoProduction,W-256,85,182,40,autoWorker.running()?L"Auto producing...":L"Auto produce",workspaceAssetsReady&&!productionLengthEdit);
else write(W-258,85,188,40,gallery?L"Reference cut":L"Session only",15,muted,false,1);
if(!named)chip(ProductionStartCreate,W-56,90,39,31,L"\u22ef",projectIndex.available&&canChoose);
else chip(DeskMedia,W-56,90,39,31,L"\u22ef",true);
const wchar_t* stages[]={L"Script",L"Scenes",L"Shots",L"Generate",L"Render"};
const int boundaries[]={0,249,505,759,1022,1411};
const int activeStep=queue?4:generate?3:reviewing?2:chosen?1:0;
tone(244,141,W-261,53,ui::surface,bayDark,softEdge,10);
if(named){
    write(262,141,W-537,53,L"Review your script and separate scene clips before producing a film.",17,paper);
    chip(OpenProductionReferences,W-246,150,211,35,L"References",idle&&workspaceAssetsReady&&!autoWorker.running());
}else for(int i=0;i<5;++i){
    const int x0=244+(W-261)*boundaries[i]/1411,x1=244+(W-261)*boundaries[i+1]/1411;
    const int mid=x0+(i==2?72:i==3?70:i==4?90:80);
    const bool stageHot=activate(DeskStage+i,x0,141,x1-x0,53,
        !productionLengthEdit);
    const bool current=i==activeStep;
    if(current){
        GraphicsPath p;
        p.AddArc(float(x0),141.f,22.f,22.f,180,90);
        p.AddLine(x0+11,141,x1-19,141);p.AddLine(x1-19,141,x1,166);
        p.AddLine(x1,166,x1-19,191);p.AddArc(float(x0),169.f,22.f,22.f,90,90);p.CloseFigure();
        LinearGradientBrush b(RectF(float(x0),141.f,float(x1-x0),53.f),Color(ui::selection),Color(ui::raised),LinearGradientModeVertical);
        Pen edge(Color(ui::selectedEdge),1.2f);g.FillPath(&b,&p);g.DrawPath(&edge,&p);
    }else if(i<4&&activeStep!=i+1)glyph(x1-15,141,29,53,L"\ue76c",16,muted);
    SolidBrush dot(current?ui::detail:ui::raised);g.FillEllipse(&dot,mid-17,149,35,35);
    if((!i&&script)||(i==1&&prepared)||(i==2&&generate))
        glyph(mid-17,149,35,35,L"\ue73e",16,current?ui::accentInk:paper);
    else write(mid-17,149,35,35,to_wstring(i+1),18,current?ui::accentInk:paper,true,1);
    write(mid+34,141,x1-mid-48,53,stages[i],18,current||stageHot?paper:muted);
}
const auto litPanel=[&](int x,int y,int width,int height,bool lit,bool hot){
    tone(x,y,width,height,lit?ui::selection:hot?ui::paint::hover:ui::surface,
         lit?ui::raised:bayDark,lit?ui::selectedEdge:hot?ui::edgeHot:softEdge,9);
    if(lit&&height>50)plated(x+2,y+12,3,height-24,ui::paint::focus,0,1.5f);
};
const bool showRoughFeedback=deskRoughFeedbackVisible();
const int guideHeight=(deskGuide==0?233:deskGuide==1?330:deskGuide==2?270:203)+(showRoughFeedback?28:0);
if(!deskFocus){
    deck(left,top,lw,foot-top);
    titleInk(left+15,top+7,lw-30,32,L"Create Your Video",24);
    bodyHelp(left+15,top+37,lw-30,45,L"Make a short film from an idea or script.");
    const wchar_t* labels[]={L"Describe the Scene",L"Script",L"Plan Production",named?L"Scene Previews":L"Preview & Export"};
    const wchar_t* notes[]={L"Start with an idea.",L"Write, import, or generate.",
        L"Cast, shots, and style.",named?L"Review clips before Produce.":L"Review, then export."};
    const wchar_t* icons[]={L"\ue70f",L"\ue8a5",L"\ue81e",L"\ue8b2"};
    for(int i=0;i<4;i++){
        const int yy=top+83+82*i;
        const bool hot=activate(DeskGuide+i,left+12,yy,lw-24,73,!productionLengthEdit);
        litPanel(left+12,yy,lw-24,73,deskGuide==i,hot);
        SolidBrush number(deskGuide==i?ui::accent:ui::raised);g.FillEllipse(&number,left+23,yy+18,36,36);
        write(left+23,yy+18,36,36,to_wstring(i+1),17,deskGuide==i?ui::accentInk:paper,true,1);
        glyph(left+62,yy,37,73,icons[i],27,paper);
        titleInk(left+105,yy+9,lw-122,26,labels[i],17);
        write(left+105,yy+34,lw-121,31,notes[i],13,muted,false,0,true,L"Corbel");
    }
    const int optionsY=top+430;
    if(named){
        chip(DeskPickCast,left+12,optionsY-6,lw-24,38,L"Cast  /  "+deskCastLabel(),idle&&workspaceAssetsReady&&!draftStageWorker.running());
    }
    if(deskGuide>=1){
        chip(DeskReferences,left+12,optionsY+40,lw-24,38,named?L"Project Assets":L"Cast",named||gallery);
        chip(DeskVoices,left+12,optionsY+86,lw-24,38,L"Voices & Dialogue",canEnterWorkspaceTab());
    }
    deck(cx,top,cw,guideHeight);
    SolidBrush counter(ui::accent);g.FillEllipse(&counter,cx+15,top+11,29,29);
    write(cx+15,top+11,29,29,to_wstring(deskGuide+1),16,ui::accentInk,true,1);
    titleInk(cx+58,top+7,cw-157,37,deskVoiceActive()?L"Voices for this script":labels[deskGuide],25);
    write(cx+cw-103,top+8,84,36,L"Step "+to_wstring(deskGuide+1)+L" of 4",14,ui::detail,false,2);
    if(deskGuide==0){
        bodyHelp(cx+16,top+44,cw-32,27,L"Describe a scene. A sentence is enough to start.");
        namespace composer=scene_composer;
        const int composerX=cx+15,composerY=top+67,composerW=cw-30,composerH=104;
        const int actionsY=top+133,actionsH=30,actionX=composerX+13,actionW=142;
        const int modelW=120,modelX=composerX+composerW-modelW-13;
        const int countW=58,countX=modelX-countW-9,noticeX=actionX+actionW+12;
        const bool editorHot=activate(DeskBriefFocus,composerX,composerY,composerW,61);
        plated(composerX,composerY,composerW,composerH,composer::surface,
            editorHot||GetFocus()==deskBrief?composer::focus:composer::edge,24.f);
        placeDeskBrief(composerX+16,composerY+8,composerW-32,53,scale);

        const bool aiAvailable=named?writerAvailable:idle;
        const bool aiHot=activate(DeskSurprise,actionX,actionsY,actionW,actionsH,aiAvailable);
        const bool aiPrimary=aiAvailable&&!deskWriter.running();
        plated(actionX,actionsY,actionW,actionsH,aiPrimary?(aiHot?composer::primaryHot:composer::primary):
            aiHot?composer::hot:composer::control,aiHot?composer::focus:composer::edge,15.f);
        write(actionX+7,actionsY,actionW-14,actionsH,L"Let AI Decide",15,
            aiPrimary?composer::primaryInk:aiAvailable?composer::paper:composer::quiet,true,1);

        const auto& notice=deskDraft().notice;
        const wstring hint=notice.empty()?(named&&castLibrary.members.empty()
            ?L"Add characters in Cast to use the writer.":L""):
            showRoughFeedback&&notice==L"Rough draft kept in the editor."?L"":notice;
        write(noticeX,actionsY,countX-noticeX-8,actionsH,hint,12,composer::quiet,false,0,true);
        write(countX,actionsY,countW,actionsH,to_wstring(GetWindowTextLengthW(deskBrief))+L" / 500",12,composer::quiet,false,2);

        const bool models=canOpenSettings();
        const bool modelHot=activate(DeskComposerModels,modelX,actionsY,modelW,actionsH,models);
        plated(modelX,actionsY,modelW,actionsH,modelHot?composer::hot:composer::control,
            modelHot?composer::focus:composer::edge,15.f);
        write(modelX+10,actionsY,modelW-35,actionsH,L"Model Hub",14,
            models?composer::paper:composer::quiet,true,1);
        glyph(modelX+modelW-28,actionsY,24,actionsH,L"\ue76c",13,composer::quiet);
        const auto& types=deskDraft().types;
        const auto count=types.count();
        write(cx+16,top+176,96,18,L"Scene types",15,paper,true);
        write(cx+114,top+176,cw-232,18,L"Mix any types, or leave all off for Auto.",13,composer::quiet);
        write(cx+cw-111,top+176,95,18,count?to_wstring(count)+L" selected":wstring(L"Auto"),13,paper,true,2);
        constexpr int n=scene_types::optionCount;
        const int bw=(cw-30-(n-1)*8)/n;
        for(int i=0;i<n;++i){
            const int xx=cx+15+i*(bw+8),yy=top+195;
            const bool hot=activate(DeskType+i,xx,yy,bw,30,idle);
            const bool typeChecked=types.selected(i);
            plated(xx,yy,bw,30,typeChecked?ui::selection:hot?composer::hot:composer::control,
                   chromeFocus==DeskType+i?composer::focus:typeChecked?ui::selectedEdge:hot?ui::edgeHot:composer::edge,8);
            plated(xx+9,yy+8,14,14,typeChecked?composer::primary:composer::surface,
                   typeChecked?composer::primary:composer::quiet,3);
            if(typeChecked)glyph(xx+9,yy+8,14,14,L"\ue73e",11,composer::primaryInk);
            write(xx+30,yy,bw-34,30,scene_types::options[i].label,13,idle?paper:composer::quiet,typeChecked);
        }
    }else{
        const int y=top+48;
        if(deskVoiceActive()){
            const bool busy=deskVoiceWorker.running();
            chip(DeskNamedVoiceBack,cx+cw-133,y,116,29,L"Back to script",!busy);
            if(deskVoiceSetup){
                const auto& setup=*deskVoiceSetup;
                write(cx+16,y,cw-145,27,L"Scene setting  /  "+setup.title,14,paper,true);
                plated(cx+15,y+29,cw-30,31,bg,ui::edgeHot,8);
                placeDeskBrief(cx+24,y+34,cw-48,20,scale);
                if(bool(IsWindowEnabled(deskBrief))==busy)EnableWindow(deskBrief,!busy);
                if(!busy)chromeActions.push_back(DeskBriefFocus);
                if(setup.setting.empty()&&GetFocus()!=deskBrief)
                    write(cx+24,y+34,cw-48,20,L"Enter the physical setting for this scene",13,muted);
                const int cell=(cw-40)/2;
                for(size_t i=0;i<setup.actors.size();++i){
                    const auto& castMember=setup.actors[i];const int xx=cx+16+int(i%2)*(cell+8),yy=y+67+int(i/2)*31;
                    const int selectW=cell*55/100;
                    write(xx,yy,cell-selectW-6,27,castMember.name,15,paper,true);
                    chip(DeskNamedPreset+int(i),xx+cell-selectW,yy,selectW,27,castMember.preset.empty()?L"Choose voice":
                         production_desk::creation::wide(castMember.preset),!busy);
                }
                const bool canPrepare=deskVoiceBundle&&!sceneChoice.custom_style&&sceneStyleSelectionNotice.empty();
                if(busy&&!deskVoiceWorker.preparing())
                    chip(DeskNamedVoiceCancel,cx+16,y+163,157,34,L"Cancel voices",true);
                else chip(DeskNamedVoiceGenerate,cx+16,y+163,175,34,busy?L"Working...":deskVoiceBundle?L"Regenerate voices":
                         L"Generate voices",idle&&deskVoiceSettingReady(),!deskVoiceBundle);
                chip(DeskNamedVoicePrepare,cx+200,y+163,150,34,L"Prepare scene",idle&&canPrepare,true);
                const auto notice=deskVoiceBundle&&sceneChoice.custom_style&&!busy?
                    L"Choose a built-in visual style before preparing these recordings.":deskVoiceNotice;
                write(cx+16,y+198,cw-32,31,notice,13,ui::detail,false,0,true);
            }else{
                write(cx+16,y+44,cw-32,30,L"Voice choices didn't load. Your script is still saved.",16,paper,true,0,true);
                write(cx+16,y+86,cw-32,65,deskVoiceNotice,14,muted,false,0,true);
                write(cx+16,y+164,cw-32,42,L"Return to Script to set up automatic previews, or retry manual voice setup.",
                      14,paper,false,0,true);
            }
        }else if(deskGuide==1){
            bodyHelp(cx+16,y,cw-32,22,L"Write, paste, or import a script, or let ODDTAKE draft one.");
            plated(cx+15,y+22,cw-30,54,bg,ui::edgeHot,9);
            placeDeskBrief(cx+25,y+28,cw-50,42,scale);
            chromeActions.push_back(DeskBriefFocus);
            const bool editHasTiming=!deskDraft().voiceCues.empty();
            const int bw=(cw-62)/4;
            chip(deskWriter.running()?int(DeskCancelWriter):int(DeskRunWriter),cx+16,y+82,bw,29,
                 deskWriter.running()?L"Cancel writing":L"Generate script",deskWriter.running()||writerAvailable,!named||deskWriter.running());
            if(currentProject.empty()){
                chip(OpenSavedSessionDraft,cx+16+(bw+10),y+82,2*bw+10,29,L"Open saved draft",idle&&canChoose);
            }else{
                chip(DeskImportScript,cx+16+(bw+10),y+82,bw,29,L"Import script",named&&idle&&workspaceAssetsReady);
                chip(DeskSaveScript,cx+16+2*(bw+10),y+82,bw,29,editHasTiming?L"Save text only":L"Save script",named&&idle&&workspaceAssetsReady&&!deskWriter.running());
            }
            const auto& edit=deskDraft();
            const bool restage=!currentDraft&&edit.generated&&edit.script==edit.generatedText;
            const bool pasted=edit.script.find_first_not_of(L" \r\n\t")!=wstring::npos;
            const bool authored=named&&pasted&&!restage&&!currentDraft;
            const bool rough=authored&&!edit.roughText.empty();
            chip(restage?int(DeskStageGenerated):authored?int(DeskStageAuthored):int(OpenProductionScript),
                 cx+16+3*(bw+10),y+82,bw,29,restage?L"Stage draft":rough?L"Use dialogue only":authored?L"Use my dialogue":L"Review script",
                 restage||authored?idle&&!draftStageWorker.running():idle&&canChoose&&(script||currentProject.empty()));
            size_t badLine=0;
            const auto lines=deskScriptLines(&badLine);
            if(scriptRewritePage<0||scriptRewritePage>=int(lines.size()))scriptRewritePage=0;
            const int listY=y+118;
            cut(cx+15,listY,cw-30);
            write(cx+20,listY+2,120,18,L"DIALOGUE LINES",12,muted,true);
            if(!badLine&&lines.size()>size_t(scriptRewriteRows)){
                write(cx+cw-164,listY+2,90,18,to_wstring(min(lines.size(),size_t(scriptRewritePage+scriptRewriteRows)))+L" of "+to_wstring(lines.size()),12,muted,false,2);
                chip(ScriptRewritePrev,cx+cw-70,listY,27,20,L"<",scriptRewritePage>0);
                chip(ScriptRewriteNext,cx+cw-39,listY,27,20,L">",scriptRewritePage+scriptRewriteRows<int(lines.size()));
            }
            const bool showRewrite=scriptRewrite&&scriptRewrite->project==currentProject&&
                scriptRewrite->source==edit.script&&scriptRewrite->cast==edit.cast;
            if(showRewrite){
                write(cx+20,listY+18,cw-40,16,L"ORIGINAL  /  LINE "+to_wstring(scriptRewrite->line),12,muted,true);
                write(cx+20,listY+34,cw-40,30,scriptRewrite->original,14,muted,false,0,true);
                write(cx+20,listY+66,cw-40,16,L"SUGGESTION",12,ui::detail,true);
                write(cx+20,listY+82,cw-40,32,scriptRewrite->suggestion,15,paper,false,0,true);
                chip(KeepScriptRewrite,cx+16,listY+118,116,24,L"Keep original",true);
                chip(UseScriptRewrite,cx+140,listY+118,143,24,L"Review rewrite",true,true);
            }else if(badLine){
                write(cx+20,listY+24,cw-40,42,L"Check line "+to_wstring(badLine)+L": use Name: words, one line per turn.",13,ui::detail,false,0,true);
            }else if(lines.empty()){
                if(currentDraft&&!productionScriptDraft->castIds.empty()){
                    chip(ScriptOpenStaged,cx+20,listY+32,176,32,L"Open saved lines",idle&&lineEditReady());
                    write(cx+208,listY+32,cw-225,32,productionScriptDraft->title,14,paper,true);
                }else write(cx+20,listY+24,cw-40,42,L"Your numbered dialogue lines appear here after you write or paste a script.",13,muted,false,0,true);
            }else{
                const int rowTop=listY+24,rowH=35,rewriteW=113,rewriteX=cx+cw-18-rewriteW;
                const int editW=92,editX=rewriteX-editW-8;
                const int timeW=103,timeX=named?editX-timeW-8:editX;
                for(int row=0;row<scriptRewriteRows&&size_t(scriptRewritePage+row)<lines.size();++row){
                    const auto i=size_t(scriptRewritePage+row);
                    const int yy=rowTop+row*rowH;
                    cut(cx+15,yy,cw-30);
                    write(cx+20,yy+2,22,31,to_wstring(i+1),13,muted,true);
                    write(cx+44,yy+2,82,31,lines[i].first,14,ui::detail,true);
                    write(cx+130,yy+2,timeX-(cx+130)-12,31,lines[i].second,14,paper);
                    if(named){
                        const auto cue=i<edit.voiceCues.size()?edit.voiceCues[i]:script_voice::VoiceCue{};
                        const auto label=cue.start_ms?script_voice::seconds(*cue.start_ms)+L" s":cue.coverage.empty()?L"Timing":L"Auto •";
                        chip(ScriptTimingBase+row,timeX,yy+4,timeW,26,label,lineEditReady()&&!autoWorker.running());
                    }
                    chip(ScriptEditBase+row,editX,yy+4,editW,26,L"Edit line",lineEditReady());
                    chip(ScriptRewriteBase+row,rewriteX,yy+4,rewriteW,26,L"Rewrite line",
                         idle&&!scriptLineWriter.running()&&!deskWriter.running()&&!draftStageWorker.running());
                }
            }
            const bool sameDraft=staged&&deskCastMatches(*productionScriptDraft)&&deskScriptMatches(*productionScriptDraft,deskDraft().script);
            if(!showRewrite&&staged&&named&&sameDraft&&!productionScriptDraft->voiceCues.empty())
                write(cx+151,listY,cw-320,20,L"Timing saved. Use Auto Produce.",13,ui::detail);
            else if(!showRewrite&&staged&&named&&sameDraft)
                chip(DeskNamedVoices,cx+151,listY-1,190,24,L"Choose voices manually",
                     idle&&!draftStageWorker.running()&&!productionScriptDraft->textChanged);
            else if(!showRewrite&&named&&pasted)
                write(cx+151,listY,cw-320,20,editHasTiming?L"Stage to save voice timing.":L"Stage before choosing voices.",13,muted);
        }else if(deskGuide==2){
            write(cx+16,y,cw-32,44,named?
                (currentDraft?L"Set up previews from your saved script. Imported worksheets below are separate and do not replace it.":
                    L"Set the style and length. To use an imported scene instead of an editable script, pick its worksheet below."):
                L"Switch to a saved project to prepare scenes.",15,paper,false,0,true);
            chip(chosen?int(SceneInputs):int(ProductionStartImport),cx+16,y+58,172,40,chosen?L"Worksheet inputs":L"Import worksheet",named&&idle&&(chosen||importing),!currentDraft);
            chip(chosen?int(PrepareAssets):int(ProductionProjects),cx+198,y+58,172,40,chosen?L"Prepare worksheet":L"Choose project",chosen?idle:canChoose);
            const int safeW=cw-396;
            if(idle&&prepared&&report->visual_style==sceneChoice.visual_style&&!needsCheck)
                chip(CheckVideoReadiness,cx+380,y+58,safeW,40,L"Recheck readiness",true);
            else chip(OpenShotReadiness,cx+380,y+58,safeW,40,L"Review shots",idle&&reviewing);
            const int rowW=cw-32-106;
            for(int j=0;j<3&&productionScroll+j<int(worksheets.size());++j){
                const auto& file=projectAssets[worksheets[productionScroll+j]];
                const int yy=y+107+j*29;
                const bool hot=activate(sceneWorksheetBase+j,cx+16,yy,rowW,25,idle);
                plated(cx+16,yy,rowW,25,&file==chosen?ui::selection:ui::field,hot?ui::detail:rule,5);
                write(cx+24,yy,rowW-16,25,file.name,13,paper);
            }
            if(worksheets.size()>3){
                chip(DeskSceneUp,cx+cw-115,y+108,41,26,L"<",productionScroll>0);
                chip(DeskSceneDown,cx+cw-66,y+108,41,26,L">",productionScroll+3<int(worksheets.size()));
            }
        }else{
            write(cx+16,y,cw-32,48,draftWorkspace?
                L"Play each scene and keep or retake individual clips. Produce combines them only when you're ready.":
                generate?L"Generate new shot candidates. Export requires reviewed moving takes and the locked audio.":chosen?
                L"Review the selected worksheet's shots and recordings.":L"Stage a script or select an imported worksheet first.",15,paper,false,0,true);
            chip(DeskGuide+2,cx+16,y+64,179,38,L"Back to planning",true);
            if(!draftWorkspace){
                if(queue)chip(OpenCreateQueue,cx+206,y+64,139,38,L"View shot queue",true);
                if(prepared)chip(DeskTimingPreview,cx+355,y+64,178,38,currentTimingPreview()?L"Open timing preview":
                    timingWorker.running()?L"Building timing...":L"Make timing preview",idle,true);
                const auto exportAction=finalExportControls();
                chip(RunFinalExport,cx+16,y+107,179,35,exportAction.title,exportAction.enabled,exportAction.primary);
                write(cx+206,y+104,cw-222,45,exportAction.note,13,muted,false,0,true);
            }else if(chosen){
                chip(SceneInputs,cx+206,y+64,180,38,L"Worksheet inputs",idle);
                if(prepared){
                    chip(OpenProductionScript,cx+396,y+64,188,38,L"Worksheet script & audio",idle);
                    chip(DeskTimingPreview,cx+16,y+107,212,34,currentTimingPreview()?L"Open worksheet timing":
                        timingWorker.running()?L"Building timing...":L"Make worksheet timing",idle);
                    const auto exportAction=finalExportControls();
                    if(exportAction.enabled)chip(RunFinalExport,cx+239,y+107,182,34,exportAction.title,true);
                }
            }
        }
        if(deskGuide==1&&!deskVoiceActive()){
            const auto& d=deskDraft();
            if(d.lineChange&&d.needsStagedPreviews&&d.notice==L"Line "+to_wstring(d.lineChange->line)+L" updated."){
                const auto n=to_wstring(d.lineChange->line);
                const auto text=d.lineChange->playable?L"Line "+n+L" updated. Scene "+n+L" preview is out of date.":
                    L"Line "+n+L" updated. Stage the script for a new preview.";
                write(cx+16,top+guideHeight-25,cw-(d.lineChange->playable?187:32),24,text,13,ui::detail,false,0,true);
                if(d.lineChange->playable)
                    chip(ScriptGoChangedScene,cx+cw-166,top+guideHeight-26,150,24,L"Go to scene "+n,
                         !autoWorker.running()&&workspaceAssetsReady);
            }else if(!showRoughFeedback||d.notice!=L"Rough draft kept in the editor.")
                write(cx+16,top+guideHeight-20,cw-32,18,d.notice,13,ui::detail,false,0,true);
        }
    }
    if(showRoughFeedback){
        const int row=top+(deskGuide==0?231:309),buttonW=141;
        cut(cx+16,row,cw+cx-16);
        write(cx+18,row+1,cw-52-buttonW,26,L"Rough draft: "+deskDraft().roughFeedback->title,14,paper,true);
        chip(DeskRoughFeedback,cx+cw-16-buttonW,row+1,buttonW,26,L"Read feedback",true);
    }
}
const int inspector=foot-111,trackEnd=inspector-5,defaultGrip=668+(H-941)*2/3;
const int previewTop=deskFocus?top:top+guideHeight+11;
splitBar.lo=previewTop+107-defaultGrip;splitBar.hi=trackEnd-119-defaultGrip;
splitBar.offset=clamp(splitBar.offset,splitBar.lo,splitBar.hi);
const int splitY=defaultGrip+splitBar.offset;
const int px=deskFocus?left:cx,pw=deskFocus?span:cw,py=deskFocus?foot:splitY;
constexpr DWORD timelineFill=ui::selectedEdge,timelineActive=ui::paint::playhead,clipFill=ui::selection;
const bool playing=productionReviewPlaying;
const int cursor=mixed?deskPosition():0;
const int cueIndex=mixed?deskLine(cursor):0;
const double currentTime=mixed?double(cursor)/sampleRate:playing?progress()*duration:0;
const wstring timeLabel=clockText(currentTime)+L" / "+clockText(duration+.5);
const auto art=[&](Bitmap* image,int xx,int yy,int ww,int hh,int radius,float vertical=.5f){
    if(!image||ww<=0||hh<=0)return;
    const auto state=g.Save();
    const RectF area{float(xx),float(yy),float(ww),float(hh)};
    GraphicsPath clip;ui::rounded(clip,area,float(radius));g.SetClip(&clip,CombineModeIntersect);
    const float iw=float(image->GetWidth()),ih=float(image->GetHeight()),ratio=min(iw/ww,ih/hh);
    g.DrawImage(image,area,(iw-ratio*ww)/2,(ih-ratio*hh)*vertical,ratio*ww,ratio*hh,UnitPixel);
    g.Restore(state);
};
tone(px,previewTop,pw,py-previewTop,bayDark,ui::canvas,softEdge,12);
if(mixed){
    art(still[cues[cueIndex].actor].get(),px+1,previewTop+1,pw-2,py-previewTop-37,11,deskFocus?.5f:.35f);
}else{
    write(px+20,previewTop+6,pw-40,max(30,py-previewTop-48),
        draftWorkspace?(currentDraft?L"Saved script: "+productionScriptDraft->title:pendingDraft?
            L"Edited script (not staged)":L"No scene preview yet"):
            showWorksheetMedia?L"Imported worksheet: "+(prepared?report->title:chosen->name):L"No scene preview yet",18,muted,true,1);
}
const int controls=py-39;
plated(px,controls,pw,38,bg,rule,11);
const bool hasAudio=mixed||(showWorksheetMedia&&prepared);
const bool playHot=activate(PlayProductionReview,px+8,controls,45,38,hasAudio&&!productionLengthEdit);
glyph(px+8,controls,45,38,playing?L"\ue71a":L"\ue768",19,playHot?ui::detail:hasAudio?paper:ui::quiet);
write(px+62,controls,100,38,hasAudio?timeLabel:L"0:00",14,hasAudio?paper:ui::quiet);
const int track=pw-252;
plated(px+158,controls+16,track,7,rule,0,4);
const int elapsed=duration?clamp(int(track*currentTime/duration),0,track):0;
if(elapsed)plated(px+158,controls+16,elapsed,7,timelineFill,0,4);
SolidBrush knob(hasAudio?paper:muted);g.FillEllipse(&knob,px+151+elapsed,controls+12,14,14);
deskScrub=Rect(px+155,controls+6,track+6,25);
if(mixed){
    hit(DeskSeek,deskScrub.X,deskScrub.Y,deskScrub.Width,deskScrub.Height);
    activate(DeskVolume,px+pw-86,controls,40,38);
}
glyph(px+pw-86,controls,40,38,deskMute?L"\ue74f":L"\ue767",19,mixed?paper:ui::quiet);
const bool expand=activate(DeskFullscreen,px+pw-45,controls,40,38,mixed);
glyph(px+pw-45,controls,40,38,deskFocus?L"\ue73f":L"\ue740",18,expand?ui::detail:mixed?paper:ui::quiet);
if(!deskFocus){
    const int lane=cx+106,laneW=cw-118;
    deck(cx,splitY,cw,trackEnd-splitY,9);
    splitBar.grip=Rect(cx,splitY-5,cw,13);
    const bool resizing=hit(DeskDivider,cx,splitY-5,cw,13)||splitBar.dragging;
    plated(cx+cw/2-37,splitY-1,74,5,resizing?ui::detail:ui::edgeHot,0,3);
    glyph(cx+6,splitY+6,18,22,L"\ue8fd",13,ui::detail);
    write(cx+28,splitY+6,70,22,L"Timeline",12,paper,true);
    if(duration)write(cx+94,splitY+6,110,22,timeLabel,12,paper);
    if(mixed){
        const int rightTools=cx+cw-12;
        auto tool=[&](int id,int xx,const wchar_t* sym,bool enabled=true){
            const bool hot=activate(id,xx,splitY+8,24,21,enabled);
            glyph(xx,splitY+8,24,21,sym,14,hot?ui::detail:enabled?paper:ui::quiet);
        };
        tool(DeskPrevious,cx+204,L"\ue7a7",cueIndex>0);
        tool(DeskNext,cx+232,L"\ue7a6",cueIndex+1<int(cues.size()));
        tool(DeskIsolate,cx+272,L"\ue8c6");
        tool(DeskCrop,cx+300,L"\ue7a8");
        tool(DeskCenter,cx+328,L"\ue81d");
        tool(DeskMark,cx+356,deskMark>=0?L"\ue735":L"\ue734");
        tool(DeskLess,rightTools-139,L"\ue738",deskZoom>1);
        plated(rightTools-113,splitY+16,69,5,rule,0,3);
        SolidBrush spot(ui::detail);g.FillEllipse(&spot,rightTools-117+16*(deskZoom-1),splitY+13,11,11);
        tool(DeskMore,rightTools-43,L"\ue710",deskZoom<5);
        tool(DeskFit,rightTools-15,L"\ue9a6");
    }
    const int visible=mixed?int(samples.size())/deskZoom:0;
    const int first=mixed?clamp(cursor-visible/2,0,int(samples.size())-visible):0;
    const int row0=splitY+51,rowH=(trackEnd-row0-3)/3;
    const wchar_t* tracks[]={mixed?L"Stills":L"Video",L"Audio",L"Dialogue"};
    const wchar_t* symbols[]={L"\ue714",L"\ue767",L"\ue8bd"};
    for(int j=0;j<3;++j){
        const int yy=row0+j*rowH;cut(cx+8,yy,cw-16);
        glyph(cx+6,yy,21,rowH,L"\ue7b3",12,muted);
        glyph(cx+28,yy,21,rowH,symbols[j],13,paper);
        write(cx+51,yy,55,rowH,tracks[j],12,paper);
    }
    box(lane,row0,1,trackEnd-row0,rule);
    if(duration){
        const int ticks=min(10,max(1,int(duration/deskZoom)));
        for(int j=0;j<=ticks;++j){
            const int pos=lane+(laneW-12)*j/ticks;
            write(pos-19,splitY+29,39,19,clockText(double(first)/sampleRate+duration*j/(ticks*deskZoom)+.5),11,muted,false,1);
        }
    }
    if(mixed){
        for(int i=0;i<laneW;++i){
            const auto from=first+size_t(visible)*i/laneW,to=first+size_t(visible)*(i+1)/laneW;
            int peak=0;for(auto k=from;k<to;++k)peak=max(peak,abs(int(samples[k])));
            const int level=min((rowH-3)/2,1+peak*rowH/56000);
            box(lane+i,row0+rowH+rowH/2-level,1,2*level,timelineFill);
        }
        for(int j=0;j<int(cues.size());++j){
            const auto& cue=cues[j];
            const auto position=[&](int t){return lane+clamp(int(double(t-first)*laneW/visible),0,laneW);};
            const int xx=position(cue.start),ww=position(cue.end)-xx,yy=row0+rowH*2+2;
            if(ww<=2)continue;
            const bool hot=activate(DeskCue+j,xx,row0,ww,3*rowH);
            art(still[cue.actor].get(),xx,row0+1,ww-1,rowH-2,3);
            plated(xx,yy,ww-1,rowH-4,clipFill,hot||j==cueIndex?timelineActive:ui::edgeHot,5);
            write(xx+6,yy,ww-10,rowH-4,cue.words,11,paper);
        }
        if(deskMark>=first&&deskMark<first+visible)box(lane+int(double(deskMark-first)*laneW/visible),row0-5,1,trackEnd-row0+2,paper);
        const int marker=lane+int(double(cursor-first)*laneW/visible);
        box(marker,row0-5,2,trackEnd-row0+2,timelineFill);SolidBrush pin(timelineActive);g.FillEllipse(&pin,marker-3,row0-8,8,8);
    }
    deck(cx,inspector,cw,111,10);
    const wstring lead=mixed?L"Line "+to_wstring(cueIndex+1)+L" \u2013 "+names[cues[cueIndex].actor]:
        draftWorkspace?(currentDraft?L"Saved script: "+productionScriptDraft->title:pendingDraft?
            L"Working script":L"No shot selected"):
            showWorksheetMedia?L"Imported worksheet: "+(prepared?report->title:chosen->name):L"No shot selected";
    write(cx+20,inspector,cw-182,32,lead,18,paper,true);
    if(mixed){
        wchar_t value[50];swprintf_s(value,L"Duration  %.1f s",double(cues[cueIndex].end-cues[cueIndex].start)/sampleRate);
        write(cx+cw-158,inspector,140,32,value,15,paper,false,2);
    }
    plated(cx+12,inspector+32,cw-24,30,bg,rule,10);
    const wchar_t* panels[]={L"Prompt",L"Animation",L"Camera",L"Audio",L"Effects"};
    const int tabW=(cw-24)/5;
    for(int i=0;i<5;++i){
        const int xx=cx+12+i*tabW;
        const bool hot=activate(DeskTab+i,xx,inspector+32,tabW,30);
        if(i==deskTab||hot)plated(xx,inspector+32,tabW,30,i==deskTab?ui::selection:ui::raised,i==deskTab?ui::selectedEdge:rule,10);
        write(xx,inspector+32,tabW,30,panels[i],15,paper,i==deskTab,1);
    }
    plated(cx+12,inspector+66,cw-24,38,bg,rule,9);
    wstring detail;
    if(!deskTab){
        if(mixed)detail=cues[cueIndex].words;
        else if(currentDraft&&!productionScriptDraft->lines.empty())detail=productionScriptDraft->lines.front();
        else if(pendingDraft)detail=L"These edits are not yet staged for preview.";
        else if(showWorksheetMedia)detail=prepared?L"Worksheet audio is ready to review.":L"Prepare the worksheet to verify its script and voices.";
    }else if(deskTab==1)detail=mixed?L"Speaker stills follow the recorded dialogue.":L"No animation selected.";
    else if(deskTab==2)detail=mixed?L"Fixed framing from the cast stills.":L"No camera direction selected.";
    else if(deskTab==3)detail=mixed?L"Good Company  /  24 kHz dialogue mix":showWorksheetMedia&&prepared?L"Worksheet audio mix":L"No recording selected.";
    else detail=L"No effects assigned.";
    if(!productionProjectNotice.empty())detail=productionProjectNotice;
    if(!productionScriptNotice.empty())detail=productionScriptNotice;
    if(!draftWorkspace){
        if(!productionWorksheetNotice.empty())detail=productionWorksheetNotice;
        if(!sceneNotice.empty())detail=sceneNotice;
        if(report&&!report->issue.empty())detail=report->issue;
        if(checked&&!checked->issue.empty())detail=checked->issue;
    }
    if(!sceneStyleSelectionNotice.empty())detail=sceneStyleSelectionNotice;
    if(showWorksheetMedia&&prepared&&!generate&&!reviewing&&!deskTab&&idle&&sceneNotice.empty())detail=createPrerequisite();
    if(productionCreate.running())detail=productionCreate.event().detail;
    if(thisCreateScene()&&!productionCreateNotice.empty())detail=productionCreateNotice;
    if(!productionLengthStatus.empty())detail=productionLengthStatus;
    if(hover==DeskIsolate)detail=L"Audition only this line";
    if(hover==DeskCrop)detail=L"Zoom to this line";
    if(hover==DeskCenter)detail=L"Go to the start of this line";
    if(hover==DeskMark)detail=deskMark>=0?L"Return to the bookmark and clear it":L"Bookmark this position";
    if(hover==DeskSettings)detail=L"Open desktop settings.";
    if(productionLengthEdit&&productionLengthStatus.empty())detail=L"Enter whole seconds or minutes and seconds (e.g. 2:30).";
    if(deskTab==3){
        if(!musicTimingNotice.empty())detail=musicTimingNotice;
        if(hover==DeskMusicTiming)detail=L"Preview a beat and save a separate WAV in your browser.";
        chip(DeskMusicTiming,cx+cw-169,inspector+69,151,31,L"Music timing",!productionLengthEdit);
    }
    write(cx+24,inspector+67,cw-(deskTab==3?202:72),36,detail,15,paper,false,0,true);
    if(hasAudio&&deskTab==0){
        const bool copyHot=activate(mixed?int(DeskCopy):int(CopyScenePath),cx+cw-48,inspector+69,32,31);
        glyph(cx+cw-48,inspector+69,32,31,L"\ue8c8",16,copyHot?ui::detail:paper);
    }
    deck(rx,top,rw,412);
    glyph(rx+11,top+3,34,45,L"\ue7f8",20,paper);
    titleInk(rx+48,top+3,rw-70,45,named?L"Worksheet output":L"Output",24);
    const int fieldX=rx+rw*38/100;
    const int menus[]={ChooseVisualStyle,ProductionResolution,ProductionFps,ProductionQuality};
    const wchar_t* fields[]={L"Visual style",L"Resolution",L"Frame rate",L"Quality"};
    const wstring options[]={visual_style::label(sceneChoice.visual_style,sceneChoice.custom_style?&*sceneChoice.custom_style:nullptr),
                             resolution,L"24 fps",L"Draft"};
    for(int i=0;i<4;++i){
        const int yy=259+i*40,fw=end-18-fieldX;
        const bool available=!productionLengthEdit&&(i?!productionWorker.running():!sceneWorker.owned_by(currentProject));
        const bool hot=activate(menus[i],fieldX,yy,fw,34,available);
        write(rx+24,yy,fieldX-rx-26,34,fields[i],15,paper);
        tone(fieldX,yy,fw,34,hot?ui::paint::hover:ui::raised,ui::field,hot?ui::selectedEdge:softEdge,7);
        write(fieldX+14,yy,fw-43,34,options[i],15,available?paper:ui::quiet);
        glyph(end-52,yy,30,34,L"\ue70d",13,muted);
    }
    const bool lengthHot=activate(ProductionLength,rx+12,431,rw-24,52,!productionWorker.running()&&!productionLengthEdit);
    tone(rx+12,431,rw-24,52,ui::raised,ui::field,lengthHot?ui::selectedEdge:softEdge,8);
    if(productionLengthEdit){
        productionLengthEditor.place(rx+24,445,rw-206,scale);
        chip(ApplyProductionLength,end-166,438,67,37,L"Set",true,true);
        chip(CancelProductionLength,end-93,438,74,37,L"Cancel",true);
    }else{
        glyph(rx+19,431,30,52,L"\ue823",19,paper);write(rx+56,431,78,52,L"Length",17,paper);
        write(rx+122,431,rw-146,52,duration>0?durationText+(productionTarget?L"  /  "+length+L" target":L""):length,16,paper,true,2);
    }
    const int nextId=named?int(DeskContinueProduction):nextAction;
    const bool nextEnabled=named?guided.available():
        idle&&(generate||needsPreparation||needsCheck||needsReview||deskGuide!=3);
    const bool genHot=activate(nextId,rx+12,494,rw-24,52,nextEnabled);
    plated(rx+12,494,rw-24,52,nextEnabled?(genHot?ui::paint::primaryHot:ui::accent):ui::surface,
           nextEnabled?(chromeFocus==nextId?ui::paint::focus:ui::selectedEdge):softEdge,10);
    if(nextEnabled)glyph(rx+27,494,35,52,L"\ue945",19,ui::generateInk);
    const wstring genTitle=named?guided.title:productionCreate.running()?L"Generating...":sceneWorker.running()?L"Preparing...":
        productionWorker.running()?L"Checking...":needsPreparation?L"Prepare scene":
        needsCheck?L"Check readiness":needsReview?L"Review shots":generate?L"Generate candidates":L"Preview & Export";
    write(rx+69,494,rw-125,52,genTitle,genTitle.size()>15?17.f:21.f,
          nextEnabled?ui::generateInk:ui::quiet,true,1);
    if(named){
        write(rx+18,552,rw-36,61,guided.help,14,paper,false,0,true);
    }else{
    const bool renderHot=activate(OpenCreateQueue,rx+12,555,rw-24,53,queue&&!productionLengthEdit);
    plated(rx+12,555,rw-24,53,renderHot?ui::raised:ui::field,renderHot?ui::detail:ui::edgeHot,9);
    // Center one visual group rather than centering the label under the icon.
    const wchar_t* queueTitle=L"Shot queue";
    constexpr int queueIcon=22,queueGap=12;
    Font queueFont(L"Segoe UI",21.f,FontStyleBold,UnitPixel);
    StringFormat queueFormat(StringFormat::GenericTypographic());
    queueFormat.SetFormatFlags(StringFormatFlagsLineLimit|StringFormatFlagsNoWrap);
    RectF queueBounds;
    const auto measuredOk=g.MeasureString(queueTitle,-1,&queueFont,PointF(0.f,0.f),&queueFormat,&queueBounds)==Ok;
    const int queueTextW=min(max(1,rw-48-queueIcon-queueGap),measuredOk?int(ceil(queueBounds.Width))+3:118);
    const int queueX=rx+(rw-queueIcon-queueGap-queueTextW)/2;
    const auto queueInk=queue?paper:ui::quiet;
    glyph(queueX,555,queueIcon,53,L"\ue8b2",queueIcon,queueInk);
    write(queueX+queueIcon+queueGap,555,queueTextW,53,queueTitle,21,queueInk,true);
    }
    deck(rx,634,rw,foot-634);
    glyph(rx+13,634,32,49,L"\ue916",19,paper);titleInk(rx+48,634,rw-180,49,L"Status",23);
    const wstring phase=deskWriter.running()?L"Writing":productionCreate.running()?L"Generating":sceneWorker.running()?L"Preparing":
        productionWorker.running()?L"Checking":draftWorkspace?(currentDraft?L"Script saved":pendingDraft?L"Edited draft":L"No script"):
        generate?L"Ready":gallery?L"Reference":needsPreparation?L"Needs preparation":!script?L"No script":L"Draft";
    if(generate&&!draftWorkspace){
        plated(end-101,646,84,25,ui::selection,ui::selectedEdge,12);
        write(end-100,645,82,27,L"Ready",14,ui::ink,true,1);
    }else write(end-158,634,139,49,phase,14,muted,true,2);
    const wchar_t* statusNames[]={L"Script",L"Scenes & Shots",L"Assets & Voices",named?L"Worksheet delivery":L"Output Settings"};
    const wstring states[]={draftWorkspace?(currentDraft?L"Saved":pendingDraft?L"Not staged":L"Missing"):
        mixed?L"Recorded":prepared?L"Prepared":chosen?L"Not prepared":L"Missing",
        draftWorkspace?(chosen?L"Worksheet separate":L"\u2014"):
        prepared?to_wstring(report->shots)+L" shots":chosen?L"Worksheet":mixed?L"Stills":L"\u2014",
        draftWorkspace?(deskVoiceActive()&&!deskVoiceSetup?L"Voice choices unavailable":L"Not checked"):
        mixed?L"Mix loaded":generate?L"Checked":prepared?L"Prepared":L"Unchecked",
        production_desk::delivery::buttonText(productionOutput.deliverySize,size.width,size.height)};
    const bool complete[]={draftWorkspace?currentDraft:script,!draftWorkspace&&prepared,!draftWorkspace&&(mixed||generate),true};
    for(int i=0;i<4;++i){
        const int yy=686+36*i;cut(rx+15,yy,rw-30);
        const bool hot=i==3&&activate(ProductionDelivery,rx+15,yy,rw-30,37,!productionWorker.running()&&!productionLengthEdit);
        glyph(rx+16,yy,30,37,complete[i]?L"\ue930":L"\uecca",18,complete[i]?ui::detail:ui::quiet);
        write(rx+59,yy,140,37,statusNames[i],15,paper);
        write(rx+191,yy,rw-209,37,states[i],14,hot?ui::detail:paper,false,2);
    }
}
