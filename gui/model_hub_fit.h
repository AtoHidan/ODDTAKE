#pragma once
// No inference, no driver probes, no benchmark guessed from download size.
// "Good fit" means a known successful ODDTAKE workload on matching hardware,
// not full-speed inference, arbitrary resolutions, or sufficient free memory now.
#include <windows.h>
#include <intrin.h>
#include <string>
#include <filesystem>
#include <cstring>
namespace model_hub {
enum class Rating { good, possible, unsupported };
struct Verdict{
    Rating rating;
    const wchar_t* reason;
    const wchar_t* label()const{
        return rating==Rating::good?L"Good fit":rating==Rating::unsupported?L"Won\u2019t fit":L"Might fit";
    }
};
enum class Pack { ornith,qwen,ltx,custom,designer,kokoro,lessac,ryan,dream };
struct Link {const wchar_t* publisher;const wchar_t* page;};
// Public model pages, never an installer, never a user-provided target. Conversions
// are deliberately labeled as such. The publisher page may not host the local format.
inline Link linkFor(Pack pack){
    switch(pack){
    case Pack::ornith:return {L"PocketAiHub",L"https://huggingface.co/PocketAiHub/Ornith-1.5-9B-Abliterated-GGUF"};
    case Pack::qwen:return {L"Qwen",L"https://huggingface.co/Qwen/Qwen3-14B-GGUF"};
    case Pack::ltx:return {L"Lightricks (base)",L"https://huggingface.co/Lightricks/LTX-2.5"};
    case Pack::custom:return {L"Qwen (base)",L"https://huggingface.co/Qwen/Qwen3-TTS-12Hz-1.7B-CustomVoice"};
    case Pack::designer:return {L"Qwen (base)",L"https://huggingface.co/Qwen/Qwen3-TTS-12Hz-1.7B-VoiceDesign"};
    case Pack::kokoro:return {L"hexgrad (base)",L"https://huggingface.co/hexgrad/Kokoro-82M"};
    case Pack::lessac:return {L"Piper voices",L"https://huggingface.co/rhasspy/piper-voices/tree/main/en/en_US/lessac/medium"};
    case Pack::ryan:return {L"Piper voices",L"https://huggingface.co/rhasspy/piper-voices/tree/main/en/en_US/ryan/medium"};
    case Pack::dream:return {L"Lykon",L"https://huggingface.co/Lykon/DreamShaper"};
    }
    return {L"",nullptr};
}
inline std::wstring cpuName(){
#if defined(_M_X64) || defined(_M_IX86)
    int registers[4]{};
    __cpuid(registers,int(0x80000000u));
    if(unsigned(registers[0])>=0x80000004u){
        char text[49]{};
        for(unsigned offset=0;offset<3;++offset){
            __cpuid(registers,int(0x80000002u+offset));
            std::memcpy(text+offset*16,registers,16);
        }
        std::wstring name;
        for(char c:text){if(c==0)break;if(c!=' '||!name.empty())name.push_back(wchar_t(c));}
        return name;
    }
#endif
    return L"CPU unknown";
}
struct Backends{
    bool writer{},video{},voice{},designer{};
    void read(const std::filesystem::path& checkout,const std::filesystem::path& home,const std::filesystem::path& python){
        namespace fs=std::filesystem;
        const auto files=[](const fs::path& dir,std::initializer_list<const wchar_t*> names){
            if(!dir.is_absolute()||dir.root_name().native().size()!=2||GetDriveTypeW(dir.root_path().c_str())!=DRIVE_FIXED)return false;
            auto at=dir.root_path();
            for(auto& segment:dir.relative_path()){
                at/=segment;
                const auto attr=GetFileAttributesW(at.c_str());
                if(attr==INVALID_FILE_ATTRIBUTES||!(attr&FILE_ATTRIBUTE_DIRECTORY)||attr&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_OFFLINE))return false;
            }
            for(auto file:names){
                const auto attr=GetFileAttributesW((dir/file).c_str());
                if(attr==INVALID_FILE_ATTRIBUTES||attr&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_OFFLINE))return false;
            }
            return true;
        };
        writer=files(home/L".lmstudio/extensions/backends/llama.cpp-win-x86_64-vulkan-avx2-2.86.1",
                     {L"llama-server.exe",L"ggml-vulkan.dll",L"llama.dll",L"ggml-cpu.dll"});
        video=files(checkout/L"deps/vulkan",{L"sd-cli.exe",L"ggml-vulkan.dll",L"stable-diffusion.dll"});
        voice=files(python.parent_path(),{L"python.exe"})&&files(python.parent_path()/L"Lib/site-packages",
               {L"onnxruntime/capi/onnxruntime_pybind11_state.pyd",L"tokenizers/__init__.py"});
        designer=files(checkout/L"assets/voice-designer-native",{L"oddtake-voice-design.exe"});
    }
};
struct DeviceInfo{
    std::wstring cpu,gpu;
    unsigned long long vram{},ram{};
    unsigned vendor{},device{},adapters{},threads{};
    bool x64{},avx2{};
    Backends runtime;
    void readCpu(){
        SYSTEM_INFO info{};GetNativeSystemInfo(&info);
        x64=info.wProcessorArchitecture==PROCESSOR_ARCHITECTURE_AMD64;
        threads=info.dwNumberOfProcessors;
        avx2=IsProcessorFeaturePresent(PF_AVX2_INSTRUCTIONS_AVAILABLE)!=FALSE;
        cpu=cpuName();
    }
};
// Conservative profiles: named Script ran Ornith 1.5 Q6_K (22 completions; 8K).
// The separate 12-shot Auto Produce run used 8K Qwen3-14B
// Q5_K_M via the AVX2 Vulkan writer, CPU CustomVoice, and 512x288 LTX at a 10 GiB
// provider budget. Match these capacities, not claimed minimums for other devices.
// An untested model or machine always stays possible, never green by extrapolation.
inline Verdict verdict(Pack pack,const DeviceInfo& device){
    constexpr auto good=Rating::good,maybe=Rating::possible,no=Rating::unsupported;
    const bool writer=pack==Pack::ornith||pack==Pack::qwen;
    const bool video=pack==Pack::ltx||pack==Pack::dream;
    if((writer||video||pack==Pack::designer)&&!device.x64)
        return {no,L"This packaged engine requires a native x64 Windows processor."};
    if(writer&&!device.avx2)
        return {no,L"The configured llama.cpp engine requires CPU AVX2 support."};
    if(!device.ram||!device.threads)return {maybe,L"Not verified. Windows did not report complete processor and RAM details."};
    const bool cpuMatch=device.x64&&device.avx2&&device.threads>=16&&device.cpu.find(L"Ryzen 7 5700X ")!=std::wstring::npos;
    const bool ramMatch=device.ram>=34278207488ull;
    if(writer||video){
        if(!(writer?device.runtime.writer:device.runtime.video))
            return {maybe,L"Not verified. The required local Vulkan engine was not found."};
        if(!device.vram||device.adapters!=1)
            return {maybe,L"Not verified. The GPU used by the Vulkan engine is unclear."};
        if(pack==Pack::ltx&&device.vram<(10ull<<30))
            return {maybe,L"Below the 10 GiB video budget. CPU offload may be needed and has not been tested."};
        if(!ramMatch)return {maybe,L"Less RAM than the tested setup. This engine may need a smaller workload."};
        if(!cpuMatch||device.vendor!=0x1002||device.device!=0x73bf||device.gpu.find(L"RX 6800 XT")==std::wstring::npos||
           device.vram<17130815488ull)
            return {maybe,L"Not verified. No matching CPU, GPU and memory test for this Vulkan setup."};
        if(pack==Pack::ltx)
            return {good,L"512 \u00d7 288 video ran on this profile using Vulkan with a 10 GiB budget. Larger frames are untested."};
        if(pack==Pack::qwen)
            return {good,L"Scriptwriting ran on this profile using Vulkan, AVX2 and an 8K context."};
        if(pack==Pack::ornith)return {good,L"8K-context writing ran on this profile via Vulkan and AVX2. This rates hardware, not script quality."};
        return {maybe,L"Vulkan engine present. No verified memory profile for background generation."};
    }
    if(pack==Pack::custom){
        if(!device.runtime.voice)return {maybe,L"Not verified. The configured ONNX speech engine could not be confirmed."};
        if(cpuMatch&&ramMatch)return {good,L"Spoken dialogue ran on this CPU and RAM profile with ONNX. No GPU required."};
        return {maybe,L"CPU speech engine present. No matching CPU and memory test on this setup."};
    }
    if(pack==Pack::designer&&!device.runtime.designer)
        return {maybe,L"Not verified. The bundled Voice Designer engine was not found."};
    return {maybe,L"Not verified. No measured memory profile for this voice and engine."};
}
} // namespace model_hub
