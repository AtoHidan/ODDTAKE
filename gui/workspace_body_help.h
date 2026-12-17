#pragma once
#include "studio_chrome.h"

namespace workspace_body_help {
// Purpose and next-step copy, not headings, action labels, badges or user text.
// Prefer the Windows UI text face and use the app's existing font fallback.
inline constexpr float size=16.5f;
inline constexpr DWORD ink=workspace_palette::muted;

class Style {
    studio_chrome::SupportingTextFamily family{L"Segoe UI Variable Text"};
    static void layout(Gdiplus::StringFormat& format){
        using namespace Gdiplus;
        format.SetFormatFlags(format.GetFormatFlags()|StringFormatFlagsLineLimit);
        format.SetTrimming(StringTrimmingEllipsisWord);
        format.SetLineAlignment(StringAlignmentNear);
    }
public:
    void draw(Gdiplus::Graphics& g,const Gdiplus::RectF& area,const std::wstring& text)const{
        using namespace Gdiplus;
        if(text.empty()||area.Width<=0||area.Height<=0)return;
        Font font(family.get(),size,FontStyleRegular,UnitPixel);
        StringFormat format(StringFormat::GenericTypographic());
        layout(format);
        SolidBrush brush(ink);
        g.DrawString(text.c_str(),-1,&font,area,&format,&brush);
    }
#if defined(ODDTAKE_TEST_MODEL_HUB)
    bool fits(Gdiplus::Graphics& g,float width,float height,const std::wstring& text)const{
        using namespace Gdiplus;
        Font font(family.get(),size,FontStyleRegular,UnitPixel);
        StringFormat format(StringFormat::GenericTypographic());
        layout(format);
        RectF used;INT fitted=0;
        return g.MeasureString(text.c_str(),int(text.size()),&font,RectF(0.f,0.f,width,height),
                               &format,&used,&fitted,nullptr)==Ok&&fitted==int(text.size());
    }
#endif
};
} // namespace workspace_body_help
