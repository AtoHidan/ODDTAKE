// Shared native shell for Production, Projects, Cast, Dialogue, Assets and Settings and Model Hub.
namespace ui=studio_chrome;
const auto write=[&](int xx,int yy,int ww,int hh,const wstring& text,float px,DWORD color,
                     bool bold=false,int align=0,bool wrap=false,const wchar_t* font=L"Segoe UI"){
    if(ww<1||hh<1||text.empty())return;
    Font f(!bold&&wcscmp(font,L"Segoe UI")==0?L"Segoe UI Semibold":font,px,bold?FontStyleBold:FontStyleRegular,UnitPixel);
    StringFormat fmt(StringFormat::GenericTypographic());
    fmt.SetFormatFlags(StringFormatFlagsLineLimit|(wrap?0:StringFormatFlagsNoWrap));
    fmt.SetAlignment(StringAlignment(align));fmt.SetLineAlignment(StringAlignmentCenter);
    fmt.SetTrimming(StringTrimmingEllipsisCharacter);
    SolidBrush ink(color);
    g.DrawString(text.c_str(),-1,&f,RectF(float(xx),float(yy),float(ww),float(hh)),&fmt,&ink);
};
const auto glyph=[&](int xx,int yy,int ww,int hh,const wchar_t* sym,int px,DWORD color){
    const auto symbol=*sym;
    if(symbol==0xe917||symbol==0xe823||symbol==0xe8b7||symbol==0xe8b2||symbol==0xe7b8||
       symbol==0xe8a5||symbol==0xe945||symbol==0xe7f8){
        const auto state=g.Save();
        g.TranslateTransform(float(xx)+(ww-px)*.5f,float(yy)+(hh-px)*.5f);
        g.ScaleTransform(px/24.f,px/24.f);
        Pen pen(Color(color),1.75f);pen.SetLineJoin(LineJoinRound);pen.SetEndCap(LineCapRound);pen.SetStartCap(LineCapRound);
        const auto path=[&](initializer_list<Point> points){g.DrawLines(&pen,points.begin(),int(points.size()));};
        if(symbol==0xe8b7){
            path({{1,20},{1,3},{9,3},{12,6},{23,6},{23,20},{1,20}});
        }else if(symbol==0xe8b2){
            g.DrawRectangle(&pen,1,7,22,15);
            path({{1,7},{0,3},{21,0},{22,4},{1,7}});path({{1,11},{23,11}});
            for(int j:{5,11,17}){path({{j,7},{j+2,11}});path({{j,6-j/6},{j+2,2-j/6}});}
            path({{10,14},{14,16},{10,18},{10,14}});
        }else if(symbol==0xe7b8){
            path({{1,6},{12,0},{23,6},{23,18},{12,24},{1,18},{1,6},{12,12},{23,6}});path({{12,12},{12,24}});
        }else if(symbol==0xe8a5){
            path({{3,1},{15,1},{21,7},{21,23},{3,23},{3,1}});path({{15,1},{15,7},{21,7}});
            for(int j:{10,14,18})path({{7,j},{16,j}});
        }else if(symbol==0xe7f8){
            g.DrawRectangle(&pen,1,2,22,15);path({{12,17},{12,22}});path({{7,22},{17,22}});
        }else if(symbol==0xe945){
            SolidBrush fill(color);
            for(auto mark:{Point(8,12),Point(18,4),Point(19,19)}){
                int r=mark.X==8?8:4;
                Point q[]={{mark.X-r,mark.Y},{mark.X-2,mark.Y-2},{mark.X,mark.Y-r},{mark.X+2,mark.Y-2},
                           {mark.X+r,mark.Y},{mark.X+2,mark.Y+2},{mark.X,mark.Y+r},{mark.X-2,mark.Y+2}};
                g.FillPolygon(&fill,q,8);
            }
        }else{
            g.DrawEllipse(&pen,1,1,22,22);path({{12,6},{12,12},{16,15}});
        }
        g.Restore(state);return;
    }
    write(xx,yy,ww,hh,sym,float(px),color,false,1,false,L"Segoe MDL2 Assets");
};
const auto activate=[&](int id,int xx,int yy,int ww,int hh,bool enabled=true){
    if(!enabled)return false;
    chromeActions.push_back(id);
    return hit(id,xx,yy,ww,hh)||chromeFocus==id;
};
constexpr DWORD softEdge=ui::edge,bayDark=ui::paint::inset,bayLight=ui::surface;
const auto cut=[&](int xx,int yy,int ww){box(xx,yy,ww,1,softEdge);};
const auto tone=[&](int x,int y,int width,int height,DWORD top,DWORD bottom,DWORD edge,float radius){
    if(width<=1||height<=1)return;
    const RectF r{float(x),float(y),float(width),float(height)};
    LinearGradientBrush fill(r,Color(top),Color(bottom),LinearGradientModeVertical);
    GraphicsPath border;ui::rounded(border,r,radius);g.FillPath(&fill,&border);
    if(edge)ui::outline(g,r,radius,1.f,edge);
};
constexpr float wordmarkScale=1.24f;
constexpr float wordmarkY=workspace_chrome::titlebarDividerY*.5f-brand::wordmarkMidY*wordmarkScale;
const auto old=g.Save();g.TranslateTransform(16,wordmarkY);g.ScaleTransform(wordmarkScale,wordmarkScale);
brand::wordmark(g,brandMark.get(),brand::shellWordmark);g.Restore(old);
box(0,workspace_chrome::titlebarDividerY,W,1,ui::shellEdge);
plated(9,65,198,H-81,ui::shellRail,ui::shellEdge,13);
write(25,77,164,22,L"WORKSPACE",12,ui::shellQuiet,true);
const bool desk=onDesk();
const int activeWorkspace=hub.active?6:settingsPage?5:assetsPane?4:productionPane?0:projectsPane?1:tab+2;
const wchar_t* navText[]={L"Production",L"Projects",L"Cast",
                         currentProject.empty()&&untitledWritingRoute&&!desk?L"Scripting":L"Dialogue",
                         L"Assets",L"Settings",L"Model Hub"};
