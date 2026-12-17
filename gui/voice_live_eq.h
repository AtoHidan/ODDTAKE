#pragma once

// Provider-independent, continuous voice audition stream. Only preview PCM
// is processed; no file, system volume, or production setting is touched.
#include "voice_eq.h"
#include <atomic>
#include <chrono>
#include <thread>

namespace oddtake::voiceeq::live {
// The audio clock must not depend on every WaveOut completion waking us
// within one 10-ms period. Five 20-ms blocks bridge several coalesced or
// late notifications, while controls still update as each block is filled.
inline constexpr int blockFrames = 480; // 20 ms at the native 24 kHz rate.
inline constexpr int queueDepth = 5;
inline constexpr int minLevel = -30, maxLevel = 6;
using Block = std::array<std::int16_t, blockFrames>;
using Queue = std::array<Block, queueDepth>;
enum class State { stopped, starting, looping, lost };

struct Parameters {
    Settings eq{};
    int level = 0;
};

inline std::uint32_t pack(Parameters p) {
    auto band=[](int db){return std::uint32_t(std::clamp(db,minDb,maxDb)-minDb);};
    // The full integer Hz setting is packed losslessly. Zero alone is off.
    return std::uint32_t(lowCutFrequency(p.eq.lowCut))
        | band(p.eq.bass)<<8 | band(p.eq.presence)<<13 | band(p.eq.air)<<18
        | std::uint32_t(p.eq.bypass)<<23
        | std::uint32_t(std::clamp(p.level,minLevel,maxLevel)-minLevel)<<24;
}
inline Parameters unpack(std::uint32_t bits) {
    auto band=[&](int from){return int((bits>>from)&31u)+minDb;};
    return {{int(bits&255u),band(8),band(13),band(18),((bits>>23)&1u)!=0},int((bits>>24)&63u)+minLevel};
}
inline std::uint32_t eqKey(Parameters p) { return pack(p)&((1u<<24)-1); }
inline double levelGain(int db) { return db<=minLevel?0:std::pow(10.0,db/20.0); }

struct Control {
    std::atomic<State> state{State::stopped};
    std::atomic<bool> stop{false};
    std::atomic<std::uint32_t> params{pack({})};
    std::atomic<int> peak{0};
};

class Mixer {
    static constexpr int warmFrames=480, fadeFrames=480, lookAhead=96;
    std::span<const std::int16_t> source;
    std::array<double,warmFrames> history{};
    std::size_t historyHead=0, historySize=0, cursor=0;
    detail::Chain current, incoming;
    Parameters applied{}, target{};
    int fade=0;
    double gain=1, gainTarget=1, headroom=1;
    const double levelGlide=1-std::exp(-1.0/(0.012*sampleRate));
    const double attack=1-std::exp(-1.0/(0.00055*sampleRate));
    const double release=1-std::exp(-1.0/(0.140*sampleRate));
    std::uint64_t clock=0;
    struct Peak {std::uint64_t at;double abs;};
    std::array<Peak,lookAhead+2> maxima{};
    std::size_t maxHead=0, maxCount=0;
    std::array<double,lookAhead> delay{}, ceilings{};

