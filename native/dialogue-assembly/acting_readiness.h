#pragma once

// Source-bound, CPU-only acceptance for planned acting beats. Not a rig
// solver, face model, cadence score, or proof of good acting.
namespace oddtake {
constexpr int act_w=480, act_h=240, act_pixels=act_w*act_h, act_search=8;
using ActImage=std::vector<unsigned char>;
struct ActBox {int x,y,w,h;};
struct ActCheck {
    std::string id, mode;
    Time first, after;
    ActBox actor{}, support{};
    std::array<ActBox,2> anchors{};
};
struct ActPoint {double x,y;};
struct ActPair {
    double actor=0,support=0,noise=0;
};
struct ActRun {Time first, after;};
struct ActResult {
    Json summary;
    std::map<fs::path,std::string> locks;
    bool hold=false;
};

ActBox act_box(const Json& value,const std::string& label) {
    if(value.type!=Type::array || value.array.size()!=4)
        reject("Acting "+label+" needs [left,top,right,bottom] normalized coordinates");
    std::array<int,4> v{};
    for(unsigned i=0;i<4;++i) {
        const double n=seconds(value.array[i],"acting region");
        if(n>1.) reject("Acting "+label+" is outside the frame");
        v[i]=static_cast<int>(std::lround(n*(i%2?act_h:act_w)));
    }
    const ActBox b{v[0],v[1],v[2]-v[0],v[3]-v[1]};
    if(b.x<act_search+2 || b.y<act_search+2 || v[2]>act_w-act_search-2 ||
       v[3]>act_h-act_search-2 || b.w<12 || b.h<12 || b.w*b.h>act_pixels/6)
        reject("Acting "+label+" needs a tight visible patch with camera-registration margin");
    return b;
}

bool act_overlap(ActBox a,ActBox b) {
    return a.x<b.x+b.w && b.x<a.x+a.w && a.y<b.y+b.h && b.y<a.y+a.h;
}
ActPoint act_center(ActBox b) {return {b.x+b.w*.5,b.y+b.h*.5};}

std::optional<ActPoint> act_register(const ActImage& a,const ActImage& b,ActBox p) {
    // Whiten the patch so a mild exposure change does not become a camera shift.
    double sum=0,square=0;
    const int n=p.w*p.h, stride=2*act_search+1;
    for(int y=p.y;y<p.y+p.h;++y) for(int x=p.x;x<p.x+p.w;++x) {
        const double v=a[y*act_w+x]; sum+=v;square+=v*v;
    }
    const auto avar=square-sum*sum/n;
    if(avar<64.*n) return {};
    std::array<double,stride*stride> score{};
    int bx=0,by=0;double best=-2;
    for(int dy=-act_search;dy<=act_search;++dy) for(int dx=-act_search;dx<=act_search;++dx) {
        double sb=0,bb=0,ab=0;
        for(int y=p.y;y<p.y+p.h;++y) for(int x=p.x;x<p.x+p.w;++x) {
            const double cur=b[(y+dy)*act_w+x+dx];
            sb+=cur;bb+=cur*cur;ab+=a[y*act_w+x]*cur;
        }
        const auto bvar=bb-sb*sb/n;
        const double s=bvar>0.?(ab-sum*sb/n)/std::sqrt(avar*bvar):-1.;
        score[(dy+act_search)*stride+dx+act_search]=s;
        if(s>best) {best=s;bx=dx;by=dy;}
    }
    double alternate=-1.;
    for(int dy=-act_search;dy<=act_search;++dy) for(int dx=-act_search;dx<=act_search;++dx)
        if(std::max(std::abs(dx-bx),std::abs(dy-by))>=3)
            alternate=std::max(alternate,score[(dy+act_search)*stride+dx+act_search]);
    if(best<.85 || best-alternate<.012 || std::abs(bx)==act_search || std::abs(by)==act_search) return {};
    const int j=(by+act_search)*stride+bx+act_search;
    const auto sub=[&](int direction) {
        const auto l=score[j-direction],r=score[j+direction],d=l-2.*best+r;
        return d< -1e-8?std::clamp(.5*(l-r)/d,-.5,.5):0.;
    };
    return ActPoint{bx+sub(1),by+sub(stride)};
}

std::optional<ActPair> act_measure(const ActImage& previous,const ActImage& current,const ActCheck& rule) {
    const auto q=act_register(previous,current,rule.anchors[0]);
    const auto r=act_register(previous,current,rule.anchors[1]);
    if(!q || !r) return {};
    const auto a=act_center(rule.anchors[0]),b=act_center(rule.anchors[1]);
    const double dx=b.x-a.x,dy=b.y-a.y,ex=dx+r->x-q->x,ey=dy+r->y-q->y;
    const double length=dx*dx+dy*dy,c=(dx*ex+dy*ey)/length,s=(dx*ey-dy*ex)/length;
    if(std::abs(std::hypot(c,s)-1.)>.075 || std::abs(s)>.08) return {};
    const auto difference=[&](ActBox p)->std::optional<double> {
        double sum=0;
        for(int y=p.y;y<p.y+p.h;++y) for(int x=p.x;x<p.x+p.w;++x) {
            const double u=a.x+q->x+c*(x-a.x)-s*(y-a.y),v=a.y+q->y+s*(x-a.x)+c*(y-a.y);
            const int ix=static_cast<int>(std::floor(u)),iy=static_cast<int>(std::floor(v));
            if(ix<0 || iy<0 || ix>=act_w-1 || iy>=act_h-1) return {};
            const double fx=u-ix,fy=v-iy;
            const auto idx=iy*act_w+ix;
            const double hi=current[idx]+fx*(int(current[idx+1])-current[idx]);
            const double lo=current[idx+act_w]+fx*(int(current[idx+act_w+1])-current[idx+act_w]);
            sum+=std::abs(hi+fy*(lo-hi)-previous[y*act_w+x]);
        }
        return sum/(p.w*p.h);
    };
    const auto n1=difference(rule.anchors[0]),n2=difference(rule.anchors[1]);
    const auto head=difference(rule.actor);
    const auto joint=rule.mode=="coupled_head"?difference(rule.support):std::optional<double>{0.};
    if(!n1 || !n2 || !head || !joint || std::max(*n1,*n2)>8.) return {};
    return ActPair{std::max(0.,*head-std::max(*n1,*n2)),
                   std::max(0.,*joint-std::max(*n1,*n2)),std::max(*n1,*n2)};
}

ActCheck read_act_check(const Json& spec,const Slot& slot,Time lag,Time fps) {
    ActCheck out;
    out.id=spec.get("id").text;
    out.mode=spec.get("kind").text;
    out.first=integer(spec.get("start_frame"),"acting check start",0,slot.frames-1);
    out.after=integer(spec.get("end_frame_exclusive"),"acting check end",out.first+lag+3,slot.frames);
    if(out.after-out.first>3*fps)
        reject("Acting check "+out.id+" window must be at most three seconds");
    const auto& base=spec.get("set_regions");
    if(base.type!=Type::array || base.array.size()!=2) reject("Acting check needs exactly two trusted set_regions");
    out.anchors={act_box(base.array[0],"set region 1"),act_box(base.array[1],"set region 2")};
    const auto a=act_center(out.anchors[0]),b=act_center(out.anchors[1]);
    if(std::hypot(a.x-b.x,a.y-b.y)<act_w*.30)
        reject("Acting set regions must be well separated");
    out.actor=act_box(spec.get("actor_region"),"actor region");
    if(out.mode=="coupled_head") {
        if(slot.kind!="dialogue" && slot.kind!="reaction")
            reject("Coupled-head checks belong to a dialogue or reaction slot");
        out.support=act_box(spec.get("support_region"),"adjacent neck/collar region");
        const auto p=act_center(out.actor),q=act_center(out.support);
        if(std::hypot(p.x-q.x,p.y-q.y)>act_w*.26)
            reject("Actor and neck/collar regions must be adjacent parts of the same visible performer");
    }
    std::vector<ActBox> boxes{out.anchors[0],out.anchors[1],out.actor};
    if(out.mode=="coupled_head") boxes.push_back(out.support);
    for(std::size_t i=0;i<boxes.size();++i) for(std::size_t j=0;j<i;++j)
        if(act_overlap(boxes[i],boxes[j])) reject("Acting check patches must not overlap");
    return out;
}

Json act_ranges(const std::vector<ActRun>& ranges,const Slot& slot) {
    Json rows(Type::array);
    for(const auto& r:ranges) {
        Json row(Type::object);
        row.object={{"start_frame",Json::integer(add(slot.start,r.first))},
                    {"end_frame_exclusive",Json::integer(add(slot.start,r.after))},
                    {"source_start_frame",Json::integer(add(slot.offset,r.first))},
                    {"source_end_frame_exclusive",Json::integer(add(slot.offset,r.after))}};
        rows.array.push_back(std::move(row));
    }
    return rows;
}

std::pair<Json,bool> inspect_acting(const fs::path& tool,const fs::path& temp,const Slot& slot,
                                  const ActCheck& spec,Time fps,Time lag) {
    const auto raw=temp/"frames.bgr",log=temp/"decode.log";
    auto filter=L"trim=start_frame="+w(add(slot.offset,spec.first))+L":end_frame="+w(add(slot.offset,spec.after))
        +L",scale=480:240:flags=area,format=gray";
    process(tool,{L"-nostdin",L"-hide_banner",L"-v",L"error",L"-xerror",L"-threads",L"1",
            L"-i",slot.source.native(),L"-map",L"0:v:0",L"-filter_threads",L"1",L"-vf",filter,
            L"-an",L"-fps_mode",L"passthrough",L"-threads",L"1",L"-f",L"rawvideo",
            L"-y",raw.native()},log,90'000,"Acting readiness "+spec.id);
    std::ifstream in(raw,std::ios::binary);
    std::vector<ActImage> queue(static_cast<size_t>(lag)+1,ActImage(act_pixels));
    std::vector<ActRun> drift, unavailable;
    std::optional<Time> first_motion,bad_start,unknown_start;
    Time valid=0,active=0,prompt_run=0;
    const Time sustained=std::max<Time>(3,(fps+5)/6);
    for(Time i=spec.first;i<spec.after;++i) {
        auto& current=queue[static_cast<size_t>((i-spec.first)%queue.size())];
        if(!in.read(reinterpret_cast<char*>(current.data()),act_pixels))
            reject("Unexpected decoded frame count for "+spec.id);
        if(i-spec.first<lag) continue;
        const auto& previous=queue[static_cast<size_t>((i-spec.first-lag)%queue.size())];
        const auto m=act_measure(previous,current,spec);
        if(!m) {
            if(!unknown_start) unknown_start=i;
        } else {
            ++valid;
            if(unknown_start) {unavailable.push_back({*unknown_start,i});unknown_start.reset();}
        }
        const bool moving=m && m->actor>=(spec.mode=="prompt_motion"?1.5:3.5);
        if(moving) {
            ++active; ++prompt_run;
            if(!first_motion && prompt_run==3) first_motion=i-2;
        } else prompt_run=0;
        // A visible strong head change over a still registered lower support
        // is the narrow failure shape. A tiny local blink is not a head move.
        const bool broken=spec.mode=="coupled_head" && moving && m->support<1.0;
        if(broken) {
            if(!bad_start) bad_start=i;
        } else if(bad_start) {
            if(i-*bad_start>=sustained) drift.push_back({*bad_start,i});
            bad_start.reset();
        }
    }
    if(in.peek()!=EOF) reject("Unexpected extra decoded frames for "+spec.id);
    if(bad_start && spec.after-*bad_start>=sustained) drift.push_back({*bad_start,spec.after});
    if(unknown_start) unavailable.push_back({*unknown_start,spec.after});
    const Time sampled=spec.after-spec.first-lag;
    const bool registration_gap=std::any_of(unavailable.begin(),unavailable.end(),
        [&](const ActRun& r){return r.after-r.first>=sustained;});
    const bool enough=valid*5>=sampled*4 && valid>=3 && !registration_gap;
    std::string state="no_planned_acting_fault_observed";
    if(!enough) state="inconclusive_camera_registration";
    else if(spec.mode=="prompt_motion" && !first_motion) {
        drift.push_back({spec.first,spec.after}); state="planned_prompt_motion_not_observed";
    } else if(spec.mode=="coupled_head") {
        if(!drift.empty()) state="head_active_over_frozen_support";
        else if(active<3) state="inconclusive_no_exercised_head_movement";
    }
    Json o(Type::object);
    o.object={{"id",Json::string(spec.id)},{"kind",Json::string(spec.mode)},{"slot",Json::string(slot.name)},
              {"status",Json::string(state)},{"observed_comparisons",Json::integer(valid)},
              {"tested_comparisons",Json::integer(sampled)},{"actor_motion_comparisons",Json::integer(active)},
              {"pair_lag_frames",Json::integer(lag)},{"first_sustained_activity_frame",
                first_motion?Json::integer(add(slot.start,*first_motion)):Json()},
              {"review_ranges",act_ranges(drift,slot)},{"unobservable_ranges",act_ranges(unavailable,slot)}};
    return {std::move(o),state!="no_planned_acting_fault_observed"};
}

ActResult validate_acting(const Json& doc,const Plan& plan,const fs::path& tool,const fs::path& temp,bool mandatory) {
    if(doc.type==Type::nil) {
        if(mandatory) reject("Production assembly version 3 requires source-bound acting_readiness");
        return {};
    }
    if(doc.type!=Type::object || integer(doc.get("version"),"acting_readiness version",1,1)!=1)
        reject("Expected acting_readiness version 1");
    if(plan.fps<12 || plan.fps>60) reject("Acting readiness supports 12-60 fps");
    const auto& checks=doc.get("checks");
    if(checks.type!=Type::array || checks.array.empty() || checks.array.size()>16)
        reject("Provide 1 to 16 planned acting checks");
    const Time lag=std::max<Time>(2,(plan.fps+3)/6);
    bool opening=false, coupled=false;
    ActResult result;
    result.summary=Json(Type::array);
    std::set<std::string> ids;
    for(const auto& row:checks.array) {
        const auto& id=row.get("id"), &mode=row.get("kind"), &name=row.get("slot");
        if(row.type!=Type::object || !nonblank(id) || id.text.size()>80 || !ids.insert(id.text).second ||
           mode.type!=Type::string || (mode.text!="prompt_motion" && mode.text!="coupled_head"))
            reject("Invalid/duplicate acting check id or kind");
        const auto found=std::find_if(plan.slots.begin(),plan.slots.end(),[&](const Slot& s){
            return name.type==Type::string && s.name==name.text;
        });
        if(found==plan.slots.end()) reject("Acting check "+id.text+" names an absent slot");
        auto spec=read_act_check(row,*found,lag,plan.fps);
        if(spec.mode=="prompt_motion") {
            if(spec.first!=0 || spec.after>std::min(found->frames,plan.fps))
                reject("Prompt-motion check must start on the shot's first frame and end inside its first second");
            opening|=found==plan.slots.begin();
        } else coupled=true;
        const auto expected=normalized_hash(row.get("source_sha256"),"acting source");
        if(!result.locks.contains(found->source)) result.locks[found->source]=sha256(found->source);
        if(result.locks.at(found->source)!=expected)
            reject("Acting review source hash changed for "+id.text);
        auto [evidence,hold]=inspect_acting(tool,temp,*found,spec,plan.fps,lag);
        evidence.object["source_sha256"]=Json::string(expected);
        result.summary.array.push_back(std::move(evidence));
        result.hold|=hold;
    }
    if(mandatory && (!opening || !coupled))
        reject("Production acting readiness requires prompt motion on the first slot and a planned coupled-head beat");
    return result;
}
}
