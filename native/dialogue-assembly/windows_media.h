#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include <objbase.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace oddtake {
namespace fs = std::filesystem;
using Time = std::uint64_t;

inline std::string utf8(const fs::path& p) {
    auto u = p.u8string();
    return {u.begin(), u.end()};
}
inline fs::path path8(const std::string& p) {
    if (p.find('\0') != std::string::npos) throw std::runtime_error("File paths cannot contain NUL");
    const auto first = reinterpret_cast<const char8_t*>(p.data());
    return fs::path(std::u8string(first, first + p.size()));
}
inline std::string read_text(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) throw std::runtime_error("Cannot read " + utf8(p));
    return {std::istreambuf_iterator<char>(in), {}};
}
inline std::runtime_error win_error(const std::string& operation) {
    return std::runtime_error(operation + " (Windows error " + std::to_string(GetLastError()) + ")");
}

class TempDir {
public:
    fs::path value;
    explicit TempDir(const fs::path& anchor) {
        GUID g{};
        if (CoCreateGuid(&g) != S_OK) throw std::runtime_error("Cannot reserve a temporary directory");
        wchar_t nonce[40]{};
        if (!StringFromGUID2(g, nonce, 40)) throw std::runtime_error("Cannot create unique temporary name");
        value = anchor / (std::wstring(L".assembly-") + nonce);
        if (!fs::create_directory(value)) throw std::runtime_error("Cannot create unique temporary directory");
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    ~TempDir() {
        // Never recursively delete a path supplied by a caller or another process.
        std::error_code ec;
        for (auto file : {"frames.bgr", "decode.log", "encode.log", "candidate.mp4"})
            fs::remove(value / file, ec);
        fs::remove(value, ec);
    }
};

class Handle {
    HANDLE value;
public:
    explicit Handle(HANDLE handle) : value(handle) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { if (value != INVALID_HANDLE_VALUE && value != nullptr) CloseHandle(value); }
    HANDLE get() const { return value; }
    bool valid() const { return value != INVALID_HANDLE_VALUE && value != nullptr; }
};

// MS CRT argv quoting. CreateProcess receives an explicit executable; no shell
// handles paths, filter expressions, manifest strings, or unicode arguments.
inline std::wstring quote_arg(const std::wstring& arg) {
    std::wstring out = L"\"";
    std::size_t backslashes = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') { ++backslashes; continue; }
        if (c == L'"') out.append(backslashes + 1, L'\\');
        out.append(backslashes, L'\\');
        backslashes = 0;
        out += c;
    }
    out.append(2 * backslashes, L'\\');
    return out + L'"';
}

inline void process(const fs::path& exe, const std::vector<std::wstring>& args, const fs::path& log,
                    DWORD timeout, const std::string& operation) {
    std::wstring command = quote_arg(exe.native());
    for (const auto& a : args) command += L" " + quote_arg(a);
    SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    Handle nul(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    Handle output(CreateFileW(log.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!nul.valid() || !output.valid()) throw win_error("Cannot open FFmpeg process streams");
    STARTUPINFOW start{};
    start.cb = sizeof(start);
    start.dwFlags = STARTF_USESTDHANDLES;
    start.hStdInput = nul.get();
    start.hStdOutput = output.get();
    start.hStdError = output.get();
    PROCESS_INFORMATION information{};
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                        nullptr, nullptr, &start, &information)) throw win_error("Cannot launch FFmpeg");
    Handle child(information.hProcess), thread(information.hThread);
    if (WaitForSingleObject(child.get(), timeout) != WAIT_OBJECT_0) {
        TerminateProcess(child.get(), 1);
        WaitForSingleObject(child.get(), INFINITE);
        throw std::runtime_error(operation + " did not finish in time");
    }
    DWORD code = 0;
    if (!GetExitCodeProcess(child.get(), &code)) throw win_error("Cannot read FFmpeg exit status");
    if (code != 0) {
        // For diagnostics, read only the tail, even for long failing inputs.
        std::ifstream in(log, std::ios::binary | std::ios::ate);
        if (in && in.tellg() > 1400) in.seekg(-1400, std::ios::end); else if (in) in.seekg(0);
        std::string tail;
        if (in) tail.assign(std::istreambuf_iterator<char>(in), {});
        throw std::runtime_error(operation + " failed (FFmpeg exit " + std::to_string(code) + "): " + tail);
    }
}