    double drySample() {
        const auto i=cursor;
        // A brief ramp on both sides of the wrap avoids a hard click even on
        // a cut imported mid-word. No samples are skipped, repeated or moved.
        const auto ramp=std::min<std::size_t>(72,source.size()/12);
        const auto edge=std::min(i,source.size()-1-i);
        const double seam=ramp&&edge<ramp?double(edge)/double(ramp):1;
        if(++cursor==source.size())cursor=0;
        return double(source[i])*seam;
    }
    void transition() {
        if(fade||eqKey(target)==eqKey(applied))return;
        incoming=detail::Chain(target.eq);
        const auto start=(historyHead+history.size()-historySize)%history.size();
        for(std::size_t i=0;i<historySize;++i)
            (void)incoming.step(history[(start+i)%history.size()]);
        // Keep the new filter's state separate; interpolate its signal, not
        // coefficients. A rapidly dragged slider coalesces into the latest
        // requested target after the current 20-ms transition finishes.
        applied.eq=target.eq;fade=1;
    }
    double wetSample(double x) {
        transition();
        double v=current.step(x);
        if(fade){
            const auto t=double(fade)/fadeFrames;
            const auto tS=t*t*(3-2*t);
            v=std::lerp(v,incoming.step(x),tS);
            if(++fade>fadeFrames){current=incoming;fade=0;}
        }
        history[historyHead]=x;
        historyHead=(historyHead+1)%history.size();
        historySize=std::min(historySize+1,history.size());
        return v;
    }
    std::int16_t protect(double x,double ceiling) {
        const double magnitude=std::abs(x)/ceiling;
        while(maxCount && clock-maxima[maxHead].at>lookAhead){
            maxHead=(maxHead+1)%maxima.size();--maxCount;
        }
        while(maxCount && maxima[(maxHead+maxCount-1)%maxima.size()].abs<=magnitude)--maxCount;
        maxima[(maxHead+maxCount)%maxima.size()]={clock,magnitude};++maxCount;
        const double bound=maxima[maxHead].abs;
        // The gentle guard only engages above -1 dBFS. Lookahead lets the
        // attack precede the peak, while the final bound cannot clip.
        const double aim=bound>1?1/bound:1.0;
        headroom+=(aim-headroom)*(aim<headroom?attack:release);
        const auto slot=std::size_t(clock%delay.size());
        const double out=delay[slot], limit=ceilings[slot];
        delay[slot]=x;ceilings[slot]=ceiling;++clock;
        const double safe=std::abs(out)>limit?limit/std::abs(out):1.0;
        const auto limited=std::clamp(out*std::min(headroom,safe),-fullScale,fullScale-1);
        return static_cast<std::int16_t>(std::lround(limited));
    }
public:
    Mixer(std::span<const std::int16_t> pcm, Parameters p):source(pcm),
        current(p.eq),incoming(p.eq),applied(p),target(p),gain(levelGain(p.level)),gainTarget(gain){}
    void set(Parameters p) {target=p;gainTarget=levelGain(p.level);}
    int fill(Block& block) {
        if(source.empty()){block.fill(0);return 0;}
        int peak=0;
        for(auto& sample:block){
            const auto wet=wetSample(drySample());
            gain+=(gainTarget-gain)*levelGlide;
            const double ceiling=fade||active(applied.eq)||gain>1.00001?peakTarget:fullScale;
            sample=protect(wet*gain,ceiling);
            peak=std::max(peak,std::abs(int(sample)));
        }
        return peak;
    }
};

// Audio backend contract: open() binds a fixed PCM ring, writable() lists
// completed buffers, submit() queues in strict order, begin() releases
// the primed ring, and wait() either
// sleeps to the backend event or reports its handle failing. Always close
// before the stack ring can go out of scope.
template<class Output>
void run(std::span<const std::int16_t> pcm,Control& c,Output& out) {
    Queue ring{};
    struct ScopedClose {Output& out;~ScopedClose(){out.close();}} cleanup{out};
    auto end=[&](State status){c.peak.store(0);c.state.store(status);};
    if(c.stop.load()||pcm.empty()){end(State::stopped);return;}
    if(!out.open(ring)){end(State::lost);return;}
    const auto initial=c.params.load();
    Mixer mixer(pcm,unpack(initial));
    for(std::size_t i=0;i<ring.size();++i){
        if(c.stop.load()){end(State::stopped);return;}
        c.peak.store(mixer.fill(ring[i]));
        if(!out.submit(i)){end(State::lost);return;}
    }
    if(c.stop.load()){end(State::stopped);return;}
    if(!out.begin()){end(State::lost);return;}
    c.state.store(State::looping);
    std::size_t next=0;
    auto setting=initial;
    auto last=std::chrono::steady_clock::now();
    while(!c.stop.load()){
        if(!out.wait()){end(c.stop.load()?State::stopped:State::lost);return;}
        // Preserve stream order even if more than one device buffer has
        // finished by the time the event arrives.
        for(std::size_t i=0;i<ring.size()&&!c.stop.load()&&out.writable(next);++i){
            const auto p=c.params.load();
            if(p!=setting){setting=p;mixer.set(unpack(p));}
            c.peak.store(mixer.fill(ring[next]));
            if(!out.submit(next)){end(c.stop.load()?State::stopped:State::lost);return;}
            next=(next+1)%ring.size();
            last=std::chrono::steady_clock::now();
        }
        if(std::chrono::steady_clock::now()-last>std::chrono::milliseconds(1500)){
            end(State::lost);return;
        }
    }
    end(State::stopped);
}
} // namespace oddtake::voiceeq::live
