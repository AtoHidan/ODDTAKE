#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <memory>

namespace oddtake::ui {
class PaintBuffer {
public:
    class Frame {
    public:
        Frame(PaintBuffer& buffer,int width,int height,bool reuse){
            if(width<=0||height<=0)return;
            if(reuse&&!buffer.busy_){
                if(!buffer.bitmap_||buffer.width_!=width||buffer.height_!=height){
                    auto next=make(width,height);
                    if(!next)return;
                    buffer.bitmap_=std::move(next);
                    buffer.width_=width;buffer.height_=height;
                }
                owner_=&buffer;
                buffer.busy_=true;
                bitmap_=buffer.bitmap_.get();
            }else{
                temporary_=make(width,height);
                bitmap_=temporary_.get();
            }
        }
        ~Frame(){if(owner_)owner_->busy_=false;}
        Frame(const Frame&)=delete;
        Frame& operator=(const Frame&)=delete;
        Gdiplus::Bitmap* get()const{return bitmap_;}
    private:
        static std::unique_ptr<Gdiplus::Bitmap> make(int width,int height){
            auto bitmap=std::make_unique<Gdiplus::Bitmap>(width,height,PixelFormat32bppPARGB);
            if(bitmap->GetLastStatus()!=Gdiplus::Ok)return {};
            return bitmap;
        }
        PaintBuffer* owner_=nullptr;
        std::unique_ptr<Gdiplus::Bitmap> temporary_;
        Gdiplus::Bitmap* bitmap_=nullptr;
    };
    void reset(){if(!busy_){bitmap_.reset();width_=height_=0;}}
private:
    std::unique_ptr<Gdiplus::Bitmap> bitmap_;
    int width_=0,height_=0;
    bool busy_=false;
};
}
