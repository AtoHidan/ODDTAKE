#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace oddtake {
template<class Plan>
std::vector<std::wstring> assembly_encode_arguments(const Plan& plan, const std::filesystem::path& candidate) {
    const auto w = [](auto n) { return std::to_wstring(n); };
    auto fps = w(plan.fps), width = w(plan.width), height = w(plan.height);
    const std::vector<std::wstring> base{L"-nostdin", L"-hide_banner", L"-v", L"error"};
    auto args = base;
    std::wstring filters, inputs;
    for (std::size_t i = 0; i < plan.slots.size(); ++i) {
        const auto& slot = plan.slots[i];
        auto index = w(i), stream = L"[v" + index + L"]";
        // FFmpeg treats -threads before -i as an input decoder option.
        // Match draft and verification lanes: one decode thread per shot,
        // rather than one auto-sized pool per input in the whole film.
        args.insert(args.end(), {L"-threads", L"1", L"-i", slot.source.native()});
        filters += L"[" + index + L":v:0]trim=start_frame=" + w(slot.offset) + L":end_frame=" + w(slot.offset + slot.frames)
            + L",settb=1/" + fps + L",setpts=N,scale=" + width + L":" + height;
        if(plan.delivery_size) {
            const auto& p=plan.delivery_size->preset;
            filters += L":flags=lanczos,setsar=" + w(p.sar_num) + L"/" + w(p.sar_den) + L":max=65535";
        } else {
            filters += L":force_original_aspect_ratio=decrease:force_divisible_by=2,pad=" + width + L":" + height
                + L":(ow-iw)/2:(oh-ih)/2,setsar=1";
        }
        filters += L",format=yuv420p" + stream + L";";
        inputs += stream;
    }
    auto count = w(plan.slots.size());
    filters += inputs + L"concat=n=" + count + L":v=1:a=0[j];[j]settb=1/" + fps + L",setpts=N[out]";
    args.insert(args.end(), {L"-i", plan.audio.native(), L"-filter_complex_threads", L"1", L"-filter_complex", filters,
        L"-map", L"[out]", L"-map", count + L":a:0", L"-fps_mode", L"passthrough",
        L"-c:v", L"libx264", L"-preset", L"fast", L"-crf", L"16", L"-c:a", L"aac", L"-b:a", L"160k",
        L"-movflags", L"+faststart", candidate.native()});
    return args;
}
} // namespace oddtake
