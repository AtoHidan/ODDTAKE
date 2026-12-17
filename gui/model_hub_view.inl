// Model inventory and per-role preferences. Share the native workspace rail, keyboard navigation and pickers.
namespace mh=model_hub;
auto& state=hub;
const auto& inv=state.inventory;
const auto& pc=inv.machine;
const auto shown=state.visible();
const int sx=233,sy=69,sw=235,base=sx+sw+16,edge=W-18,span=edge-base;
constexpr DWORD pane=ui::paint::inset,edgeInk=ui::edge,dim=ui::muted,
    hubText=ui::ink,side=ui::surface,headInk=ui::field,rollover=ui::paint::hover,
    selectedInk=ui::selection,chipSurface=ui::raised,fieldEdge=ui::paint::controlEdge,
    focusLine=ui::paint::focus;
const auto hubRule=[&](int x,int y,int width){box(x,y,width,1,edgeInk);};
box(217,52,W-217,H-52,ui::canvas);
write(239,4,W-425,43,L"Model Hub",17,dim);
plated(sx,sy,sw,H-sy-17,side,edgeInk,15.f);
write(sx+20,sy+10,sw-32,51,L"Model Hub",25,hubText,true,0,false,L"Bahnschrift SemiCondensed");
const auto nav=[&](int n,int top,const wchar_t* name,const wchar_t* mark){
    const int id=n<0?int(mh::Installed):mh::Local+n;
    const bool current=n<=0?(n<0)==state.installedOnly:n==state.category;
    const bool hot=activate(id,sx+10,top,sw-20,44);
    if(current||hot)plated(sx+10,top,sw-20,44,current?selectedInk:rollover,hot?focusLine:0,9.f);
    glyph(sx+14,top,37,44,mark,18,current?hubText:dim);
    write(sx+49,top,sw-87,44,name,16,current?hubText:dim,current);
    const auto count=std::count_if(inv.rows.begin(),inv.rows.end(),[&](const auto& row){
        return n<0?row.complete():!n||(row.category==n&&(!state.installedOnly||row.complete()));
    });
    write(sx+sw-48,top,28,44,to_wstring(count),14,current?hubText:dim,false,2);
};
nav(-1,sy+62,L"Installed models",L"\ue7f8");
nav(0,sy+110,L"All models",L"\ueca5");
hubRule(sx+22,sy+169,sw-44);
write(sx+22,sy+185,sw-44,27,L"FILM ROLES",13,dim,true);
nav(1,sy+218,L"Scriptwriting",L"\ue8a5");
nav(2,sy+266,L"Video",L"\ue8b2");
nav(3,sy+314,L"Voices",L"\ue720");
nav(4,sy+362,L"Images",L"\ueb9f");
const int bottom=H-405;
hubRule(sx+22,bottom,sw-44);
write(sx+22,bottom+15,sw-44,28,L"THIS PC",13,dim,true);
write(sx+22,bottom+48,sw-39,56,pc.gpu,16,hubText,true,0,true);
const auto stat=[&](int y,const wstring& key,const wstring& value,DWORD color){
    write(sx+22,y,99,32,key,15,dim);
    write(sx+105,y,sw-127,32,value,15,color,true,2);
};
write(sx+22,bottom+101,sw-39,52,pc.cpu,15,dim,false,0,true);
stat(bottom+157,L"VRAM",pc.vram?mh::sizeLabel(pc.vram):L"Unknown",hubText);
stat(bottom+191,L"RAM",pc.ram?mh::sizeLabel(pc.ram):L"Unknown",hubText);
hubRule(sx+22,bottom+235,sw-44);
stat(bottom+246,pc.drive+L" free",pc.haveFree?mh::sizeLabel(pc.free):L"Unknown",hubText);
stat(bottom+280,L"Models",inv.allocationKnown?mh::sizeLabel(inv.allocated):L"Unknown",hubText);
write(sx+22,bottom+324,sw-40,25,L"Shared files counted once",13,dim);
const auto pill=[&](int id,int x,int width,const wstring& caption,const wchar_t* mark,bool strong=false,bool arrow=false){
    const bool hot=activate(id,x,sy,width,43);
    const auto ink=strong?ui::accentInk:hubText;
    plated(x,sy,width,43,strong?(hot?ui::paint::primaryHot:ui::accent):hot?rollover:pane,strong?0:hot?focusLine:fieldEdge,19.f);
    glyph(x+9,sy,31,43,mark,17,ink);
    write(x+42,sy,width-(arrow?74:49),43,caption,16,ink,strong);
    if(arrow)glyph(x+width-36,sy,30,43,L"\ue70d",13,dim);
};
pill(mh::Category,base,157,mh::categories[state.category],L"\ue8a5",false,true);
const int searchX=base+167,searchW=edge-392-searchX;
const bool focus=GetFocus()==state.edit;
const bool hotSearch=activate(mh::Search,searchX,sy,searchW-(state.query.empty()?0:38),43);
plated(searchX,sy,searchW,43,ui::paint::inset,(hotSearch||focus)?focusLine:fieldEdge,19.f);
glyph(searchX+9,sy,33,43,L"\ue721",17,dim);
if(state.query.empty()&&!focus)write(searchX+45,sy,searchW-58,43,L"Search models...",16,dim);
if(!state.query.empty()){
    const bool hot=activate(mh::Clear,searchX+searchW-36,sy+4,30,35);
    glyph(searchX+searchW-36,sy+4,30,35,L"\ue711",14,hot?hubText:dim);
}
if(state.edit){
    const int px=max(10,int(16*scale+.5f));
    if(px!=state.fontPx){
        const auto font=CreateFontW(-px,0,0,0,FW_MEDIUM,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
                                    CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
        if(font){
            SendMessageW(state.edit,WM_SETFONT,WPARAM(font),FALSE);
            if(state.font)DeleteObject(state.font);
            state.font=font;state.fontPx=px;
        }
    }
    const bool show=focus||!state.query.empty();
    if(show){
        MoveWindow(state.edit,int((searchX+44)*scale),int((sy+11)*scale),int((searchW-84)*scale),int(23*scale),TRUE);
        ShowWindow(state.edit,SW_SHOWNA);
    }else ShowWindow(state.edit,SW_HIDE);
}
pill(mh::Filter,edge-381,128,state.filter?L"Filters  1":L"Filters",L"\ue71c",false,true);
pill(mh::Sort,edge-243,105,L"Sort",L"\ue8cb",false,true);
pill(mh::Refresh,edge-128,128,L"Refresh",L"\ue72c",true);
wstring summary=L"Models: "+to_wstring(shown.size());
if(state.filter)summary+=wstring(L"   /   ")+mh::filters[state.filter];
if(state.sort)summary+=wstring(L"   /   ")+mh::sorting[state.sort];
write(base+2,sy+52,span-150,35,summary,15,dim);
if(state.filter||state.sort||state.category||!state.query.empty()){
    const bool hot=activate(mh::Reset,edge-125,sy+50,125,36);
    write(edge-123,sy+50,119,36,L"Clear all",15,hot?hubText:dim,true,2);
}
const int tableY=sy+95,headH=49,rowH=62;
const int tableH=headH+max(1,int(shown.size()))*rowH+(state.selected>=0?110:0);
plated(base,tableY,span,tableH,pane,edgeInk,11.f);
plated(base+1,tableY+1,span-2,headH-1,headInk,0,10.f);
box(base+1,tableY+headH-12,span-2,12,headInk);
const int nameX=base+69,engineX=edge-130,statusX=engineX-121,diskX=statusX-123,roleX=diskX-131,
          formatX=roleX-115,paramX=formatX-98;
const auto header=[&](int x,int width,const wchar_t* text){write(x,tableY,width,headH,text,14,dim,true);};
header(base+18,paramX-base-30,L"Model");
header(paramX,95,L"Parameters");
header(formatX,110,L"Format");
header(roleX,127,L"Role");
header(diskX,115,L"On disk");
header(statusX,119,L"This device");
header(engineX,120,L"Engine");
int yy=tableY+headH;
if(shown.empty()){
    const bool empty=state.installedOnly&&!state.category&&!state.filter&&state.query.empty();
    write(base+20,yy,span-40,rowH,empty?L"No complete bundles found. Open All models to check missing files.":
          L"No matches. Try another name or clear the filters.",16,dim);
}
for(const int index:shown){
    const auto& row=inv.rows[size_t(index)];
    const bool expanded=index==state.selected,hot=activate(mh::Row+index,base+1,yy+1,span-2,rowH-1);
    if(hot||expanded)plated(base+2,yy+1,span-4,rowH-2,expanded?selectedInk:rollover,hot?focusLine:0,6.f);
    hubRule(base+1,yy,span-2);
    glyph(base+6,yy,24,rowH,expanded?L"\ue70d":L"\ue76c",13,hot?hubText:dim);
    const wchar_t* marks[]={L"",L"\ue8a5",L"\ue8b2",L"\ue720",L"\ueb9f"};
    plated(base+30,yy+14,34,34,chipSurface,0,9.f);
    glyph(base+30,yy+14,34,34,marks[row.category],18,ui::detail);
    write(nameX+5,yy+2,paramX-nameX-11,34,row.name,16,hubText,true);
    const bool assigned=row.job()!=model_roles::Role::none;
    const auto status=wstring(row.status())+(row.chosen?(row.selectable?L"   /   Selected":L"   /   Check setup"):
                      assigned&&row.complete()?L"   /   Off":row.shared?L"   /   Shared":L"");
    write(nameX+5,yy+31,paramX-nameX-11,23,status,13,!row.complete()||(row.chosen&&!row.selectable)?ui::paint::warningInk:row.chosen?hubText:dim);
    write(paramX,yy,88,rowH,row.params,15,hubText);
    write(formatX,yy,109,rowH,row.format,15,hubText);
    const int badgeW=int(row.role.size())*8+23;
    plated(roleX,yy+18,badgeW,26,chipSurface,edgeInk,6.f);
    write(roleX+2,yy+18,badgeW-4,26,row.role,14,hubText,false,1);
    write(diskX,yy,114,rowH,row.diskLabel(),15,hubText);
    const auto fit=mh::verdict(row.pack,pc);
    const bool good=fit.rating==mh::Rating::good,no=fit.rating==mh::Rating::unsupported;
    plated(statusX,yy+17,98,28,good?chipSurface:no?ui::paint::errorFill:ui::paint::warningFill,
               good?ui::selectedEdge:no?ui::paint::errorEdge:ui::paint::warningEdge,8.f);
    write(statusX+2,yy+17,94,28,fit.label(),14,good?hubText:no?ui::paint::errorInk:ui::paint::warningInk,true,1);
    write(engineX,yy,122,rowH,row.engine,15,hubText);
    yy+=rowH;
    if(expanded){
        write(nameX+5,yy+2,edge-nameX-229,25,row.detail,15,hubText);
        write(nameX+5,yy+27,edge-nameX-229,42,fit.reason,15,dim,false,0,true);
        const auto where=mh::linkFor(row.pack);
        if(where.page){
            const int bx=edge-203;
            const bool linkHot=activate(mh::Source,bx,yy+5,182,37);
            plated(bx,yy+5,182,37,linkHot?selectedInk:chipSurface,linkHot?focusLine:fieldEdge,12.f);
            write(bx+10,yy+5,137,37,L"Hugging Face",15,hubText,true,1);
            glyph(bx+141,yy+5,30,37,L"\ue8a7",15,hubText);
            write(bx,yy+44,182,24,where.publisher,13,dim,false,1);
        }
        const auto modelDetails=(row.category==1?wstring(L"LM Studio"):wstring(L"ODDTAKE"))+
            L"    /    "+to_wstring(row.found)+L" of "+to_wstring(row.files.size())+L" files    /    "+
            mh::sizeLabel(row.logical)+L" file size    /    "+row.diskLabel()+L" on disk"+
            (row.shared?L"    /    Shared via hard links":L"");
        const auto choice=row.action(state.installedOnly);
        const bool choices=choice!=mh::Record::Action::none;
        write(nameX+5,yy+71,edge-nameX-(choices?229:22),28,modelDetails,14,dim);
        if(choices){
            const int bx=edge-203;
            const bool hotRole=activate(mh::ToggleRole,bx,yy+70,182,32);
            plated(bx,yy+70,182,32,hotRole?selectedInk:chipSurface,hotRole?focusLine:fieldEdge,11.f);
            write(bx+4,yy+70,174,32,choice==mh::Record::Action::disable?L"Disable":
                  choice==mh::Record::Action::restore?L"Restore default":L"Use for writing",15,hubText,true,1);
        }
        yy+=110;
    }
}
bodyHelp(base+4,tableY+tableH+12,span-10,32,state.notice.empty()?
         (state.installedOnly?L"Choose one model per job. Changes apply to new jobs only.":
          L"Expand a model to check its setup or restore a default."):state.notice);
