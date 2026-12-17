#pragma once

// Keep provider inventory separate from model/shot validation. Detection of a
// device does not establish available memory, usable kernels, or renderability.
#include "../dialogue-assembly/json.h"
#include <algorithm>
#include <set>

namespace oddtake::device_capability {
inline constexpr std::string_view configured = "vulkan0";
inline constexpr size_t output_limit = 64 * 1024;
enum class Status { missing, probe_failed, unknown, no_backend, discovered };
struct Device {
    std::string id, name;
};
struct Inventory {
    Status status;
    std::vector<Device> devices{};
};

inline std::string normalized(std::string_view id) {
    std::string out(id);
    for (auto& ch : out) if ('A' <= ch && ch <= 'Z') ch = char(ch - 'A' + 'a');
    if (out == "cpu") return out;
    // The local take build uses Vulkan. Other backend names do not prove the
    // selected Vulkan route exists, regardless of the adapter vendor.
    if (!out.starts_with("vulkan") || out.size() < 7 || out.size() > 9
        || (out.size() > 7 && out[6] == '0')) return {};
    for (size_t i = 6; i < out.size(); ++i)
        if (out[i] < '0' || out[i] > '9') return {};
    return out;
}

inline Inventory parse(std::string_view text) {
    if (text.size() > output_limit || text.find('\0') != text.npos) return {Status::unknown};
    Inventory result{Status::unknown};
    std::set<std::string> seen;
    while (!text.empty()) {
        auto sep = text.find('\n');
        auto row = text.substr(0, sep);
        text.remove_prefix(sep == text.npos ? text.size() : sep + 1);
        auto tab = row.find('\t');
        if (tab == row.npos) continue; // a diagnostic, not an inventory row
        auto id = normalized(row.substr(0, tab));
        if (id.empty()) continue;
        auto name = row.substr(tab + 1);
        while (!name.empty() && (name.back() == '\r' || name.back() == ' ')) name.remove_suffix(1);
        while (!name.empty() && name.front() == ' ') name.remove_prefix(1);
        if (name.empty() || name.size() > 200 || !seen.insert(id).second
            || std::any_of(name.begin(), name.end(), [](unsigned char ch){ return ch < 0x20 || ch == 0x7f; }))
            return {Status::unknown};
        // Provider display names have no documented encoding guarantee on
        // Windows; the backend ID does not depend on these display bytes.
        const bool ascii = std::all_of(name.begin(), name.end(), [](unsigned char ch){ return ch < 0x80; });
        if (result.devices.size() == 32) return {Status::unknown};
        result.devices.push_back({std::move(id), ascii ? std::string(name) : "Device name unavailable"});
    }
    if (!result.devices.empty())
        result.status = seen.contains(std::string(configured)) ? Status::discovered : Status::no_backend;
    return result;
}

inline Json report(const Inventory& inventory) {
    Json result(Json::Type::object), devices(Json::Type::array);
    auto& out = result.object;
    auto put = [&](const char* key, std::string_view value) { out[key] = Json::string(std::string(value)); };
    put("schema", "oddtake-local-video-capability");
    out["version"] = Json::integer(1);
    put("engine", "ltx-local-take");
    put("provider", "stable-diffusion.cpp");
    put("configured_backend", configured);
    put("memory_status", "not_measured");
    out["generation_verified"] = Json(Json::Type::boolean, "false");
    for (const auto& entry : inventory.devices) {
        Json row(Json::Type::object);
        row.object["id"] = Json::string(entry.id);
        row.object["name"] = Json::string(entry.name);
        devices.array.push_back(std::move(row));
    }
    out["devices"] = std::move(devices);
    switch (inventory.status) {
        case Status::missing:
            put("status", "provider_missing");
            put("message", "The local Vulkan video provider is not installed here. Imported-source assembly is a separate route.");
            break;
        case Status::probe_failed:
            put("status", "provider_query_failed");
            put("message", "The installed video provider could not list its devices. Check the provider and Vulkan driver, then retry.");
            break;
        case Status::unknown:
            put("status", "unknown");
            put("message", "The provider did not return recognizable local device information. Render capability is unknown.");
            break;
        case Status::no_backend:
            put("status", "configured_backend_not_detected");
            put("message", "The installed provider did not list Vulkan0, which this video route uses. CPU or a different device is not a fallback.");
            break;
        case Status::discovered:
            put("status", "configured_backend_detected");
            put("message", "The installed provider lists Vulkan0. Graph support, available memory, and actual generation are not checked.");
            break;
    }
    return result;
}
}
