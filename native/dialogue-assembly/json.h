#pragma once

// Minimal JSON value/reader for the assembly manifest. It keeps numeric lexemes
// so a JSON integer cannot be confused with a float or a boolean.
#include <charconv>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace oddtake {
struct Json {
    enum class Type { nil, boolean, number, string, array, object };
    Type type = Type::nil;
    std::string text;
    std::vector<Json> array;
    std::map<std::string, Json> object;
    Json() = default;
    explicit Json(Type t, std::string s = {}) : type(t), text(std::move(s)) {}
    static Json integer(std::uint64_t n) { return Json(Type::number, std::to_string(n)); }
    static Json string(std::string s) { return Json(Type::string, std::move(s)); }
    const Json& get(std::string_view k) const {
        static const Json missing;
        auto found = object.find(std::string(k));
        return found == object.end() ? missing : found->second;
    }
    bool has(const std::string& k) const { return object.contains(k); }
};

class JsonReader {
    std::string_view s;
    std::size_t p = 0;
    bool reject_duplicate_keys = false;
    [[noreturn]] void error() const { throw std::runtime_error("Invalid JSON at byte " + std::to_string(p)); }
    char peek() const { return p < s.size() ? s[p] : '\0'; }
    void space() { while (p < s.size() && (peek()==' ' || peek()=='\r' || peek()=='\n' || peek()=='\t')) ++p; }
    bool eat(char c) { if (p < s.size() && peek() == c) { ++p; return true; } return false; }
    char next() { if (p >= s.size()) error(); return s[p++]; }
    void need(char c) { if (!eat(c)) error(); }
    void literal(std::string_view value) {
        if (s.substr(p, value.size()) != value) error();
        p += value.size();
    }
    unsigned hex4() {
        unsigned val = 0;
        for (int i = 0; i < 4; ++i) {
            char c = next();
            val *= 16;
            if (c >= '0' && c <= '9') val += c - '0';
            else if (c >= 'a' && c <= 'f') val += c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') val += c - 'A' + 10;
            else error();
        }
        return val;
    }
    static void utf8(std::string& out, unsigned cp) {
        if (cp < 0x80) out += static_cast<char>(cp);
        else if (cp < 0x800) {
            out += static_cast<char>(0xc0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3f));
        } else if (cp < 0x10000) {
            out += static_cast<char>(0xe0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3f));
            out += static_cast<char>(0x80 | (cp & 0x3f));
        } else {
            out += static_cast<char>(0xf0 | (cp >> 18));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3f));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3f));
            out += static_cast<char>(0x80 | (cp & 0x3f));
        }
    }
    std::string string() {
        need('"');
        std::string out;
        while (!eat('"')) {
            char c = next();
            if (static_cast<unsigned char>(c) < 0x20) error();
            if (c != '\\') { out += c; continue; }
            switch (next()) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                auto cp = hex4();
                if (cp >= 0xd800 && cp <= 0xdbff) {
                    literal("\\u");
                    auto tail = hex4();
                    if (tail < 0xdc00 || tail > 0xdfff) error();
                    cp = 0x10000 + (cp - 0xd800) * 1024 + (tail - 0xdc00);
                } else if (cp >= 0xdc00 && cp <= 0xdfff) error();
                utf8(out, cp); break;
            }
            default: error();
            }
        }
        return out;
    }
    bool digits() {
        auto from = p;
        while (peek() >= '0' && peek() <= '9') ++p;
        return p != from;
    }
    Json number() {
        auto from = p;
        eat('-');
        if (!eat('0') && !digits()) error();
        if (eat('.') && !digits()) error();
        if (eat('e') || eat('E')) {
            if (!eat('+')) eat('-');
            if (!digits()) error();
        }
        return Json(Json::Type::number, std::string(s.substr(from, p - from)));
    }
    Json read(unsigned depth) {
        if (depth > 64) error();
        space();
        switch (peek()) {
        case '{': {
            Json obj(Json::Type::object); ++p; space();
            if (eat('}')) return obj;
            do {
                space(); auto name = string(); space(); need(':');
                if (reject_duplicate_keys && obj.object.contains(name)) error();
                obj.object[std::move(name)] = read(depth + 1);
                space();
            } while (eat(','));
            need('}'); return obj;
        }
        case '[': {
            Json arr(Json::Type::array); ++p; space();
            if (eat(']')) return arr;
            do { arr.array.push_back(read(depth + 1)); space(); } while (eat(','));
            need(']'); return arr;
        }
        case '"': return Json::string(string());
        case 't': literal("true"); return Json(Json::Type::boolean, "true");
        case 'f': literal("false"); return Json(Json::Type::boolean, "false");
        case 'n': literal("null"); return Json();
        default: return number();
        }
    }
public:
    explicit JsonReader(std::string_view text, bool strict_keys = false) : s(text), reject_duplicate_keys(strict_keys) {
        if (s.starts_with("\xEF\xBB\xBF")) p = 3;
    }
    Json parse() {
        auto val = read(0); space();
        if (p != s.size()) error();
        return val;
    }
};

inline std::string quoted_json(const std::string& text) {
    std::string out = "\"";
    constexpr char hex[] = "0123456789abcdef";
    for (unsigned char c : text) {
        if (c == '"' || c == '\\') { out += '\\'; out += static_cast<char>(c); }
        else if (c < 0x20) { out += "\\u00"; out += hex[c >> 4]; out += hex[c & 15]; }
        else out += static_cast<char>(c);
    }
    return out + '"';
}

inline std::string dump(const Json& j, unsigned depth = 0) {
    using T = Json::Type;
    if (j.type == T::nil) return "null";
    if (j.type == T::string) return quoted_json(j.text);
    if (j.type == T::number || j.type == T::boolean) return j.text;
    std::string out(1, j.type == T::object ? '{' : '['), indent(depth * 2 + 2, ' ');
    bool first = true;
    auto item = [&](std::string value) {
        if (!first) out += ',';
        out += '\n' + indent + value;
        first = false;
    };
    if (j.type == T::object) {
        for (const auto& [key, val] : j.object) item(quoted_json(key) + ": " + dump(val, depth + 1));
    } else for (const auto& val : j.array) item(dump(val, depth + 1));
    if (!first) out += '\n' + std::string(depth * 2, ' ');
    return out + (j.type == T::object ? '}' : ']');
}
}