inline fs::path envpath(const wchar_t* name) {
    auto n = GetEnvironmentVariableW(name, nullptr, 0);
    if (!n) return {};
    std::wstring value(n, L'\0');
    auto count = GetEnvironmentVariableW(name, value.data(), n);
    if (!count || count >= n) return {};
    value.resize(count); return fs::path(value);
}
inline fs::path ffmpeg(const fs::path& entry) {
    auto env = envpath(L"ODDTAKE_FFMPEG");
    if (env.empty()) env = envpath(L"IMAGEIO_FFMPEG_EXE");
    if (!env.empty()) {
        if (!fs::is_regular_file(env)) throw std::runtime_error("Configured FFmpeg path is not a file: " + utf8(env));
        return fs::absolute(env);
    }
    for (const auto& candidate : {entry.parent_path() / "ffmpeg.exe", fs::current_path() / "deps/ffmpeg/bin/ffmpeg.exe"}) {
        if (fs::is_regular_file(candidate)) return fs::absolute(candidate);
    }
    std::array<wchar_t, 32768> buf{};
    auto n = SearchPathW(nullptr, L"ffmpeg.exe", nullptr, static_cast<DWORD>(buf.size()), buf.data(), nullptr);
    if (n > 0 && n < buf.size()) return fs::path(buf.data());
    throw std::runtime_error("FFmpeg not found; set ODDTAKE_FFMPEG to its existing ffmpeg.exe path");
}

inline std::string sha256(const fs::path& p) {
    struct Crypto {
        BCRYPT_ALG_HANDLE alg = nullptr;
        BCRYPT_HASH_HANDLE hash = nullptr;
        ~Crypto() { if (hash) BCryptDestroyHash(hash); if (alg) BCryptCloseAlgorithmProvider(alg, 0); }
    } c;
    auto check = [](NTSTATUS r) { if (r != 0) throw std::runtime_error("Windows SHA-256 failed"); };
    check(BCryptOpenAlgorithmProvider(&c.alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0));
    // Keep the system allocation alive through BCryptDestroyHash.
    check(BCryptCreateHash(c.alg, &c.hash, nullptr, 0, nullptr, 0, 0));
    std::ifstream in(p, std::ios::binary);
    if (!in) throw std::runtime_error("Cannot read locked source: " + utf8(p));
    std::array<unsigned char, 65536> bytes{};
    while (in.read(reinterpret_cast<char*>(bytes.data()), bytes.size()) || in.gcount())
        check(BCryptHashData(c.hash, bytes.data(), static_cast<ULONG>(in.gcount()), 0));
    if (!in.eof() || in.bad()) throw std::runtime_error("Failed to read whole locked source");
    std::array<unsigned char, 32> hash{};
    check(BCryptFinishHash(c.hash, hash.data(), static_cast<ULONG>(hash.size()), 0));
    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    for (auto cbyte : hash) { result += hex[cbyte >> 4]; result += hex[cbyte & 15]; }
    return result;
}

inline std::uint32_t little(std::span<const unsigned char> bytes, std::size_t start, unsigned count) {
    std::uint32_t value = 0;
    for (unsigned i = 0; i < count; ++i) value |= static_cast<std::uint32_t>(bytes[start + i]) << (8 * i);
    return value;
}
inline bool fourcc(std::span<const unsigned char> bytes, std::size_t start, const std::string& id) {
    return std::equal(id.begin(), id.end(), bytes.begin() + start);
}
inline std::pair<Time, Time> pcm(const fs::path& p) {
    auto bad = [&]() {
        return std::runtime_error("Expected a complete nonempty PCM WAV: " + utf8(p));
    };
    std::ifstream in(p, std::ios::binary);
    Time size = fs::file_size(p);
    std::array<unsigned char, 40> b{};
    auto read = [&](std::size_t n) {
        if (!in.read(reinterpret_cast<char*>(b.data()), n)) throw bad();
    };
    read(12);
    if (!fourcc(b, 0, "RIFF") || !fourcc(b, 8, "WAVE")) throw bad();
    Time riff_end = Time(little(b, 4, 4)) + 8;
    if (riff_end > size) throw bad();
    Time cursor = 12, rate = 0, align = 0;
    while (cursor + 8 <= riff_end) {
        in.seekg(static_cast<std::streamoff>(cursor));
        read(8);
        Time length = little(b, 4, 4);
        cursor += 8;
        if (cursor + length > riff_end) throw bad();
        if (fourcc(b, 0, "fmt ")) {
            if (length < 16 || rate != 0) throw bad();
            read(static_cast<std::size_t>(std::min<Time>(length, b.size())));
            auto format = little(b, 0, 2), channels = little(b, 2, 2), bits = little(b, 14, 2);
            rate = little(b, 4, 4); align = little(b, 12, 2);
            constexpr std::array<unsigned char, 16> pcm_subtype{1, 0, 0, 0, 0, 0, 16, 0, 128, 0, 0, 170, 0, 56, 155, 113};
            const bool extensible = format == 0xfffe && length >= 40 && little(b, 16, 2) >= 22
                && std::equal(pcm_subtype.begin(), pcm_subtype.end(), b.begin() + 24);
            if ((format != 1 && !extensible) || !channels || !rate || !bits
                || align != static_cast<Time>(channels) * ((bits + 7) / 8)) throw bad();
        } else if (fourcc(b, 0, "data")) {
            if (!align || length < align || length % align != 0) throw bad();
            return {length / align, rate};
        }
        cursor += length + (length % 2);
    }
    throw bad();
}
}
