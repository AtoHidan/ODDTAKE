#pragma once

// View only. These estimates never become spoken words, WAV measurements,
// source-cue offsets, edit decisions, or a required field in legacy drafts.
namespace dialogue_timing {
using namespace winrt::Windows::Data::Json;
using Millis=std::uint64_t;
struct Row {Millis begin=0,end=0,pause=0;};
struct Plan {Millis duration=0;std::vector<Row> rows;};
inline constexpr Millis maxMillis=86'400'000;
inline std::optional<Millis> exact(double number,Millis min,Millis max){
    if(!std::isfinite(number)||number<double(min)||number>double(max)||std::floor(number)!=number)return {};
    return Millis(number);
}
inline std::optional<Millis> requested(const JsonObject& doc){
    if(!doc.HasKey(L"requested_seconds"))return {};
    try{return exact(doc.GetNamedNumber(L"requested_seconds"),1,maxMillis/1000);}
    catch(...){return {};}
}
inline std::optional<Plan> read(const JsonObject& doc,unsigned lineCount){
    if(!doc.HasKey(L"estimated_timing")||lineCount<1||lineCount>128)return {};
    try{
        const auto timing=doc.GetNamedObject(L"estimated_timing");
        if(timing.GetNamedNumber(L"version",0)!=1||timing.GetNamedString(L"basis",L"")!=L"text-only")return {};
        const auto estimate=exact(timing.GetNamedNumber(L"estimated_duration_ms"),1,maxMillis);
        const auto trailing=exact(timing.GetNamedNumber(L"estimated_trailing_hold_ms"),0,maxMillis);
        const auto lines=timing.GetNamedArray(L"turns");
        if(!estimate||!trailing||lines.Size()!=lineCount)return {};
        Plan plan;plan.duration=*estimate;plan.rows.reserve(lineCount);
        Millis previous=0;
        for(unsigned i=0;i<lineCount;++i){
            const auto row=lines.GetObjectAt(i);
            if(row.GetNamedNumber(L"turn_index")!=i+1)return {};
            const auto begin=exact(row.GetNamedNumber(L"estimated_start_ms"),previous,*estimate);
            const auto end=exact(row.GetNamedNumber(L"estimated_end_ms"),begin?*begin+1:1,*estimate);
            const auto pause=exact(row.GetNamedNumber(L"estimated_pause_before_ms"),0,*estimate);
            if(!begin||!end||!pause||*begin-previous!=*pause)return {};
            const auto reasons=row.GetNamedArray(L"pause_reasons");
            if(reasons.Size()>4)return {};
            for(const auto& reason:reasons)if(reason.GetString().size()>32)return {};
            plan.rows.push_back({*begin,*end,*pause});previous=*end;
        }
        if(previous+*trailing!=*estimate)return {};
        return plan;
    }catch(...){return {};}
}
inline std::wstring time(Millis ms,bool decimal){
    // Tenths are for readability, not sub-second playback precision.
    const auto ticks=decimal?(ms+50)/100:ms/1000;
    const auto whole=decimal?ticks/10:ticks;
    const auto seconds=whole%60;
    auto out=std::to_wstring(whole/60)+L":"+(seconds<10?L"0":L"")+std::to_wstring(seconds);
    if(decimal)out+=L"."+std::to_wstring(ticks%10);
    return out;
}
inline std::wstring line(const std::wstring& speaker,const std::wstring& words,const Row* estimate){
    if(!estimate)return speaker+L": "+words+L"\r\n\r\n";
    return speaker+L"    "+time(estimate->begin,true)+L"–"+time(estimate->end,true)+L"\r\n"+words+L"\r\n\r\n";
}
}

