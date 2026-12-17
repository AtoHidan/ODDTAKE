#pragma once
#include "studio_chrome.h"

// A focused list/detail view of the exact shot identities from the checker.
namespace production_desk::shot_ui {
inline constexpr int rows=7;
struct Actions {
    int back,check,choose,clear,prev,next,base;
};
template<class Heading,class Type,class Support,class Divider,class Card,class Button,class Row>
void draw(int x,int y,int right,int bottom,const scene_ui::Report* report,const Readiness* checked,
          const bridge::BindingFile* binding,std::wstring_view notice, bool busy,int index,int scroll,Actions ids,
          Heading heading,Type type,Support support,Divider divider,Card card,Button button,Row row){
    const int width=right-x;
    constexpr DWORD textInk=studio_chrome::ink,gold=studio_chrome::accent,quietInk=studio_chrome::muted;
    const int panelW=std::max(365,width*42/100),panelX=right-panelW,listRight=panelX-20,listW=listRight-x;
    const int panelY=y+134,pad=panelX+15,padW=panelW-30;
    heading(x-2,y+5,L"Shot readiness",46);
    support(x,y+64,width-190,48,report&&report->ready()?L"Prepared scene: "+report->title:
            L"Prepare this scene before reviewing video inputs.",17,true);
    button(ids.back,right-170,y+15,170,L"Back to Production",true,false);
    divider(x,y+110,right);
    type(x,panelY+6,listW,18,L"LOCKED SHOTS",12,quietInk,true,false);
    if(checked&&!checked->shots.empty()){
        for(int i=scroll;i<std::min(int(checked->shots.size()),scroll+rows);++i){
            const auto& shot=checked->shots[size_t(i)];
            const int top=panelY+35+(i-scroll)*58;
            row(ids.base+i-scroll,x,top,listW,53,i==index);
            auto title=kindTitle(shot.kind);
            if(!shot.speaker.empty())title+=L"  /  "+shot.speaker;
            type(x+11,top+6,listW-159,25,std::to_wstring(i+1)+L". "+title,17,textInk,true,false);
            support(x+11,top+33,listW-170,17,shot.id,12,false);
            type(listRight-150,top+16,141,25,statusText(shot.status),12,
                 shot.status==ShotStatus::blocked?gold:quietInk,true,false);
        }
        if(int(checked->shots.size())>rows){
            const int pageY=panelY+35+rows*58+4;
            button(ids.prev,listRight-91,pageY,40,L"<",scroll>0,false);
            button(ids.next,listRight-42,pageY,40,L">",scroll+rows<int(checked->shots.size()),false);
        }
    }else{
        divider(x,panelY+29,listRight);
        type(x,panelY+51,listW,32,busy?L"Checking shots…":L"Check these inputs",23,textInk,true,false);
        const auto text=checked&&!checked->issue.empty()?checked->issue:
            busy?L"Verifying the prepared scene and the selected project-local inputs.":
                 L"Run the check to see which approved references or moving sources each shot needs.";
        support(x,panelY+92,listW,68,text,15,true);
    }
    card(panelX,panelY,panelW,std::min(bottom-panelY,500),studio_chrome::surface,studio_chrome::edge,5.f);
    if(checked&&!checked->shots.empty()){
        const auto& shot=checked->shots[size_t(std::clamp(index,0,int(checked->shots.size())-1))];
        type(pad,panelY+14,padW,18,statusText(shot.status),12,quietInk,true,false);
        heading(pad,panelY+36,kindTitle(shot.kind),27);
        support(pad,panelY+75,padW,24,(shot.speaker.empty()?L"":shot.speaker+L"   /   ")+
                L"Frames "+std::to_wstring(shot.begin)+L"–"+std::to_wstring(shot.end)+L"  (end excluded)",14,false);
        divider(pad,panelY+111,panelX+panelW-15);
        type(pad,panelY+127,padW,25,L"Next step",16,textInk,true,false);
        support(pad,panelY+156,padW,79,shot.next+(shot.detail.empty()?L"":L" "+shot.detail),15,true);
        if(checked->launcherVerified){
            support(pad,panelY+231,padW,54,!checked->sceneBlocker.empty()?L"Scene: "+checked->sceneBlocker:
                shot.video?L"Reviewed visual source is bound.":
                shot.reference?L"Reference bound; no reviewed moving source yet.":L"No matching input has been bound.",13,true);
        }else if(!checked->checkerNotice.empty())
            type(pad,panelY+228,padW,55,checked->checkerNotice,13,gold,false,true);
    }else{
        type(pad,panelY+15,padW,18,L"READ-ONLY CHECK",12,quietInk,true,false);
        heading(pad,panelY+35,L"Reviewed inputs",27);
        support(pad,panelY+80,padW,82,L"Attach an existing reviewed inputs record from this project, or check without one to see what’s missing.",15,true);
    }
    divider(pad,panelY+292,panelX+panelW-15);
    type(pad,panelY+308,padW,22,L"Reviewed inputs file",15,textInk,true,false);
    support(pad,panelY+334,padW,33,binding?binding->file.filename().native():
            L"None selected. This action does not approve files.",14,true);
    const bool pickable=report&&report->ready()&&!busy;
    button(ids.choose,pad,panelY+374,190,L"Choose reviewed inputs…",pickable,false);
    if(binding)button(ids.clear,pad+201,panelY+374,67,L"Clear",!busy,false);
    button(ids.check,pad,panelY+430,144,busy?L"Checking…":L"Check inputs",pickable,true);
    if(!notice.empty())type(pad+154,panelY+429,padW-154,60,std::wstring(notice),12,gold,false,true);
}
}
