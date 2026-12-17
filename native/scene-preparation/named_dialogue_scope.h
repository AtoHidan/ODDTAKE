#pragma once

// The selected roster is authoritative. Built-in links also require verified
// reference bytes; ordinary named entries only need their scoped manifests.
// No voice assets or model files are read.
#include "film_handoff.h"
#include "../../gui/builtin_cast_identity.h"

namespace oddtake::scene_preparation::draft {
struct NamedCast {
    struct Actor { std::wstring id, name; };
    fs::path directory;
    a::Handle parent, roster, archive;
    std::vector<Actor> selected;
    JsonArray identities;

    static bool id_ok(std::wstring_view id) {
        return a::guid(id) && id.find_first_not_of(L"0-") != std::wstring_view::npos;
    }
    static bool name_ok(std::wstring_view name) {
        return a::clean_name(name, 48) &&
               name.find_first_not_of(L" \t\r\n\u0085\u00a0\u2028\u2029") == 0 &&
               name.find_last_not_of(L" \t\r\n\u0085\u00a0\u2028\u2029") == name.size() - 1 &&
               name.find_first_of(L"\u0085\u2028\u2029") == std::wstring_view::npos;
    }
    NamedCast(const a::Project& project, const JsonObject& source)
        : directory(project.root / L"cast-library") {
        constexpr auto mismatch = "Open this draft in its original project with the original active Cast";
        if (source.GetNamedString(L"project_id", L"") != project.id) a::fail(mismatch);
        const auto requested = source.GetNamedArray(L"cast");
        if (requested.Size() < 1 || requested.Size() > 5)
            a::fail("A named draft needs one to five selected project characters");
        parent = a::pin_directory(directory);
        roster = a::read_file(directory / L"cast.json", true);
        constexpr auto manifest_issue = "Invalid project Cast metadata";
        const auto doc = film::checked_json(roster, 64 * 1024, manifest_issue);
        if (doc.GetNamedNumber(L"version", 0) != 1) a::fail(manifest_issue);
        const auto characters = doc.GetNamedArray(L"characters");
        if (characters.Size() < 1 || characters.Size() > 24) a::fail(manifest_issue);
        std::vector<Actor> all;
        for (const auto& value : characters) {
            const auto row = value.GetObject();
            Actor actor{std::wstring(row.GetNamedString(L"id")), std::wstring(row.GetNamedString(L"name"))};
            if (!id_ok(actor.id) || !name_ok(actor.name) ||
                std::any_of(all.begin(), all.end(), [&](const Actor& prev) {
                    return a::equal(prev.id, actor.id) || a::equal(prev.name, actor.name);
                })) a::fail(manifest_issue);
            const auto key=std::wstring(row.GetNamedString(L"builtin_catalog_id",L""));
            const auto hash=std::wstring(row.GetNamedString(L"reference_sha256",L""));
            if(!key.empty()){
                cast::builtin_identity::verify_active(project,key,actor.id,actor.name,
                    std::wstring(row.GetNamedString(L"sheet",L"")),hash);
            }else if(!hash.empty()||cast::builtin_identity::reserved(actor.name))a::fail(manifest_issue);
            all.push_back(std::move(actor));
        }
        std::vector<std::wstring> archived;
        const auto archive_path = directory / L"cast-archive.json";
        if (a::path_exists(archive_path)) {
            archive = a::read_file(archive_path, true);
            const auto hide = film::checked_json(archive, 64 * 1024, manifest_issue);
            if (hide.GetNamedNumber(L"version", 0) != 1) a::fail(manifest_issue);
            const auto list = hide.GetNamedArray(L"archived");
            if (list.Size() > all.size()) a::fail(manifest_issue);
            for (const auto& value : list) {
                std::wstring id(value.GetString());
                if (std::none_of(all.begin(), all.end(), [&](const Actor& actor) { return a::equal(actor.id, id); }) ||
                    std::any_of(archived.begin(), archived.end(), [&](const auto& prev) { return a::equal(prev, id); }))
                    a::fail(manifest_issue);
                archived.push_back(std::move(id));
            }
        }
        for (uint32_t i = 0; i < requested.Size(); ++i) {
            const auto row = requested.GetObjectAt(i);
            const auto id = std::wstring(row.GetNamedString(L"id"));
            const auto name = std::wstring(row.GetNamedString(L"name"));
            const auto role = i == 0 ? L"lead" : i == 1 ? L"counterpart" : L"support";
            const auto actor = std::find_if(all.begin(), all.end(), [&](const Actor& member) {
                return member.id == id && member.name == name;
            });
            if (row.Size() != 3 || row.GetNamedString(L"role") != role || actor == all.end() ||
                std::any_of(archived.begin(), archived.end(), [&](const auto& inactive) { return a::equal(inactive, id); }) ||
                std::any_of(selected.begin(), selected.end(), [&](const Actor& prior) { return prior.id == id; }))
                a::fail(mismatch);
            selected.push_back(*actor);
            identities.Append(row);
        }
    }
    size_t index(std::wstring_view id, std::wstring_view name) const {
        for (size_t i = 0; i < selected.size(); ++i)
            if (selected[i].id == id && selected[i].name == name) return i;
        a::fail("A draft turn or shot subject does not match the selected Cast identity");
    }
    void before_publish() const {
        // Existing manifests stay pinned. Notice an archive created while
        // this copy was being prepared before exposing the new board.
        if (!archive && a::path_exists(directory / L"cast-archive.json"))
            a::fail("The project Cast changed. Reopen the draft before staging");
    }
};
}
