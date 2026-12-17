#pragma once

// Project-scoped, inert asset storage. The UI supplies the exact local file
// selected by the user; this module never searches, interprets or plays assets.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <objbase.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cwctype>
#include <filesystem>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "ole32.lib")

namespace oddtake::assets {
namespace fs = std::filesystem;
enum class AssetKind { automatic, voice, script, workflow, picture_reference, video_reference };
enum class Disposition { imported, duplicate, cancelled, restored };
struct AssetRecord {
    std::wstring name;
    fs::path stored_path;
    std::wstring kind;
    bool requires_companions = false;
    std::string sha256;
    std::uint64_t bytes = 0;
};
struct ImportResult {
    Disposition disposition = Disposition::cancelled;
    AssetRecord asset;
};

namespace detail {
using namespace winrt::Windows::Data::Json;
using U64 = std::uint64_t;
inline constexpr U64 floor = 50ull * 1024 * 1024 * 1024;
inline constexpr U64 metadata_reserve = 16ull * 1024 * 1024;
inline constexpr U64 text_limit = 8ull * 1024 * 1024;
inline constexpr U64 catalog_limit = 4ull * 1024 * 1024;
inline constexpr size_t block = 1024 * 1024;

[[noreturn]] inline void fail(const char* message) { throw std::runtime_error(message); }
class Handle {
    HANDLE value_ = INVALID_HANDLE_VALUE;
public:
    explicit Handle(HANDLE value = INVALID_HANDLE_VALUE) : value_(value) {}
    ~Handle() { reset(); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& other) noexcept : value_(std::exchange(other.value_, INVALID_HANDLE_VALUE)) {}
    Handle& operator=(Handle&& other) noexcept {
        if (this != &other) { reset(); value_ = std::exchange(other.value_, INVALID_HANDLE_VALUE); }
        return *this;
    }
    void reset() { if (*this) CloseHandle(std::exchange(value_, INVALID_HANDLE_VALUE)); }
    explicit operator bool() const { return value_ && value_ != INVALID_HANDLE_VALUE; }
    HANDLE get() const { return value_; }
};

inline bool equal(std::wstring_view a, std::wstring_view b) {
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(),
                                static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}
inline bool clean_name(std::wstring_view s, size_t max) {
    return !s.empty() && s.size() <= max &&
           std::none_of(s.begin(), s.end(), [](wchar_t c) { return c < 32 || c == 127; });
}
inline fs::path local_path(const fs::path& path, bool storage) {
    if (!path.is_absolute() || path.native().starts_with(L"\\\\") || path.root_name().native().size() != 2
        || path.root_name().native()[1] != L':')
        fail("Choose a local file or project on a Windows drive");
    auto type = GetDriveTypeW(path.root_path().c_str());
    if (type != DRIVE_FIXED && (storage || type != DRIVE_REMOVABLE))
        fail("Project storage must be on a local fixed drive; choose a local source file");
    for (const auto& segment : path.relative_path()) {
        auto part = segment.native();
        if (part.empty()) continue;
        if (!clean_name(part, 255) || part == L"." || part == L".." ||
            part.find_first_of(L":<>|*?\"") != std::wstring::npos || part.back() == L'.' || part.back() == L' ')
            fail("Invalid or redirected filesystem path");
    }
    auto normalized = path.lexically_normal();
    if (normalized.filename().empty() && normalized.has_relative_path()) normalized = normalized.parent_path();
    return normalized;
}
inline std::wstring native(const fs::path& path) { return L"\\\\?\\" + path.native(); }
inline bool path_exists(const fs::path& path) {
    if (GetFileAttributesW(native(path).c_str()) != INVALID_FILE_ATTRIBUTES) return true;
    const auto code = GetLastError();
    if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) return false;
    fail("Could not inspect a local asset or catalog path");
}
inline BY_HANDLE_FILE_INFORMATION inspect(const Handle& handle, bool is_dir, bool private_file = false) {
    BY_HANDLE_FILE_INFORMATION result{};
    if (!handle || !GetFileInformationByHandle(handle.get(), &result) ||
        (result.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE)) ||
        bool(result.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != is_dir ||
        (!is_dir && (GetFileType(handle.get()) != FILE_TYPE_DISK || (private_file && result.nNumberOfLinks != 1))))
        fail("Asset paths must be ordinary local files or directories, not links or redirects");
    return result;
}
inline Handle pin_directory(const fs::path& path) {
    Handle opened(CreateFileW(native(path).c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    inspect(opened, true);
    return opened;
}
inline std::vector<Handle> pin_chain(const fs::path& path) {
    std::vector<Handle> pinned;
    auto part = path.root_path();
    pinned.push_back(pin_directory(part));
    for (const auto& segment : path.relative_path()) {
        if (segment.empty()) continue;
        part /= segment;
        pinned.push_back(pin_directory(part));
    }
    return pinned;
}
inline Handle read_file(const fs::path& path, bool private_file = false, bool replaced = false) {
    Handle result(CreateFileW(native(path).c_str(), GENERIC_READ,
        FILE_SHARE_READ | (replaced ? FILE_SHARE_DELETE : 0), nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!result) fail("Selected file or project data is missing, in use, or unreadable");
    inspect(result, false, private_file);
    return result;
}
inline U64 length(const Handle& file) {
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file.get(), &size) || size.QuadPart < 0) fail("Could not determine asset size");
    return static_cast<U64>(size.QuadPart);
}
inline void seek(const Handle& file, U64 offset) {
    LARGE_INTEGER where{}; where.QuadPart = static_cast<LONGLONG>(offset);
    if (!SetFilePointerEx(file.get(), where, nullptr, FILE_BEGIN)) fail("Could not seek in asset");
}
inline void read_exact(const Handle& file, std::span<unsigned char> data) {
    size_t cursor = 0;
    while (cursor < data.size()) {
        DWORD got = 0, want = static_cast<DWORD>((std::min)(block, data.size() - cursor));
        if (!ReadFile(file.get(), data.data() + cursor, want, &got, nullptr) || !got)
            fail("Asset data is truncated or unreadable");
        cursor += got;
    }
}
inline void write_exact(const Handle& file, std::span<const unsigned char> data) {
    size_t cursor = 0;
    while (cursor < data.size()) {
        DWORD got = 0, want = static_cast<DWORD>((std::min)(block, data.size() - cursor));
        if (!WriteFile(file.get(), data.data() + cursor, want, &got, nullptr) || !got)
            fail("Could not write imported asset data");
        cursor += got;
    }
}
inline std::wstring text(const Handle& file, U64 max) {
    const auto n = length(file);
    if (!n || n > max) fail("Text, workflow or catalog file is empty or too large");
    std::string bytes(static_cast<size_t>(n), '\0');
    seek(file, 0);
    read_exact(file, {reinterpret_cast<unsigned char*>(bytes.data()), bytes.size()});
    const auto view = std::string_view(bytes).substr(bytes.starts_with("\xEF\xBB\xBF") ? 3 : 0);
    if (view.empty() || !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, view.data(),
                                            static_cast<int>(view.size()), nullptr, 0))
        fail("Use a readable UTF-8 text or JSON file");
    for (unsigned char ch : view)
        if ((ch < 32 && ch != '\t' && ch != '\n' && ch != '\r') || ch == 127)
            fail("Text contains binary or control data");
    auto wide = winrt::to_hstring(view);
    if (std::wstring_view(wide).find_first_not_of(L" \t\r\n") == std::wstring_view::npos)
        fail("Text contains no content");
    return std::wstring(wide);
}
inline JsonObject json(const Handle& file, U64 max, const char* message) {
    const auto value = text(file, max);
    JsonObject result{nullptr};
    if (!JsonObject::TryParse(winrt::hstring(value), result)) fail(message);
    return result;
}
inline bool guid(std::wstring_view id) {
    if (id.size() != 36) return false;
    for (size_t i = 0; i < id.size(); ++i) {
        const auto c = id[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) { if (c != L'-') return false; }
        else if (!(c >= L'0' && c <= L'9') && !(c >= L'a' && c <= L'f') && !(c >= L'A' && c <= L'F')) return false;
    }
    return true;
}
inline std::wstring token() {
    GUID id{};
    wchar_t result[40]{};
    if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, result, 40)) fail("Could not reserve unique asset storage");
    return std::wstring(result + 1, 36);
}
struct Project {
    fs::path root;
    std::vector<Handle> parents;
    Handle marker;
    std::wstring id;
    explicit Project(const fs::path& location)
        : root(local_path(location, true)), parents(pin_chain(root)), marker(read_file(root / L"project.json", true)) {
        auto doc = json(marker, 1024 * 1024, "Not an ODDTAKE project manifest");
        if (doc.GetNamedNumber(L"version", 0) != 1) fail("Unsupported project manifest");
        id = std::wstring(doc.GetNamedString(L"id", L""));
        if (!guid(id) || !clean_name(doc.GetNamedString(L"name", L""), 48)) fail("Invalid project metadata");
    }
};
inline constexpr bool fits(U64 usable, U64 additional) {
    return usable >= floor + metadata_reserve && additional <= usable - floor - metadata_reserve;
}
inline void headroom(const fs::path& path, U64 additional) {
    ULARGE_INTEGER available{}, free{};
    if (!GetDiskFreeSpaceExW(native(path).c_str(), &available, nullptr, &free))
        fail("Could not check the project drive's free space");
    auto usable = (std::min)(available.QuadPart, free.QuadPart);
    if (!fits(usable, additional))
        fail("Import needs enough space to leave 50 GiB free on the project drive");
}
struct Format { AssetKind category; const wchar_t* extension; const wchar_t* label; bool companions; };
inline constexpr Format formats[]{
    {AssetKind::voice, L".wav", L"Voice", false},
    {AssetKind::voice, L".mp3", L"Voice", false},
    {AssetKind::script, L".txt", L"Script/prompt", false},
    {AssetKind::script, L".md", L"Script/prompt", false},
    {AssetKind::workflow, L".json", L"Workflow (reference only)", true},
    {AssetKind::picture_reference, L".png", L"Picture reference", false},
    {AssetKind::picture_reference, L".jpg", L"Picture reference", false},
    {AssetKind::picture_reference, L".jpeg", L"Picture reference", false},
    {AssetKind::video_reference, L".mp4", L"Video reference", false},
};
inline const Format& format(const fs::path& path) {
    const auto extension = path.extension().native();
    for (auto& f : formats) if (equal(extension, f.extension)) return f;
    fail("Choose a supported voice, script, workflow, PNG/JPEG picture or MP4 video");
}
inline unsigned le16(const unsigned char* p) { return unsigned(p[0]) | (unsigned(p[1]) << 8); }
inline U64 le32(const unsigned char* p) { return le16(p) | (U64(le16(p + 2)) << 16); }
inline bool mark(const unsigned char* p, std::string_view id) {
    return std::equal(id.begin(), id.end(), p);
}
inline void wave(const Handle& file, U64 size) {
    std::array<unsigned char, 16> b{};
    if (size < 44) fail("The selected WAV is incomplete");
    seek(file, 0); read_exact(file, std::span(b).first(12));
    if (!mark(b.data(), "RIFF") || !mark(b.data() + 8, "WAVE") || le32(b.data() + 4) + 8 != size)
        fail("The selected file is not a complete RIFF/WAVE voice file");
    bool fmt = false, data = false;
    U64 at = 12;
    for (unsigned chunks = 0; at + 8 <= size && chunks < 4096; ++chunks) {
        seek(file, at); read_exact(file, std::span(b).first(8));
        const auto n = le32(b.data() + 4);
        const auto next = at + 8 + n + (n & 1);
        // A final odd-byte chunk may omit padding in common WAV producers.
        if (next > size && at + 8 + n != size) fail("The selected WAV contains a truncated chunk");
        if (mark(b.data(), "fmt ")) {
            if (n < 16 || fmt) fail("The selected WAV has invalid format data");
            read_exact(file, b);
            if (!le16(b.data()) || !le16(b.data() + 2) || !le32(b.data() + 4) || !le16(b.data() + 12))
                fail("The selected WAV has invalid audio parameters");
            fmt = true;
        } else if (mark(b.data(), "data")) {
            if (!n || !fmt || data) fail("The selected WAV has invalid audio data");
            data = true;
        }
        at = (std::min)(next, size);
    }
    if (at != size || !fmt || !data) fail("The selected WAV has no readable voice data chunk");
}
inline unsigned mp3_frame(const unsigned char* p) {
    unsigned version = (p[1] >> 3) & 3, layer = (p[1] >> 1) & 3, bitrate = p[2] >> 4, sr = (p[2] >> 2) & 3;
    if (p[0] != 255 || (p[1] & 0xE0) != 0xE0 || version == 1 || layer != 1 ||
        bitrate == 0 || bitrate == 15 || sr == 3) return 0;
    constexpr unsigned v1[]{0,32,40,48,56,64,80,96,112,128,160,192,224,256,320,0};
    constexpr unsigned v2[]{0,8,16,24,32,40,48,56,64,80,96,112,128,144,160,0};
    constexpr unsigned sampling[]{44100,48000,32000};
    auto rate = sampling[sr] / (version == 3 ? 1u : version == 2 ? 2u : 4u);
    return (version == 3 ? 144000u * v1[bitrate] : 72000u * v2[bitrate]) / rate + ((p[2] >> 1) & 1);
}
inline void mp3(const Handle& file, U64 size) {
    if (size < 10) fail("The selected MP3 is incomplete");
    std::array<unsigned char, 10> b{};
    seek(file, 0); read_exact(file, b);
    U64 at = 0;
    if (mark(b.data(), "ID3")) {
        if (b[3] < 2 || b[3] > 4 || ((b[6] | b[7] | b[8] | b[9]) & 0x80))
            fail("The selected MP3 has an invalid ID3 tag");
        at = 10 + (b[3] == 4 && (b[5] & 0x10) ? 10 : 0)
             + (U64(b[6]) << 21) + (U64(b[7]) << 14) + (U64(b[8]) << 7) + b[9];
    }
    if (at + 4 > size) fail("The selected MP3 has no audio frames");
    auto prefix = std::vector<unsigned char>(static_cast<size_t>((std::min)(size - at, U64{2048})));
    seek(file, at); read_exact(file, prefix);
    for (size_t i = 0; i + 4 <= prefix.size(); ++i) {
        const auto frame = mp3_frame(prefix.data() + i);
        const auto next = at + i + frame;
        if (frame < 4 || next > size) continue;
        if (next == size) return;
        if (next + 4 <= size) {
            seek(file, next); read_exact(file, std::span(b).first(4));
            const auto follow = mp3_frame(b.data());
            if (follow && next + follow <= size) return;
        }
        if (next + 128 == size) {
            seek(file, next); read_exact(file, std::span(b).first(3));
            if (mark(b.data(), "TAG")) return;
        }
    }
    fail("The selected file does not look like MPEG Layer III audio");
}
inline U64 be32(const unsigned char* p) {
    return (U64(p[0])<<24)|(U64(p[1])<<16)|(U64(p[2])<<8)|p[3];
}
inline void reference_picture(const Format& format,const Handle& file,U64 size) {
    if(size<16||size>12ull*1024*1024)fail("Choose a PNG or JPEG picture up to 12 MiB.");
    std::array<unsigned char,16> b{};seek(file,0);read_exact(file,b);
    constexpr unsigned char png[]={137,80,78,71,13,10,26,10};
    const bool match=equal(format.extension,L".png")?
        std::equal(std::begin(png),std::end(png),b.begin())&&mark(b.data()+12,"IHDR"):
        b[0]==255&&b[1]==216&&b[2]==255;
    if(!match)fail("The file contents do not match the selected picture format.");
}
struct MP4Box {U64 begin,end;std::array<unsigned char,4> type;};
inline MP4Box mp4_box(const Handle& file,U64 pos,U64 limit) {
    if(limit-pos<8)fail("This MP4 file has an incomplete box.");
    std::array<unsigned char,16> b{};
    seek(file,pos);read_exact(file,std::span(b).first(8));
    U64 size=be32(b.data()), head=8;
    if(size==1){
        if(limit-pos<16)fail("This MP4 file has an incomplete box.");
        read_exact(file,std::span(b).subspan(8,8));head=16;
        size=(be32(b.data()+8)<<32)|be32(b.data()+12);
    }else if(!size)size=limit-pos;
    if(size<head||size>limit-pos)fail("This MP4 file has invalid box limits.");
    return {pos+head,pos+size,{b[4],b[5],b[6],b[7]}};
}
inline bool video_track(const Handle& file,U64 pos,U64 limit,unsigned level,unsigned& boxes) {
    bool found=false;
    for(;pos<limit;){
        if(++boxes>10000)fail("This MP4 file has too many boxes.");
        const auto b=mp4_box(file,pos,limit);
        const bool descend=(level==0&&mark(b.type.data(),"trak"))||(level==1&&mark(b.type.data(),"mdia"));
        if(descend&&video_track(file,b.begin,b.end,level+1,boxes))found=true;
        if(level==2&&mark(b.type.data(),"hdlr")&&b.end-b.begin>=12){
            std::array<unsigned char,4> type{};seek(file,b.begin+8);read_exact(file,type);
            if(mark(type.data(),"vide"))found=true;
        }
        pos=b.end;
    }
    return found;
}
inline void reference_video(const Handle& file,U64 size) {
    if(size<32||size>128ull*1024*1024)fail("Choose an MP4 video up to 128 MiB.");
    bool brand=false,data=false,visual=false;unsigned boxes=0;
    for(U64 pos=0;pos<size;){
        if(++boxes>10000)fail("This MP4 file has too many boxes.");
        const auto b=mp4_box(file,pos,size);
        if(pos==0&&mark(b.type.data(),"ftyp")&&b.end-b.begin>=8)brand=true;
        if(mark(b.type.data(),"mdat")&&b.end>b.begin)data=true;
        if(mark(b.type.data(),"moov")&&video_track(file,b.begin,b.end,0,boxes))visual=true;
        pos=b.end;
    }
    if(!brand||!data||!visual)fail("Choose a complete MP4 containing a video track.");
}
inline void verify(const Format& f, const Handle& file, U64 size) {
    if (equal(f.extension, L".wav")) wave(file, size);
    else if (equal(f.extension, L".mp3")) mp3(file, size);
    else if (f.category == AssetKind::picture_reference) reference_picture(f,file,size);
    else if (f.category == AssetKind::video_reference) reference_video(file,size);
    else if (f.category == AssetKind::workflow) {
        auto object = json(file, text_limit, "Choose a syntactically valid JSON workflow object");
        if (!object.Size()) fail("The JSON workflow has no content");
    } else (void)text(file, text_limit);
}
class Hash {
    BCRYPT_ALG_HANDLE alg_ = nullptr;
    BCRYPT_HASH_HANDLE hash_ = nullptr;
public:
    Hash() {
        if (BCryptOpenAlgorithmProvider(&alg_, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
            fail("Could not start asset integrity check");
        if (BCryptCreateHash(alg_, &hash_, nullptr, 0, nullptr, 0, 0) < 0) {
            BCryptCloseAlgorithmProvider(alg_, 0); fail("Could not start asset integrity check");
        }
    }
    ~Hash() { BCryptDestroyHash(hash_); BCryptCloseAlgorithmProvider(alg_, 0); }
    Hash(const Hash&) = delete;
    Hash& operator=(const Hash&) = delete;
    void update(std::span<unsigned char> b) {
        if (BCryptHashData(hash_, b.data(), static_cast<ULONG>(b.size()), 0) < 0) fail("Asset integrity check failed");
    }
    std::string finish() {
        std::array<unsigned char, 32> bytes{};
        if (BCryptFinishHash(hash_, bytes.data(), static_cast<ULONG>(bytes.size()), 0) < 0) fail("Asset integrity check failed");
        std::string out; out.reserve(64);
        for (auto c : bytes) { out += "0123456789abcdef"[c >> 4]; out += "0123456789abcdef"[c & 15]; }
        return out;
    }
};
inline std::string digest(const Handle& file, U64 size, const Handle* output = nullptr, const fs::path& storage = {}) {
    seek(file, 0);
    Hash hash;
    std::vector<unsigned char> bytes(block);
    for (U64 at = 0; at < size;) {
        if (output && (at % (64 * block)) == 0) headroom(storage, size - at);
        auto part = std::span(bytes).first(static_cast<size_t>((std::min)(size - at, U64{block})));
        read_exact(file, part);
        hash.update(part);
        if (output) write_exact(*output, part);
        at += part.size();
    }
    return hash.finish();
}
inline bool valid_hash(std::string_view hash) {
    return hash.size() == 64 && hash.find_first_not_of("0123456789abcdef") == std::string_view::npos;
}
inline std::wstring widen_ascii(std::string_view s) { return {s.begin(), s.end()}; }
inline fs::path stored(const std::string& hash, const Format& f) {
    return fs::path(L"assets") / (widen_ascii(hash) + f.extension);
}
inline void json_string(JsonObject& o, const wchar_t* key, const std::wstring& val) {
    o.SetNamedValue(key, JsonValue::CreateStringValue(winrt::hstring(val)));
}
inline U64 number(std::wstring_view input) {
    U64 out = 0;
    if (input.empty() || input.size() > 19) fail("Invalid catalog file length");
    for (auto ch : input) {
        if (ch < L'0' || ch > L'9') fail("Invalid catalog file length");
        const auto digit = static_cast<U64>(ch - L'0');
        if (out > (UINT64_MAX - digit) / 10) fail("Invalid catalog file length");
        out = out * 10 + digit;
    }
    if (!out) fail("Invalid catalog file length");
    return out;
}
enum class MissingAsset { reject, omit, retain };
inline std::vector<AssetRecord> records(const Project& project, const fs::path& catalog, bool inspect_files = true,
                                        MissingAsset absent = MissingAsset::reject, size_t* missing = nullptr) {
    if (missing) *missing = 0;
    if (!path_exists(catalog)) return {};
    auto file = read_file(catalog, true, true);
    auto doc = json(file, catalog_limit, "Invalid project asset catalog");
    if (doc.GetNamedNumber(L"version", 0) != 1 || !equal(doc.GetNamedString(L"project_id", L""), project.id))
        fail("Asset catalog belongs to a different project or version");
    auto list = doc.GetNamedArray(L"assets");
    if (list.Size() > 10000) fail("Project asset catalog is too large");
    std::set<std::string> seen;
    std::vector<AssetRecord> out;
    for (uint32_t i = 0; i < list.Size(); ++i) {
        auto row = list.GetObjectAt(i);
        const auto name = std::wstring(row.GetNamedString(L"name", L""));
        const auto hash = winrt::to_string(row.GetNamedString(L"sha256", L""));
        auto path = fs::path(std::wstring(row.GetNamedString(L"path", L"")));
        const auto& f = format(path);
        if (!clean_name(name, 255) || !valid_hash(hash) || !seen.insert(hash).second ||
            path != stored(hash, f) || !equal(row.GetNamedString(L"kind", L""), f.label))
            fail("Invalid or nonlocal record in the project asset catalog");
        const auto bytes = number(row.GetNamedString(L"bytes", L""));
        if (inspect_files) {
            const auto leaf = project.root / path;
            if (absent != MissingAsset::reject && !path_exists(leaf)) {
                if (missing) ++*missing;
                if (absent == MissingAsset::omit) continue;
            } else {
                auto copy = read_file(leaf, true);
                if (length(copy) != bytes) fail("A stored project asset no longer matches its catalog");
            }
        }
        out.push_back({name, std::move(path), f.label, f.companions, hash, bytes});
    }
    return out;
}
class Temp {
    fs::path path_;
    bool pending_ = true;
public:
    Handle file;
    explicit Temp(const fs::path& dir) : path_(dir / (token() + L".pending")),
        file(CreateFileW(native(path_).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr)) {
        if (!file) fail("Could not reserve temporary asset storage");
    }
    Temp(const Temp&) = delete;
    Temp& operator=(const Temp&) = delete;
    ~Temp() { file.reset(); if (pending_) DeleteFileW(native(path_).c_str()); }
    void promote(const fs::path& target, bool replace = false) {
        if (!FlushFileBuffers(file.get())) fail("Could not save imported asset to disk");
        file.reset();
        if (!MoveFileExW(native(path_).c_str(), native(target).c_str(),
                         MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0)))
            fail("Could not publish imported asset data without overwriting an existing file");
        pending_ = false;
    }
};
inline void copy_asset(const Project& project, const fs::path& dir, const Handle& source,
                       U64 size, const std::string& hash, const fs::path& target) {
    headroom(project.root, size);
    Temp pending(dir);
    if (digest(source, size, &pending.file, project.root) != hash)
        fail("The original changed during import; nothing was published");
    headroom(project.root, 0);
    pending.promote(target); // Not a replacement; never clobber even on a race.
}
inline void publish_catalog(const Project& project, const fs::path& catalogue, const std::vector<AssetRecord>& all) {
    JsonObject doc; JsonArray rows;
    doc.SetNamedValue(L"version", JsonValue::CreateNumberValue(1));
    json_string(doc, L"project_id", project.id);
    for (const auto& item : all) {
        JsonObject row;
        json_string(row, L"name", item.name); json_string(row, L"path", item.stored_path.native());
        json_string(row, L"kind", item.kind); json_string(row, L"sha256", widen_ascii(item.sha256));
        json_string(row, L"bytes", std::to_wstring(item.bytes));
        row.SetNamedValue(L"requires_companions", JsonValue::CreateBooleanValue(item.requires_companions));
        rows.Append(row);
    }
    doc.SetNamedValue(L"assets", rows);
    const auto bytes = winrt::to_string(doc.Stringify());
    if (bytes.size() > catalog_limit || all.size() > 10000) fail("Project asset catalog is too large");
    Temp temp(catalogue.parent_path());
    write_exact(temp.file, {reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size()});
    const auto replace = path_exists(catalogue);
    if (replace) { auto existing = read_file(catalogue, true, true); (void)existing; }
    temp.promote(catalogue, replace);
}
} // namespace detail

