#pragma once
#include "workspace_palette.h"

namespace scene_composer {
namespace paint=workspace_palette;
inline constexpr DWORD surface=0xff1f1f1f,edge=paint::controlEdge,focus=paint::focus,
    control=paint::raised,hot=paint::hover,quiet=paint::quiet,paper=paint::ink,
    primary=paint::primary,primaryHot=paint::primaryHot,primaryInk=paint::onPrimary;
inline LRESULT brush(HDC dc){
    constexpr COLORREF background=paint::native(surface);
    SetTextColor(dc,paint::native(paper));
    SetBkColor(dc,background);
    SetDCBrushColor(dc,background);
    return LRESULT(GetStockObject(DC_BRUSH));
}
inline void cue(HWND edit,HDC dc){
    if(!dc||GetFocus()==edit||GetWindowTextLengthW(edit))return;
    RECT rect{};
    SendMessageW(edit,EM_GETRECT,0,reinterpret_cast<LPARAM>(&rect));
    if(rect.right<=rect.left||rect.bottom<=rect.top)return;
    const auto saved=SaveDC(dc);
    if(!saved)return;
    if(const auto font=HFONT(SendMessageW(edit,WM_GETFONT,0,0)))SelectObject(dc,font);
    SetBkMode(dc,TRANSPARENT);
    SetTextColor(dc,paint::native(quiet));
    DrawTextW(dc,L"Describe the scene you want to make...",-1,&rect,DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);
    RestoreDC(dc,saved);
}
} // namespace scene_composer
