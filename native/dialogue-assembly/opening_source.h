#pragma once

// Compiles an editorial opening into the exact source window requested from
// the whole-frame generator. Frames outside delivery_range never go to edit.
namespace oddtake {
constexpr Time opening_warmup=8, opening_tail=8, ltx_max_frames=121;
constexpr Time maximum_opening_delivery=ltx_max_frames-opening_warmup-opening_tail;

Json opening_frame_range(Time first,Time after) {
    Json span(Type::array);
    span.array={Json::integer(first),Json::integer(after)};
    return span;
}

Json compile_opening_source(Time deliver,Time fps,const std::string& reference_hash,
                            const std::string& intent,const std::string& lead,const std::string& partner,
                            const std::string& scene_beat,const std::string& lead_region,
                            const std::string& partner_region) {
    Json recipe(Type::object);
    recipe.object={{"schema",Json::string("oddtake-opening-source")},
                   {"version",Json::integer(1)},{"fps",Json::integer(fps)}};
    if(fps!=24 || deliver>maximum_opening_delivery) {
        recipe.object["status"]=Json::string("opening_source_not_supported_at_requested_timing");
        return recipe;
    }
    const Time visible_start=opening_warmup,visible_after=visible_start+deliver;
    const Time rendered=1+8*((visible_after+opening_tail+6)/8);
    const Time react_at=visible_start+std::max<Time>(2,deliver/3);
    const Time release_at=visible_start+std::max<Time>(4,deliver*2/3);
    const auto start=std::to_string(visible_start);
    const auto react=std::to_string(react_at);
    const auto release=std::to_string(release_at);
    const auto source_lead=lead+" (the figure "+lead_region+")";
    const auto source_partner=partner+" (the figure "+partner_region+")";
    std::string first, response;
    if(intent=="notice") {
        first=source_lead+" shifts attention to the concrete cue first, with a small chin turn and matching eyeline";
        response=source_partner+" follows that eyeline, then looks back to "+lead;
    } else if(intent=="challenge") {
        first=source_lead+" makes a restrained confident chin lift and slight shoulder adjustment while meeting "+partner+"'s gaze";
        response=source_partner+" answers with a brief brow lift and one natural blink, not a simultaneous nod";
    } else if(intent=="listen") {
        first=source_lead+" leans in a little on a visible inhale, then steadies the eyeline on "+partner;
        response=source_partner+" shifts focus back to "+lead+" and lets the shoulders ease";
    } else if(intent=="invite") {
        first=source_lead+" opens the shoulder line slightly to make room and meets "+partner+"'s gaze";
        response=source_partner+" gives a small questioning head tilt, then softens into a restrained expression";
    } else reject("Opening source needs a supported acting intent");
    Json phases(Type::array);
    const auto phase=[&](const std::string& kind,const std::string& actor,
                         Time a,Time b,const std::string& action) {
        Json row(Type::object);
        row.object={{"kind",Json::string(kind)},{"actor",Json::string(actor)},
                    {"source_frames",opening_frame_range(a,b)},{"action",Json::string(action)}};
        phases.array.push_back(std::move(row));
    };
    phase("initiation",lead,2,visible_start,first);
    phase("response",partner,react_at,release_at,response);
    phase("settle","both",release_at,visible_after,"Ease into attentive eye contact; maintain light breathing until the cut.");
    std::string prompt="Continuous silent wide two-shot with the same camera and set as the opening reference. "
        "Starting just after the reference, "+first+". The action is already visibly underway by frame "+start+
        ", not a held poster. Around frame "+react+", "+response+". At frame "+release+
        " settle naturally into the next conversation beat while still breathing. "
        "Move each head together with its own neck and shoulders; keep hands in their established contacts. "
        "Lips at rest; do not talk. Hold identity, wardrobe, props, light and camera steady. "
        "Scene context, not dialogue: "+scene_beat;
    recipe.object["status"]=Json::string("planned");
    recipe.object["provider"]=Json::string("ltx_silent_whole_frame");
    recipe.object["generation_frames"]=Json::integer(rendered);
    recipe.object["delivery_frames"]=opening_frame_range(visible_start,visible_after);
    recipe.object["reference_sha256"]=Json::string(reference_hash);
    recipe.object["phases"]=std::move(phases);
    recipe.object["prompt"]=Json::string(std::move(prompt));
    return recipe;
}
}
