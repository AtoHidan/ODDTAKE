// Release-mode fixture through real Cast buttons, in project-local temporary
// stores only. No model, playback, rendering, or production profile is used.
bool isolatedCastArchiveFixture(){
    const auto proof=voice::environment(L"ODDTAKE_CAST_ARCHIVE_PROOF");
    if(!proof.is_absolute()||!fs::is_regular_file(proof/L"cast-archive-fixture.marker"))return false;
    for(const auto* slot:{L"ODDTAKE_PROJECTS_DIR",L"ODDTAKE_PROJECT_ROOT",L"ODDTAKE_CAST_DIR",L"ODDTAKE_VOICE_PROFILE_DIR",
                          L"ODDTAKE_CAST_ARCHIVE_SHEET",L"ODDTAKE_CAST_ARCHIVE_WAV"}){
        const auto place=voice::environment(slot);
        if(!place.is_absolute()||place.parent_path()!=proof)return false;
    }
    return true;
}
template<class Click,class Capture>
int checkCastArchive(bool reopen,Click click,Capture capture){
    namespace hashes=oddtake::assets::detail;
    const auto proof=voice::environment(L"ODDTAKE_CAST_ARCHIVE_PROOF");
    const auto sourceSheet=voice::environment(L"ODDTAKE_CAST_ARCHIVE_SHEET"),sourceWav=voice::environment(L"ODDTAKE_CAST_ARCHIVE_WAV");
    ofstream evidence(proof/(reopen?L"cast-archive-reopen.txt":L"cast-archive-check.txt"));
    if(!evidence)return 160;
    auto require=[&](bool ok,const char* why){if(!ok)throw runtime_error(why);};
    auto refresh=[](){InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);};
    auto exists=[](int id){return any_of(hits.begin(),hits.end(),[&](const Hit& h){return h.id==id;});};
    auto quiet=[](){return !provider.running()&&!voicePreview.running()&&!device;};
    auto digest=[](const fs::path& p){return hashes::digest(hashes::read_file(p),fs::file_size(p));};
    auto follow=[&](const wstring& id){
        auto at=find_if(projectIndex.entries.begin(),projectIndex.entries.end(),[&](const auto& entry){return entry.id==id;});
        require(at!=projectIndex.entries.end(),"Project not listed");
        click(ShowProjects);click(projectRowBase+1+int(at-projectIndex.entries.begin()));
        require(currentProject==id&&!projectsPane,"Open the requested named project");
    };
    auto project=[&](const wchar_t* name){
        if(!projectsPane)click(ShowProjects);
        click(BeginProject);
        SetWindowTextW(voiceName,name);click(SaveProject);
        require(projectName==name&&!projectsPane&&currentProject!=projects::legacy,"Create a real named project");
        return currentProject;
    };
    auto character=[&](const wchar_t* name,bool sheet=false){
        click(NewCharacter);require(creatingCharacter,"Open the New character form");
        SetWindowTextW(voiceName,name);
        if(sheet){require(stageSheet(sourceSheet),"Stage the real PNG");refresh();}
        click(CreateCharacter);
        require(designer&&hasActor()&&actorName(actor)==name,"Create actual cast member in this project");
        const auto key=actorKey(actor);
        if(!sheet)click(CloseVoice);
        return key;
    };
    auto scope=[&](const wchar_t* name){
        auto at=find_if(projectIndex.entries.begin(),projectIndex.entries.end(),[&](const auto& entry){return entry.name==name;});
        require(at!=projectIndex.entries.end(),"Expected only fixture projects");
        return *at;
    };
    try{
        if(!reopen){
            require(projectsPane&&projectIndex.entries.empty(),"Fixture starts with no named projects");
            click(projectRowBase);
            require(currentProject==projects::legacy&&hasActor()&&actor<2,"Built-in named leads loaded");
            const auto priorCues=cueCount();
            const auto priorLegacyPCM=samples;
            require(!exists(ReviewCastRemoval),"Built-in Leon has no Remove action");
            action(ReviewCastRemoval);require(pendingCastRemoval.empty(),"Forced built-in removal is ignored");
            click(3);
            require(actor==1&&!exists(ReviewCastRemoval)&&cueCount()==priorCues&&samples==priorLegacyPCM,
                    "Built-in Mara and Good Company Dialogue stay protected");
            require(!fs::exists(voice::environment(L"ODDTAKE_CAST_DIR")/L"cast-archive.json"),"No built-in archive is written");

            click(OpenVoice);
            require(designer&&studioArtTried[1],"Gallery voice designer attempted to load its optional portrait");
            click(CloseVoice);
            const auto primary=project(L"Archive Fixture A");
            require(!studioArt[0]&&!studioArt[1]&&!studioArtTried[0]&&!studioArtTried[1],
                    "Switching projects releases gallery images and retries missing art on return");
            const auto i=character(L"Inez",true);
            require(importDraft(sourceWav),"Load the actual WAV through the existing import boundary");
            SetWindowTextW(voiceName,L"Inez saved voice");SetWindowTextW(voicePrompt,L"Fictional fixture direction");
            SetWindowTextW(voiceTranscript,L"Exact fixture words.");
            refresh();click(SaveVoice);click(SetVoice);
            const auto activeProfile=voices.active(i);
            require(activeProfile&&defaultSamples==gallery::readPcm(sourceWav),"Real saved default bound to Inez");
            click(CloseVoice);
            const auto copied=castLibrary.sheetPath(castLibrary.members.front());
            const auto saved=voices.audition(i,*activeProfile);
            const auto vMeta=projectFolder/L"voice-profiles"/L"custom-profiles.json";
            const auto cMeta=projectFolder/L"cast-library"/L"cast.json";
            const auto history=projectFolder/L"media"/L"prior-scene.json";
            {ofstream f(history);f<<"{\"cast_id\":\""<<winrt::to_string(i)<<"\",\"voice_id\":\""<<winrt::to_string(activeProfile->id)<<"\"}\n";}
            const auto archive=projectFolder/L"cast-library"/L"cast-archive.json";
            const auto o=character(L"Owen");
            const auto cHash=digest(cMeta),vHash=digest(vMeta),sceneHash=digest(history);
            const auto sheetHash=digest(sourceSheet),wavHash=digest(sourceWav);
            require(digest(copied)==sheetHash&&digest(saved)==wavHash,"Character owns exact fixture media copies");

            click(castRowBase+2);require(actorKey(actor)==i&&exists(ReviewCastRemoval),"Inez selected, Remove visible");
            click(ReviewCastRemoval);
            require(pendingCastRemoval==i&&exists(CancelCastRemoval)&&exists(ConfirmCastRemoval)&&
                    chromeFocus==CancelCastRemoval&&!fs::exists(archive),"Opening confirmation is read-only and defaults to Keep");
            require(capture(L"cast-archive-confirmation.png",1440,900),"Capture confirmation");
            refresh();
            action(castRowBase+3);
            require(actorKey(actor)==i&&pendingCastRemoval==i,"Confirmation locks exact actor ID");
            SendMessageW(window,WM_KEYDOWN,VK_ESCAPE,0);refresh();
            require(pendingCastRemoval.empty()&&actorKey(actor)==i&&!fs::exists(archive),"Escape cancels without writing archive");
            click(ReviewCastRemoval);click(CancelCastRemoval);
            require(castLibrary.members.size()==2&&!fs::exists(archive),"Keep character leaves data alone");
            require(CreateDirectoryW(archive.c_str(),nullptr)!=FALSE,"Make an isolated write-blocking sidecar path");
            click(ReviewCastRemoval);click(ConfirmCastRemoval);
            require(pendingCastRemoval==i&&castLibrary.members.size()==2&&castLibrary.archived().empty()&&
                    castArchiveStatus.find(L"still in Cast")!=wstring::npos,"Failed commit leaves roster unchanged");
            require(RemoveDirectoryW(archive.c_str())!=FALSE,"Remove only the empty blocking test directory");
            SendMessageW(window,WM_KEYDOWN,VK_TAB,0);refresh();
            require(chromeFocus==ConfirmCastRemoval,"Tab focuses the independent confirm action");
            SendMessageW(window,WM_KEYDOWN,VK_RETURN,0);refresh();
            require(pendingCastRemoval.empty()&&hasActor()&&actorKey(actor)==o&&castLibrary.members.size()==1&&
                    castLibrary.archived().size()==1&&castLibrary.archived()[0].id==i&&quiet(),"Only target archived, remaining actor selected");
            require(digest(cMeta)==cHash&&digest(vMeta)==vHash&&digest(copied)==sheetHash&&digest(saved)==wavHash&&
                    digest(history)==sceneHash,"Only archive sidecar changed; all existing references and bytes preserved");

            const auto other=project(L"Archive Fixture B");
            const auto secondInez=character(L"Inez");
            const auto bRoot=projectFolder;
            require(secondInez!=i&&castLibrary.archived().empty()&&!castLibrary.restore(i)&&
                    !fs::exists(bRoot/L"cast-library"/L"cast-archive.json"),"Same display name in another project stays independent");
            click(OpenCastArchive);
            require(castArchivePane&&!exists(castRestoreBase),"Empty archive in the sibling project");
            click(CloseCastArchive);
            click(ReviewCastRemoval);click(ConfirmCastRemoval);
            require(!hasActor()&&castLibrary.members.empty()&&castLibrary.archived().size()==1&&quiet(),
                    "Removing the last cast member leaves a safe empty roster");
            click(OpenCastArchive);click(castRestoreBase);
            require(hasActor()&&actorKey(actor)==secondInez&&castLibrary.archived().empty(),"Restore works when no other actor is active");
            follow(primary);
            require(castLibrary.members.size()==1&&castLibrary.archived().size()==1&&castLibrary.archived()[0].id==i,
                    "Switching back loads only this project's archive");

            click(NewCharacter);SetWindowTextW(voiceName,L"Inez");click(CreateCharacter);
            require(creatingCharacter&&castStatus.find(L"Archived cast")!=wstring::npos&&castLibrary.members.size()==1,
                    "Archived identity reserves its name for safe restoration");
            click(CancelCharacter);click(OpenCastArchive);
            require(castArchivePane&&exists(castRestoreBase)&&capture(L"cast-archive-laptop.png",900,640),"Native archive list and Restore fit laptop layout");
            refresh();
            const auto bytes=fs::file_size(archive);
            require(bytes>0&&quiet(),"Archive committed only to fixture project");
            ofstream receipt(proof/L"cast-archive-fixture.txt");
            receipt<<winrt::to_string(i)<<'\n'<<winrt::to_string(other)<<'\n'<<cHash<<'\n'<<vHash<<'\n'<<sceneHash<<'\n';
            require(bool(receipt),"Persist fixture expectations for fresh process");
            evidence<<"Verified native remove review, Keep/Escape, actor identity lock, per-project archive and exact source/profile/scene bytes; no audio or model.\n";
        }else{
            ifstream receipt(proof/L"cast-archive-fixture.txt");
            string i,b,cHash,vHash,sHash;
            receipt>>i>>b>>cHash>>vHash>>sHash;
            require(bool(receipt),"Read expected IDs and hashes");
            const auto id=wstring(winrt::to_hstring(i));
            const auto parent=scope(L"Archive Fixture A");
            require(currentProject==parent.id&&!projectsPane&&castLibrary.members.size()==1&&castLibrary.archived().size()==1&&
                    castLibrary.archived()[0].id==id,"Archived roster survives a fresh application launch");
            click(OpenCastArchive);
            require(exists(castRestoreBase),"Restore action is visible");
            click(castRestoreBase);
            require(!castArchivePane&&hasActor()&&actorKey(actor)==id&&activeSheet&&castLibrary.archived().empty()&&
                    castLibrary.members[0].id==id&&castLibrary.members.size()==2,"Restore uses the same ID, original order, and sheet");
            const auto root=projectFolder;
            const auto saved=voices.active(id);
            require(saved&&saved->name==L"Inez saved voice"&&defaultSamples==gallery::readPcm(sourceWav)&&
                    digest(voices.audition(id,*saved))==digest(sourceWav)&&digest(castLibrary.sheetPath(castLibrary.members[0]))==digest(sourceSheet)&&
                    digest(root/L"cast-library"/L"cast.json")==cHash&&digest(root/L"voice-profiles"/L"custom-profiles.json")==vHash&&
                    digest(root/L"media"/L"prior-scene.json")==sHash&&quiet(),"Restored files, assigned voice and previous scene match byte-for-byte");
            require(capture(L"cast-restored.png",1440,900),"Capture the genuine restored character and saved voice");
            refresh();
            follow(wstring(winrt::to_hstring(b)));
            require(castLibrary.archived().empty()&&castLibrary.members.size()==1&&castLibrary.members[0].id!=id&&quiet(),"Sibling project was not edited");
            follow(parent.id);
            require(castLibrary.archived().empty()&&castLibrary.members[0].id==id&&
                    capture(L"cast-restored-reopened.png",1440,900),"Restored membership persists on switch/reopen");
            const auto paging=project(L"Paging Fixture");
            require(currentProject==paging&&firstCast()==2&&castRows==5,"Named roster excludes both gallery slots");
            for(const auto* name:{L"One",L"Two",L"Three",L"Four",L"Five"}){
                character(name);
                require(!exists(ScrollCastUp)&&!exists(ScrollCastDown)&&!exists(2)&&!exists(3),
                        "One page of custom characters has no pager or hidden gallery rows");
            }
            const auto sixth=character(L"Six");
            require(castScroll==3&&exists(ScrollCastUp)&&!exists(ScrollCastDown)&&exists(castRowBase+7),
                    "Sixth character is visible on the final page");
            click(ScrollCastUp);
            require(castScroll==2&&chromeFocus==castRowBase+2&&!exists(ScrollCastUp)&&exists(ScrollCastDown)&&
                    !exists(2)&&!exists(3)&&actorKey(actor)==sixth,"Page back focuses first real row without switching characters");
            action(ScrollCastUp);refresh();
            require(castScroll==2&&!exists(2)&&!exists(3),"Even a stale Back action cannot reveal a gallery row");
            click(ScrollCastDown);
            require(castScroll==3&&chromeFocus==castRowBase+7&&!exists(ScrollCastDown),"Page forward focuses the new row");
            SendMessageW(window,WM_KEYDOWN,VK_DOWN,0);refresh();
            require(castScroll==2&&actor==2&&chromeFocus==castRowBase+2&&exists(chromeFocus),
                    "Down wraps to first project character and keeps focus visible");
            SendMessageW(window,WM_KEYDOWN,VK_UP,0);refresh();
            require(castScroll==3&&actorKey(actor)==sixth&&chromeFocus==castRowBase+7&&exists(chromeFocus)&&quiet(),
                    "Up wraps to the last project character, not a gallery slot");
            follow(parent.id);click(castRowBase+2);
            require(actorKey(actor)==id&&activeSheet&&defaultSamples==gallery::readPcm(sourceWav),
                    "Character sheet and default voice still belong to the restored actor");
            evidence<<"Verified named roster bounds, focus, archive persistence and per-project media isolation.\n";
        }
    }catch(const std::exception& e){evidence<<"FAILED: "<<e.what()<<'\n';return 161;}
    return evidence?0:162;
}
