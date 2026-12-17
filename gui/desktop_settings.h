#pragma once
#include <shellapi.h>
#include <filesystem>
#include <string>

namespace desktop_settings {
enum Option : unsigned { closeToTray=1, minimizeToTray=2, startMaximized=4 };
inline constexpr UINT trayMessage=WM_APP+138;
inline constexpr UINT exitMessage=WM_APP+139;
inline constexpr UINT trayId=1;

struct Preferences {
    std::filesystem::path file;
    unsigned options=0;
    bool has(Option option)const{return (options&option)!=0;}
    void load(){
        options=file.empty()?0:GetPrivateProfileIntW(L"Desktop",L"WindowOptions",0,file.c_str())&7;
    }
    bool save(unsigned next){
        if(file.empty())return false;
        std::error_code error;
        std::filesystem::create_directories(file.parent_path(),error);
        if(error||!WritePrivateProfileStringW(L"Desktop",L"WindowOptions",std::to_wstring(next).c_str(),file.c_str()))
            return false;
        options=next;
        return true;
    }
};

struct Tray {
    bool active=false;
    UINT taskbarCreated=RegisterWindowMessageW(L"TaskbarCreated");
    NOTIFYICONDATAW data(HWND owner)const{
        NOTIFYICONDATAW d{};d.cbSize=sizeof(d);d.hWnd=owner;d.uID=trayId;
        d.uFlags=NIF_MESSAGE|NIF_ICON|NIF_TIP;d.uCallbackMessage=trayMessage;
        d.hIcon=reinterpret_cast<HICON>(SendMessageW(owner,WM_GETICON,ICON_SMALL,0));
        if(!d.hIcon)d.hIcon=LoadIconW(nullptr,IDI_APPLICATION);
        wcscpy_s(d.szTip,L"ODDTAKE");
        return d;
    }
    bool add(HWND owner){
        auto d=data(owner);
        active=Shell_NotifyIconW(NIM_ADD,&d)!=FALSE;
        return active;
    }
    void remove(HWND owner){
        if(!active)return;
        auto d=data(owner);
        Shell_NotifyIconW(NIM_DELETE,&d);
        active=false;
    }
    bool hide(HWND owner){
        if(!active&&!add(owner))return false;
        ShowWindow(owner,SW_HIDE);
        return true;
    }
    void restore(HWND owner,bool focus=true){
        ShowWindow(owner,IsIconic(owner)?SW_RESTORE:focus?SW_SHOW:SW_SHOWNOACTIVATE);
        remove(owner);
        if(focus)SetForegroundWindow(owner);
    }
    void menu(HWND owner){
        auto menu=CreatePopupMenu();
        if(!menu)return;
        constexpr UINT open=1,quit=2;
        AppendMenuW(menu,MF_STRING,open,L"Open ODDTAKE");
        SetMenuDefaultItem(menu,open,FALSE);
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        AppendMenuW(menu,MF_STRING,quit,L"Exit ODDTAKE");
        POINT cursor{};GetCursorPos(&cursor);
        SetForegroundWindow(owner);
        const auto choice=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTBUTTON,cursor.x,cursor.y,0,owner,nullptr);
        DestroyMenu(menu);
        PostMessageW(owner,WM_NULL,0,0);
        if(choice==open)restore(owner);
        if(choice==quit)PostMessageW(owner,exitMessage,0,0);
    }
};
}
