#pragma once

#include "../native/render-settings/delivery.h"

// The GUI side of the optional delivery settings contract. The local
// readiness and Create video workers must echo the complete normalized
// selection before the UI trusts it. Working dimensions never change here.
namespace production_desk::delivery {
using namespace winrt::Windows::Data::Json;
namespace spec=oddtake::delivery;
using Pixels=spec::Count;
enum class Preset { working, p480, p720, p1080, p1440, p2160 };
inline constexpr UINT working=1,first=2;
inline const spec::Preset& selected(Preset preset){return spec::presets.at(std::size_t(preset)-1);}
inline std::wstring name(const spec::Preset& option){
    return option.key=="4k"?std::wstring(L"4K"):std::wstring(winrt::to_hstring(option.key));
}
inline bool compatible(Pixels width,Pixels height){
    return width>=2&&width<=3840&&height>=2&&height<=2160&&width%2==0&&height%2==0&&width*9==height*16;
}
inline bool compatible(Preset preset,Pixels width,Pixels height){return preset==Preset::working||compatible(width,height);}
inline std::string_view resize(const spec::Preset& option,Pixels workingWidth,Pixels workingHeight){
    if(option.width==workingWidth&&option.height==workingHeight)return "none";
    return option.height>workingHeight?"lanczos-upscale":"lanczos-downscale";
}
inline std::wstring buttonText(Preset preset,Pixels width,Pixels height){
    if(preset==Preset::working)return L"Same as working";
    const auto& option=selected(preset);
    const auto effect=resize(option,width,height);
    return name(option)+(effect=="lanczos-upscale"?L" upscale":effect=="lanczos-downscale"?L" resize":L" native");
}
inline std::wstring note(Preset preset,Pixels width,Pixels height){
    if(!compatible(width,height))return L"Choose 1024 × 576 working size for 16:9 delivery.";
    if(preset==Preset::working)return L"Delivery applies only to export after the takes are reviewed.";
    const auto& option=selected(preset);
    const auto effect=resize(option,width,height);
    return L"Reviewed export: "+std::to_wstring(option.width)+L" × "+std::to_wstring(option.height)+
           (effect=="lanczos-upscale"?L" (upscaled, no crop).":effect=="lanczos-downscale"?L" (resized, no crop).":L" (no resize).");
}
inline bool apply(UINT command,Preset& preset,Pixels width,Pixels height){
    if(command==working){preset=Preset::working;return true;}
    if(command<first||std::size_t(command-first)>=spec::presets.size()||!compatible(width,height))return false;
    preset=Preset(command-first+1);return true;
}
inline HMENU menu(Preset preset,Pixels width,Pixels height){
    const auto popup=CreatePopupMenu();
    if(!popup)return nullptr;
    auto add=[&](UINT command,const std::wstring& label,bool enable=true,bool checked=false){
        return AppendMenuW(popup,MF_STRING|(enable?0:MF_GRAYED)|(checked?MF_CHECKED:0),command,label.c_str())!=FALSE;
    };
    bool ok=add(working,L"Same as working size",true,preset==Preset::working);
    if(compatible(width,height)){
        ok=ok&&AppendMenuW(popup,MF_SEPARATOR,0,nullptr);
        for(std::size_t i=0;i<spec::presets.size()&&ok;++i){
            const auto& option=spec::presets[i];
            const auto effect=resize(option,width,height);
            const auto text=name(option)+L"  "+std::to_wstring(option.width)+L" × "+std::to_wstring(option.height)+
                (effect=="lanczos-upscale"?L" (upscale)":effect=="lanczos-downscale"?L" (resize)":L" (native)");
            ok=add(first+UINT(i),text,true,preset==Preset(i+1));
        }
    }else ok=ok&&AppendMenuW(popup,MF_SEPARATOR,0,nullptr)&&add(99,L"Choose 1024 × 576 working size for 16:9 delivery",false);
    if(!ok){DestroyMenu(popup);return nullptr;}
    return popup;
}
inline void writeRequest(oddtake::Json& settings,Preset preset,Pixels width,Pixels height){
    if(preset==Preset::working)return;
    if(!compatible(width,height))throw std::runtime_error("Choose a 16:9 working size for the selected delivery preset");
    namespace b=oddtake::render_settings;
    auto request=b::object();
    request.object={{"preset",b::text(selected(preset).key)},{"policy",b::text(spec::policy)}};
    settings.object.emplace("delivery",std::move(request));
}
inline bool verified(const JsonObject& report,Preset preset,Pixels width,Pixels height){
    if(preset==Preset::working)return !report.HasKey(L"delivery");
    if(!compatible(width,height)||!report.HasKey(L"delivery"))return false;
    const auto row=oddtake::JsonReader(winrt::to_string(report.GetNamedObject(L"delivery").Stringify()),true).parse();
    return oddtake::dump(row)==oddtake::dump(spec::snapshot({selected(preset),width,height}));
}
}
