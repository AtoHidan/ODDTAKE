#pragma once

// Measures presentation timing and inherited copy cadence from decoded video.
// It deliberately does not infer frame rate from nominal metadata alone or
// turn a low-motion picture into an interpolation/editing decision.
#include <fstream>
#include <regex>

namespace oddtake {
struct PresentedFrame {
    std::int64_t pts, duration;
    Time width, height, sar_num, sar_den;
    std::string checksum;
};
struct Presentation {
    Time tick_num=0, tick_den=0;
    std::vector<PresentedFrame> frames;
};

inline Presentation read_presentation(const fs::path& log, const fs::path& media, Time fps) {
    // Exact FFmpeg filter input time base, not its rounded human-readable FPS.
    const std::regex rate(R"(config in time_base:\s*(\d+)/(\d+),\s*frame_rate:\s*(\d+)/(\d+))");
    const std::regex number(R"(\bn:\s*(\d+)\s+pts:\s*(-?\d+)\s+)");
    const std::regex duration(R"(\bduration:\s*(\d+)\b)");
    const std::regex dimensions(R"(\bs:(\d+)x(\d+)\b)");
    const std::regex sar(R"(\bsar:(\d+)/(\d+)\b)");
    const std::regex digest(R"(\bplane_checksum:\[([A-Fa-f0-9 ]+)\])");
    Presentation out;
    std::ifstream lines(log, std::ios::binary);
    for(std::string line;std::getline(lines,line);) {
        if(line.find("[Parsed_showinfo_")==std::string::npos) continue;
        std::smatch m;
        if(std::regex_search(line,m,rate)) {
            const auto num=std::stoull(m[1].str()), den=std::stoull(m[2].str());
            const auto fps_num=std::stoull(m[3].str()), fps_den=std::stoull(m[4].str());
            const double actual=fps_den ? static_cast<double>(fps_num)/static_cast<double>(fps_den) : 0.;
            if(std::abs(actual-static_cast<double>(fps))>.02)
                reject("Expected a video at "+std::to_string(fps)+" fps, found "+std::to_string(actual)+": "+utf8(media));
            if(!num||!den||(out.tick_den&&(num!=out.tick_num||den!=out.tick_den)))
                reject("Missing or changing presentation time base: "+utf8(media));
            out.tick_num=num;out.tick_den=den;
        }else if(line.find(" n:")!=std::string::npos) {
            PresentedFrame f{};
            if(!std::regex_search(line,m,number)||std::stoull(m[1].str())!=out.frames.size())
                reject("Missing or discontinuous decoded frame index/PTS: "+utf8(media));
            f.pts=std::stoll(m[2].str());
            if(std::regex_search(line,m,duration))f.duration=std::stoll(m[1].str());
            if(!std::regex_search(line,m,dimensions))reject("Missing decoded picture size: "+utf8(media));
            f.width=std::stoull(m[1].str()); f.height=std::stoull(m[2].str());
            if(std::regex_search(line,m,sar)) { f.sar_num=std::stoull(m[1].str()); f.sar_den=std::stoull(m[2].str()); }
            if(!f.width||!f.height||!std::regex_search(line,m,digest))
                reject("Missing decoded pixel checksums: "+utf8(media));
            f.checksum=m[1].str();
            out.frames.push_back(std::move(f));
        }
    }
    if(!out.tick_den||out.frames.empty())reject("No decoded video frames or readable video frame rate: "+utf8(media));
    return out;
}

inline void verify_presentation(const Presentation& p, Time offset, Time count, Time fps,
                                const std::string& section) {
    auto range=std::span(p.frames).subspan(static_cast<std::size_t>(offset),static_cast<std::size_t>(count));
    const auto period=static_cast<double>(p.tick_den)/static_cast<double>(p.tick_num)/static_cast<double>(fps);
    // Allow normal container tick rounding (e.g. 41/42 ms at 24 fps), but
    // never allow an extra full frame where the period is exactly representable.
    const auto slop=std::abs(period-std::round(period))<1e-8 ? 1e-6 : 1.000001;
    for(std::size_t i=0;i<range.size();++i) {
        const double elapsed=static_cast<double>(range[i].pts)-static_cast<double>(range.front().pts);
        const double interval=i?static_cast<double>(range[i].pts)-static_cast<double>(range[i-1].pts):period;
        const double declared=range[i].duration>0?static_cast<double>(range[i].duration):period;
        if(interval<=0||std::abs(interval-period)>slop||
           std::abs(elapsed-period*static_cast<double>(i))>slop||
           std::abs(declared-period)>slop) {
            reject("Nonuniform presentation cadence in "+section+" at frame "+std::to_string(offset+i)
                   +" (interval "+std::to_string(interval)+", duration "+std::to_string(declared)
                   +", expected "+std::to_string(period)+" time-base ticks). "
                    "A fixed-frame cut would silently retime this source; supply a reviewed constant-cadence take.");
        }
    }
}

struct ExportNotes {
    Json summary;
    Time period=0;
};

inline ExportNotes export_notes(const Presentation& p,Time offset,Time count,Time fps,
                                Time output_width,Time output_height) {
    const auto range=std::span(p.frames).subspan(static_cast<std::size_t>(offset),static_cast<std::size_t>(count));
    const auto& first=range.front();
    Time repeats=0,current=1,largest=1;
    std::vector<Time> updates;
    for(std::size_t i=1;i<range.size();++i) {
        const auto& a=range[i-1];const auto& b=range[i];
        if(a.width==b.width&&a.height==b.height&&a.checksum==b.checksum) {
            ++repeats;largest=std::max(largest,++current);
        }else {updates.push_back(i);current=1;}
    }
    // A real sustained pose or a brief repeated patch is not evidence that
    // the whole clip was up-converted from a lower update cadence.
    Time period=0;
    if(range.size()>=16&&updates.size()>=4) {
        std::map<Time,Time> gaps;
        for(std::size_t i=1;i<updates.size();++i)++gaps[updates[i]-updates[i-1]];
        for(const auto& [gap,hits]:gaps) {
            if(gap<2||gap>8||hits*5<(updates.size()-1)*4||
               updates.front()>gap||range.size()-updates.back()>gap)continue;
            period=gap;break;
        }
    }
    const auto fit=std::min(static_cast<double>(output_width)/static_cast<double>(first.width),
                            static_cast<double>(output_height)/static_cast<double>(first.height));
    Json result(Json::Type::object);
    result.object={
        {"decoded_width",Json::integer(first.width)},{"decoded_height",Json::integer(first.height)},
        {"fit_scale_percent",Json::integer(static_cast<Time>(std::llround(fit*100)))},
        {"resolution_relation",Json::string(fit>1.00001?"upscaled_for_canvas":fit<.99999?"downscaled_for_canvas":"native_pixels")},
        {"nominal_fps",Json::integer(fps)},{"compared_pairs",Json::integer(count-1)},
        {"matching_pixel_checksum_pairs",Json::integer(repeats)},{"longest_matching_run_frames",Json::integer(largest)},
        {"periodic_hold_interval_frames",period?Json::integer(period):Json{}},
    };
    return {std::move(result), period};
}
}
