// Only included in the test build, after the Cast/Voice Designer UI.
bool isolatedVoiceSourceStore(){
    const auto proof=voice::environment(L"ODDTAKE_VOICE_SOURCE_PROOF");
    if(!proof.is_absolute()||!fs::is_directory(proof))return false;
    for(const auto* name:{L"ODDTAKE_PROJECTS_DIR",L"ODDTAKE_VOICE_PROFILE_DIR",L"ODDTAKE_CAST_DIR"}){
        const auto place=voice::environment(name);
        if(place.parent_path()!=proof||fs::exists(place))return false;
    }
    return true;
}

int checkVoiceSource(const auto& click){
    const auto external=voice::environment(L"ODDTAKE_VOICE_SOURCE_WAV");
    if(!external.is_absolute()||!fs::is_regular_file(external))return 141;
    const auto externalPcm=gallery::readPcm(external);
    auto bytes=[](const fs::path& path){
        ifstream f(path,ios::binary);
        return string(istreambuf_iterator<char>(f),{});
    };
    const auto original=bytes(external);
    auto repaint=[](){InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);};
    auto hitExists=[](int id){return any_of(hits.begin(),hits.end(),[&](const Hit& hit){return hit.id==id;});};
    auto idle=[](){return !provider.running()&&!device&&!voicePreview.running();};
    if(currentProject!=projects::legacy||actor!=0||line()<0)return 142;
    const auto cue=cues[line()];
    const vector<short> expected(samples.begin()+cue.start,samples.begin()+cue.end);
    click(OpenVoice);
    SetWindowTextW(voiceName,L"");SetWindowTextW(voicePrompt,L"");SetWindowTextW(voiceTranscript,L"");
    repaint();
    if(!designer||engineReady||!hitExists(LoadTestVoice)||!hitExists(PlayDraft)||hitExists(UseSavedDescription))return 143;
    click(LoadTestVoice);
    if(draftSamples!=expected||!draftPath.empty()||readOnlyVoiceName!=L"Leon / Established"||
        !hitExists(PlayDraft)||hitExists(SaveVoice)||!idle()||!editorText(voicePrompt).empty()||
        !editorText(voiceTranscript).empty()||!editorText(voiceName).empty())return 144;

    // Populate only the explicit fresh smoke store from the caller's existing WAV.
    const auto profile=voices.save(actorKey(actor),L"Read-only test source",L"Saved fictional direction",
                                   external,false,L"Fixture words.");
    const auto store=voice::storePath()/L"profiles.json";
    const auto copied=voices.audition(actorKey(actor),profile);
    const auto unassignedMeta=bytes(store);
    repaint();click(VoiceNext);click(LoadTestVoice);
    if(!selectedVoice()||draftSamples!=expected||!draftPath.empty()||!idle()||voices.active(0)||
        !hitExists(UseSavedDescription)||!editorText(voicePrompt).empty()||bytes(store)!=unassignedMeta)return 145;
    click(UseSavedDescription);
    if(editorText(voicePrompt)!=profile.description||!editorText(voiceTranscript).empty()||
       !editorText(voiceName).empty()||draftSamples!=expected||!idle()||voices.active(0)||
       bytes(store)!=unassignedMeta||bytes(copied)!=original||hitExists(SaveVoice))return 146;
    click(SetVoice); // Only this explicit action may switch the preview default.
    const auto assignedMeta=bytes(store);
    if(!voices.active(0)||voices.active(0)->id!=profile.id||assignedMeta==unassignedMeta)return 147;
    click(VoicePrev); // Browse Established while the assigned voice remains current.
    SetWindowTextW(voicePrompt,L"");repaint();click(LoadTestVoice);
    if(selectedVoice()||!voices.active(0)||voices.active(0)->id!=profile.id||draftSamples!=externalPcm||
       !draftPath.empty()||readOnlyVoiceName!=profile.name||!idle()||hitExists(SaveVoice)||
       hitExists(UseSavedDescription)||bytes(store)!=assignedMeta||bytes(copied)!=original||
       !editorText(voicePrompt).empty()||!editorText(voiceTranscript).empty())return 148;

    const auto held=fs::path(copied.native()+L".held");
    fs::rename(copied,held); // Only the test's own copied recording, never the input.
    loadTestVoice(selectedVoice());repaint();
    if(draftSamples!=externalPcm||!idle()||voiceStatus.find(L"unreadable")==wstring::npos)return 149;
    click(VoiceNext);
    if(!draftSamples.empty()||hitExists(LoadTestVoice)||hitExists(PlayDraft)||!hitExists(ImportVoice)||!idle())return 150;
    fs::rename(held,copied);

    if(!importDraft(external))return 152;
    repaint();click(VoiceNext);
    if(!hitExists(SaveVoice)||hitExists(LoadTestVoice)||hitExists(UseSavedDescription)||
        !needsDraftGuard()||draftPath!=external)return 153;
    loadTestVoice(selectedVoice());useSavedDescription(selectedVoice());
    if(draftPath!=external||draftSamples!=externalPcm||!idle()||bytes(external)!=original||
       bytes(copied)!=original||bytes(store)!=assignedMeta||!editorText(voicePrompt).empty())return 154;
    click(CloseVoice);click(ShowProjects);click(BeginProject);
    SetWindowTextW(voiceName,L"Fresh Source Project");click(SaveProject);
    click(NewCharacter);SetWindowTextW(voiceName,L"Source Demo Actor");click(CreateCharacter);
    if(!designer||!hasActor()||!cues.empty()||actor<2||hitExists(LoadTestVoice)||hitExists(PlayDraft)||
       hitExists(PlayVoice)||!hitExists(ImportVoice))return 155;
    loadTestVoice(selectedVoice());repaint();
    if(!draftSamples.empty()||!draftPath.empty()||hitExists(PlayDraft)||hitExists(SaveVoice)||
       engineReady||!idle()||needsDraftGuard()||voices.active(actorKey(actor))||
       voiceStatus.find(L"No saved voice for this character")==wstring::npos)return 156;

    ofstream evidence(voice::environment(L"ODDTAKE_VOICE_SOURCE_PROOF")/L"voice-source-check.txt");
    evidence<<"Established and current saved sources stage exact PCM with the input fields blank.\nNo voice or demo is loaded for a new project cast member without its own WAV.\n"
              "Saved description copy touches only the editable description; no provider, audio device, file or default changes.\n"
              "Browsing does not override the preview default. No read-only clip can be saved as a new profile.\n"
              "Missing current recording and explicit loaded draft preserve the earlier audio and original WAV bytes.\n";
    return evidence?0:157;
}
