#pragma once

namespace dialogue_workspace {
using namespace Gdiplus;

inline void text(Graphics& graphics,const Rect& bounds,const std::wstring& words,float size,DWORD color,
                 bool heavy=false,const wchar_t* family=L"Segoe UI",bool wrap=true,bool centerY=false){
    if(bounds.Width<1||bounds.Height<1||words.empty())return;
    const RectF area{float(bounds.X),float(bounds.Y),float(bounds.Width),float(bounds.Height)};
    Font font(family,size,heavy?FontStyleBold:FontStyleRegular,UnitPixel);
    StringFormat format(StringFormat::GenericTypographic());
    format.SetFormatFlags(format.GetFormatFlags()|StringFormatFlagsLineLimit|(wrap?0:StringFormatFlagsNoWrap));
    format.SetTrimming(StringTrimmingEllipsisWord);
    if(centerY)format.SetLineAlignment(StringAlignmentCenter);
    SolidBrush paint(color);graphics.DrawString(words.c_str(),-1,&font,area,&format,&paint);
}

inline std::wstring estimated_runtime(double seconds){
    if(!std::isfinite(seconds)||seconds<=0||seconds>86400)return {};
    const int whole=std::max(1,int(std::lround(seconds)));
    auto label=std::wstring(L"Estimated speaking time: ");
    if(whole<60)return label+std::to_wstring(whole)+L" s";
    label+=std::to_wstring(whole/60)+L" min";
    if(whole%60)label+=L" "+std::to_wstring(whole%60)+L" s";
    return label;
}
inline std::wstring runtime_summary(const dialogue_script::Result& result){
    std::wstring value;
    if(result.requestedSeconds)value=L"Target "+dialogue_timing::time(*result.requestedSeconds*1000,false);
    if(result.status==dialogue_script::Status::draft){
        auto estimate=result.lineTiming?L"Text estimate "+dialogue_timing::time(result.lineTiming->duration,true):
                                       estimated_runtime(result.estimatedSeconds);
        if(!estimate.empty())value+=(value.empty()?L"":L"   /   ")+estimate;
    }
    return value;
}
inline std::wstring visual_notes(const dialogue_script::Result& result){
    using namespace dialogue_script;
    if(result.status!=dialogue_script::Status::draft||!result.data||!result.data.HasKey(L"shots"))return {};
    const auto list=result.data.GetNamedArray(L"shots");
    std::wstring out;
    for(unsigned i=0;i<list.Size();i++){
        const auto shot=list.GetObjectAt(i);
        const auto read=[&](const wchar_t* field,size_t cap){
            if(!shot.HasKey(field))return std::wstring{};
            const auto v=shot.GetNamedValue(field);
            if(v.ValueType()!=JsonValueType::String)return std::wstring{};
            const auto value=strip(std::wstring(v.GetString()));
            return plain_view_text(value,cap)?value:std::wstring{};
        };
        const auto framing=read(L"framing",100),action=read(L"action",4000);
        std::wstring heading=framing==L"two_shot"?L"Two-shot":framing==L"evidence_insert"?L"Evidence insert":
            framing==L"return_to_two_shot"?L"Return to two-shot":framing==L"listener_reaction"?L"Listener reaction":framing;
        if(heading.empty()&&action.empty())continue;
        if(heading.empty())heading=L"Shot "+std::to_wstring(i+1);
        for(const auto& [field,where]:{std::pair{L"before_turn",L"Before"},std::pair{L"at_turn",L"On"},std::pair{L"after_turn",L"After"}}){
            if(!shot.HasKey(field))continue;
            const auto value=shot.GetNamedValue(field);
            if(value.ValueType()!=JsonValueType::Number)continue;
            const double n=value.GetNumber();
            if(n>=1&&n<=128&&std::floor(n)==n){
                heading+=L"  /  "+std::wstring(where)+L" line "+std::to_wstring(int(n));break;
            }
        }
        out+=heading+L"\r\n";
        if(!action.empty())out+=action+L"\r\n";
        out+=L"\r\n";
    }
    return out;
}

inline void waveform(Graphics& graphics,const Rect& area,const short* pcm,int count,float progress){
    if(!pcm||count<=0||area.Width<=4||area.Height<=4)return;
    const int columns=area.Width/4;
    const int mid=area.Y+area.Height/2;
    SolidBrush elapsed(studio_chrome::accent),rest(studio_chrome::edgeHot);
    for(int col=0;col<columns;col++){
        int peak=0;
        for(int i=int(std::int64_t(col)*count/columns);i<int(std::int64_t(col+1)*count/columns);i++)
            peak=std::max(peak,std::abs(int(pcm[i])));
        const int half=1+int((area.Height/2-2)*std::sqrt(peak/32768.f));
        graphics.FillRectangle(col<columns*progress?&elapsed:&rest,area.X+4*col,mid-half,2,2*half);
    }
}
}
