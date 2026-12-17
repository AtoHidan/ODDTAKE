#pragma once

// Production review reads only the selected project's own editable draft and
// the exact prepared review mix. Neither source is an approved cut.
#include "production_draft_stage.h"

namespace production_review {
namespace fs=std::filesystem;
namespace a=oddtake::assets::detail;
namespace n=oddtake::scene_preparation;
using namespace winrt::Windows::Data::Json;
struct Draft {
    fs::path directory;
    std::wstring project,title;
    std::vector<std::wstring> lines;
    double estimatedSeconds=0;
    bool textChanged=false,prepared=false,authored=false;
    std::vector<std::wstring> castIds;
    n::draft::VoiceCues voiceCues;
    std::string metadataHash;
};
inline Draft read_draft(const a::Project& project,const std::wstring& draftId){
    if(!a::guid(draftId))a::fail("Invalid Production draft identifier.");
    const auto relative=L"production-drafts/"+draftId;
    const auto folder=project.root/L"production-drafts"/draftId;
    const auto pinned=a::pin_chain(folder);
    const auto receipt=a::read_file(folder/L"draft.json",true);
    const auto doc=n::film::checked_json(receipt,1024*1024,"Invalid Production draft record");
    if(doc.GetNamedString(L"schema",L"")!=L"oddtake-production-draft"||doc.GetNamedNumber(L"version",0)!=1||
       doc.GetNamedString(L"status",L"")!=L"draft-staged"||doc.GetNamedBoolean(L"approved",true)||doc.GetNamedBoolean(L"ready",true)||
       doc.GetNamedString(L"project_id",L"")!=project.id||doc.GetNamedString(L"draft_id",L"")!=draftId||
       doc.GetNamedString(L"script_path",L"")!=relative+L"/dialogue.txt")
        a::fail("This draft does not belong to the selected project.");
    auto title=std::wstring(doc.GetNamedString(L"title",L""));
    if(!a::clean_name(title,240))a::fail("Invalid Production draft title.");
    const auto estimate=doc.GetNamedNumber(L"estimated_seconds",0);
    const auto original=winrt::to_string(doc.GetNamedString(L"initial_script_sha256",L""));
    const auto file=a::read_file(folder/L"dialogue.txt",true);
    const bool authored=doc.GetNamedString(L"source_kind",L"")==L"authored-dialogue";
    const auto raw=a::text(file,256*1024);
    const auto body=authored?raw:dialogue_brief::normalize(raw);
    Draft out{folder,project.id,std::move(title),{},0,!a::valid_hash(original)||a::digest(file,a::length(file))!=original};
    out.authored=authored;
    out.metadataHash=a::digest(receipt,a::length(receipt));
    if(doc.HasKey(L"voice_cues"))
        out.voiceCues=n::draft::voice_cues(doc,doc.GetNamedArray(L"initial_turn_bindings"));
    if(authored||doc.GetNamedNumber(L"source_version",0)==2){
        const auto cast=doc.GetNamedArray(L"cast");
        if(!cast.Size()||cast.Size()>5)a::fail("Invalid authored dialogue Cast.");
        for(const auto& record:cast){
            const auto id=std::wstring(record.GetObject().GetNamedString(L"id"));
            if(!a::guid(id))a::fail("Invalid authored dialogue Cast.");
            out.castIds.push_back(id);
        }
    }
    if(!out.textChanged&&std::isfinite(estimate)&&estimate>0&&estimate<=86400)out.estimatedSeconds=estimate;
    size_t cursor=0;
    while(cursor<body.size()){
        const auto end=body.find(L'\n',cursor);
        auto line=std::wstring_view(body).substr(cursor,end==std::wstring::npos?end:end-cursor);
        if(!authored)line=dialogue_brief::trimmed(line);
        if(!line.empty())out.lines.emplace_back(line);
        if(out.lines.size()>512)a::fail("The staged script is too long to preview here.");
        if(end==std::wstring::npos)break;
        cursor=end+1;
    }
    if(out.lines.empty())a::fail("The staged script is empty.");
    return out;
}
// Scope is exactly production-drafts within this named workspace. Ignore
// incomplete staging, aliases, and other projects' records. Never ingest audio.
inline std::optional<Draft> latest(const fs::path& directory,const std::wstring& id) {
    const a::Project project(directory);
    if(project.id!=id)a::fail("The selected project's identity changed.");
    const auto base=project.root/L"production-drafts";
    if(!a::path_exists(base))return {};
    const auto parent=a::pin_directory(base);
    std::vector<std::pair<std::uint64_t,std::wstring>> candidates;
    for(const auto& item:fs::directory_iterator(base)){
        const auto key=item.path().filename().native();
        if(!a::guid(key)||!voice::validId(key))continue;
        if(candidates.size()>=256)a::fail("There are too many staged drafts to preview. Open the project folder directly.");
        try{
            const auto directoryPin=a::pin_directory(item.path());
            const auto receipt=a::read_file(item.path()/L"draft.json",true);
            FILETIME written{};
            if(!GetFileTime(receipt.get(),nullptr,nullptr,&written))continue;
            const auto tick=(std::uint64_t(written.dwHighDateTime)<<32)|written.dwLowDateTime;
            candidates.emplace_back(tick,key);
        }catch(...){}
    }
    std::sort(candidates.rbegin(),candidates.rend());
    for(const auto& candidate:candidates){
        try{return read_draft(project,candidate.second);}
        catch(...){}
    }
    return {};
}
inline Draft prepared_script(const fs::path& directory,const scene_ui::Report& scene){
    const a::Project project(directory);const auto id=production_desk::bridge::packageId(scene);
    if(project.id!=scene.project||!scene.ready()||!a::guid(id)||!a::valid_hash(scene.receiptHash))
        a::fail("Select the exact prepared scene for this project.");
    const auto folder=project.root/L"prepared-scenes"/id;
    const auto paths=a::pin_chain(folder);
    const auto receipt=a::read_file(folder/L"provenance.json",true);
    if(a::length(receipt)>64*1024||a::digest(receipt,a::length(receipt))!=scene.receiptHash)
        a::fail("The prepared scene receipt has changed. Check the scene again.");
    const auto sealed=n::film::checked_json(receipt,64*1024,"Invalid prepared scene receipt");
    if(sealed.GetNamedString(L"schema",L"")!=L"oddtake-scene-provenance"||sealed.GetNamedNumber(L"version",0)!=1||
       sealed.GetNamedString(L"project_id",L"")!=scene.project||sealed.GetNamedString(L"package_id",L"")!=id)
        a::fail("The prepared script does not belong to this project and scene.");
    const auto expected=n::film::hash(sealed.GetNamedObject(L"output_sha256"),L"scene-plan.json","Missing prepared scene plan checksum");
    const auto file=a::read_file(folder/L"scene-plan.json",true);
    if(a::length(file)>512*1024||a::digest(file,a::length(file))!=expected)
        a::fail("The prepared script is not the verified scene plan.");
    const auto plan=n::film::checked_json(file,512*1024,"Invalid prepared scene plan");
    if(plan.GetNamedString(L"schema",L"")!=L"oddtake-prepared-scene"||plan.GetNamedNumber(L"version",0)!=1||
       plan.GetNamedString(L"project_id",L"")!=project.id)
        a::fail("This prepared script is outside the chosen project.");
    const auto rows=plan.GetNamedArray(L"dialogue"),cast=plan.GetNamedArray(L"cast");
    if(!rows.Size()||rows.Size()!=scene.cues||cast.Size()!=scene.voices)
        a::fail("The prepared script does not match the sceneÃ¢â‚¬â„¢s cue list.");
    std::map<std::wstring,std::wstring> names;
    for(const auto& item:cast){
        const auto row=item.GetObject();
        names.emplace(n::token(row,L"id"),n::field(row,L"display_name",80,"Invalid prepared cast name"));
    }
    Draft out{folder,project.id,scene.title,{},0,false,true};
    for(const auto& item:rows){
        const auto row=item.GetObject();
        const auto actor=names.find(n::token(row,L"speaker"));
        if(actor==names.end())a::fail("Unknown speaker in the prepared scene.");
        out.lines.push_back(actor->second+L": "+n::field(row,L"words",500,"Invalid prepared spoken text"));
    }
    return out;
}
inline std::vector<short> audio(const fs::path& directory,const scene_ui::Report& scene){
    const a::Project project(directory);
    const auto id=production_desk::bridge::packageId(scene);
    if(project.id!=scene.project||!scene.ready()||!a::guid(id)||!a::valid_hash(scene.receiptHash)||!scene.samples||
       scene.samples>uint64_t(n::max_seconds)*n::sample_rate)a::fail("Prepare this projectÃ¢â‚¬â„¢s scene before previewing audio.");
    const auto folder=project.root/L"prepared-scenes"/id;
    const auto paths=a::pin_chain(folder);
    const auto file=a::read_file(folder/L"provenance.json",true);
    if(a::length(file)>64*1024||a::digest(file,a::length(file))!=scene.receiptHash)
        a::fail("The prepared scene receipt has changed. Check the scene again.");
    const auto doc=n::film::checked_json(file,64*1024,"Invalid prepared scene receipt");
    if(doc.GetNamedString(L"schema",L"")!=L"oddtake-scene-provenance"||doc.GetNamedNumber(L"version",0)!=1||
       doc.GetNamedString(L"project_id",L"")!=scene.project||doc.GetNamedString(L"package_id",L"")!=id)
        a::fail("The review audio does not belong to this project and scene.");
    const auto verified=n::film::hash(doc.GetNamedObject(L"output_sha256"),L"review.wav","The scene has no verified review WAV");
    const auto path=folder/L"review.wav";
    const auto wav=a::read_file(path,true);
    const auto bytes=a::length(wav);
    if(bytes!=44+2*scene.samples||a::digest(wav,bytes)!=verified)
        a::fail("The review audio no longer matches the prepared receipt.");
    auto pcm=gallery::readPcm(path);
    if(pcm.size()!=scene.samples)a::fail("The review audio sample count does not match the prepared scene.");
    return pcm;
}
}