const wchar_t* navIcon[]={L"\ue8b2",L"\ue8b7",L"\ue716",L"\ue8bd",L"\ue7b8",L"\ue713",L"\ueca5"};
const int navId[]={ShowProduction,ShowProjects,0,1,ProductionAssets,DeskSettings,model_hub::Open};
for(int order=0;order<7;++order){
    const int i=order==5?6:order==6?5:order;
    const int yy=workspace_chrome::railY(i,H);
    const bool current=i==activeWorkspace;
    const bool changing=!guardProjects&&!sceneStyleForm&&!creatingProject;
    // Keep Production focusable on its own landing screen; it restores that screen.
    const bool enabled=changing&&(i<2||
        ((i==2||i==3)&&canEnterWorkspaceTab())||
        (i==4&&supportsAssets()&&(productionPane||projectsPane||(!needsDraftGuard()&&!castArchivePane&&pendingCastRemoval.empty())))||
        (i>=5&&(settingsPage||canOpenSettings())));
    const auto xx=workspace_chrome::railEntryX,ww=workspace_chrome::railEntryWidth,hh=workspace_chrome::railEntryHeight;
    const bool hot=activate(navId[i],xx,yy,ww,hh,enabled);
    if(current||hot)plated(xx,yy,ww,hh,current?ui::shellSelected:ui::shellHover,0,8);
    if(enabled&&chromeFocus==navId[i])
        ui::outline(g,RectF(float(xx),float(yy),float(ww),float(hh)),8.f,1.6f,ui::paint::focus);
    const auto color=current?ui::shellText:enabled?ui::shellMuted:ui::shellQuiet;
    glyph(xx+6,yy,33,hh,navIcon[i],19,current?ui::shellText:color);
    write(xx+43,yy,ww-50,hh,navText[i],16,color,current);
}
box(24,355,168,1,ui::shellEdge);
box(24,H-124,168,1,ui::shellEdge);
