inline int checkDraftVideoPreview(){
    namespace draft=production_desk::draft_preview;
    namespace a=oddtake::assets::detail;
    const auto root=voice::environment(L"ODDTAKE_DRAFT_PREVIEW_TEST_ROOT");
    if(!root.is_absolute()||root!=fs::current_path()||!fs::is_regular_file(root/L"draft-preview-fixture.marker"))return 381;
    wchar_t desktop[128]{};DWORD written=0;
    if(!GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,desktop,sizeof desktop,&written)||
       !wstring_view(desktop).starts_with(L"OddtakeIsolatedNativeTest-"))return 382;
    std::string phase="read fixture";
    try{
        const auto example=voice::readJson(root/L"result.json");
        const auto job=std::wstring(example.GetNamedString(L"job_id"));
        if(!draft::exact_id(job))return 383;
        const auto project=root/L"fixture-project";
        draft::Source source{project,project/L"reviewed sequence.json",std::wstring(example.GetNamedString(L"project_id")),
            std::wstring(example.GetNamedString(L"package_id")),L"production-jobs/"+job+L"/job.json",
            draft::digest_field(example,L"provenance_sha256"),draft::digest_field(example,L"bindings_sha256"),
            draft::digest_field(example,L"settings_sha256")};
        phase="verify saved queue and original MP4";
        auto previous=[&]{const draft::Pinned input(source);return draft::verify(source,input,example,0);}();
        if(!previous.ready()||previous.frames!=288||previous.fps!=24||previous.width!=512||previous.height!=288||
           previous.mediaHash!="15ae578b8dee1df8a642015cb955cb8d26456871321941edf2682d90dcf28132")return 383;
        auto execute=[](const draft::Source& input){
            draft::Worker native;
            native.start(input);
            const auto deadline=GetTickCount64()+85000;
            do{
                if(auto reply=native.poll())return *reply;
                Sleep(25);
            }while(GetTickCount64()<deadline);
            throw runtime_error("Native draft preview did not finish in the CPU fixture timeout");
        };
        auto invalid=source;invalid.bindingsHash=std::string(64,'0');
        const auto denied=execute(invalid);
        if(denied.ready()||denied.notice.find(L"reviewed inputs changed")==wstring::npos)return 384;
        phase="generate actual draft preview";
        const auto current=execute(source);
        if(!current.ready()||current.media==previous.media||current.frames!=288||current.fps!=24||
           current.width!=512||current.height!=288){
            ofstream error("draft-preview-test-error.txt");error<<winrt::to_string(winrt::hstring(current.notice));
            return 385;
        }
        phase="verify explicit player handoff";
        static fs::path opened;
        const auto silent=[](HWND,const fs::path& path){opened=path;return true;};
        if(!draft::open(nullptr,current,silent)||opened!=current.media||!draft::open(nullptr,previous,silent))return 386;
        opened.clear();
        auto forged=current;forged.mediaHash=std::string(64,'f');
        try{(void)draft::open(nullptr,forged,silent);return 387;}catch(const std::exception&){}
        if(!opened.empty())return 387;
        const auto native=voice::readJson(current.receipt);
        if(native.GetNamedBoolean(L"final_published",true)||!native.GetNamedBoolean(L"unapproved",false)||
           native.GetNamedBoolean(L"lip_sync_reviewed",true)||native.GetNamedNumber(L"sealed_audio_samples",0)!=288000||
           draft::digest_field(native,L"job_sha256")!=draft::digest_field(example,L"job_sha256"))return 388;
        ofstream proof("draft-preview-private-check.txt");
        proof<<"Private desktop; real direct native/CPU preview bridge from exact saved queue.\n"
               "New verified MP4: 512x288, 288 frames / 24 fps, 288,000 soundtrack samples. Original preserved.\n"
               "Updated ledger and forged media hash blocked; opening captured silently, no media player, model or final export.\n";
        proof<<winrt::to_string(winrt::hstring(current.media.native()))<<"\n"<<current.mediaHash<<"\n";
        return proof?0:388;
    }catch(const winrt::hresult_error& e){
        ofstream error("draft-preview-test-error.txt");error<<phase<<": "<<winrt::to_string(e.message());return 389;
    }catch(const std::exception& e){ofstream error("draft-preview-test-error.txt");error<<phase<<": "<<e.what();return 389;}
}
