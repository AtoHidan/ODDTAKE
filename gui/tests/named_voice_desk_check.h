#if defined(ODDTAKE_TEST_PRODUCTION_START)
template<class Click,class Capture>
int checkNamedVoiceDesk(Click click,Capture capture){
    if(voice::environment(L"ODDTAKE_NAMED_VOICE_PROOF").empty())return 0;
    const auto refresh=[](){InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);};
    const auto has=[](int id){return std::any_of(hits.begin(),hits.end(),[&](const auto& hit){return hit.id==id;});};
    const auto wait=[&](UINT timer,auto pending){
        const auto limit=GetTickCount64()+10000;
        while(pending()&&GetTickCount64()<limit){Sleep(20);SendMessageW(window,WM_TIMER,timer,0);}
        refresh();return !pending();
    };
    const auto previous=currentProject;
    try{
        projectIndex.create(L"Named Voice Fixture");
        activateProject(projectIndex.active);showProduction();
        const bool builtin=GetEnvironmentVariableW(L"ODDTAKE_BUILTIN_AUTHORED_VOICE_PROOF",nullptr,0)!=0;
        cast::Member a,b;
        const auto refs=voice::environment(L"ODDTAKE_PROJECT_ROOT")/L"runs"/L"gallery-rebuild";
        if(builtin){
            const oddtake::assets::detail::Project project(projectFolder);
            cast::pending_builtin::stage(project,voice::ids[0],refs/L"leon.png");
            cast::pending_builtin::stage(project,voice::ids[1],refs/L"mara.png");
            a=castLibrary.activateBuiltin(project,voice::ids[0]);b=castLibrary.activateBuiltin(project,voice::ids[1]);
            refresh();click(DeskGuide+1);
            productionStartTestMenu=[](int id,HMENU)->UINT{return id==DeskPickCast?1u:0u;};
            click(DeskPickCast);
            productionStartTestMenu=[](int id,HMENU)->UINT{return id==DeskPickCast?2u:0u;};
            click(DeskPickCast);
            productionStartTestMenu=nullptr;
            const auto dialogue=L"**Leon:** The battery must be dead.\r\n**Mara:** Try the meter before replacing it.\r\n"
                                L"**Leon:** The needle holds at the mark.\r\n**Mara:** Then clean the clip, not the battery.";
            SendMessageW(deskBrief,EM_SETSEL,0,-1);
            SendMessageW(deskBrief,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(dialogue));
            refresh();click(DeskStageAuthored);
            if(!wait(8,[&]{return draftStageWorker.running();})||!productionScriptDraft||
               !productionScriptDraft->authored||productionScriptDraft->castIds!=vector<wstring>{a.id,b.id}||
               deskDraft().script!=dialogue||!has(DeskNamedVoices))return 481;
        }else{
        a=castLibrary.create(L"Inez",{});
        b=castLibrary.create(L"Owen",{});
        auto draft=R"({
          "version":2,"status":"draft","approved":false,"title":"The Broken Beacon","issues":[],
          "project_id":"PROJECT","cast":[{"id":"ACTOR_A","name":"Inez","role":"lead"},{"id":"ACTOR_B","name":"Owen","role":"counterpart"}],
          "turns":[{"speaker":"Inez","speaker_id":"ACTOR_A","say":"The battery must be dead."},
                   {"speaker":"Owen","speaker_id":"ACTOR_B","say":"Try the meter before replacing it."},
                   {"speaker":"Inez","speaker_id":"ACTOR_A","say":"The needle holds at the mark."},
                   {"speaker":"Owen","speaker_id":"ACTOR_B","say":"Then clean the clip, not the battery."}],
          "words":25,"estimated_seconds":4.05,
          "shots":[
             {"framing":"two_shot","before_turn":1,"hold_seconds":0.5,"action":"Set the meter on the workbench.","subjects":["Inez","Owen"],"subject_ids":["ACTOR_A","ACTOR_B"]},
             {"framing":"evidence_insert","before_turn":3,"hold_seconds":0.5,"action":"The meter needle holds at the mark."},
             {"framing":"return_to_two_shot","at_turn":3,"subjects":["Inez","Owen"],"subject_ids":["ACTOR_A","ACTOR_B"]},
             {"framing":"listener_reaction","after_turn":4,"hold_seconds":0.75,"action":"Inez puts the new battery away.","subjects":["Inez"],"subject_ids":["ACTOR_A"]}],
          "estimated_timing":{"basis":"text-only","version":1,"estimated_duration_ms":4050,"estimated_trailing_hold_ms":750,"turns":[
             {"turn_index":1,"estimated_start_ms":500,"estimated_end_ms":1000,"estimated_pause_before_ms":500,"pause_reasons":["opening"]},
             {"turn_index":2,"estimated_start_ms":1100,"estimated_end_ms":1600,"estimated_pause_before_ms":100,"pause_reasons":["turn"]},
             {"turn_index":3,"estimated_start_ms":2200,"estimated_end_ms":2700,"estimated_pause_before_ms":600,"pause_reasons":["turn","evidence-insert"]},
             {"turn_index":4,"estimated_start_ms":2800,"estimated_end_ms":3300,"estimated_pause_before_ms":100,"pause_reasons":["turn"]}]}
        })"s;
        for(const auto& [placeholder,v]:{std::pair{"PROJECT",currentProject},std::pair{"ACTOR_A",a.id},std::pair{"ACTOR_B",b.id}}){
            const auto value=winrt::to_string(winrt::hstring(v));
            for(size_t offset=0;(offset=draft.find(placeholder,offset))!=string::npos;offset+=value.size())
                draft.replace(offset,strlen(placeholder),value);
        }
        const auto source=fs::current_path()/L"named-voice-original-writer-fixture.json";
        {ofstream output(source,std::ios::binary);output<<draft;}
        const auto result=production_draft_stage::stage({projectFolder,currentProject,projectName},{source,{}});
        if(!result.ready())return 482;
        refreshProductionScript();refresh();click(DeskGuide+1);
        }
        click(DeskNamedVoices);
        if(!deskVoiceActive()||!deskVoiceSetup||deskVoiceSetup->actors.size()!=2||deskVoiceSetup->actors[0].id!=a.id||
           deskVoiceSetup->actors[1].id!=b.id||!deskVoiceSetup->actors[0].preset.empty()||
           !deskVoiceSetup->actors[1].preset.empty()||deskVoiceSettingReady()||has(DeskNamedVoiceGenerate)||has(DeskNamedVoicePrepare)){
            wofstream(L"named-voice-ui-error.txt")<<deskGuide<<L" mode="<<deskVoiceActive()<<L" setup="<<bool(deskVoiceSetup)
                <<L" staged="<<bool(productionScriptDraft)<<L" status="<<deskVoiceNotice;return 483;
        }
        if(!builtin&&!capture(L"named-voices-unassigned-900.png",900,630))return 484;
        refresh();SendMessageW(deskBrief,EM_SETSEL,0,-1);
        SendMessageW(deskBrief,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(L"Lighthouse instrument bench at dusk"));
        refresh();
        // Click the actual private app hit targets. Only the menu selection is
        // injected; the ordinary app action, setup and process adapter run.
        productionStartTestMenu=[](int id,HMENU)->UINT{return id==DeskNamedPreset?1u:2u;};
        click(DeskNamedPreset);
        if(has(DeskNamedVoiceGenerate)||!deskVoiceSetup||deskVoiceSetup->actors[0].preset!="Voice1")return 485;
        click(DeskNamedPreset+1);
        productionStartTestMenu=nullptr;
        if(!has(DeskNamedVoiceGenerate)||has(DeskNamedVoicePrepare)||
           (!builtin&&!capture(L"named-voices-selected-1440.png",1440,900))){
            wofstream(L"named-voice-ui-error.txt")<<deskVoiceSetup->setting<<L" "
                <<production_desk::creation::wide(deskVoiceSetup->actors[0].preset)<<L" "
                <<production_desk::creation::wide(deskVoiceSetup->actors[1].preset);return 486;
        }
        refresh();click(DeskNamedVoiceGenerate);
        if(!wait(13,[&]{return deskVoiceWorker.running();})||!deskVoiceBundle||selectedSceneReport()||
           !has(DeskNamedVoicePrepare)){
            wofstream(L"named-voice-ui-error.txt")<<deskVoiceNotice;return 487;
        }
        const auto sealed=*deskVoiceBundle;
        click(DeskNamedVoicePrepare);
        if(!wait(13,[&]{return deskVoiceWorker.running();})||!selectedSceneReport()||
           !selectedSceneReport()->ready()||selectedSceneReport()->samples!=sealed.samples||deskGuide!=3||
           productionCreate.running()||!has(DeskTimingPreview)){
            wofstream(L"named-voice-ui-error.txt")<<deskVoiceNotice;return 488;
        }
        if(builtin){
            namespace assets=oddtake::assets::detail;
            namespace recordings=oddtake::scene_preparation::recordings;
            const auto folder=projectFolder/L"turn-recordings"/sealed.id;
            const auto receiptFile=assets::read_file(folder/recordings::receipt_name,true);
            if(assets::digest(receiptFile,assets::length(receiptFile))!=sealed.hash)return 492;
            const auto receipt=assets::json(receiptFile,256*1024,"Invalid fixture voice bundle.");
            if(receipt.GetNamedString(L"draft_id")!=productionScriptDraft->directory.filename().native()||
               receipt.GetNamedString(L"project_id")!=currentProject||receipt.GetNamedBoolean(L"approved",true)||
               receipt.GetNamedBoolean(L"ready",true)||receipt.GetNamedBoolean(L"speaker_and_words_audibly_verified",true))return 493;
            const auto binds=assets::read_file(folder/L"turn-bindings.json",true);
            if(assets::widen_ascii(assets::digest(binds,assets::length(binds)))!=receipt.GetNamedString(L"bindings_sha256"))return 494;
            const auto binding=assets::json(binds,256*1024,"Invalid fixture bindings.");
            const auto turns=binding.GetNamedArray(L"turns");
            const auto& script=productionScriptDraft->lines;
            if(turns.Size()!=4||script.size()!=4||binding.GetNamedArray(L"silent_beats").Size()!=0||
               binding.GetNamedObject(L"scene").HasKey(L"visual_reveal"))return 495;
            const auto presets=binding.GetNamedObject(L"voice_generation").GetNamedObject(L"voices");
            if(presets.GetNamedObject(a.id).GetNamedString(L"preset")!=L"Voice1"||
               presets.GetNamedObject(b.id).GetNamedString(L"preset")!=L"Voice2")return 496;
            for(uint32_t i=0;i<turns.Size();++i){
                const auto row=turns.GetObjectAt(i);
                const auto one=assets::read_file(folder/(L"turn-"+std::to_wstring(i+1)+L".wav"),true);
                if(row.GetNamedNumber(L"turn_index")!=i+1||row.GetNamedString(L"speaker")!=(i%2?b.id:a.id)||
                   std::wstring(row.GetNamedString(L"transcript"))!=script[i].substr(script[i].find(L": ")+2)||
                   assets::widen_ascii(assets::digest(one,assets::length(one)))!=row.GetNamedString(L"recording_sha256"))return 497;
            }
            const auto prepared=scene_ui::package_folder(projectFolder,*selectedSceneReport());
            const auto proofFile=assets::read_file(prepared/L"provenance.json",true);
            const auto proofHash=assets::digest(proofFile,assets::length(proofFile));
            if(proofHash!=selectedSceneReport()->receiptHash||device||productionCreate.running()||
               timingWorker.running()||fs::exists(projectFolder/L"production-jobs")||
               !fs::exists(prepared/L"review.wav"))return 498;
            const auto plan=assets::json(assets::read_file(prepared/L"scene-plan.json",true),256*1024,"Invalid fixture scene.");
            const auto preparedCues=plan.GetNamedArray(L"dialogue");
            if(preparedCues.Size()!=4)return 499;
            for(uint32_t i=0;i<preparedCues.Size();++i)
                if(preparedCues.GetObjectAt(i).GetNamedString(L"words")!=std::wstring_view(script[i]).substr(script[i].find(L": ")+2))return 499;
            ofstream proof("named-voice-built-in-prepare-verified.txt");
            proof<<"Activated Leon/Mara authored lines used explicit Voice1/Voice2. Exact project, draft, transcript, UUID, binding and per-turn synthetic WAV hashes verified through native Prepare. No model, playback, timing video, GPU render or approval.\n";
            proof<<sealed.hash<<"\n"<<proofHash<<"\n";
            return proof?0:499;
        }
        click(DeskTimingPreview);
        if(!wait(11,[&]{return timingWorker.running();})||!currentTimingPreview()||
           !capture(L"named-voices-timing-mp4-1440.png",1440,900))return 489;
        if(device||productionCreate.running()||fs::exists(projectFolder/L"production-jobs"))return 490;
        {
            ofstream proof("named-voice-ui-verified.txt");
            proof<<"Named cast chosen explicitly. Provider is CPU test tones, not real voices. Native Prepare and timing preview passed. No final video.\n";
            proof<<timingResult->media.string()<<"\n"<<timingResult->hash<<"\n";
        }
        if(!previous.empty()){activateProject(previous);projectIndex.select(previous);showProjects();}
        return 0;
    }catch(const std::exception& e){ofstream("named-voice-ui-error.txt")<<e.what();return 491;}
     catch(const winrt::hresult_error& e){wofstream(L"named-voice-ui-error.txt")<<std::wstring(e.message());return 491;}
}
#endif
