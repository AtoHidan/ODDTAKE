#pragma once
#include <windows.h>

// Paint roles only. Soft White branding is owned separately by brand.h.
// Neutral charcoal keeps project artwork and status copy distinct from chrome.
namespace workspace_palette {
inline constexpr DWORD canvas=0xff141414, inset=0xff191919, panel=0xff202020,
    field=0xff242424, raised=0xff2a2a2a, hover=0xff303030, pressed=0xff272727,
    selection=0xff3a3a3a, edge=0xff393939, controlEdge=0xff505050,
    edgeHot=0xff767676, selectedEdge=0xff898989, focus=0xffd0d0d0,
    ink=0xfff2ebdd, muted=0xffcbc4b9, quiet=0xffaaa59d, detail=0xffd8d0c3,
    primary=0xffe6e1d8, primaryHot=0xfff3efe7, primaryPressed=0xffccc6bb,
    onPrimary=0xff1b1b1b, track=0xff565656, playhead=0xffd7d1c5,
    warningFill=0xff302720, warningEdge=0xff705d49, warningInk=0xfff0cca0,
    errorFill=0xff322424, errorEdge=0xff805252, errorInk=0xfff4b7b3,
    closeHover=0xff8a3033;

inline constexpr COLORREF native(DWORD color){
    return RGB((color>>16)&255,(color>>8)&255,color&255);
}
inline constexpr DWORD translucent(DWORD color,DWORD alpha){
    return (color&0x00ffffff)|(alpha<<24);
}
}
