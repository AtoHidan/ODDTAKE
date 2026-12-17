#pragma once
#include <mfplay.h>
#pragma comment(lib,"mfplay.lib")

namespace production_auto::review_player {
// A single native child surface. Paused/finished frames repaint on demand.
// Media Foundation uses the local stream directly, not a shell/player launch.
class Player {
    winrt::com_ptr<IMFPMediaPlayer> media;
    HWND surface=nullptr;
    ULONGLONG started=0;
    static LRESULT CALLBACK view(HWND hwnd,UINT message,WPARAM wp,LPARAM lp){
        if(message==WM_NCCREATE){
            const auto create=reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        auto self=reinterpret_cast<Player*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(message==WM_PAINT){
            PAINTSTRUCT paint{};
            const auto dc=BeginPaint(hwnd,&paint);
            if(!self||!self->media||FAILED(self->media->UpdateVideo()))
                FillRect(dc,&paint.rcPaint,reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            EndPaint(hwnd,&paint);return 0;
        }
        if(message==WM_SIZE&&self&&self->media)self->media->UpdateVideo();
        if(message==WM_ERASEBKGND)return 1;
        if(message==WM_NCDESTROY&&self){self->surface=nullptr;self->unload();}
        return DefWindowProcW(hwnd,message,wp,lp);
    }
    void unload(){
        if(media){media->Shutdown();media=nullptr;}
    }
public:
    bool showing()const{return surface&&bool(media);}
    ~Player(){close();}
    void close(){
        unload();
        if(surface)DestroyWindow(surface);
        surface=nullptr;
    }
    void place(int x,int y,int width,int height){
        if(!surface)return;
        RECT rect{};GetWindowRect(surface,&rect);
        POINT origin{rect.left,rect.top};ScreenToClient(GetParent(surface),&origin);
        if(origin.x!=x||origin.y!=y||rect.right-rect.left!=width||rect.bottom-rect.top!=height)
            SetWindowPos(surface,nullptr,x,y,width,height,SWP_NOACTIVATE|SWP_NOZORDER);
    }
    bool open(HWND parent,const std::filesystem::path& path){
        close();
        static constexpr auto name=L"OddtakeShotReviewVideo";
        const auto instance=GetModuleHandleW(nullptr);
        WNDCLASSW cls{};cls.hInstance=instance;cls.lpszClassName=name;cls.lpfnWndProc=view;
        if(!RegisterClassW(&cls)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return false;
        surface=CreateWindowExW(0,name,L"Shot preview",WS_CHILD|WS_CLIPSIBLINGS,
                                0,0,1,1,parent,nullptr,instance,this);
        if(!surface)return false;
        // The lifetime of the parent stays with the UI thread, not MF callbacks.
        if(FAILED(MFPCreateMediaPlayer(path.c_str(),TRUE,0,nullptr,surface,media.put()))||!media){
            close();return false;
        }
        #if defined(ODDTAKE_TEST_REVIEW_MUTE)
        media->SetMute(TRUE);
#endif
        started=GetTickCount64();ShowWindow(surface,SW_SHOWNOACTIVATE);
        return true;
    }
    enum Status { loading, playing, unavailable };
    Status status(bool* hasAudio=nullptr)const{
        if(!media)return unavailable;
        MFP_MEDIAPLAYER_STATE state{};
        SIZE video{};
        winrt::com_ptr<IMFPMediaItem> item;
        BOOL sound=FALSE,audioSelected=FALSE;
        if(SUCCEEDED(media->GetState(&state))&&state==MFP_MEDIAPLAYER_STATE_PLAYING&&
           SUCCEEDED(media->GetNativeVideoSize(&video,nullptr))&&video.cx>0&&video.cy>0&&
           SUCCEEDED(media->GetMediaItem(item.put()))&&item&&
           SUCCEEDED(item->HasAudio(&sound,&audioSelected))){
            if(hasAudio)*hasAudio=sound&&audioSelected;
            return playing;
        }
        return GetTickCount64()-started<8000?loading:unavailable;
    }
};
}
