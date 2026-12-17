#if defined(ODDTAKE_TEST_PRODUCTION_REFERENCES)
inline int checkProductionReferences(const std::function<void(int)>& click){
    namespace r=production_references;
    namespace a=r::a;
    const auto base=voice::environment(L"ODDTAKE_REFERENCE_PROOF");
    std::ofstream proof(base/L"native-reference-proof.txt");
    auto need=[&](bool yes,const char* why){if(!yes)throw std::runtime_error(why);};
    auto refresh=[](){InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);};
    auto enabled=[](int id){return std::any_of(hits.begin(),hits.end(),[&](const auto& h){return h.id==id;});};
    auto execute=[&](std::initializer_list<WPARAM> actions){
        std::vector<WPARAM> pending(actions);
        r::testDialog=[pending](HWND modal,r::Form& form){
            form.picker=[](HWND,bool pic){
                return voice::environment(L"ODDTAKE_REFERENCE_PROOF")/
                    (pic?L"input-picture.png":L"input-video.mp4");
            };
            form.reviewer=[](HWND,const fs::path&,const wstring& speaker)->std::optional<wstring>{
                if(speaker!=L"Leon 2")a::fail("Confirm the exact first speaker.");
                return L"three_quarter_right";
            };
            form.openVideo=[](HWND,const fs::path& file){
                std::ofstream(voice::environment(L"ODDTAKE_REFERENCE_PROOF")/L"opened-clip.txt")
                    << file.string();
            };
            for(const auto id:pending)PostMessageW(modal,WM_COMMAND,id,0);
            PostMessageW(modal,WM_COMMAND,IDCANCEL,0);
        };
        refresh();need(enabled(OpenProductionReferences),"Actual Production References control was not reachable.");
        click(OpenProductionReferences);r::testDialog={};refresh();
    };
    try{
        need(!currentProject.empty()&&currentProject!=projects::legacy,"Open disposable named project.");
        const a::Project project(projectIndex.location(currentProject));
        need(project.root.parent_path().parent_path()==base,"Test must be disposable.");
        click(ShowProduction);refresh();
        need(productionPane&&!autoVisible(),"References starts in the actual Production screen.");
        execute({r::clipImport,r::clipOpen});
        const auto clipOnly=r::load(project);
        need(clipOnly.picture.empty()&&!clipOnly.clip.empty()&&!clipOnly.use,"Saved clip failed to reopen.");
        need(!r::request(project.root,std::nullopt,false),"Clip entered a render request.");
        need(fs::is_regular_file(base/L"opened-clip.txt"),"Clip review did not open the original project asset.");
        execute({r::pictureImport});
        auto selection=r::load(project);
        need(!selection.picture.empty()&&!selection.use,"Import must not opt in a picture.");
        click(OpenAutoProduction);refresh();
        need(autoVisible(),"Open actual Auto Produce page.");
        refreshAutoStaged();
        need(bool(autoStagedOffer),"Test needs a verified staged draft.");
        autoStagedPicked=autoStagedOffer;autoScriptSource=AutoScriptSource::useStaged;
        execute({r::pictureUse});
        selection=r::load(project);
        const auto ref=r::request(project.root,autoStagedPicked,false);
        need(selection.use&&ref&&ref->sha==selection.picture&&ref->angle==L"three_quarter_right","Exact first-shot selection did not reopen.");
        production_auto::Request good{project.root,project.id,L"",autoStagedPicked->cast,"stylized-3d",autoStagedPicked};
        good.reference=ref;
        need(good.ready(),"Exact picture request should be ready without motion video.");
        const auto wire=good.json().GetNamedObject(L"media_references");
        need(wire.Size()==4&&wire.GetNamedString(L"picture_fit")==L"contain"&&!wire.HasKey(L"clip_sha256"),"Wrong picture/clip worker wire.");
        bool stale=false,conflict=false;
        try{(void)r::request(project.root,std::nullopt,false);}catch(...){stale=true;}
        try{(void)r::request(project.root,autoStagedPicked,true);}catch(...){conflict=true;}
        need(stale&&conflict,"Armed picture must never silently fall back on stale stage or coverage conflict.");
        execute({r::pictureOff,r::clipClear});
        const auto off=r::load(project);
        need(!off.use&&!off.picture.empty()&&off.clip.empty(),"Turn off must preserve stored photo and detach selected video.");
        need(oddtake::assets::list_assets(project.root).size()==2,"Detach must not erase project assets.");
        need(!autoWorker.running()&&!provider.running(),"No model or renderer expected.");
        proof<<"PASS: Production and Auto Produce entry controls; project clip import/open seam; explicit picture opt-in, exact draft, contain, conflicts, detach; no model\n";
        return 0;
    }catch(const std::exception& e){proof<<"FAIL: "<<e.what()<<"\n";return 231;}
    catch(...){proof<<"FAIL: Native exception\n";return 232;}
}
#endif

