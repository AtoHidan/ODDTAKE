// Called only by the isolated real Signed Copy scene-preparation check.
inline int checkProductionCreate(const fs::path& ledger,const auto& enabled,const auto& click,
                                 const auto& refresh,const auto& capture){
    if(voice::environment(L"ODDTAKE_MOCK_CREATE_TEST").native()!=L"1")return 0;
    namespace c=production_desk::creation;
    namespace b=production_desk::bridge;
    namespace d=production_desk::delivery;
    namespace n=scene_ui::native;
    namespace a=oddtake::assets::detail;
    using namespace winrt::Windows::Data::Json;
    const auto temp=voice::environment(L"ODDTAKE_SCENE_TEST_ROOT");
    const auto fixtureEntry=temp/L"create_video_fixture.py";
    const auto report=selectedSceneReport();
    if(!report||!report->ready()||
       !fs::is_regular_file(temp/L"scene-fixture.marker")||!fs::is_regular_file(fixtureEntry))return 350;
    // Verify the real read-only worker accepts the canonical explicit preset
    // before replacing only candidate execution with the deterministic spy.
    productionOutput={production_desk::default_resolution,d::Preset::p1080};
    productionReadiness.reset();refresh();click(CheckVideoReadiness);
    const auto checkDeadline=GetTickCount64()+10000;
    while(productionWorker.running()&&GetTickCount64()<checkDeadline){
        MSG msg;while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
        Sleep(15);
    }
    const auto initial=selectedReadiness();
    if(productionWorker.running()||!initial||!initial->launcherVerified||initial->blocked()!=5)return 364;
    auto fixture=*initial;
    auto binding=b::choose(projectFolder,*report,ledger);
    fixture.bindingsHash=binding.hash;
    fixture.receiptHash=report->receiptHash;
    productionBinding=binding;
    productionReadiness=fixture;
    refresh();
    // Independently true blocker: a ledger alone cannot make Create video usable.
    if(enabled(StartCreateVideo)||productionCreate.running()||fs::exists(temp/L"queue-spy.txt"))return 351;
    for(auto& shot:fixture.shots){
        shot.status=shot.kind==L"insert"?production_desk::ShotStatus::reviewedSource:production_desk::ShotStatus::candidateReady;
        shot.reference=shot.kind!=L"insert";shot.video=!shot.reference;
    }
    fixture.sceneBlocker.clear();productionReadiness=fixture;
    auto runtime=b::runtime();
    if(!runtime.ready())return 352;
    runtime.root=temp;runtime.entry=fixtureEntry;
    productionCreateEndpoint=c::Endpoint{std::move(runtime)};
    if(!productionTarget||productionTarget->seconds!=3)return 353;
    refresh();
    if(enabled(StartCreateVideo)||createPrerequisite().find(L"Target length differs")==wstring::npos)return 353;
    productionTarget.reset();
    auto request=[&](const wchar_t* mode){
        const auto& size=production_desk::dimensions(productionOutput);
        JsonObject test,out;
        a::json_string(test,L"case",mode);
        a::json_string(test,L"project_path",projectFolder.native());
        a::json_string(test,L"project_id",currentProject);
        a::json_string(test,L"package_id",b::packageId(*report));
        n::set_text(test,L"provenance_sha256",report->receiptHash);
        n::set_text(test,L"bindings_sha256",binding.hash);
        n::set_number(out,L"width",size.width);n::set_number(out,L"height",size.height);
        n::set_number(out,L"fps",report->fps);n::set_number(out,L"locked_frames",report->frames);
        test.SetNamedValue(L"output",out);
        const auto delivery=oddtake::delivery::snapshot({d::selected(productionOutput.deliverySize),size.width,size.height});
        test.SetNamedValue(L"delivery",JsonObject::Parse(winrt::to_hstring(oddtake::dump(delivery))));
        JsonArray shots;
        for(const auto& shot:fixture.shots){
            JsonObject row;JsonArray span;
            a::json_string(row,L"shot_id",shot.id);a::json_string(row,L"kind",shot.kind);
            if(!shot.speaker.empty())a::json_string(row,L"speaker",shot.speaker);
            else row.SetNamedValue(L"speaker",JsonValue::CreateNullValue());
            span.Append(JsonValue::CreateNumberValue(double(shot.begin)));
            span.Append(JsonValue::CreateNumberValue(double(shot.end)));
            row.SetNamedValue(L"editorial_frames",span);
            shots.Append(row);
        }
        test.SetNamedValue(L"shots",shots);
        voice::writeJson(temp/L"queue-fixture.json",test);
    };
    bool sawEstimate=false,sawElapsed=false;
    for(const auto mode:{L"success",L"blocked",L"tampered",L"missing_delivery",L"wrong_delivery"}){
        request(mode);productionReadiness=fixture;refresh();
        if(!enabled(StartCreateVideo)||!createPrerequisite().empty()||productionQueuePane)return 354;
        click(StartCreateVideo);
        if(!productionCreate.running()||!productionQueuePane||!enabled(CloseCreateQueue)||
           productionCreate.eta(GetTickCount64()))return 355;
        click(CloseCreateQueue);
        if(productionQueuePane||!productionCreate.running()||!enabled(OpenCreateQueue)||enabled(StartCreateVideo))return 356;
        click(OpenCreateQueue);
        if(!productionQueuePane||!productionCreate.running())return 356;
        const auto deadline=GetTickCount64()+9000;
        while(productionCreate.running()&&GetTickCount64()<deadline){
            MSG msg;while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
            const auto now=GetTickCount64();
            if(productionCreate.eta(now)&&wstring_view(mode)==L"success"&&!sawEstimate){
                sawEstimate=true;
                if(!capture(L"production-live-queue-900.png",900,630))return 357;
                refresh();
            }
            sawElapsed|=productionCreate.elapsed(now)>=500;
            Sleep(15);
        }
        const auto& event=productionCreate.event();
        if(productionCreate.running()||!fs::exists(temp/L"queue-spy.txt")||productionCreate.eta(GetTickCount64()))return 358;
        if(wstring_view(mode)==L"success"){
            if(event.state!=c::Event::State::needsReview||event.generated!=4||event.retained!=1||event.jobReceipt.empty()||
               !sawEstimate||!sawElapsed||!enabled(CopyCreateReceipt)||!enabled(GenerateDraftPreview)||enabled(OpenDraftPreview)||
               !capture(L"production-queue-needs-review.png",1440,900))return 359;
            refresh();
        }else if(wstring_view(mode)==L"blocked"){
            if(event.state!=c::Event::State::blocked||event.generated||
               !event.jobReceipt.empty()||event.detail.find(L"50 GiB")==wstring::npos)return 360;
        }else if(event.state!=c::Event::State::invalid||!event.jobReceipt.empty()||enabled(CopyCreateReceipt))return 361;
        click(CloseCreateQueue);
        if(productionQueuePane)return 362;
    }
    // Unequal workload and retained evidence never earn an ETA sample.
    std::vector<production_desk::Shot> work(3);
    work[0].kind=L"insert";work[0].end=90;work[0].status=production_desk::ShotStatus::reviewedSource;
    work[1].kind=work[2].kind=L"dialogue";
    work[1].end=45;work[2].end=90;work[1].status=work[2].status=production_desk::ShotStatus::candidateReady;
    std::vector<c::TimelineRow> clock(3);
    clock[0]={c::Step::retained,100,200};
    if(c::remaining(work,clock,250))return 363;
    clock[1]={c::Step::review,200,1200};clock[2]={c::Step::creating,1200,0};
    if(c::remaining(work,clock,1700)!=2000||c::remaining(work,clock,3500))return 363;
    std::ofstream proof(temp/L"production-delivery-check.txt");
    proof<<"Real readiness echoed 1080p delivery and 1024x576 working size. Mock Create received both under the sealed "
           "settings digest. Missing or switched delivery was rejected; the native queue and ETA checks passed. "
           "No model, synthesis or MP4 write.\n";
    if(!proof)return 365;
    productionBinding.reset();productionReadiness.reset();
    return 0;
}

