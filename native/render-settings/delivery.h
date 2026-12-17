#pragma once

// A sealed delivery raster, independent of diffusion/model and timeline.
#include "../dialogue-assembly/json.h"
#include <array>
#include <cstdint>
#include <optional>
#include <stdexcept>

namespace oddtake::delivery {
using Count = std::uint64_t;
struct Preset {
    std::string_view key;
    Count width,height,sar_num,sar_den;
};
inline constexpr std::string_view policy = "same-aspect-lanczos";
inline constexpr std::array presets{
    Preset{"480p",854,480,1280,1281},
    Preset{"720p",1280,720,1,1},
    Preset{"1080p",1920,1080,1,1},
    Preset{"1440p",2560,1440,1,1},
    Preset{"4k",3840,2160,1,1}
};
struct Selection {
    Preset preset;
    Count working_width,working_height;
};
inline Selection choose(const Json& request,Count work_w,Count work_h) {
    if(request.type!=Json::Type::object||request.object.size()!=2||
       request.get("preset").type!=Json::Type::string||
       request.get("policy").type!=Json::Type::string||request.get("policy").text!=policy)
        throw std::runtime_error("Delivery needs an explicit preset and same-aspect-lanczos policy");
    if(work_w<2||work_w>3840||work_h<2||work_h>2160||work_w%2||work_h%2||work_w*9!=work_h*16)
        throw std::runtime_error("Widescreen delivery needs exact 16:9 working frames; no crop or stretch");
    for(const auto& preset:presets) {
        if(preset.key==request.get("preset").text) return Selection{preset,work_w,work_h};
    }
    throw std::runtime_error("Unknown delivery preset: use 480p, 720p, 1080p, 1440p or 4k");
}
inline Json snapshot(const Selection& s) {
    const auto& p=s.preset;
    const auto label=p.width==s.working_width&&p.height==s.working_height?"none":
        p.height>s.working_height?"lanczos-upscale":"lanczos-downscale";
    Json out(Json::Type::object);
    out.object={{"preset",Json::string(std::string(p.key))},{"policy",Json::string(std::string(policy))},
        {"width",Json::integer(p.width)},{"height",Json::integer(p.height)},
        {"working_width",Json::integer(s.working_width)},{"working_height",Json::integer(s.working_height)},
        {"sar_num",Json::integer(p.sar_num)},{"sar_den",Json::integer(p.sar_den)},{"resize",Json::string(label)}};
    return out;
}
inline Selection sealed(const Json& data,Count work_w,Count work_h) {
    Json request(Json::Type::object);
    request.object={{"preset",data.get("preset")},{"policy",data.get("policy")}};
    const auto result=choose(request,work_w,work_h);
    if(dump(snapshot(result))!=dump(data))
        throw std::runtime_error("Delivery dimensions, working size or exact pixel aspect differ from the sealed preset");
    return result;
}
} // namespace oddtake::delivery
