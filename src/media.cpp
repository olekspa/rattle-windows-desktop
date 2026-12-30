// Windows image codecs and PDF rendering stay off the UI thread. Never run
// preview handlers, follow links or pass file names to the PDF renderer.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <roapi.h>
#include <shlobj.h>
#include <shellapi.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Data.Pdf.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Storage.Streams.h>
#include <vector>
#include <algorithm>
#include <string>
#include <memory>
#include "media.h"

extern "C" BOOL plain_parents(const WCHAR *);
namespace {
using namespace winrt;
using namespace winrt::Windows::Storage::Streams;
using namespace winrt::Windows::Graphics::Imaging;
struct Job {
    std::wstring path;
    UINT64 size,stamp,epoch;
    unsigned priority;
    HWND owner;
    COLORREF background;
    bool large() const {return priority==4;}
    bool matches(const Job &b) const {
        return size==b.size && stamp==b.stamp && epoch==b.epoch && path==b.path;
    }
};
struct Result {
    Job key;
    Media info{};
    std::vector<unsigned char> pixels;
    UINT64 age=0;
    ~Result(){if(info.icon)DestroyIcon(info.icon);}
};
constexpr size_t capacity=32*1024*1024;
std::unique_ptr<Result> cache[48],published;
UINT64 clock_tick=0,epoch=0;
SRWLOCK gate=SRWLOCK_INIT;
struct Guard {
    Guard(){AcquireSRWLockExclusive(&gate);}
    ~Guard(){ReleaseSRWLockExclusive(&gate);}
};
std::vector<Job> todo;
Job busy{};
HANDLE wake=nullptr,worker=nullptr;
bool stopping=false;
bool valid(HANDLE file,const Job &j) {
    BY_HANDLE_FILE_INFORMATION a{};
    return GetFileType(file)==FILE_TYPE_DISK && GetFileInformationByHandle(file,&a) &&
        !(a.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_OFFLINE)) &&
        (UINT64(a.nFileSizeHigh)<<32 | a.nFileSizeLow)==j.size &&
        (UINT64(a.ftLastWriteTime.dwHighDateTime)<<32 | a.ftLastWriteTime.dwLowDateTime)==j.stamp;
}
enum Type {other,image,pdf,text};
Type kind(const WCHAR *p) {
    auto ext=wcsrchr(p,L'.');
    if(!ext) return other;
    for(auto s:{L".jpg",L".jpeg",L".png",L".gif",L".bmp",L".tif",L".tiff",L".webp",L".heic"})
        if(!_wcsicmp(ext,s))return image;
    if(!_wcsicmp(ext,L".pdf"))return pdf;
    for(auto s:{L".txt",L".md",L".csv",L".log",L".json",L".ini",L".xml",L".yaml",L".rt",L".py",L".h",L".c",L".cpp",L".rs",L".js",L".css"})
        if(!_wcsicmp(ext,s))return text;
    return other;
}
void decode(Result &r) {
    auto &j=r.key;
    auto &m=r.info;
    // Reserved job type only for a catalog item, never a file-browser entry.
    // Resolve the shell icon on this worker and keep the monogram on failure.
    if(j.size==UINT64_MAX) {
        SHFILEINFOW icon{};
        if(j.stamp==1) {
            PIDLIST_ABSOLUTE id=nullptr;
            std::wstring link=L"shell:AppsFolder\\"+j.path;
            if(SUCCEEDED(SHParseDisplayName(link.c_str(),nullptr,&id,0,nullptr))) {
                SHGetFileInfoW(reinterpret_cast<LPCWSTR>(id),0,&icon,sizeof(icon),SHGFI_PIDL|SHGFI_ICON|SHGFI_LARGEICON);
                CoTaskMemFree(id);
            }
        } else if(plain_parents(j.path.c_str())) {
            DWORD attr=GetFileAttributesW(j.path.c_str());
            if(attr!=INVALID_FILE_ATTRIBUTES && !(attr&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY)))
                SHGetFileInfoW(j.path.c_str(),0,&icon,sizeof(icon),SHGFI_ICON|SHGFI_LARGEICON);
        }
        m.icon=icon.hIcon;
        return;
    }
    auto type=kind(j.path.c_str());
    if(type==other || !j.size || (type!=text && j.size>32*1024*1024) || !plain_parents(j.path.c_str())) return;
    handle f{CreateFileW(j.path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr)};
    if(!f || !valid(f.get(),j))return;
    DWORD n=static_cast<DWORD>(type==text?std::min<UINT64>(j.size,3072):j.size);
    std::vector<uint8_t> bytes(n);
    DWORD got=0;
    if(!ReadFile(f.get(),bytes.data(),n,&got,nullptr) || got!=n || !valid(f.get(),j))return;
    f.close();
    if(type==text) {
        if(n>=2 && bytes[0]==255 && bytes[1]==254) {
            memcpy(m.text,bytes.data()+2,std::min<size_t>((n-2)&~1u,sizeof(m.text)-2));
        } else {
            int skip=n>=3 && bytes[0]==239 && bytes[1]==187 && bytes[2]==191 ? 3 : 0;
            WCHAR decoded[3073]{};
            int total=MultiByteToWideChar(CP_UTF8,0,reinterpret_cast<char *>(bytes.data())+skip,
                                           int(n)-skip,decoded,3072);
            if(total>0)memcpy(m.text,decoded,std::min<size_t>(total,1099)*sizeof(WCHAR));
        }
        return;
    }
    InMemoryRandomAccessStream stream;
    DataWriter writer{stream};
    writer.WriteBytes(bytes);
    writer.StoreAsync().get();
    writer.DetachStream();
    stream.Seek(0);
    const uint32_t edge=j.large()?1400:480;
    if(type==pdf) {
        auto doc=winrt::Windows::Data::Pdf::PdfDocument::LoadFromStreamAsync(stream).get();
        m.pages=doc.PageCount();
        if(!m.pages)return;
        auto page=doc.GetPage(0);
        auto size=page.Size();
        if(!(size.Width>0 && size.Height>0 && size.Width<100000 && size.Height<100000))return;
        auto scale=edge/std::max(size.Width,size.Height);
        winrt::Windows::Data::Pdf::PdfPageRenderOptions options;
        options.DestinationWidth(std::max(1u,uint32_t(scale*size.Width)));
        options.DestinationHeight(std::max(1u,uint32_t(scale*size.Height)));
        InMemoryRandomAccessStream bitmap;
        page.RenderToStreamAsync(bitmap,options).get();
        page.Close();
        stream=bitmap;
        stream.Seek(0);
    }
    auto decoder=BitmapDecoder::CreateAsync(stream).get();
    auto w=decoder.PixelWidth(),h=decoder.PixelHeight();
    if(!w || !h || w>32768 || h>32768 || uint64_t(w)*h>64000000)return;
    double ratio=std::min(1.,double(edge)/std::max(w,h));
    BitmapTransform transform;
    transform.ScaledWidth(std::max(1u,uint32_t(w*ratio)));
    transform.ScaledHeight(std::max(1u,uint32_t(h*ratio)));
    transform.InterpolationMode(BitmapInterpolationMode::Fant);
    auto bitmap=decoder.GetSoftwareBitmapAsync(BitmapPixelFormat::Bgra8,BitmapAlphaMode::Premultiplied,
        transform,ExifOrientationMode::RespectExifOrientation,ColorManagementMode::ColorManageToSRgb).get();
    m.width=bitmap.PixelWidth(); m.height=bitmap.PixelHeight();
    if(!m.width || !m.height || m.width>edge || m.height>edge)return;
    Buffer data(m.width*m.height*4);
    bitmap.CopyToBuffer(data);
    if(data.Length()!=m.width*m.height*4)return;
    r.pixels.assign(data.data(),data.data()+data.Length());
    // The GDI destination is opaque. Composite premultiplied pixels on the
    // worker so transparent artwork matches the current preview surface.
    for(size_t i=0;i<r.pixels.size();i+=4) {
        unsigned free_alpha=255-r.pixels[i+3];
        if(!free_alpha)continue;
        r.pixels[i]+=static_cast<unsigned char>((GetBValue(j.background)*free_alpha+127)/255);
        r.pixels[i+1]+=static_cast<unsigned char>((GetGValue(j.background)*free_alpha+127)/255);
        r.pixels[i+2]+=static_cast<unsigned char>((GetRValue(j.background)*free_alpha+127)/255);
        r.pixels[i+3]=255;
    }
    m.source_width=decoder.OrientedPixelWidth();m.source_height=decoder.OrientedPixelHeight();
    m.pixels=r.pixels.data();
}
DWORD WINAPI run(void *) {
    if(FAILED(RoInitialize(RO_INIT_MULTITHREADED)))return 1;
    for(;;) {
        WaitForSingleObject(wake,INFINITE);
        std::unique_ptr<Result> result;
        {
            Guard lock;
            if(stopping)break;
            if(todo.empty() || published)continue;
            auto next=std::max_element(todo.begin(),todo.end(),[](auto &a,auto &b){return a.priority<b.priority;});
            busy=std::move(*next);
            todo.erase(next);
            result=std::make_unique<Result>();
            result->key=busy;
        }
        try {decode(*result);} catch(...) {result->info=Media{};result->pixels.clear();}
        {
            Guard lock;
            if(stopping)break;
            published=std::move(result);
            if(!PostMessageW(busy.owner,MEDIA_READY,0,0)){published.reset();SetEvent(wake);}
            busy=Job{};
        }
    }
    RoUninitialize();
    return 0;
}
}
extern "C" const Media *media_get(HWND owner,const WCHAR *path,UINT64 size,UINT64 stamp,unsigned priority,COLORREF background) {
    if(!path[0] || (size!=UINT64_MAX && kind(path)==other))return nullptr;
    Job j{path,size,stamp,epoch,priority,owner,background};
    const Media *fallback=nullptr;
    for(auto &item:cache)if(item && item->key.matches(j)) {
        item->age=++clock_tick;
        if(item->key.large() || !j.large())return &item->info;
        fallback=&item->info;
    }
    Guard lock;
    if(stopping)return fallback;
    if(!worker) {
        wake=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        if(wake)worker=CreateThread(nullptr,0,run,nullptr,0,nullptr);
        if(!worker){if(wake)CloseHandle(wake);wake=nullptr;return fallback;}
    }
    if((j.matches(busy) && (busy.large() || !j.large())) ||
       (published && j.matches(published->key) && (published->key.large() || !j.large())))return fallback;
    for(auto &queued:todo)if(queued.matches(j)){queued.priority=std::max(priority,queued.priority);return fallback;}
    if(todo.size()>=32){
        auto low=std::min_element(todo.begin(),todo.end(),[](auto &a,auto &b){return a.priority<b.priority;});
        if(low->priority>=priority)return fallback;
        todo.erase(low);
    }
    todo.push_back(std::move(j));
    SetEvent(wake);
    return fallback;
}
extern "C" void media_reset(BOOL clear) {
    Guard lock;
    todo.clear();
    if(clear){++epoch;for(auto &item:cache)item.reset();}
}
extern "C" void media_receive() {
    Guard lock;
    if(!published)return;
    if(published->key.epoch==epoch) {
        size_t total=published->pixels.size();
        for(auto &item:cache) {
            if(item && item->key.matches(published->key))item.reset();
            if(item)total+=item->pixels.size();
        }
        while(total>capacity) {
            auto oldest=std::min_element(std::begin(cache),std::end(cache),[](auto &a,auto &b){
                return a && (!b || a->age<b->age);
            });
            if(!*oldest)break;
            total-=(*oldest)->pixels.size();
            oldest->reset();
        }
        auto slot=std::min_element(std::begin(cache),std::end(cache),[](auto &a,auto &b){
            return !a ? bool(b) : b && a->age<b->age;
        });
        published->age=++clock_tick;
        *slot=std::move(published);
    } else published.reset();
    SetEvent(wake);
}
extern "C" void media_stop() {
    if(!worker)return;
    {Guard lock; stopping=true;SetEvent(wake);}
    if(WaitForSingleObject(worker,2000)==WAIT_OBJECT_0)CloseHandle(wake);
    CloseHandle(worker);
}
