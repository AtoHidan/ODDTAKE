#pragma once

#include <windows.h>
#include <mmsystem.h>
#include "voice_live_eq.h"

namespace oddtake::voiceeq::live {
class WaveSink {
    HANDLE wake{};
    HWAVEOUT wave{};
    std::array<WAVEHDR, queueDepth> headers{};
    std::size_t prepared=0;
    bool paused=false;
public:
    explicit WaveSink(HANDLE event):wake(event){}
    WaveSink(const WaveSink&)=delete;
    WaveSink& operator=(const WaveSink&)=delete;

    bool open(Queue& ring) {
        WAVEFORMATEX fmt={WAVE_FORMAT_PCM,1,sampleRate,2*sampleRate,2,16,0};
        if(waveOutOpen(&wave,WAVE_MAPPER,&fmt,reinterpret_cast<DWORD_PTR>(wake),0,CALLBACK_EVENT)!=MMSYSERR_NOERROR){
            wave=nullptr;return false;
        }
        // Queue the complete first ring before the device starts draining.
        // On drivers that don't implement pause-before-first-write, keep
        // normal WaveOut semantics and the larger ring's scheduling margin.
        paused=waveOutPause(wave)==MMSYSERR_NOERROR;
        for(std::size_t i=0;i<ring.size();++i){
            auto& hdr=headers[i];
            hdr.lpData=reinterpret_cast<LPSTR>(ring[i].data());
            hdr.dwBufferLength=DWORD(ring[i].size()*sizeof(std::int16_t));
            if(waveOutPrepareHeader(wave,&hdr,sizeof hdr)!=MMSYSERR_NOERROR)return false;
            ++prepared;
        }
        return true;
    }
    bool submit(std::size_t i) {return waveOutWrite(wave,&headers[i],sizeof(WAVEHDR))==MMSYSERR_NOERROR;}
    bool begin(){return !paused||waveOutRestart(wave)==MMSYSERR_NOERROR;}
    bool writable(std::size_t i) const {
        return (*static_cast<const volatile DWORD*>(&headers[i].dwFlags)&WHDR_DONE)!=0;
    }
    // A completion is normally event-driven. Poll defensively on a short
    // timeout when a driver coalesces notifications or delays delivery.
    bool wait(){return WaitForSingleObject(wake,8)!=WAIT_FAILED;}
    void close() {
        if(!wave)return;
        waveOutReset(wave);
        for(std::size_t i=0;i<prepared;++i)waveOutUnprepareHeader(wave,&headers[i],sizeof(WAVEHDR));
        waveOutClose(wave);wave=nullptr;prepared=0;
    }
};

// Main/UI owns start/stop and a single worker owns WaveOut and its buffer
// ring. Changes only publish a parameter snapshot: no reset, reopen, rewind,
// or buffer lifetime changes in response to sliders.
class Preview {
    HANDLE event{};
    std::thread worker;
    Control control;
public:
    Preview()=default;
    Preview(const Preview&)=delete;
    Preview& operator=(const Preview&)=delete;
    ~Preview(){stop();}

    State state() const {return control.state.load();}
    bool running() const {const auto s=state();return s==State::starting||s==State::looping;}
    int peak() const {return control.peak.load();}
    void set(Parameters p){control.params.store(pack(p));}
    bool start(std::span<const std::int16_t> pcm, Parameters p) {
        if(pcm.empty())return false;
        stop();
        event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        if(!event){control.state.store(State::lost);return false;}
        try{
            std::vector<std::int16_t> audio(pcm.begin(),pcm.end());
            control.stop.store(false);control.peak.store(0);set(p);
            control.state.store(State::starting);
            worker=std::thread([this,source=std::move(audio)]{
                SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_ABOVE_NORMAL);
                WaveSink sink(event);
                run(source,control,sink);
            });
        }catch(...){
            CloseHandle(event);event=nullptr;control.state.store(State::lost);return false;
        }
        return true;
    }
    void stop() {
        if(event){
            control.stop.store(true);
            SetEvent(event);
            if(worker.joinable())worker.join();
            CloseHandle(event);event=nullptr;
        }
        control.peak.store(0);control.state.store(State::stopped);
    }
};
} // namespace oddtake::voiceeq::live
