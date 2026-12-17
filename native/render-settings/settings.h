#pragma once

// Pure native plan adapter. No renderer, media, model, or filesystem operations.
#include "custom_styles.h"
#include "delivery.h"
#include <algorithm>
#include <array>
#include <set>
#include <span>

namespace oddtake::render_settings {
using Kind = Json::Type;
using Count = std::uint64_t;
inline constexpr Count ltx_native_fps = 24, ltx_max_take_frames = 121;
struct Look {
    std::string_view id, label, art, group, subject, environment, light_color, motion;
    unsigned atlas_number;
};
inline constexpr std::string_view default_style="ps2-cutscene";
inline constexpr Look unchanged{"reference-match","Match references",
    "Keep the approved reference's existing visual treatment, palette, materials and lighting.",
    "Reference", "Keep approved subject surfaces.", "Keep approved environment surfaces.",
    "Keep approved light and color.", "Keep existing style and surface appearance stable in motion.",0};
inline constexpr std::array looks{
#define ODDTAKE_STYLE(id,label,group,art,subject,environment,light,motion,number) \
    Look{id,label,art,group,subject,environment,light,motion,number},
#include "../../src/style_atlas.def"
#undef ODDTAKE_STYLE
};
inline constexpr std::string_view identity =
    "Keep the approved cast facial structure, hairstyle, proportions, clothing, set, prop geometry and camera continuity. "
    "One continuous shot; do not insert cuts, subtitles, facial donor patches, frame duplication or new characters.";
inline Json text(std::string_view value) { return Json::string(std::string(value)); }
inline Json yes(bool value) { return Json(Kind::boolean, value ? "true" : "false"); }
inline Json object() { return Json(Kind::object); }
inline Json array() { return Json(Kind::array); }
[[noreturn]] inline void fail(std::string message) { throw std::runtime_error(std::move(message)); }
inline std::string str(const Json& value, std::string label, size_t maxBytes=500) {
    if (value.type != Kind::string || value.text.empty() || value.text.size() > maxBytes ||
        value.text.find_first_not_of(' ') == std::string::npos ||
        std::any_of(value.text.begin(),value.text.end(),[](unsigned char c){return c<32||c==127;}))
        fail("Invalid or missing "+label);
    return value.text;
}
inline Count num(const Json& value, std::string label, Count lo, Count hi) {
    Count n{};
    const auto* begin = value.text.data();
    const auto* end = begin + value.text.size();
    const auto r = std::from_chars(begin,end,n);
    if(value.type!=Kind::number||r.ec!=std::errc{}||r.ptr!=end||n<lo||n>hi)
        fail("Invalid or unsupported "+label);
    return n;
}
inline void fields(const Json& row, std::string label, std::initializer_list<std::string_view> allowed) {
    if(row.type!=Kind::object)fail("Expected "+label+" object");
    for(const auto& [key,unused]:row.object) {
        (void)unused;
        if(std::find(allowed.begin(),allowed.end(),key)==allowed.end())fail("Unknown "+label+" field: "+key);
    }
}
inline void schema(const Json& doc,std::string_view expected) {
    if(doc.type!=Kind::object||str(doc.get("schema"),"schema")!=expected||
       num(doc.get("version"),"version",1,1)!=1)fail("Use "+std::string(expected)+" v1");
}
inline bool id(std::string_view key) {
    return !key.empty()&&key.size()<=64&&key.front()!='-'&&
        std::all_of(key.begin(),key.end(),[](unsigned char c){
            return (c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'||c=='_';
        });
}
inline const Look& look(std::string_view name) {
    if(name==unchanged.id)return unchanged;
    auto found=std::find_if(looks.begin(),looks.end(),[&](const auto& p){return p.id==name;});
    if(found==looks.end())fail("Visual style preset is not implemented: "+std::string(name));
    return *found;
}
enum class Engine { Assembly, LocalTake };
struct Settings {
    Engine engine;
    Count width,height,fps;
    std::string scene_style="reference-match";
    std::map<std::string,std::string> shot_styles;
    std::map<std::string,CustomStyle> custom_styles;
    bool cadence_required=true,refine=false,use_style_atlas=false;
    Count seed=42,vram=8;
    std::optional<delivery::Selection> delivery_size{};
};
inline std::string_view engine_name(Engine e) {
    return e==Engine::Assembly ? "native-assembly" : "ltx-local-take";
}
inline Look resolve_look(const Settings& s,std::string_view key) {
    if(!key.starts_with(custom_prefix))return look(key);
    auto found=s.custom_styles.find(std::string(key));
    if(found==s.custom_styles.end())
        fail("Selected custom visual style needs its immutable name and direction snapshot: "+std::string(key));
    const auto& row=found->second;
    return {row.id,row.name,row.direction,"Custom",{}, {}, {}, {},0};
}
inline void read_style(Settings& out,const Json& row) {
    fields(row,"style",{"scene","shots","custom"});
    out.scene_style="reference-match";out.shot_styles.clear();out.custom_styles.clear();
    if(row.has("custom")) {
        const auto& values=row.get("custom");
        if(values.type!=Kind::array||values.array.size()>12)fail("Use up to twelve selected custom style snapshots");
        for(const auto& item:values.array) {
            auto style=parse_custom_style(item);
            const auto key=style.id;
            if(!out.custom_styles.emplace(key,std::move(style)).second)
                fail("Duplicate custom visual style ID: "+key);
        }
    }
    if(row.has("scene"))out.scene_style=str(row.get("scene"),"scene style",64);
    if(row.has("shots")) {
        const auto& shots=row.get("shots");
        if(shots.type!=Kind::object||shots.object.size()>256)fail("Expected shot-style object keyed by authored shot ID");
        for(const auto& [key,value]:shots.object) {
            if(!id(key))fail("Invalid style override shot ID");
            out.shot_styles.emplace(key,str(value,"shot style",64));
        }
    }
}
inline void validate_styles(const Settings& s) {
    (void)resolve_look(s,s.scene_style);
    if(s.shot_styles.size()>256||s.custom_styles.size()>12)fail("Too many style overrides or snapshots");
    std::set<std::string> used{s.scene_style};
    for(const auto& [key,style]:s.shot_styles) {
        if(!id(key))fail("Invalid style override shot ID");
        (void)resolve_look(s,style);
        used.insert(style);
    }
    for(const auto& [key,style]:s.custom_styles) {
        validate_custom_style(style);
        if(key!=style.id)fail("Custom visual style map key does not match the snapshot");
        if(!used.contains(key))fail("Embed only the selected custom style snapshots");
    }
}
inline Json snapshot_style(const Settings& s) {
    validate_styles(s);
    Json row=object();
    row.object["scene"]=text(s.scene_style);
    if(!s.shot_styles.empty()) {
        Json overrides=object();
        for(const auto& [shot,style]:s.shot_styles)overrides.object[shot]=text(style);
        row.object["shots"]=std::move(overrides);
    }
    if(!s.custom_styles.empty()) {
        Json custom=array();
        for(const auto& [key,style]:s.custom_styles) {
            (void)key;
            custom.array.push_back(custom_style_json(style));
        }
        row.object["custom"]=std::move(custom);
    }
    return row;
}
inline constexpr unsigned style_atlas_version=1;
// Shared by the native plan and creative document validator. The recipe is
// bounded art data only; it cannot change the render engine or timeline.
inline Json atlas_recipe(const Look& look) {
    auto recipe=object();
    const auto custom=look.id.starts_with(custom_prefix);
    recipe.object={{"schema",text("oddtake-style-atlas-recipe")},{"version",Json::integer(style_atlas_version)},
        {"id",text(look.id)},{"name",text(look.label)},{"group",text(look.group)},
        {"atlas_number",Json::integer(look.atlas_number)},
        {"art_direction",text(look.art)},{"subject",text(look.subject)},{"environment",text(look.environment)},
        {"light_color",text(look.light_color)},{"motion",text(look.motion)},
        {"scope",text(custom?"authored-surface-direction-only":"preset-surface-direction-only")}};
    return recipe;
}
inline Json atlas_selection(const Json& style) {
    Settings selection{};
    read_style(selection,style);
    validate_styles(selection);
    if(!style.has("scene")||selection.scene_style==unchanged.id||style.has("shots")||
       dump(style)!=dump(snapshot_style(selection)))
        fail("Choose exactly one explicit Atlas scene style with only its selected custom snapshot");
    auto result=object();
    result.object={{"style",snapshot_style(selection)},{"recipe",atlas_recipe(resolve_look(selection,selection.scene_style))}};
    return result;
}
inline std::string atlas_motion(const Look& look) {
    if(look.id==unchanged.id)return std::string(look.art);
    std::string result="Apply this look to surface treatment only; do not restyle an approved reference or change identity. ";
    result += look.art;
    // The full environmental/subject recipe belongs in source image generation.
    // Motion follows already styled sources without introducing a different look.
    if(!look.motion.empty()) result += " In motion: " + std::string(look.motion);
    result += " Retain native timing and real continuous movement.";
    return result;
}
inline void validate_settings(const Settings& s) {
    if(s.engine!=Engine::Assembly&&s.engine!=Engine::LocalTake)fail("Render engine is not implemented");
    if(s.width<2||s.width>3840||s.height<2||s.height>2160||s.width%2||s.height%2||s.fps<8||s.fps>120)
        fail("Invalid or unsupported even output dimensions or FPS");
    validate_styles(s);
    if(s.delivery_size)
        (void)delivery::sealed(delivery::snapshot(*s.delivery_size),s.width,s.height);
    if(s.engine==Engine::Assembly) {
        if(s.refine)fail("Cannot apply LTX refinement to native assembly");
    } else {
        if(s.fps!=ltx_native_fps)fail("Current LTX take route emits native 24 fps only. No interpolation or FPS conversion.");
        if(s.seed>2147483647||s.vram<6||s.vram>14)fail("Invalid LTX seed or Vulkan budget");
        auto grid=s.refine?64u:32u;
        if(s.width<256||s.height<256||s.width>1280||s.height>1280||s.width%grid||s.height%grid)
            fail("LTX needs dimensions from 256 to 1280, both divisible by "+std::to_string(grid));
    }
}
inline Settings parse(const Json& doc) {
    schema(doc,"oddtake-render-settings");
    fields(doc,"settings",{"schema","version","engine","output","style","motion","ltx","delivery","style_atlas_version"});
    const auto engine=str(doc.get("engine"),"explicit render engine");
    Settings out{};
    if(engine=="native-assembly")out.engine=Engine::Assembly;
    else if(engine=="ltx-local-take")out.engine=Engine::LocalTake;
    else fail("Render engine is not implemented: "+engine);
    auto& output=doc.get("output");
    fields(output,"output",{"width","height","fps"});
    out.width=num(output.get("width"),"output width",2,3840);
    out.height=num(output.get("height"),"output height",2,2160);
    out.fps=num(output.get("fps"),"output FPS",8,120);
    if(out.width%2||out.height%2)fail("Output dimensions must be even");
    if(doc.has("style"))read_style(out,doc.get("style"));
    if(doc.has("style_atlas_version"))out.use_style_atlas=num(doc.get("style_atlas_version"),
        "style Atlas recipe version",style_atlas_version,style_atlas_version)==style_atlas_version;
    if(doc.has("delivery"))out.delivery_size=delivery::choose(doc.get("delivery"),out.width,out.height);
    if(doc.has("motion")) {
        const auto& row=doc.get("motion");
        fields(row,"motion",{"cadence","review"});
        if(row.has("cadence")&&str(row.get("cadence"),"cadence policy")!="native")
            fail("Motion interpolation, synthetic frames and cadence retiming are not implemented");
        if(row.has("review")) {
            auto review=str(row.get("review"),"cadence review policy");
            if(review!="required"&&review!="report-only")fail("Use required or report-only cadence review");
            out.cadence_required=review=="required";
        }
    }
    if(doc.has("ltx")) {
        if(out.engine!=Engine::LocalTake)fail("Changing look cannot silently switch engines; LTX controls need explicit ltx-local-take");
        const auto& row=doc.get("ltx");
        fields(row,"LTX",{"mode","seed","vram_gib"});
        if(row.has("mode")) {
            auto mode=str(row.get("mode"),"LTX quality mode");
            if(mode!="draft"&&mode!="refine")fail("Use LTX draft or refine; both need independent output review");
            out.refine=mode=="refine";
        }
        if(row.has("seed"))out.seed=num(row.get("seed"),"LTX seed",0,2147483647);
        if(row.has("vram_gib"))out.vram=num(row.get("vram_gib"),"LTX Vulkan budget in GiB",6,14);
    }
    validate_settings(out);
    return out;
}

// A prepared package can carry an exact style snapshot. Reusing the
// editable style library at render time could change the prepared choice.
inline Settings bind_prepared_style(Settings s,const Json& prepared,bool explicit_style) {
    schema(prepared,"oddtake-prepared-scene");
    if(!prepared.has("style"))return s; // Older packages had no style selection metadata.
    auto locked=s;
    read_style(locked,prepared.get("style"));
    validate_settings(locked);
    if(explicit_style&&(s.scene_style!=locked.scene_style||s.shot_styles!=locked.shot_styles||
                        s.custom_styles!=locked.custom_styles))
        fail("Requested visual style differs from the prepared package; prepare a new scene to change it");
    return locked;
}

struct Shot {
    std::string key, camera, action;
    Count begin,end;
};
struct Timeline {
    Count fps,frames;
    std::vector<Shot> shots;
};
inline void validate_timeline(const Timeline& t) {
    if(t.fps<8||t.fps>120||!t.frames||t.frames>180*t.fps||t.shots.empty()||t.shots.size()>256)
        fail("Invalid locked timeline");
    std::set<std::string> seen;
    Count end=0;
    for(const auto& shot:t.shots) {
        if(!id(shot.key)||!seen.insert(shot.key).second||shot.begin!=end||shot.end<=shot.begin||shot.end>t.frames)
            fail("Invalid, repeated or non-contiguous shot ID/range: "+shot.key);
        end=shot.end;
    }
    if(end!=t.frames)fail("Shot ranges do not cover the locked timeline");
}
inline Timeline from_prepared(const Json& doc) {
    schema(doc,"oddtake-prepared-scene");
    const auto& fmt=doc.get("format");
    Timeline t{num(fmt.get("frame_rate"),"locked FPS",8,120),num(fmt.get("frame_count"),"locked frames",1,21600),{}};
    const auto& shots=doc.get("shots");
    if(shots.type!=Kind::array||shots.array.size()>256)fail("Invalid prepared shot list");
    for(const auto& row:shots.array) {
        const auto& span=row.get("frames");
        if(span.type!=Kind::array||span.array.size()!=2)fail("Shot needs a half-open frame range");
        t.shots.push_back({str(row.get("id"),"shot ID",64),str(row.get("camera"),"shot camera"),
            str(row.get("action"),"shot action",2000),num(span.array[0],"shot start",0,t.frames),
            num(span.array[1],"shot end",1,t.frames)});
    }
    validate_timeline(t);
    return t;
}
inline Look effective(const Settings& settings,std::string_view shot) {
    auto found=settings.shot_styles.find(std::string(shot));
    return resolve_look(settings,found==settings.shot_styles.end()?settings.scene_style:found->second);
}
inline void match(const Settings& s,const Timeline& t) {
    validate_settings(s);
    validate_timeline(t);
    if(s.fps!=t.fps)fail("Output FPS must exactly match the locked timeline; nothing will be retimed");
    for(const auto& [key,unused]:s.shot_styles) {
        (void)unused;
        if(std::none_of(t.shots.begin(),t.shots.end(),[&](const Shot& shot){return shot.key==key;}))
            fail("Style override does not belong to this locked scene: "+key);
    }
}
inline Count take_frames(Count editorial) {
    // Extra trailing source frames are not added to the locked edit.
    return (std::max)(Count{17},1+8*((editorial+6)/8));
}
inline Json take_args(const Settings& s,Count source) {
    Json argv=array();
    auto option=[&](std::string_view flag,Count value){
        argv.array.push_back(text(flag));argv.array.push_back(text(std::to_string(value)));
    };
    option("--frames",source);option("--width",s.width);option("--height",s.height);
    option("--seed",s.seed);option("--vram",s.vram);
    if(s.refine)argv.array.push_back(text("--refine"));
    return argv;
}

inline Json plan(const Settings& s,const Timeline& t) {
    match(s,t);
    Json report=object(), output=object(), motion=object(), shots=array(), blockers=array();
    output.object={{"width",Json::integer(s.width)},{"height",Json::integer(s.height)},{"fps",Json::integer(t.fps)},
                   {"locked_frames",Json::integer(t.frames)},{"spatial_resolution_verified",yes(false)}};
    motion.object={{"policy",text("native")},{"forbid_frame_resampling",yes(true)},
        {"review",text(s.cadence_required?"required":"report-only")},{"cadence_evidence",text("not-measured")},
        {"smoothness_verified",yes(false)}};
    if(s.cadence_required)blockers.array.push_back(text("source-cadence-not-measured"));
    if(s.engine==Engine::Assembly&&t.shots.size()>32)
        blockers.array.push_back(text("native-assembly-slot-count-over-limit"));
    for(const auto& source:t.shots) {
        const auto style=effective(s,source.key);
        const auto length=source.end-source.begin;
        Json row=object(), needs=array();
        row.object={{"id",text(source.key)},{"start_frame",Json::integer(source.begin)},
            {"end_frame",Json::integer(source.end)},{"frames",Json::integer(length)},
            {"style",text(style.id)},{"style_name",text(style.label)},{"art_direction",text(style.art)}};
        if(s.use_style_atlas)row.object["style_recipe"]=atlas_recipe(style);
        if(s.engine==Engine::Assembly) {
            row.object["style_application"]=text(style.id=="reference-match"?"preserve-existing-source":"requires-already-styled-source");
            needs.array.push_back(text("approved-moving-source-and-provenance"));
            if(length<2)needs.array.push_back(text("native-assembly-slot-under-two-frames"));
            if(style.id!="reference-match")needs.array.push_back(text("native-assembly-does-not-restyle"));
        } else {
            auto candidate=take_frames(length);
            row.object["style_application"]=text("reference-conditioned-direction-only");
            needs.array.push_back(text("approved-style-matched-reference"));
            needs.array.push_back(text("local-engine-model-and-hardware-preflight"));
            needs.array.push_back(text("generation-and-source-approval"));
            if(candidate>ltx_max_take_frames) {
                needs.array.push_back(text("shot-over-single-native-take-limit"));
            } else {
                const auto direction=s.use_style_atlas?atlas_motion(style):std::string(style.art);
                const auto prompt=source.camera+". "+source.action+". "+direction+" "+std::string(identity);
                if(prompt.size()>4000)fail("Shot direction exceeds the local take prompt budget: "+source.key);
                Json take=object();
                take.object={{"argv_options",take_args(s,candidate)},{"direction",text(prompt)},
                    {"native_fps",Json::integer(ltx_native_fps)},{"source_frames",Json::integer(candidate)},
                    {"edit_use_first_frames",Json::integer(length)},{"spare_tail_frames",Json::integer(candidate-length)},
                    {"target_width",Json::integer(s.width)},{"target_height",Json::integer(s.height)},
                    {"base_width",Json::integer(s.refine?s.width/2:s.width)},
                    {"base_height",Json::integer(s.refine?s.height/2:s.height)},
                    {"mode",text(s.refine?"refine":"draft")}};
                row.object["local_take_request"]=std::move(take);
            }
        }
        if(s.cadence_required)needs.array.push_back(text("measured-cadence-on-exact-selected-source-range"));
        row.object["requirements"]=std::move(needs);
        shots.array.push_back(std::move(row));
    }
    report.object={{"schema",text("oddtake-render-settings-plan")},{"version",Json::integer(1)},
        {"status",text("planned-not-render-ready")},{"engine",text(engine_name(s.engine))},
        {"scene_style",text(s.scene_style)},{"style",snapshot_style(s)},{"output",std::move(output)},{"motion",std::move(motion)},
        {"shots",std::move(shots)},{"blockers",std::move(blockers)},{"preserves_locked_timeline",yes(true)},
        {"requires_visual_review",yes(true)}};
    if(s.delivery_size)report.object["delivery"]=delivery::snapshot(*s.delivery_size);
    if(s.use_style_atlas)report.object["style_atlas_version"]=Json::integer(style_atlas_version);
    return report;
}

// Map actual renderer fields only. This copies the native manifest; it cannot
// certify its source media, execute it, or approve a look from a text request.
inline Json apply_native_assembly(const Settings& s,const Timeline& t,const Json& original) {
    match(s,t);
    if(s.engine!=Engine::Assembly)fail("Cannot apply this engine's settings to a native assembly manifest");
    (void)str(original.get("audio"),"assembly audio reference",4096);
    (void)str(original.get("cues"),"assembly cue reference",4096);
    const auto& rows=original.get("slots");
    if(original.type!=Kind::object||rows.type!=Kind::array||rows.array.size()!=t.shots.size()||rows.array.size()>32)
        fail("Assembly manifest must carry the same 1 to 32 ordered slots");
    if((original.has("fps")?num(original.get("fps"),"source manifest FPS",8,120):24)!=t.fps)
        fail("Existing assembly cadence does not match the locked timeline");
    for(size_t i=0;i<t.shots.size();++i) {
        const auto& slot=rows.array[i];
        const auto& shot=t.shots[i];
        if(effective(s,shot.key).id!="reference-match")
            fail("Native assembly does not apply style "+std::string(effective(s,shot.key).id)+
                 "; choose a verified source in that look first");
        if(str(slot.get("id"),"assembly slot ID",64)!=shot.key||
           num(slot.get("frames"),"assembly slot duration",2,t.frames)!=shot.end-shot.begin)
            fail("Existing assembly slot identity or duration differs from the locked edit: "+shot.key);
    }
    auto mapped=original;
    if(s.delivery_size) {
        if(!original.has("assembly_version")||
           num(original.get("assembly_version"),"delivery assembly version",3,3)!=3)
            fail("Explicit delivery size requires reviewed native assembly version 3");
        const auto sealed=delivery::snapshot(*s.delivery_size);
        if(original.has("delivery")&&dump(original.get("delivery"))!=dump(sealed))
            fail("Delivery differs from the original manifest; bind a new reviewed delivery selection");
        mapped.object["delivery"]=sealed;
        mapped.object["width"]=Json::integer(s.delivery_size->preset.width);
        mapped.object["height"]=Json::integer(s.delivery_size->preset.height);
    } else {
        if(original.has("delivery"))fail("Preserve the manifest's explicit delivery choice in the settings");
        mapped.object["width"]=Json::integer(s.width);
        mapped.object["height"]=Json::integer(s.height);
    }
    mapped.object["fps"]=Json::integer(t.fps);
    return mapped;
}

struct SourceWindow {
    std::string_view sha256;
    Count begin,frames,fps;
};
struct CadenceEvidence {
    SourceWindow measured;
    bool decoded_and_reviewed;
    bool cadence_flags;
};
inline bool valid_sha(std::string_view sha) {
    return sha.size()==64&&sha.find_first_not_of("0123456789abcdef")==std::string_view::npos;
}
inline std::string_view cadence_status(const SourceWindow& selected,const CadenceEvidence* evidence=nullptr) {
    // Binding/decoder verification is the caller's responsibility. A nominal
    // FPS or one passing actor motion ROI is never cadence evidence.
    if(!evidence||!evidence->decoded_and_reviewed)return "not-measured";
    const auto& actual=evidence->measured;
    if(!valid_sha(selected.sha256)||selected.frames<2||selected.fps<8||selected.fps>120||
       selected.sha256!=actual.sha256||selected.begin!=actual.begin||selected.frames!=actual.frames||
       selected.fps!=actual.fps)return "evidence-does-not-match";
    return evidence->cadence_flags?"flags-require-review":"no-flag-from-matched-review";
}

inline Json catalog() {
    Json response=object(),style=array(),engines=array();
    for(const auto& look:looks) {
        Json row=object();row.object={{"id",text(look.id)},{"name",text(look.label)},
            {"direction",text(look.art)},{"group",text(look.group)},{"atlas_number",Json::integer(look.atlas_number)},{"requires_matching_reference",yes(look.id!="reference-match")}};
        style.array.push_back(std::move(row));
    }
    for (const auto& title:{"native-assembly","ltx-local-take"})engines.array.push_back(text(title));
    response.object={{"schema",text("oddtake-render-settings-catalog")},{"version",Json::integer(1)},
        {"styles",std::move(style)},{"default_style",text(default_style)},{"engines",std::move(engines)},{"engine_auto_switch",yes(false)},
        {"unsupported",text("stop-motion, fps interpolation, and style transfer on existing footage are not implemented")}};
    return response;
}
} // namespace oddtake::render_settings
