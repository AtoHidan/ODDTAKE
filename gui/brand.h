#pragma once
#include "brand_resources.h"
#include <ole2.h>

namespace brand {
using namespace Gdiplus;
inline constexpr DWORD shellWordmark=0xfff2f2f2;
inline std::unique_ptr<Bitmap> mark(HINSTANCE instance) {
    const auto res=FindResourceW(instance,MAKEINTRESOURCEW(IDR_ODDTAKE_JUMP_CUT_MARK),RT_RCDATA);
    if(!res)return {};  // Standalone test builds may omit branding resources.
    const auto bytes=SizeofResource(instance,res);
    const auto data=LockResource(LoadResource(instance,res));
    if(!data||bytes==0||bytes>65536)return {};
    winrt::com_ptr<IStream> stream;
    if(FAILED(CreateStreamOnHGlobal(nullptr,TRUE,stream.put())))return {};
    ULONG wrote=0;
    if(FAILED(stream->Write(data,bytes,&wrote))||wrote!=bytes)return {};
    const LARGE_INTEGER origin{};
    if(FAILED(stream->Seek(origin,STREAM_SEEK_SET,nullptr)))return {};
    std::unique_ptr<Bitmap> raster(Bitmap::FromStream(stream.get()));
    if(!raster||raster->GetLastStatus()!=Ok||raster->GetWidth()!=128||raster->GetHeight()!=128)return {};
    auto mark=std::make_unique<Bitmap>(128,128,PixelFormat32bppPARGB);
    // Materialize the exact PNG before releasing the GDI+ source stream.
    Graphics g(mark.get());g.SetCompositingMode(CompositingModeSourceCopy);
    if(g.DrawImage(raster.get(),Rect(0,0,128,128),0,0,128,128,UnitPixel)!=Ok)return {};
    return mark;
}
class WindowIcon {
    HICON icon{};
public:
    WindowIcon(HINSTANCE instance,int width,int height):
        icon(static_cast<HICON>(LoadImageW(instance,MAKEINTRESOURCEW(IDI_ODDTAKE_JUMP_CUT),
                                           IMAGE_ICON,width,height,0))){}
    ~WindowIcon(){if(icon)DestroyIcon(icon);}
    WindowIcon(const WindowIcon&)=delete;
    WindowIcon& operator=(const WindowIcon&)=delete;
    HICON get()const{return icon;}
    bool sized(int width,int height)const{
        ICONINFO entry{};
        if(!icon||!GetIconInfo(icon,&entry))return false;
        BITMAP bitmap{};
        const bool ok=entry.hbmColor&&GetObjectW(entry.hbmColor,sizeof(bitmap),&bitmap)&&
            bitmap.bmWidth==width&&bitmap.bmHeight==height;
        if(entry.hbmColor)DeleteObject(entry.hbmColor);
        if(entry.hbmMask)DeleteObject(entry.hbmMask);
        return ok;
    }
};
inline constexpr float wordmarkMidY=25.f;
inline void wordmark(Graphics& g,Bitmap* badge,DWORD color) {
    constexpr float badgeSide=30.f,letterScale=98.f/415.4f,letterX=49.f;
    if(badge){
        const auto old=g.GetInterpolationMode();
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        g.DrawImage(badge,RectF(13.f,wordmarkMidY-badgeSide*.5f,badgeSide,badgeSide),0.f,0.f,128.f,128.f,UnitPixel);
        g.SetInterpolationMode(old);
    }
    // Native translation of the seven original even-odd paths in
    // branding/oddtake-wordmark.svg. No font or SVG engine at runtime.
    GraphicsPath art(FillModeAlternate);
    const auto contour=[&](float offset,std::initializer_list<PointF> vertices) {
        std::vector<PointF> local;local.reserve(vertices.size());
        for(const auto& p:vertices)local.emplace_back(letterX+(offset+p.X)*letterScale,
            wordmarkMidY+(p.Y-32.f)*letterScale);
        art.AddPolygon(local.data(),int(local.size()));
    };
    contour(0,{{9,0},{43,0},{52,9},{52,55},{43,64},{9,64},{0,55},{0,9}});
    contour(0,{{11,14},{11,50},{14,53},{38,53},{41,50},{41,14},{38,11},{14,11}});
    for(float d:{60.f,120.f}){
        contour(d,{{0,0},{39,0},{52,13},{52,51},{39,64},{0,64}});
        contour(d,{{11,11},{11,53},{34,53},{41,46},{41,18},{34,11}});
    }
    contour(180,{{0,0},{52,0},{52,11},{31,11},{31,64},{20,64},{20,11},{0,11}});
    contour(238,{{18,0},{34,0},{54,64},{42,64},{38,50},{13,50},{9,64},{-3,64}});
    contour(238,{{17,39},{34,39},{25,11}});
    contour(302,{{0,0},{11,0},{11,28},{37,0},{52,0},{26,30},{53,64},{39,64},{19,39},{11,47},{11,64},{0,64}});
    contour(363,{{0,0},{48,0},{48,11},{11,11},{11,25},{42,25},{42,36},{11,36},{11,53},{48,53},{48,64},{0,64}});
    SolidBrush fill(color);
    Pen stroke(Color(color),4.4f*letterScale);
    stroke.SetLineJoin(LineJoinMiter);stroke.SetMiterLimit(2.f);
    g.FillPath(&fill,&art);
    g.DrawPath(&stroke,&art);
}
}