inline std::vector<AssetRecord> list_assets(const fs::path& project_root, size_t* missing = nullptr) {
    if (missing) *missing = 0;
    try {
        const detail::Project project(project_root);
        const auto dir = project.root / L"assets";
        if (!detail::path_exists(dir)) return {};
        const auto pinned = detail::pin_directory(dir);
        return detail::records(project, dir / L"catalog.json", true, detail::MissingAsset::omit, missing);
    } catch (const winrt::hresult_error&) { detail::fail("Project asset catalog or manifest is malformed"); }
}

inline ImportResult import_asset(const fs::path& project_root, const fs::path& user_selected_file,
                                 AssetKind expected = AssetKind::automatic) {
    using namespace detail;
    if (user_selected_file.empty()) return {};
    try {
        const auto selected = local_path(user_selected_file, false);
        const auto name = selected.filename().native();
        const auto& f = format(selected);
        if (expected != AssetKind::automatic && expected != f.category)
            fail("The selected file is not the chosen asset category");
        auto source_dirs = pin_chain(selected.parent_path());
        auto source = read_file(selected);
        const auto size = length(source);
        if (!size) fail("The selected asset is empty");
        verify(f, source, size);
        const Project project(project_root);
        const auto dir = project.root / L"assets";
        if (!path_exists(dir)) {
            headroom(project.root, size);
            if (!CreateDirectoryW(native(dir).c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
                fail("Could not create project storage");
        }
        auto directory = pin_directory(dir);
        Handle lock(CreateFileW(native(dir / L"import.lock").c_str(), GENERIC_READ, 0, nullptr,
                               OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        if (!lock) fail("An import is already active or the project is not writable");
        inspect(lock, false, true);
        auto catalog = dir / L"catalog.json";
        // Preserve missing entries in the catalog so an exact reimport can
        // repair their original path and all existing worksheet bindings.
        auto all = records(project, catalog, true, MissingAsset::retain);
        const auto hash = digest(source, size);
        for (const auto& a : all) {
            if (a.sha256 != hash) continue;
            if (a.bytes != size) fail("The existing project asset did not pass its integrity check");
            const auto target = project.root / a.stored_path;
            if (!path_exists(target)) {
                copy_asset(project, dir, source, size, hash, target);
                return {Disposition::restored, a};
            }
            auto same = read_file(target, true);
            if (length(same) != size || digest(same, size) != hash)
                fail("The existing project asset did not pass its integrity check");
            return {Disposition::duplicate, a};
        }
        AssetRecord record{name, stored(hash, f), f.label, f.companions, hash, size};
        auto target = project.root / record.stored_path;
        bool present = false;
        // An interrupted earlier import can leave a completed, unlisted file.
        // Reattach it only if its exact name, format and contents all match.
        if (path_exists(target)) {
            auto unlisted = read_file(target, true);
            if (length(unlisted) != size || digest(unlisted, size) != hash)
                fail("Existing project file would be overwritten; nothing was replaced");
            present = true;
        }
        if (present) headroom(project.root, 0);
        else copy_asset(project, dir, source, size, hash, target);
        all.push_back(record);
        publish_catalog(project, catalog, all);
        return {Disposition::imported, std::move(record)};
    } catch (const winrt::hresult_error&) { detail::fail("Project asset catalog, manifest, or workflow is malformed"); }
}
} // namespace oddtake::assets
