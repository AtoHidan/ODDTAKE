#pragma once

#include "opening_source.h"

// The legacy assembly contract still reproduces archived cuts. Version 2
// requires a planned whole-frame opening whenever an actual silent slot fits.
namespace oddtake {
constexpr int grid_w = 320, grid_h = 180, grid_bytes = grid_w * grid_h;
struct OpeningBox { int x, y, w, h; };
struct Opening {
    Json summary;
    fs::path plate;
    OpeningBox lead{}, partner{};
    std::array<OpeningBox, 2> set{};
    Time frames = 0;
};
OpeningBox box(const Json& value, const std::string& label) {
    if (value.type != Type::array || value.array.size() != 4) reject("Opening needs four normalized coordinates for " + label);
    std::array<int, 4> r{};
    for (unsigned i = 0; i < r.size(); ++i) {
        auto n = seconds(value.array[i], label + " coordinate");
        if (n > 1.) reject("Opening region lies outside the frame: " + label);
        r[i] = static_cast<int>(std::lround(n * (i % 2 ? grid_h : grid_w)));
    }
    if (r[0] < 4 || r[1] < 4 || r[2] > grid_w - 4 || r[3] > grid_h - 4
        || r[2] - r[0] < 8 || r[3] - r[1] < 6
        || (r[2] - r[0]) * (r[3] - r[1]) > grid_bytes / 5)
        reject("Opening region must be a tight, in-frame patch: " + label);
    return {r[0], r[1], r[2] - r[0], r[3] - r[1]};
}
bool intersect(OpeningBox a, OpeningBox b) {
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}
std::string normalized_hash(const Json& value, const std::string& label) {
    if (value.type != Type::string || value.text.size() != 64) reject("Opening needs a " + label + " SHA-256");
    auto result = value.text;
    for (char& ch : result) {
        if (ch >= 'A' && ch <= 'F') ch = char(ch - 'A' + 'a');
        if (!(ch >= 'a' && ch <= 'f') && !(ch >= '0' && ch <= '9')) reject("Invalid opening " + label + " SHA-256");
    }
    return result;
}
Opening plan_opening(const Json& manifest, const fs::path& base, const std::vector<Cue>& cues, Time fps) {
    Opening result;
    result.summary = Json(Type::object);
    auto& out = result.summary.object;
    auto first = cues.front().first;
    out = {{"first_speech_frame", Json::integer(first)}, {"fps", Json::integer(fps)},
           {"first_speaker", Json::string(cues.front().actor)}};
    const auto& entries = manifest.get("slots");
    bool intro = entries.type == Type::array && !entries.array.empty() && entries.array.front().get("kind").text == "intro";
    if (!intro && first < (3 * fps + 9) / 10) {
        out["decision"] = Json::string("start_on_speaker");
        out["frames"] = Json::integer(0);
        out["reason"] = Json::string("No useful silent slot before the locked line. Keep its onset.");
        return result;
    }
    if (intro)
        result.frames = integer(entries.array.front().get("frames"), "opening frames", 2, 113);
    else
        result.frames = std::min({first, fps, Time{113}});
    if (result.frames > first)
        reject("Silent opening would change or overlap the locked first line");
    if (result.frames < (3 * fps + 9) / 10)
        reject("Silent opening is too short for acting; cut directly to the speaker without changing the line");

    const auto& spec = manifest.get("opening_motion");
    if (spec.type != Type::object) reject("A reserved silent intro needs an opening_motion plan");
    auto partner = std::find_if(cues.begin() + 1, cues.end(),
        [&](const Cue& candidate) { return candidate.actor != cues.front().actor; });
    if (partner == cues.end()) reject("Opening performance needs two distinct scene actors");
    result.plate = source_path(base, spec.get("plate"), "approved wide opening plate");
    const auto& context = spec.get("beat"), &intent = spec.get("intent");
    if (!nonblank(context) || context.text.size() > 280)
        reject("Opening needs a short concrete scene beat");
    if (!nonblank(intent)) reject("Opening needs a supported intent");
    const auto& lead = cues.front().actor;
    const auto& other = partner->actor;
    std::string action;
    if (intent.text == "notice")
        action = lead + " notices the concrete cue first, then meets " + other + "'s gaze; they register the change with a small look back.";
    else if (intent.text == "challenge")
        action = lead + " gives " + other + " a slight confident chin or eyebrow lift; the partner holds the look and reacts with a tiny brow change.";
    else if (intent.text == "listen")
        action = lead + " settles with a small breath while " + other + " gives a natural blink and refocuses on them.";
    else if (intent.text == "invite")
        action = lead + " makes room with a subtle shoulder release and quiet eye contact; " + other + " answers with a restrained expression.";
    else reject("Opening intent must be notice, challenge, listen, or invite");

    const auto& regions = spec.get("regions");
    result.lead = box(regions.get(lead), lead);
    result.partner = box(regions.get(other), other);
    const auto& anchors = regions.get("set");
    if (anchors.type != Type::array || anchors.array.size() != 2)
        reject("Opening needs two distant textured set anchors");
    result.set = {box(anchors.array[0], "set anchor 1"), box(anchors.array[1], "set anchor 2")};
    const std::array patches{result.lead, result.partner, result.set[0], result.set[1]};
    for (unsigned i = 0; i < patches.size(); ++i)
        for (unsigned j = i + 1; j < patches.size(); ++j)
            if (intersect(patches[i], patches[j])) reject("Opening actor and set patches must not overlap");
    if (std::abs(result.set[0].x + result.set[0].w / 2 - result.set[1].x - result.set[1].w / 2) < grid_w / 3)
        reject("Opening set anchors must be at least one third of the frame apart horizontally");

    out["decision"] = Json::string("whole_frame_silent_performance");
    out["opening_slot_required"] = Json(Type::boolean, "true");
    out["actor"] = Json::string(lead);
    out["partner"] = Json::string(other);
    out["intent"] = intent;
    out["start_frame"] = Json::integer(0);
    out["frames"] = Json::integer(result.frames);
    out["plate_sha256"] = Json::string(sha256(result.plate));
    if (intro) {
        const auto& id=entries.array.front().get("id");
        if (!nonblank(id)) reject("Reserve a named opening source slot");
        const int dx=2*(result.lead.x-result.partner.x)+result.lead.w-result.partner.w;
        const int dy=2*(result.lead.y-result.partner.y)+result.lead.h-result.partner.h;
        const bool horizontal=std::abs(dx)*grid_h>=std::abs(dy)*grid_w;
        const bool earlier=horizontal?dx<0:dy<0;
        const std::string lead_region=horizontal?(earlier?"on screen left":"on screen right")
                                                  :(earlier?"higher in frame":"lower in frame");
        const std::string partner_region=horizontal?(earlier?"on screen right":"on screen left")
                                                     :(earlier?"lower in frame":"higher in frame");
        out["source_generation"] = compile_opening_source(result.frames, fps, out["plate_sha256"].text,
                                                           intent.text, lead, other, context.text,
                                                           lead_region, partner_region);
        auto& job=out["source_generation"];
        job.object["slot_id"]=id;
        job.object["authored_frames"]=opening_frame_range(0,result.frames);
        if (job.get("status").text == "planned")
            out["minimum_render_frames"] = job.get("generation_frames");
    }
    out["direction"] = Json::string("Locked wide two-shot, no dialogue. Scene beat: " + context.text + " " + action
        + " Animate each actor as one whole head, hair, neck and torso, within one continuous whole-frame take. "
          "Keep hands and props at their existing contact points and the set fixed. Do not patch in another performance or move the camera. "
          "End the opener at the planned cut without moving the first line.");
    return result;
}

double opening_delta(std::span<const unsigned char> frame, std::span<const unsigned char> previous,
                     OpeningBox box, int dx, int dy, int px = 0, int py = 0) {
    unsigned sum = 0;
    for (int y = box.y; y < box.y + box.h; ++y)
        for (int x = box.x; x < box.x + box.w; ++x)
            sum += static_cast<unsigned>(std::abs(int(frame[(y + dy) * grid_w + x + dx]) - int(previous[(y + py) * grid_w + x + px])));
    return static_cast<double>(sum) / (box.w * box.h);
}
std::pair<int, int> anchor_shift(std::span<const unsigned char> frame,
                                 std::span<const unsigned char> previous, OpeningBox box) {
    double best = opening_delta(frame, previous, box, 0, 0);
    std::pair<int, int> shift{0, 0};
    for (int dy = -4; dy <= 4; ++dy)
        for (int dx = -4; dx <= 4; ++dx) {
            const double cost = opening_delta(frame, previous, box, dx, dy) + .08 * (std::abs(dx) + std::abs(dy));
            if (cost < best) { best = cost; shift = {dx, dy}; }
        }
    if (std::abs(shift.first) > 1 || std::abs(shift.second) > 1 || best > 4.)
        reject("Opening set anchors moved; a camera push or scene drift is not character acting");
    return shift;
}
void require_opening_motion(const fs::path& tool, const fs::path& temp, const Slot& slot, const Opening& opening) {
    auto raw = temp / "frames.bgr", log = temp / "decode.log";
    auto filter = L"trim=start_frame=" + w(slot.offset) + L":end_frame=" + w(slot.offset + slot.frames)
        + L",scale=320:180:flags=area,format=gray";
    process(tool, {L"-nostdin", L"-hide_banner", L"-v", L"error", L"-xerror", L"-threads", L"1",
                    L"-i", slot.source.native(), L"-map", L"0:v:0", L"-vf", filter,
                    L"-an", L"-fps_mode", L"passthrough", L"-threads", L"1", L"-f", L"rawvideo",
                    L"-y", raw.native()}, log, 90'000, "Opening motion review");
    std::ifstream in(raw, std::ios::binary);
    std::vector<unsigned char> first(grid_bytes), frame(grid_bytes);
    if (!in.read(reinterpret_cast<char*>(first.data()), grid_bytes)) reject("Cannot decode opening to check motion");
    for (auto anchor : opening.set) {
        double sum = 0., squares = 0.;
        for (int y = anchor.y; y < anchor.y + anchor.h; ++y)
            for (int x = anchor.x; x < anchor.x + anchor.w; ++x) {
                double n = first[y * grid_w + x]; sum += n; squares += n * n;
            }
        int count = anchor.w * anchor.h;
        if (squares / count - (sum / count) * (sum / count) < 64.)
            reject("Opening set anchor is flat; use a fixed, textured set detail");
    }
    auto last = first;
    std::pair<int, int> last_a{}, last_b{};
    Time lead = 0, partner = 0, lead_steps = 0, partner_steps = 0;
    for (Time i = 1; i < slot.frames; ++i) {
        if (!in.read(reinterpret_cast<char*>(frame.data()), grid_bytes)) reject("Truncated opening motion evidence");
        auto a = anchor_shift(frame, first, opening.set[0]);
        auto b = anchor_shift(frame, first, opening.set[1]);
        if (std::abs(a.first - b.first) > 1 || std::abs(a.second - b.second) > 1)
            reject("Opening set anchors disagree; the background does not hold a fixed camera");
        const auto background = std::max(opening_delta(frame, first, opening.set[0], a.first, a.second),
                                         opening_delta(frame, first, opening.set[1], b.first, b.second));
        // Register each face against its nearest rigid detail; use a gross
        // motion sanity check, never claim to prove anatomy or natural acting.
        auto nearest = [&](OpeningBox subject, std::pair<int, int> left, std::pair<int, int> right) {
            return std::abs(subject.x - opening.set[0].x) <= std::abs(subject.x - opening.set[1].x) ? left : right;
        };
        auto [ax, ay] = nearest(opening.lead, a, b);
        auto [bx, by] = nearest(opening.partner, a, b);
        auto [pax, pay] = nearest(opening.lead, last_a, last_b);
        auto [pbx, pby] = nearest(opening.partner, last_a, last_b);
        if (opening_delta(frame, first, opening.lead, ax, ay) > std::max(1.5, background + .75)) ++lead;
        if (opening_delta(frame, first, opening.partner, bx, by) > std::max(.9, background + .4)) ++partner;
        auto background_step = std::max(
            opening_delta(frame, last, opening.set[0], a.first, a.second, last_a.first, last_a.second),
            opening_delta(frame, last, opening.set[1], b.first, b.second, last_b.first, last_b.second));
        if (opening_delta(frame, last, opening.lead, ax, ay, pax, pay) > std::max(.55, background_step + .3)) ++lead_steps;
        if (opening_delta(frame, last, opening.partner, bx, by, pbx, pby) > std::max(.4, background_step + .25)) ++partner_steps;
        frame.swap(last);
        last_a = a;
        last_b = b;
    }
    if (lead < 2 || partner < 2 || lead_steps < 2 || partner_steps < 2)
        reject("Opening lacks detectable independent acting in both character regions; no static or camera-only opener");
}
void validate_opening_source(const Json& spec, const Slot& slot, const Opening& opening) {
    const auto& take = spec.get("take");
    if (take.type != Type::object || take.get("method").type != Type::string || take.get("method").text != "whole_frame"
        || take.object.size() != 3)
        reject("Opening take must come from a whole-frame render, with no donor, mask, overlay or face warp");
    if (normalized_hash(take.get("plate_sha256"), "plate") != opening.summary.get("plate_sha256").text)
        reject("Opening take does not reference the approved wide plate");
    if (normalized_hash(take.get("source_sha256"), "source") != sha256(slot.source))
        reject("Opening moving source does not match the recorded take");
}
}
