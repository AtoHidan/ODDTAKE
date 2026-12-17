#pragma once
// Compile with ODDTAKE_TEST_MODEL_HUB; --check-model-hub runs on deskCheck's private desktop only.
template<class Click,class Capture>
int checkModelHub(const Click& click,const Capture& capture){
    namespace mh=model_hub;
    const auto refresh=[](){InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);};
    const auto has=[](int id){return any_of(hits.begin(),hits.end(),[&](const Hit& item){return item.id==id;});};
    const auto proof=voice::environment(L"ODDTAKE_DESK_PROOF");
    const auto opened=currentProject;
    // The test executable never uses the real preference store.
    if(!modelPrefs.directory.empty()||!proof.is_absolute()||fs::exists(proof/L"roles"))return 742;
    modelPrefs.directory=proof/L"roles";
    using Role=model_roles::Role;
    wstring issue,picked;
    auto reopened=modelPrefs;
    if(!modelPrefs.save(Role::writer,L"ornith")||!reopened.allow(Role::writer,issue,&picked)||picked!=L"ornith")return 743;
    const auto frozen=model_roles::jobEnvironment(picked);
    if(!modelPrefs.save(Role::writer,L"qwen")||!reopened.allow(Role::writer,issue,&picked)||picked!=L"qwen")return 744;
    const auto writerBlock=[](const vector<wchar_t>& block,const wstring& value){
        const auto key=wstring(model_roles::writerKey)+L"=";
        int n=0;
        if(block.size()<2||block[block.size()-2]||block.back())return false;
        for(auto item=block.data();*item;item+=wcslen(item)+1){
            if(_wcsnicmp(item,key.c_str(),key.size()))continue;
            if(wstring(item)!=key+value)return false;
            ++n;
        }
        return n==1;
    };
    if(!writerBlock(frozen,L"ornith")||!writerBlock(model_roles::jobEnvironment(picked),L"qwen"))return 745;
    if(modelPrefs.save(Role::writer,L"custom")||modelPrefs.save(Role::video,L"kokoro")||
       modelPrefs.save(Role::dialogue,L"qwen")||modelPrefs.save(Role::none,L"off"))return 746;
    if(!modelPrefs.save(Role::writer,L"off")||reopened.allow(Role::writer,issue)||
       !reopened.allow(Role::dialogue,issue)||!reopened.allow(Role::video,issue))return 747;
    if(!modelPrefs.save(Role::video,L"off")||reopened.allow(Role::video,issue)||!reopened.allow(Role::dialogue,issue))return 748;
    if(!modelPrefs.save(Role::dialogue,L"off")||reopened.allow(Role::dialogue,issue))return 749;
    // An unavailable store without a known setting cannot disable defaults.
    // Once a regular preference file is known, never override it on read failure.
    const auto unavailable=proof/L"roles-is-a-file";
    ofstream(unavailable)<<"not a directory";
    const model_roles::Preferences inaccessible{unavailable/L"preferences"};
    if(!inaccessible.allow(Role::video,issue)||!inaccessible.allow(Role::dialogue,issue)||
       inaccessible.read(Role::writer)!=model_roles::initial(Role::writer)||
       inaccessible.save(Role::dialogue,L"off"))return 759;
    const auto locked=CreateFileW(modelPrefs.file(Role::dialogue).c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,
                                  FILE_ATTRIBUTE_NORMAL,nullptr);
    if(locked==INVALID_HANDLE_VALUE)return 760;
    const bool bypassedExplicitChoice=reopened.allow(Role::dialogue,issue);
    CloseHandle(locked);
    if(bypassedExplicitChoice||reopened.allow(Role::dialogue,issue))return 761;
    using Entry=model_roles::Entry;
    using model_roles::preferenceEntry;
    if(preferenceEntry(INVALID_FILE_ATTRIBUTES,ERROR_FILE_NOT_FOUND)!=Entry::missing||
       preferenceEntry(INVALID_FILE_ATTRIBUTES,ERROR_PATH_NOT_FOUND)!=Entry::missing||
       preferenceEntry(INVALID_FILE_ATTRIBUTES,ERROR_ACCESS_DENIED)!=Entry::unusable||
       preferenceEntry(FILE_ATTRIBUTE_REPARSE_POINT,ERROR_SUCCESS)!=Entry::unusable||
       preferenceEntry(FILE_ATTRIBUTE_OFFLINE,ERROR_SUCCESS)!=Entry::unusable||
       preferenceEntry(FILE_ATTRIBUTE_DIRECTORY,ERROR_SUCCESS)!=Entry::unusable||
       preferenceEntry(FILE_ATTRIBUTE_NORMAL,ERROR_SUCCESS)!=Entry::ordinary)return 765;
    const model_roles::Preferences fresh{proof/L"roles-entry-check"};
    if(!fresh.allow(Role::video,issue)||!fs::create_directory(fresh.directory)||
       !fresh.allow(Role::video,issue)||!fs::create_directory(fresh.file(Role::video)))return 766;
    if(fresh.allow(Role::video,issue)||fresh.save(Role::video,L"off")||
       !fresh.allow(Role::dialogue,issue)||!fs::is_directory(fresh.file(Role::video)))return 767;
    mh::Record fakeDefault{},fakeAlternate{},inventoryOnly{};
    fakeDefault.pack=mh::Pack::custom;fakeAlternate.pack=mh::Pack::qwen;inventoryOnly.pack=mh::Pack::kokoro;
    using Action=mh::Record::Action;
    if(fakeDefault.action(false)!=Action::restore||fakeDefault.selectable||fakeDefault.complete()||
       fakeAlternate.action(true)!=Action::none||inventoryOnly.action(false)!=Action::none)return 762;
    fakeAlternate.found=1;fakeAlternate.files={L"qwen.gguf"};
    if(fakeAlternate.action(true)!=Action::none)return 763;
    fakeAlternate.selectable=true;
    if(fakeAlternate.action(false)!=Action::none||fakeAlternate.action(true)!=Action::enable)return 764;
    ofstream(modelPrefs.file(Role::writer),ios::binary|ios::trunc)<<"unrecognised";
    if(reopened.allow(Role::writer,issue)||!modelPrefs.save(Role::writer,L"ornith")||
       !modelPrefs.save(Role::video,L"ltx")||!modelPrefs.save(Role::dialogue,L"custom"))return 750;
    if(!onDesk()||!has(mh::Open))return 701;
    click(mh::Open);
    if(!hub.active||!settingsPage||!has(mh::Search)||has(DeskStage)||has(SettingsTray))return 702;
    const auto present=count_if(hub.inventory.rows.begin(),hub.inventory.rows.end(),[](const auto& item){return item.complete();});
    if(!hub.installedOnly||int(hub.visible().size())!=present||!has(mh::Installed)||!has(mh::Local))return 734;
    if(!capture(L"model-hub-installed.png",1600,900))return 735;
    refresh();
    for(const int key:hub.visible())if(!hub.inventory.rows[size_t(key)].complete())return 736;
    click(mh::Local);
    if(hub.installedOnly||hub.visible().size()!=9||!has(mh::Row+8))return 703;
    if(!capture(L"model-hub.png",1600,900))return 704;
    refresh();
    ofstream evidence(proof/L"inventory.txt");
    for(const auto& item:hub.inventory.rows)
        evidence<<item.category<<" "<<item.found<<" / "<<item.files.size()<<" logical="<<item.logical
                <<" allocated="<<item.allocated<<" shared="<<item.shared<<" writer="<<item.configured<<"\n";
    evidence<<"total="<<hub.inventory.allocated<<" vram="<<hub.inventory.machine.vram<<" ram="<<hub.inventory.machine.ram<<"\n";
    for(const auto& item:hub.inventory.rows){
        if(!wstring(mh::linkFor(item.pack).page).starts_with(L"https://huggingface.co/"))return 726;
        evidence<<"profile "<<int(item.pack)<<" fit="<<int(mh::verdict(item.pack,hub.inventory.machine).rating)<<"\n";
    }
    mh::DeviceInfo ref{};ref.cpu=L"AMD Ryzen 7 5700X 8-Core Processor";ref.gpu=L"AMD Radeon RX 6800 XT";
    ref.x64=ref.avx2=true;ref.vendor=0x1002;ref.device=0x73bf;ref.adapters=1;ref.threads=16;
    ref.ram=32ull<<30;ref.vram=16ull<<30;ref.runtime={true,true,true,true};
    if(mh::verdict(mh::Pack::ltx,ref).rating!=mh::Rating::good)return 727;
    if(mh::verdict(mh::Pack::ornith,ref).rating!=mh::Rating::good)return 728;
    ref.vendor=0x10de;
    if(mh::verdict(mh::Pack::ornith,ref).rating!=mh::Rating::possible)return 739;
    ref.vendor=0x1002;
    ref.vram=8ull<<30;
    if(mh::verdict(mh::Pack::ltx,ref).rating!=mh::Rating::possible)return 729;
    if(mh::verdict(mh::Pack::custom,ref).rating!=mh::Rating::good)return 730;
    ref.ram=8ull<<30;
    if(mh::verdict(mh::Pack::custom,ref).rating!=mh::Rating::possible)return 731;
    ref.avx2=false;
    if(mh::verdict(mh::Pack::qwen,ref).rating!=mh::Rating::unsupported)return 732;
    ref.avx2=true;ref.runtime.writer=false;ref.ram=32ull<<30;ref.vram=16ull<<30;
    if(mh::verdict(mh::Pack::qwen,ref).rating!=mh::Rating::possible)return 733;
    click(mh::Row+2);
    if(hub.selected!=2||has(mh::ToggleRole)||!has(mh::Source)||!capture(L"model-hub-detail.png",1280,820))return 705;
    refresh();click(mh::Speech);
    if(hub.visible().size()!=5||has(mh::Row+2)||hub.selected!=-1)return 706;
    click(mh::Search);
    if(!IsWindowVisible(hub.edit))return 707;
    SetWindowTextW(hub.edit,L"kOKOro");refresh();
    if(hub.visible().size()!=1||!has(mh::Row+5)||has(mh::Row+3))return 708;
    if(!capture(L"model-hub-search.png",1440,900))return 709;
    refresh();SendMessageW(hub.edit,WM_KEYDOWN,VK_ESCAPE,0);refresh();
    if(!hub.query.empty()||!hub.active||hub.visible().size()!=5)return 740;
    SetWindowTextW(hub.edit,L"kOKOro");refresh();
    refresh();click(mh::Clear);
    if(!hub.query.empty()||hub.visible().size()!=5)return 710;
    click(mh::Writers);
    if(hub.visible().size()!=2)return 711;
    click(mh::Local);
    if(hub.visible().size()!=9)return 712;
    click(mh::Refresh);
    if(hub.visible().size()!=9)return 713;
