#pragma once
// Exercises real window messages and tray registration against a disposable preference file.
template<class Click,class Capture>
int checkDesktopSettings(bool reopen,const Click& click,const Capture& capture){
    using namespace desktop_settings;
    const auto visible=[](){return IsWindowVisible(window)!=FALSE;};
    const auto hasHit=[](int id){return std::any_of(hits.begin(),hits.end(),[&](const Hit& hit){return hit.id==id;});};
    click(DeskSettings);
    if(!settingsPage||!hasHit(SettingsExit)||!hasHit(SettingsTray)||!hasHit(SettingsMinimize)||
       !hasHit(SettingsMaximized)||hasHit(DeskStage))return 601;
    if(reopen){
        if(desktopPrefs.options!=(closeToTray|minimizeToTray|startMaximized)||!IsZoomed(window))return 602;
        click(SettingsExit);click(SettingsMinimize);click(SettingsMaximized);
        if(desktopPrefs.options||desktopTray.active)return 603;
        SendMessageW(window,WM_SYSCOMMAND,SC_MINIMIZE,0);
        if(!IsIconic(window)||desktopTray.active)return 604;
        ShowWindow(window,SW_RESTORE);
        SendMessageW(window,WM_CLOSE,0,0);
        return IsWindow(window)?605:0;
    }
    if(desktopPrefs.options!=0)return 606;
    if(!capture(L"ODDTAKE Desktop Settings.png",1440,900))return 607;
    click(ShowProduction);
    if(settingsPage||!onDesk()||!hasHit(DeskStage))return 608;
    click(ShowProjects);click(DeskSettings);
    if(!settingsPage)return 609;
    SendMessageW(window,WM_KEYDOWN,VK_ESCAPE,0);UpdateWindow(window);
    if(settingsPage||!projectsPane)return 610;
    click(DeskSettings);
    click(SettingsTray);click(SettingsMinimize);click(SettingsMaximized);
    if(desktopPrefs.options!=(closeToTray|minimizeToTray|startMaximized))return 611;
    SendMessageW(window,WM_CLOSE,0,0);
    if(visible()||!desktopTray.active)return 612;
    SendMessageW(window,trayMessage,trayId,WM_LBUTTONUP);
    if(!visible()||desktopTray.active)return 613;
    SendMessageW(window,WM_SYSCOMMAND,SC_MINIMIZE,0);
    if(visible()||!desktopTray.active)return 614;
    SendMessageW(window,exitMessage,0,0); // Same command used by the tray menu.
    return IsWindow(window)?615:0;
}
