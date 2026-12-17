#pragma once

// Deterministic timing-only scheduling from a receipt-verified handoff.
// Does not repair authored camera coverage, move speech, bind takes or launch a provider.
#include "scene_preparation.h"
#include <tuple>

namespace oddtake::scene_preparation::schedule {
namespace rs = oddtake::render_settings;
using Frame = rs::Count;
constexpr Frame fps = rs::ltx_native_fps;
constexpr Frame max_take = rs::ltx_max_take_frames;
constexpr Frame per_frame = sample_rate / fps;
constexpr Frame min_slot = 2, max_native_slots = 32;
// Matches the native whole-frame opener's hidden eight-frame lead and tail.
constexpr Frame opening_lead=8, opening_tail=8, max_opening=max_take-opening_lead-opening_tail;
constexpr Frame max_evidence=120; // current reviewed-proof decoder window
constexpr int blocked_exit = 3;

struct Span { Frame begin, end; };
struct Marker {
    std::wstring id, speaker, speaker_name, words;
    Span samples, frames;
    Frame cue_index;
};
struct Partition {
    Frame chunks, silent_chunks, next, quiet_penalty;
    bool valid;
};

inline Span span(const JsonArray& pair) {
    if(pair.Size()!=2)a::fail("Invalid verified scheduling range");
    const auto bound=[](double n){return integer(n,0,max_seconds*sample_rate,"Invalid integral scheduling boundary");};
    const auto first=bound(pair.GetNumberAt(0)), end=bound(pair.GetNumberAt(1));
    if(end<=first)a::fail("A verified scheduling interval is empty");
    return {first,end};
}
inline JsonArray pair(Frame begin,Frame end) {
    JsonArray result;
    result.Append(JsonValue::CreateNumberValue(static_cast<double>(begin)));
    result.Append(JsonValue::CreateNumberValue(static_cast<double>(end)));
    return result;
}
inline JsonArray pair(Span range) {return pair(range.begin,range.end);}
inline std::wstring wide(const JsonObject& source,const wchar_t* key) {return std::wstring(source.GetNamedString(key));}

inline JsonObject cause(const char* code,const char* text,const std::wstring& shot={}) {
    JsonObject result;
    set_text(result,L"code",code);set_text(result,L"message",text);
    if(!shot.empty())a::json_string(result,L"authored_shot_id",shot);
    return result;
}

inline std::vector<Marker> markers(const JsonObject& slot,const JsonArray& cues) {
    std::vector<Marker> found;
    for(const auto& index:slot.GetNamedArray(L"cue_indices")) {
        const auto i=integer(index.GetNumber(),0,cues.Size()-1,"Invalid verified scheduling cue index");
        const auto cue=cues.GetObjectAt(static_cast<uint32_t>(i));
        found.push_back({wide(cue,L"id"),wide(cue,L"speaker_id"),wide(cue,L"speaker"),wide(cue,L"say"),
                         span(cue.GetNamedArray(L"samples")),span(cue.GetNamedArray(L"cover_frames")),i});
    }
    return found;
}

// Dynamic programming avoids a greedy final one-frame remainder. Give first
// priority to fewest native requests, then avoid silent-only fragments when
// possible, then prefer legal cuts farther from an active cue. No time shift.
inline std::vector<Span> partition(Span shot,const std::vector<Marker>& cues) {
    const auto length=shot.end-shot.begin;
    std::vector<bool> allowed(static_cast<size_t>(length+1),true);
    std::vector<Frame> starts(static_cast<size_t>(length+1)),penalty(static_cast<size_t>(length+1));
    for(const auto& cue:cues) {
        if(cue.frames.begin<shot.begin||cue.frames.end>shot.end)
            a::fail("A verified cue leaves its authored shot");
        ++starts[static_cast<size_t>(cue.frames.begin-shot.begin+1)];
        for(Frame p=cue.frames.begin+1;p<cue.frames.end;++p)allowed[static_cast<size_t>(p-shot.begin)]=false;
        // A cut just on the edge is sample-exact, but within the same
        // number of chunks prefer a little real silence either side.
        for(Frame p=1;p<length;++p) {
            const Frame at=(shot.begin+p)*per_frame;
            const auto distance=at<cue.samples.begin?cue.samples.begin-at:
                at>cue.samples.end?at-cue.samples.end:0;
            const auto cost=distance>=per_frame?0:per_frame-distance;
            auto& target=penalty[static_cast<size_t>(p)];
            target=(std::max)(target,cost);
        }
    }
    for(size_t p=1;p<starts.size();++p)starts[p]+=starts[p-1];
    std::vector<Partition> best(static_cast<size_t>(length+1));
    best.back()={0,0,length,0,true};
    for(Frame first=length;first-- > 0;) {
        if(!allowed[static_cast<size_t>(first)])continue;
        auto& winner=best[static_cast<size_t>(first)];
        for(Frame end=(std::min)(length,first+max_take);end>=first+min_slot;--end) {
            const auto& rest=best[static_cast<size_t>(end)];
            if(!rest.valid||!allowed[static_cast<size_t>(end)])continue;
            const auto silence=starts[static_cast<size_t>(first)]==starts[static_cast<size_t>(end)];
            Partition candidate{rest.chunks+1,rest.silent_chunks+static_cast<Frame>(silence),end,
                                rest.quiet_penalty+penalty[static_cast<size_t>(end)],true};
            if(!winner.valid||std::tie(candidate.chunks,candidate.silent_chunks,candidate.quiet_penalty)<
                              std::tie(winner.chunks,winner.silent_chunks,winner.quiet_penalty))winner=candidate;
        }
    }
    std::vector<Span> planned;
    if(!best.front().valid)return planned;
    for(Frame p=0;p<length;) {
        const auto q=best[static_cast<size_t>(p)].next;
        planned.push_back({shot.begin+p,shot.begin+q});
        p=q;
    }
    return planned;
}

inline JsonObject take(const rs::Settings& settings,Frame frames,const std::string& kind) {
    JsonObject result;
    const auto lead=kind=="intro"?opening_lead:0;
    const auto tail=kind=="intro"?opening_tail:0;
    const auto requested=rs::take_frames(frames+lead+tail);
    if(requested>max_take)a::fail("Internal invalid native source frame count");
    set_text(result,L"provider_lane",kind=="intro"?"ltx_silent_whole_frame":"ltx-dgl-locked-audio-draft");
    set_number(result,L"native_fps",fps);
    set_number(result,L"source_frames",requested);
    set_number(result,L"working_width",settings.width);
    set_number(result,L"working_height",settings.height);
    result.SetNamedValue(L"generation_delivery_frames",pair(lead,lead+frames));
    result.SetNamedValue(L"delivery_source_frames",pair(0,frames));
    set_number(result,L"hidden_tail_frames",requested-lead-frames);
    // Opening provider owns its frame count and performs the lead/tail
    // trim itself; do not emit its prohibited --frames override.
    if(kind=="dialogue") {
        result.SetNamedValue(L"argv_options",JsonArray::Parse(winrt::to_hstring(oddtake::dump(rs::take_args(settings,requested)))));
        set_number(result,L"locked_guide_samples",requested*per_frame);
    } else result.SetNamedValue(L"provider_trims_delivery",JsonValue::CreateBooleanValue(true));
    return result;
}

inline JsonObject schedule(const JsonObject& verified,const rs::Settings& settings) {
    const auto timeline=verified.GetNamedObject(L"timeline");
    const auto all=timeline.GetNamedArray(L"cues");
    const auto original=timeline.GetNamedArray(L"slots");
    JsonArray planned, blockers;
    JsonObject result;
    set_text(result,L"schema","oddtake-prepared-shot-schedule");
    set_number(result,L"version",1);
    set_text(result,L"scope","Read-only timing proposal. No reference, rendered take, measured lip cue, or quality approval.");
    result.SetNamedValue(L"ready_to_generate",JsonValue::CreateBooleanValue(false));
    result.SetNamedValue(L"render_started",JsonValue::CreateBooleanValue(false));
    result.SetNamedValue(L"ready_to_assemble",JsonValue::CreateBooleanValue(false));
    result.SetNamedValue(L"final_published",JsonValue::CreateBooleanValue(false));
    result.SetNamedValue(L"project_complete",JsonValue::CreateBooleanValue(false));
    result.SetNamedValue(L"preserves_locked_timeline",JsonValue::CreateBooleanValue(true));
    for(const auto* key:{L"package_verified",L"project_id",L"package_id",L"provenance_sha256",L"scene_plan_sha256",L"review_audio"})
        result.SetNamedValue(key,verified.GetNamedValue(key));
    if(verified.HasKey(L"style"))result.SetNamedValue(L"style",verified.GetNamedValue(L"style"));
    result.SetNamedValue(L"frame_rate",timeline.GetNamedValue(L"frame_rate"));
    result.SetNamedValue(L"frame_count",timeline.GetNamedValue(L"frame_count"));
    set_number(result,L"authored_shot_count",original.Size());
    set_number(result,L"native_max_take_frames",max_take);
    set_number(result,L"sample_rate_hz",sample_rate);
    if(settings.engine!=rs::Engine::LocalTake||settings.refine||settings.fps!=fps)
        blockers.Append(cause("native_draft_schedule_required","Current complete-cue scheduling represents the local 24 fps Draft provider only."));
    for(const auto& item:verified.GetNamedArray(L"blockers")) {
        const auto issue=item.GetObject();
        const auto name=issue.GetNamedString(L"code");
        if(name==L"visual_evidence_slot_unresolved"||name==L"visual_evidence_not_between_spoken_beats")
            blockers.Append(issue);
    }
    if(blockers.Size()==0) {
        Frame cursor=0,cuesPlanned=0;
        for(const auto& value:original) {
            const auto shot=value.GetObject();
            const auto id=wide(shot,L"id");
            const auto authored=span(shot.GetNamedArray(L"frame_range"));
            if(authored.begin!=cursor)a::fail("Noncontiguous verified scheduling input");
            cursor=authored.end;
            const auto authoredKind=winrt::to_string(shot.GetNamedString(L"kind"));
            const auto cue=markers(shot,all);
            const auto length=authored.end-authored.begin;
            std::vector<Span> chunks;
            if(length<min_slot) {
                blockers.Append(cause("slot_too_short","The authored shot is too short for the native assembler.",id));
                continue;
            }
            if(authoredKind=="dialogue") {
                if(!shot.HasKey(L"actor_id")) {
                    blockers.Append(cause("authored_speaker_coverage_required",
                                          "This shot has multiple speakers without a chosen speaker camera. Do not invent coverage.",id));
                    continue;
                }
                bool blocked=false;
                for(const auto& line:cue) {
                    if(line.frames.end-line.frames.begin>max_take) {
                        auto b=cause("complete_cue_exceeds_native_take",
                                     "The complete line exceeds one native take. No speech or cue endpoint was cut.",id);
                        a::json_string(b,L"cue_id",line.id);
                        b.SetNamedValue(L"samples",pair(line.samples));
                        b.SetNamedValue(L"cover_frames",pair(line.frames));
                        blockers.Append(b);
                        blocked=true;
                    }
                }
                if(blocked)continue;
                chunks=partition(authored,cue);
                if(chunks.empty()) {
                    auto b=cause("no_safe_whole_frame_cut",
                                 "No legal whole-frame partition preserves these complete cues. Supply an authored pause or different take.",id);
                    b.SetNamedValue(L"frame_range",pair(authored));
                    blockers.Append(b);
                    continue;
                }
            } else if(authoredKind=="intro"&&length>max_opening) {
                blockers.Append(cause("opening_exceeds_native_window",
                                      "Keep the whole-frame opener inside its native delivery window; no split or speaker delay is inferred.",id));
                continue;
            } else if(authoredKind=="insert"&&length>max_evidence) {
                blockers.Append(cause("proof_insert_exceeds_review_window",
                                      "The readable proof exceeds the current reviewed source window; no subdivided evidence is inferred.",id));
                continue;
            } else chunks.push_back(authored);
            for(const auto& chunk:chunks) {
                JsonObject row;
                JsonArray lines;
                for(const auto& line:cue) {
                    const bool hits=line.frames.begin<chunk.end&&line.frames.end>chunk.begin;
                    if(!hits)continue;
                    if(line.frames.begin<chunk.begin||line.frames.end>chunk.end)
                        a::fail("Internal unsafe cue cut");
                    JsonObject entry;
                    a::json_string(entry,L"cue_id",line.id);
                    a::json_string(entry,L"speaker_id",line.speaker);
                    a::json_string(entry,L"speaker",line.speaker_name);
                    a::json_string(entry,L"say",line.words);
                    set_number(entry,L"cue_index",line.cue_index);
                    entry.SetNamedValue(L"scene_samples",pair(line.samples));
                    entry.SetNamedValue(L"cover_frames",pair(line.frames));
                    const auto origin=chunk.begin*per_frame;
                    entry.SetNamedValue(L"source_cue_targets_samples",pair(line.samples.begin-origin,line.samples.end-origin));
                    lines.Append(entry);
                    ++cuesPlanned;
                }
                auto kind=authoredKind;
                if(kind=="dialogue"&&lines.Size()==0)kind="reaction";
                a::json_string(row,L"authored_shot_id",id);
                set_text(row,L"chunk_id","segment-"+std::to_string(planned.Size()+1));
                set_text(row,L"kind",kind);
                set_text(row,L"authored_kind",authoredKind);
                row.SetNamedValue(L"frame_range",pair(chunk));
                row.SetNamedValue(L"sample_range",pair(chunk.begin*per_frame,chunk.end*per_frame));
                row.SetNamedValue(L"camera",shot.GetNamedValue(L"authored_camera"));
                row.SetNamedValue(L"action",shot.GetNamedValue(L"authored_action"));
                row.SetNamedValue(L"required_source_cues",lines);
                const auto look=rs::effective(settings,winrt::to_string(winrt::hstring(id)));
                set_text(row,L"style",std::string(look.id));
                row.SetNamedValue(L"source_bound",JsonValue::CreateBooleanValue(false));
                row.SetNamedValue(L"needs_continuity_review",JsonValue::CreateBooleanValue(true));
                if(kind=="dialogue") {
                    row.SetNamedValue(L"speaker_id",shot.GetNamedValue(L"actor_id"));
                    row.SetNamedValue(L"speaker",shot.GetNamedValue(L"actor"));
                    row.SetNamedValue(L"take",take(settings,chunk.end-chunk.begin,kind));
                    set_text(row,L"source_requirement","same_scene_approved_speaker_reference_per_chunk");
                } else if(kind=="intro") {
                    row.SetNamedValue(L"take",take(settings,chunk.end-chunk.begin,kind));
                    set_text(row,L"source_requirement","approved_whole_frame_opening_annotation");
                } else {
                    row.SetNamedValue(L"take",JsonValue::CreateNullValue());
                    set_text(row,L"source_requirement",kind=="insert"?"reviewed_readable_evidence":"reviewed_silent_moving_source");
                    if(kind=="insert") {
                        row.SetNamedValue(L"evidence_prop",shot.GetNamedValue(L"evidence_prop"));
                        row.SetNamedValue(L"required_legible_lines",shot.GetNamedValue(L"required_legible_lines"));
                    }
                }
                planned.Append(row);
            }
        }
        const auto verifiedFrames=integer(timeline.GetNamedNumber(L"frame_count"),1,max_seconds*fps,"Invalid verified scheduling frame count");
        if(cursor!=verifiedFrames)a::fail("Scheduling proposal does not cover the verified timeline");
        if(planned.Size()>max_native_slots)
            blockers.Append(cause("native_assembly_slot_limit",
                                  "The legal cut plan exceeds the native assembler slot limit; no timings were changed."));
        if(blockers.Size()==0&&cuesPlanned!=all.Size())
            a::fail("Scheduling proposal must carry each exact authored cue once");
    }
    if(blockers.Size()>0) {
        set_text(result,L"status","blocked");
        result.SetNamedValue(L"chunks",JsonArray{});
    } else {
        set_text(result,L"status","planned");
        result.SetNamedValue(L"chunks",planned);
    }
    result.SetNamedValue(L"blockers",blockers);
    return result;
}
} // namespace oddtake::scene_preparation::schedule
