#pragma once
#include "production_create_bridge.h"
#include "studio_chrome.h"

namespace production_desk::creation::queue_ui {
inline constexpr int rows=7;
struct Actions {int back,copy,previous,next,generatePreview,openPreview,exportFinal=0;};
struct Preview {
    bool actionable=false,working=false,ready=false;
    std::wstring note;
};
struct FinalAction {
    bool enabled=false,primary=false;
    std::wstring title,note;
};
inline const wchar_t* name(Step step){
    switch(step){
    case Step::queued:return L"Queued";
    case Step::creating:return L"Creating";
    case Step::review:return L"Needs review";
    case Step::retained:return L"Reviewed source";
    case Step::failed:return L"Failed";
    default:return L"Not started";
    }
}
template<class Heading,class Type,class Support,class Divider,class Button>
void draw(int x,int y,int right,int bottom,const Worker& worker,int scroll,Actions ids,const Preview& preview,
          Heading heading,Type type,Support support,Divider divider,Button button,const FinalAction& final={}){
    const auto spec=worker.spec();
    const auto& job=worker.event();
    const auto& timeline=worker.timeline();
    if(!spec||timeline.size()!=spec->shots.size())return;
    constexpr DWORD ink=studio_chrome::ink,quietInk=studio_chrome::muted,accent=studio_chrome::accent;
    const auto now=GetTickCount64();
    const int width=right-x;
    heading(x-2,y+5,L"Production queue",46);
    const auto& working=dimensions(spec->output);
    if(spec->output.deliverySize!=delivery::Preset::working){
        support(x,y+64,width-180,22,spec->projectName+L" / "+spec->scene.title,16,false);
        support(x,y+86,width-180,18,delivery::note(spec->output.deliverySize,working.width,working.height),13,false);
    }else support(x,y+64,width-180,31,spec->projectName+L" / "+spec->scene.title,17,true);
    button(ids.back,right-167,y+15,167,L"Back to Production",true,false);
    divider(x,y+108,right);
    type(x,y+124,155,18,L"ELAPSED",12,quietInk,true,false);
    type(x,y+144,155,29,clockText(worker.elapsed(now)),24,ink,true,false);
    type(x+184,y+124,173,18,L"GENERATION ETA",12,quietInk,true,false);
    const auto eta=worker.eta(now);
    type(x+184,y+144,173,29,!worker.running()?L"—":eta?L"About "+clockText(*eta):L"Estimating…",22,ink,true,false);
    const int state=x+380;
    type(state,y+125,right-state,21,worker.running()?L"LOCAL GENERATION":L"JOB RESULT",12,quietInk,true,false);
    const auto text=worker.running()?(!job.detail.empty()?job.detail:job.phase.empty()?L"Rechecking sealed inputs.":job.phase):
                                    job.detail;
    support(state,y+147,right-state,44,text,15,true);
    const int first=y+218,col=right-232;
    type(x,y+194,col-x,18,L"AUTHORED SHOT",12,quietInk,true,false);
    type(col,y+194,140,18,L"STATE",12,quietInk,true,false);
    type(right-85,y+194,85,18,L"GENERATION",12,quietInk,true,false);
    for(int i=scroll;i<std::min(int(timeline.size()),scroll+rows);++i){
        const auto& shot=spec->shots[size_t(i)];
        const auto& row=timeline[size_t(i)];
        const int rowY=first+(i-scroll)*49;
        divider(x,rowY,right);
        auto label=std::to_wstring(i+1)+L". "+kindTitle(shot.kind);
        if(!shot.speaker.empty())label+=L" / "+shot.speaker;
        type(x+2,rowY+5,col-x-8,20,label,16,ink,true,false);
        support(x+2,rowY+26,col-x-8,18,L"Frames "+std::to_wstring(shot.begin)+L"–"+std::to_wstring(shot.end)+L" (end excluded)",12,false);
        type(col,rowY+13,140,25,name(row.step),15,row.step==Step::creating||row.step==Step::failed?accent:ink,true,false);
        const auto measured=row.began?(row.ended?row.ended:now)-row.began:0;
        const auto spent=!row.began?L"—":measured&&measured<1000?L"<1 s":clockText(measured);
        type(right-85,rowY+13,82,25,spent,15,quietInk,false,false);
    }
    const int foot=std::min(bottom-40,first+rows*49+16);
    int nextAction=x;
    if(preview.working||preview.ready||preview.actionable){
        button(preview.ready?ids.openPreview:ids.generatePreview,x,foot,173,
               preview.working?L"Generating preview…":preview.ready?L"Open draft preview":L"Generate preview",!preview.working,true);
        nextAction+=184;
    }
    if(!worker.running()&&!job.jobReceipt.empty()){
        button(ids.copy,nextAction,foot,142,L"Copy review path",true,false);
        nextAction+=152;
    }
    if(ids.exportFinal&&!final.title.empty()){
        button(ids.exportFinal,nextAction,foot,170,final.title,final.enabled,final.primary);
        nextAction+=181;
    }
    if(timeline.size()>size_t(rows)){
        button(ids.previous,right-94,foot,41,L"<",scroll>0,false);
        button(ids.next,right-42,foot,41,L">",scroll+rows<int(timeline.size()),false);
    }
    support(nextAction,foot+5,right-nextAction-103,44,
            !final.note.empty()?final.note:!preview.note.empty()?preview.note:worker.running()?
                L"ETA uses comparable draft shots, not review time.":L"Draft shots are not an exported video.",13,true);
}
}

