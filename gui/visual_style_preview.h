#pragma once

// Optional illustrative assets only. Nothing here participates in render settings.
#include "visual_style_selection.h"
#include "studio_chrome.h"
#include <gdiplus.h>
#include <commdlg.h>
#include <memory>

namespace visual_style::preview {
namespace a=visual_style::library::a;
namespace backend=oddtake::render_settings;
namespace fs=std::filesystem;
using namespace Gdiplus;
inline constexpr a::U64 byteLimit=8*1024*1024;
inline constexpr unsigned sideLimit=3072;

inline std::vector<unsigned char> read(const a::Handle& file){
    const auto count=a::length(file);
    if(!count||count>byteLimit)a::fail("A preview image must be under 8 MiB");
    std::vector<unsigned char> bytes(static_cast<size_t>(count));
    a::read_exact(file,bytes);
    return bytes;
}
struct Raster {
    winrt::com_ptr<IStream> stream; // GDI+ needs the backing stream until Bitmap is destroyed.
    std::unique_ptr<Bitmap> source;
};
inline Raster decode(std::span<const unsigned char> bytes){
    if(bytes.empty()||bytes.size()>byteLimit)a::fail("A preview image must be under 8 MiB");
    Raster result;
    winrt::check_hresult(CreateStreamOnHGlobal(nullptr,TRUE,result.stream.put()));
    ULONG wrote=0;
    winrt::check_hresult(result.stream->Write(bytes.data(),static_cast<ULONG>(bytes.size()),&wrote));
    if(wrote!=bytes.size())a::fail("Could not read the complete preview image");
    winrt::check_hresult(result.stream->Seek({},STREAM_SEEK_SET,nullptr));
    result.source=std::make_unique<Bitmap>(result.stream.get());
    GUID format{};
    const auto width=result.source->GetWidth(),height=result.source->GetHeight();
    if(result.source->GetLastStatus()!=Ok||result.source->GetRawFormat(&format)!=Ok||
       (format!=ImageFormatPNG&&format!=ImageFormatJPEG)||width==0||height==0||
       width>sideLimit||height>sideLimit)a::fail("Use a readable PNG or JPEG up to 3072 pixels per side");
    return result;
}
inline std::unique_ptr<Bitmap> scaled(const Raster& image,Rect area={}){
    if(!image.source)return {};
    const int width=int(image.source->GetWidth()),height=int(image.source->GetHeight());
    if(!area.Width&&!area.Height)area=Rect(0,0,width,height);
    if(area.X<0||area.Y<0||area.Width<=0||area.Height<=0||
       area.Width>width-area.X||area.Height>height-area.Y)a::fail("Style preview tile exceeds its verified sheet bounds");
    const auto factor=(std::min)(1.f,(std::min)(480.f/float(area.Width),270.f/float(area.Height)));
    const int w=(std::max)(1,int(float(area.Width)*factor+.5f)),h=(std::max)(1,int(float(area.Height)*factor+.5f));
    auto result=std::make_unique<Bitmap>(w,h,PixelFormat32bppPARGB);
    Graphics graphics(result.get());
    graphics.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    if(graphics.DrawImage(image.source.get(),Rect(0,0,w,h),area.X,area.Y,area.Width,area.Height,UnitPixel)!=Ok||
       result->GetLastStatus()!=Ok)a::fail("Could not decode the preview pixels");
    return result;
}
inline fs::path builtinDirectory(){
    wchar_t image[32768]{};
    const auto n=GetModuleFileNameW(nullptr,image,DWORD(std::size(image)));
    if(!n||n>=std::size(image))return {};
    const auto bin=fs::path(std::wstring_view(image,n)).parent_path(),gui=bin.parent_path();
    if(_wcsicmp(bin.filename().c_str(),L"bin")!=0||_wcsicmp(gui.filename().c_str(),L"gui")!=0)return {};
    return gui/L"assets"/L"style-previews";
}
struct Tile {
    std::string_view id;
    size_t sheet;
    int x,y,width,height;
};
constexpr std::array<std::wstring_view,5> sheetNames{L"atlas-1.png",L"atlas-2.png",L"atlas-3.png",L"atlas-4.png",L"originals.png"};
inline constexpr Tile tiles[]={
    {},
#if __has_include("assets/style-previews/atlas-tiles.def")
#define ODDTAKE_STYLE_PREVIEW(id,sheet,x,y,width,height) {id,sheet,x,y,width,height},
#include "assets/style-previews/atlas-tiles.def"
#undef ODDTAKE_STYLE_PREVIEW
#endif
};
class Sheets {
    std::optional<Raster> source_;
    size_t sheet_=0;
public:
    void clear(){source_.reset();sheet_=0;}
    std::unique_ptr<Bitmap> lookup(std::string_view id){
        const auto tile=std::find_if(std::begin(tiles),std::end(tiles),[&](const auto& t){return t.id==id;});
        if(tile==std::end(tiles)||tile->sheet<1||tile->sheet>sheetNames.size())return {};
        if(sheet_!=tile->sheet){
            clear();
            const auto directory=builtinDirectory();
            if(directory.empty()||!a::path_exists(directory))return {};
            const auto pinned=a::pin_chain(directory);
            const auto path=directory/sheetNames[tile->sheet-1];
            if(!a::path_exists(path))return {};
            source_.emplace(decode(read(a::read_file(path,true))));
            sheet_=tile->sheet;
        }
        return scaled(*source_,Rect(tile->x,tile->y,tile->width,tile->height));
    }
};
inline fs::path customPath(const a::Project& project,std::string_view id){
    if(!backend::custom_style_id(id))a::fail("Choose a saved custom style first");
    return project.root/L"visual-styles"/(std::wstring(id.begin(),id.end())+L".preview");
}
inline std::unique_ptr<Bitmap> custom(const fs::path& projectRoot,const std::wstring& projectId,std::string_view id){
    const a::Project project(projectRoot);
    if(project.id!=projectId)a::fail("This preview belongs to a different project");
    const auto path=customPath(project,id);
    if(!a::path_exists(path.parent_path()))return {};
    const auto pinned=a::pin_directory(path.parent_path());
    if(!a::path_exists(path))return {};
    return scaled(decode(read(a::read_file(path,true))));
}
inline void saveCustom(const fs::path& projectRoot,const std::wstring& projectId,const backend::CustomStyle& style,
                       const fs::path& source){
    const a::Project project(projectRoot);
    if(project.id!=projectId)a::fail("This preview belongs to a different project");
    selection::validate({style.id,style},library::load(projectRoot,projectId));
    const auto target=customPath(project,style.id);
    const auto pinned=a::pin_directory(target.parent_path());
    const auto sourcePath=a::local_path(source,false);
    const auto sourceParents=a::pin_chain(sourcePath.parent_path());
    const auto bytes=read(a::read_file(sourcePath,false));
    (void)scaled(decode(bytes));
    const bool replacing=a::path_exists(target);
    if(replacing)(void)scaled(decode(read(a::read_file(target,true))));
    a::Temp pending(target.parent_path());
    a::write_exact(pending.file,bytes);
    pending.promote(target,replacing);
}
inline fs::path pick(HWND owner){
    wchar_t result[32768]{};
    OPENFILENAMEW dialog{};dialog.lStructSize=sizeof(dialog);dialog.hwndOwner=owner;
    dialog.lpstrFilter=L"Preview images (*.png;*.jpg;*.jpeg)\0*.png;*.jpg;*.jpeg\0";
    dialog.lpstrFile=result;dialog.nMaxFile=DWORD(std::size(result));dialog.lpstrTitle=L"Save a custom style preview from this image";
    dialog.Flags=OFN_EXPLORER|OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_DONTADDTORECENT;
    return GetOpenFileNameW(&dialog)?fs::path(result):fs::path();
}
}
