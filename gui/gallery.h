#pragma once

// The approved cut supplies both the spoken cue timings and the PCM they index.
// A worktree or a main checkout can host the shell without bundling the footage.
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace gallery {
namespace fs = std::filesystem;
inline constexpr int sampleRate = 24000;
inline constexpr std::array<const wchar_t*,2> names{L"Leon",L"Mara"};
struct Cue { int actor, start, end; std::wstring words; };
struct Preview {
    fs::path directory;
    std::array<fs::path,2> portraits;
    std::vector<short> audio;
    std::vector<Cue> cues;
    bool rebuilt = false;
};

inline std::vector<fs::path> projectRoots() {
    std::vector<fs::path> roots;
    auto push = [&](const fs::path& p) {
        if (std::find(roots.begin(), roots.end(), p) == roots.end()) roots.push_back(p);
    };
    wchar_t buffer[32768]{};
    auto n = GetEnvironmentVariableW(L"ODDTAKE_PROJECT_ROOT", buffer, static_cast<DWORD>(std::size(buffer)));
    if (n && n < std::size(buffer)) push(fs::absolute(fs::path(buffer)));
    auto ancestors = [&](fs::path here) {
        for (int i=0; i<10 && !here.empty(); ++i) {
            push(here);
            const auto marker = here/L".git";
            if (fs::is_regular_file(marker)) {
                std::ifstream in(marker, std::ios::binary);
                std::string line;
                if (std::getline(in, line) && line.compare(0,8,"gitdir: ")==0) {
                    if (!line.empty() && line.back()=='\r') line.pop_back();
                    auto start = reinterpret_cast<const char8_t*>(line.data()+8);
                    auto git = (here/fs::path(std::u8string_view(start,line.size()-8))).lexically_normal();
                    auto trees = git.parent_path(), common = trees.parent_path();
                    if (trees.filename()==L"worktrees" && common.filename()==L".git")
                        push(common.parent_path());
                }
            }
            const auto parent = here.parent_path();
            if (parent == here) break;
            here = parent;
        }
    };
    ancestors(fs::current_path());
    n = GetModuleFileNameW(nullptr, buffer, static_cast<DWORD>(std::size(buffer)));
    if (n && n < std::size(buffer)) ancestors(fs::path(buffer).parent_path());
    return roots;
}

template <size_t N> inline unsigned little(const std::array<unsigned char,N>& bytes, size_t at, size_t n) {
    unsigned v=0;
    for (size_t i=0; i<n; ++i) v |= unsigned(bytes[at+i]) << (8*i);
    return v;
}

inline std::vector<short> readPcm(const fs::path& path) {
    auto bad=[](){ throw std::runtime_error("Expected a complete 24 kHz mono PCM WAV"); };
    std::ifstream in(path, std::ios::binary);
    std::array<unsigned char,16> b{};
    auto read=[&](size_t n){ if(!in.read(reinterpret_cast<char*>(b.data()), n)) bad(); };
    read(12);
    if (memcmp(b.data(),"RIFF",4) || memcmp(b.data()+8,"WAVE",4)) bad();
    const auto limit = std::uint64_t(little(b,4,4))+8;
    if (limit>fs::file_size(path) || limit>64*1024*1024) bad();
    bool format=false;
    for (std::uint64_t pos=12; pos+8<=limit;) {
        in.seekg(static_cast<std::streamoff>(pos));
        read(8);
        const auto size = little(b,4,4);
        pos+=8;
        if (pos+size>limit) bad();
        if (!memcmp(b.data(),"fmt ",4)) {
            if (format || size<16) bad();
            read(16);
            format=little(b,0,2)==1 && little(b,2,2)==1 && little(b,4,4)==sampleRate &&
                   little(b,12,2)==sizeof(short) && little(b,14,2)==16;
            if (!format) bad();
        } else if (!memcmp(b.data(),"data",4)) {
            if (!format || !size || size%sizeof(short)) bad();
            std::vector<short> audio(size/sizeof(short));
            if (!in.read(reinterpret_cast<char*>(audio.data()), size)) bad();
            return audio;
        }
        pos+=size+size%2;
    }
    bad();
    return {};
}

inline std::vector<Cue> readCues(const fs::path& path, size_t sampleCount) {
    using namespace winrt::Windows::Data::Json;
    std::ifstream in(path, std::ios::binary);
    if (!in || fs::file_size(path)>64*1024) throw std::runtime_error("Missing or oversized gallery cue JSON");
    std::string text{std::istreambuf_iterator<char>(in), {}};
    if (text.compare(0,3,"\xEF\xBB\xBF")==0) text.erase(0,3);
    const auto doc = JsonArray::Parse(winrt::to_hstring(text));
    // The existing one-page Dialogue view is designed for up to five cues.
    if (!doc.Size() || doc.Size()>5) throw std::runtime_error("The gallery preview needs one to five cues");
    std::vector<Cue> cues;
    std::array<bool,2> has{};
    int previous=0;
    auto sample=[&](double value) {
        if (!std::isfinite(value) || value<0 || value>double(sampleCount)/sampleRate)
            throw std::runtime_error("Gallery cue lies outside the mixed WAV");
        return int(std::llround(value*sampleRate));
    };
    for (unsigned i=0; i<doc.Size(); ++i) {
        auto row=doc.GetObjectAt(i);
        auto speaker=row.GetNamedString(L"speaker"), say=row.GetNamedString(L"say");
        int actor=speaker==names[0]?0:(speaker==names[1]?1:-1);
        int start=sample(row.GetNamedNumber(L"start")), end=sample(row.GetNamedNumber(L"end"));
        if (actor<0 || say.empty() || start<previous || start>=end)
            throw std::runtime_error("Invalid speaker, line, or overlapping gallery cue");
        cues.push_back({actor,start,end,std::wstring(say)});
        previous=end;
        has[actor]=true;
    }
    if (!has[0] || !has[1]) throw std::runtime_error("Good Company needs dialogue for both cast members");
    return cues;
}

inline Preview load() {
    Preview p;
    const auto roots=projectRoots();
    for (bool rebuilt : {true,false}) {
        for (const auto& root : roots) {
            const auto project=root/L"runs"/(rebuilt?L"gallery-rebuild":L"gallery-revision");
            if (!fs::is_directory(project)) continue;
            p.directory=fs::canonical(project);
            p.rebuilt=rebuilt;
            p.portraits={p.directory/(rebuilt?L"leon.png":L"Leon reference.png"),
                         p.directory/(rebuilt?L"mara.png":L"Mara seated reference.png")};
            p.audio=readPcm(p.directory/(rebuilt?L"final-mix.wav":L"Gallery revised dialogue.wav"));
            p.cues=readCues(p.directory/L"gallery-cues.json",p.audio.size());
            return p;
        }
    }
    throw std::runtime_error("Good Company preview sources not found");
}
}
