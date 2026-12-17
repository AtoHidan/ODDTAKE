#pragma once

// Compiled only by tests/run_voice_delivery.cmd. Uses the real window,
// Win32 slider messages, Generate button, request writer and result poller.
template<class Click>
int checkVoiceDelivery(Click click){
    using voice::delivery::Values;
    namespace preset=voice::line_presets;
    const auto evidence=voice::environment(L"ODDTAKE_DELIVERY_PROOF");
    const auto root=voice::environment(L"ODDTAKE_PROJECTS_DIR");
    const auto spy=voice::environment(L"ODDTAKE_VOICE_DESIGNER");
    if(!evidence.is_absolute()||!root.is_absolute()||root.parent_path()!=evidence||
       !spy.is_absolute()||spy.filename()!=L"voice-delivery-spy.exe"||!projectIndex.entries.empty())return 121;

    click(BeginProject);SetWindowTextW(voiceName,L"Delivery Control Test");
    click(SaveProject);click(NewCharacter);SetWindowTextW(voiceName,L"Test character");
    click(CreateCharacter);
    if(!designer||!engineReady||!hasActor()||!voiceDelivery.track(3)||voiceDelivery.values()!=Values{}||
       voiceLine.value()!=preset::Choice{}||!IsWindowVisible(voiceLine.pick(preset::cueId))||
       IsWindowVisible(voiceLine.pick(preset::intensityId)))return 122;
    const std::wstring original=L"Original warm voice with clear consonants.";
    const std::wstring words=L"These are the audition words.";
    SetWindowTextW(voicePrompt,original.c_str());SetWindowTextW(voiceTranscript,words.c_str());
    SetWindowTextW(voiceName,L"Test audition");

    auto set=[&](size_t index,int delta){
        const auto bar=voiceDelivery.track(index);
        SendMessageW(bar,WM_KEYDOWN,delta>0?VK_RIGHT:VK_LEFT,0);
        UpdateWindow(window);
    };
    unsigned calls=0;
    auto generate=[&](const std::wstring& expected){
        click(GenerateVoice);
        if(!provider.running())return false;
        const auto limit=GetTickCount64()+4000;
        while(provider.running()&&GetTickCount64()<limit){
            Sleep(15);SendMessageW(window,WM_TIMER,2,0);
        }
        UpdateWindow(window);
        try{
            const auto sent=voice::readJson(evidence/(L"request-"+std::to_wstring(++calls)+L".json"));
            return !provider.running()&&draftDesigned&&!draftSamples.empty()&&
                sent.Size()==4&&sent.GetNamedNumber(L"version")==1&&
                std::wstring(sent.GetNamedString(L"character_id"))==actorKey(actor)&&
                std::wstring(sent.GetNamedString(L"description"))==expected&&
                std::wstring(sent.GetNamedString(L"audition_text"))==words&&editorText(voicePrompt)==original;
        }catch(...){return false;}
    };
    if(!generate(original))return 123;

    const std::array expected{
        L"Speak with a gentler touch, without whispering.",L"Use a little more chest resonance.",
        L"Take the words slightly more slowly.",L"Keep the voicing a little steadier, with natural inflection."
    };
    for(size_t i=0;i<expected.size();++i){
        voiceDelivery.reset();set(i,i==2?-1:1);
        Values targeted{};targeted[i]=i==2?-1:1;
        if(voiceDelivery.values()!=targeted||!generate(original+L" For this audition: "+expected[i]))return 124+int(i);
    }

    // Use real trackbar drag in addition to arrow input.
    voiceDelivery.reset();
    const auto soft=voiceDelivery.track(0);
    RECT thumb{},channel{};
    SendMessageW(soft,TBM_GETTHUMBRECT,0,reinterpret_cast<LPARAM>(&thumb));
    SendMessageW(soft,TBM_GETCHANNELRECT,0,reinterpret_cast<LPARAM>(&channel));
    const auto gripY=(thumb.top+thumb.bottom)/2;
    SendMessageW(soft,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM((thumb.left+thumb.right)/2,gripY));
    SendMessageW(soft,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(channel.right+20,gripY));
    SendMessageW(soft,WM_LBUTTONUP,0,MAKELPARAM(channel.right+20,gripY));
    if(voiceDelivery.values()!=Values{2,0,0,0})return 128;
    set(1,1);set(2,-1);set(3,1);
    const auto combined=original+L" For this audition: Speak gently with soft vocal edges, but stay clearly voiced. "+
        expected[1]+L" "+expected[2]+L" "+expected[3];
    if(voiceDelivery.values()!=Values{2,1,-1,1}||!generate(combined))return 129;

    // 400 two-byte UTF-8 characters are valid alone, but can't fit any suffix.
    const std::wstring oversizedWithDirections(400,L'\u00E9');
    const auto existingDraft=draftPath;
    SetWindowTextW(voicePrompt,oversizedWithDirections.c_str());click(GenerateVoice);
    if(provider.running()||draftPath!=existingDraft||!draftDesigned||
       voiceStatus.find(L"800 UTF-8 bytes")==std::wstring::npos)return 130;
    SetWindowTextW(voicePrompt,original.c_str());

    set(3,1);click(SaveVoice);
    if(!voices.character(actorKey(actor)).profiles.empty()||draftPath!=existingDraft||
       voiceStatus.find(L"changed")==std::wstring::npos)return 131;
    set(3,-1);
    const auto originalDefault=voices.character(actorKey(actor)).defaultId;
    click(SaveVoice);
    const auto& record=voices.character(actorKey(actor));
    if(record.profiles.size()!=1||record.profiles[0].description!=combined||record.defaultId!=originalDefault||
       voices.active(actorKey(actor))||editorText(voicePrompt)!=original)return 132;

    set(2,1);click(ShowProjects);
    if(!guardProjects||projectsPane)return 133;
    click(KeepDraft);
    if(guardProjects||voiceDelivery.values()!=Values{2,1,0,1})return 134;
    click(CloseVoice);click(OpenVoice);
    if(voiceDelivery.values()!=Values{}||!editorText(voicePrompt).empty()||
       fs::exists(evidence/(L"request-"+std::to_wstring(calls+1)+L".json")))return 135;

    SetWindowTextW(voicePrompt,original.c_str());SetWindowTextW(voiceTranscript,words.c_str());
    SetWindowTextW(voiceName,L"Another audition");
    auto choose=[&](int id,int value){
        const auto h=voiceLine.pick(id);
        SendMessageW(h,CB_SETCURSEL,WPARAM(value),0);
        SendMessageW(window,WM_COMMAND,MAKEWPARAM(id,CBN_SELCHANGE),LPARAM(h));
        UpdateWindow(window);
    };
    constexpr std::array<std::wstring_view,13> keys{L"neutral",L"whisper",L"scream",L"sceptical",L"scared",
        L"deadpan",L"awkward",L"nervous",L"annoyed",L"relieved",L"excited",L"sincere",L"confused"};
    constexpr std::array<std::wstring_view,13> meanings{L"",L"Actually whisper",L"projected shout",L"Question the claim",
        L"Let fear",L"Play it straight",L"socially uncomfortable",L"mild nerves",L"irritation",L"tension drop",
        L"energized",L"without sarcasm",L"genuinely puzzled"};
    if(preset::canonical.size()!=keys.size()||
       SendMessageW(voiceLine.pick(preset::cueId),CB_GETCOUNT,0,0)!=preset::optionCount)return 210;
    for(int i=0;i<int(keys.size());++i){
        choose(preset::cueId,i);
        const auto expectedTake=preset::append(original,{i,preset::natural});
        if(preset::option(i).id!=keys[size_t(i)]||
           preset::option(i).direction.find(meanings[size_t(i)])==std::wstring_view::npos||
           voiceLine.value()!=preset::Choice{i,preset::natural}||
           bool(IsWindowVisible(voiceLine.pick(preset::intensityId)))==!i||!generate(expectedTake))return 211+i;
    }
    for(int i=int(keys.size());i<preset::optionCount;++i){
        choose(preset::cueId,i);
        if(!generate(preset::append(original,{i,preset::natural})))return 224+i-int(keys.size());
    }

    // Opposing softness says "stay clearly voiced"; a whisper remains the
    // last explicit line instruction. Neither instruction enters the transcript.
    choose(preset::cueId,1);
    choose(preset::intensityId,2);
    SendMessageW(soft,TBM_SETPOS,TRUE,2);
    SendMessageW(window,WM_HSCROLL,MAKEWPARAM(TB_THUMBPOSITION,2),LPARAM(soft));
    const auto full=preset::append(voice::delivery::description(original,voiceDelivery.values()),{1,2});
    const auto earlier=full.find(L"stay clearly voiced");
    const auto priority=full.find(L"Line delivery overrides conflicting wording");
    const auto later=full.find(L"Actually whisper");
    if(earlier==std::wstring::npos||priority<=earlier||later<=priority||
       full.find(L"unmistakable")==std::wstring::npos||!generate(full)){
        std::ofstream extra(evidence/L"preset-conflict.txt");
        extra<<winrt::to_string(full)<<"\nPreset "<<voiceLine.value().cue<<", intensity "<<voiceLine.value().intensity<<
            ", softness "<<voiceDelivery.values()[0]<<", calls "<<calls<<"\n";
        return 227;
    }

    const auto protectedDraft=draftPath;
    const auto before=voices.character(actorKey(actor)).profiles.size();
    choose(preset::intensityId,0);
    if(provider.running()||voiceStatus.find(L"changed")==std::wstring::npos||draftPath!=protectedDraft)return 228;
    click(SaveVoice);
    if(voices.character(actorKey(actor)).profiles.size()!=before||draftPath!=protectedDraft)return 229;
    SendMessageW(soft,TBM_SETPOS,TRUE,0);
    SendMessageW(window,WM_HSCROLL,MAKEWPARAM(TB_THUMBPOSITION,0),LPARAM(soft));
    const std::wstring almostFull(386,L'é');
    SetWindowTextW(voicePrompt,almostFull.c_str());click(GenerateVoice);
    if(provider.running()||draftPath!=protectedDraft||voiceStatus.find(L"800 UTF-8 bytes")==std::wstring::npos)return 230;
    choose(preset::cueId,5);
    if(voiceLine.value()!=preset::Choice{5,preset::natural})return 231;
    choose(preset::cueId,0);
    if(voiceLine.value()!=preset::Choice{}||IsWindowVisible(voiceLine.pick(preset::intensityId)))return 232;
    if(provider.running()||device||voicePreview.running()||voices.active(actorKey(actor))||
       fs::exists(evidence/(L"request-"+std::to_wstring(calls+1)+L".json")))return 233;
    SetWindowTextW(voicePrompt,original.c_str());SetWindowTextW(voiceTranscript,words.c_str());
    choose(preset::cueId,1);
    std::ofstream proof(evidence/L"voice-delivery-check.txt");
    proof<<"Native Cast Voice Designer: neutral and four independent requests, real slider drag, combined requests, UTF-8 budget,\n"
         <<"stale-draft refusal, explicit save without default switch, edit guard, and neutral reopen.\n"
         <<"13 engine line cues + 3 audition extras, intensity, priority, untouched spoken text and budget refusal; "<<calls<<" spy jobs; no synthesis.\n";
    return proof?0:136;
}