#if defined(ODDTAKE_TEST_PRODUCTION_START)
    productionStartTestMenu=[](int id,HMENU menu)->UINT{
        if(id==mh::Category&&GetMenuItemCount(menu)==5)return 3;
        if(id==mh::Sort&&GetMenuItemCount(menu)==5)return 3;
        if(id==mh::Filter&&GetMenuItemCount(menu)==5)return 3;
        return 0;
    };
    click(mh::Category);if(hub.category!=2||hub.visible().size()!=1)return 714;
    click(mh::Reset);click(mh::Filter);if(hub.filter!=2||hub.visible().size()!=2)return 715;
    click(mh::Sort);if(hub.sort!=2||hub.visible().size()!=2)return 716;
    if(hub.inventory.rows[1].complete()&&hub.inventory.rows[0].complete()&&
       hub.inventory.rows[hub.visible().front()].allocated<hub.inventory.rows[hub.visible().back()].allocated)return 717;
    productionStartTestMenu=nullptr;
    click(mh::Reset);
#endif
    click(mh::Installed);if(!hub.installedOnly||int(hub.visible().size())!=present)return 737;
    if(has(mh::Row)){
        click(mh::Row);
        if(!capture(L"model-hub-installed-ornith.png",1600,900))return 741;
        refresh();
        if(!has(mh::ToggleRole))return 751;
        click(mh::ToggleRole);
        if(reopened.allow(Role::writer,issue)||hub.inventory.rows[0].chosen||hub.inventory.rows[1].chosen)return 752;
        if(!has(mh::ToggleRole))return 753;
        click(mh::ToggleRole);
        if(!reopened.allow(Role::writer,issue,&picked)||picked!=L"ornith"||!hub.inventory.rows[0].chosen)return 754;
        click(mh::Refresh);
    }
    if(has(mh::Row+2)){
        click(mh::Row+2);
        if(!capture(L"model-hub-installed-detail.png",1600,900))return 738;
        refresh();
    }
    if(has(mh::Row+5)){
        click(mh::Row+5);
        if(has(mh::ToggleRole))return 756;
    }
    // A built-in default must be restorable even if its files or runtime
    // are not provable, including when it isn't listed under Installed.
    if(!modelPrefs.save(Role::video,L"off"))return 755;
    click(mh::Local);click(mh::Row+2);
    if(!has(mh::ToggleRole)||hub.inventory.rows[2].chosen)return 757;
    click(mh::ToggleRole);
    if(!reopened.allow(Role::video,issue)||!hub.inventory.rows[2].chosen)return 758;
    click(DeskSettings);
    if(hub.active||!settingsPage||!has(SettingsTray)||IsWindowVisible(hub.edit))return 718;
    click(mh::Open);
    if(!hub.active||has(SettingsExit))return 719;
    click(ShowProduction);
    if(hub.active||settingsPage||!onDesk()||opened!=currentProject)return 720;
    click(ShowProjects);click(mh::Open);
    if(!hub.active||!projectsPane)return 721;
    SendMessageW(window,WM_KEYDOWN,VK_ESCAPE,0);refresh();
    if(hub.active||settingsPage||!projectsPane||opened!=currentProject)return 722;
    const auto testDir=proof/L"dedup";
    if(!fs::create_directory(testDir))return 723;
    ofstream(testDir/L"blob.dat")<<"bounded inventory test";
    fs::create_hard_link(testDir/L"blob.dat",testDir/L"alias.dat");
    mh::Record fake{};
    fake.directory=testDir;fake.files={L"blob.dat"};
    auto alias=fake;alias.files={L"alias.dat"};
    set<mh::Identity> seen;mh::Bytes sum=0;
    mh::measure(fake,seen,sum);mh::measure(alias,seen,sum);
    if(!fake.complete()||!alias.complete()||!fake.shared||sum!=fake.allocated||seen.size()!=1)return 724;
    mh::Record partial{};
    partial.directory=testDir;partial.files={L"alias.dat",L"missing.dat"};
    mh::measure(partial,seen,sum);
    if(partial.complete()||partial.found!=1||sum!=fake.allocated)return 725;
    evidence<<"PASS navigation, role, search, reset, menus, refresh, shared allocation, missing-file handling\n";
    return 0;
}
