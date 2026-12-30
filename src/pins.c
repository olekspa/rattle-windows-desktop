// Only explicit user choices are saved. Pin files contain keys, never commands.
// Keys are matched against a fresh, separately enumerated application catalog.
#include "desktop.h"

#define PIN_LIMIT 64
#define SIGNATURE 0x31504452u
typedef struct { DWORD magic, count; WCHAR keys[PIN_LIMIT][MAX_PATH]; } Pins;
static Pins pins = { SIGNATURE, 0, {{0}} };
UINT app_view;
API void desk_view(UINT value) { app_view = value % 5; }

static const WCHAR *identity(const Item *row) {
    return row->app_id[0] ? row->app_id : row->path;
}
API UINT desk_app_key(UINT index, WCHAR *buf, UINT cap, UINT *flags) {
    if (tab != 1 || index >= active->count) return 0;
    Item *row = &active->items[index];
    *flags = (row->packaged ? 1u : 0u) | (row->pinned ? 2u : 0u);
    if (row->path[0] && row->app_id[0]) *flags |= 4u;
    const WCHAR *key = identity(row);
    size_t n = wcslen(key);
    if (n >= cap) return 0;
    memcpy(buf,key,n*sizeof(*key));
    return (UINT)n;
}
API UINT desk_alias_key(UINT index, WCHAR *buf, UINT cap) {
    if (tab != 1 || index >= active->count) return 0;
    Item *row = &active->items[index];
    size_t n = wcslen(row->path);
    if (!row->app_id[0] || n >= cap) return 0;
    memcpy(buf,row->path,n*sizeof(*buf));
    return (UINT)n;
}

static int location_for_pins(WCHAR *path, BOOL create) {
    if (mode == 2) return 0; // Live probes never load or change personal pins.
    WCHAR dir[MAX_PATH];
    if (portable) {
        if (FAILED(StringCchCopyW(dir,MAX_PATH,portable_dir))) return -1;
    } else if (mode == 1) {
        DWORD n = GetModuleFileNameW(NULL,dir,MAX_PATH);
        if (!n || n>=MAX_PATH) return 0;
        WCHAR *sep = wcsrchr(dir,L'\\');
        if (!sep) return 0;
        *sep = 0;
        if (FAILED(StringCchPrintfW(path,MAX_PATH,L"%s\\sample-pins.fixture",dir)) ||
            GetFileAttributesW(path)==INVALID_FILE_ATTRIBUTES) return 0;
    } else {
        PWSTR local=NULL;
        if (FAILED(SHGetKnownFolderPath(&FOLDERID_LocalAppData,KF_FLAG_DONT_VERIFY,NULL,&local))) return -1;
        HRESULT hr = StringCchPrintfW(dir,MAX_PATH,L"%s\\Rattle Desktop",local);
        CoTaskMemFree(local);
        if (FAILED(hr)) return -1;
        if (create && !CreateDirectoryW(dir,NULL) && GetLastError()!=ERROR_ALREADY_EXISTS) return -1;
    }
    DWORD attrs = GetFileAttributesW(dir);
    if (attrs!=INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) return -1;
    return SUCCEEDED(StringCchPrintfW(path,MAX_PATH,L"%s\\pins-v1.bin",dir)) ? 1 : -1;
}
// The appearance file shares the pin directory but never the pin data.
// Probe and sample modes are deterministic and cannot change a user's choice.
static BOOL appearance_path(WCHAR *path,BOOL create) {
    if (mode || location_for_pins(path,create)!=1) return FALSE;
    WCHAR *leaf=wcsrchr(path,L'\\');
    return leaf && SUCCEEDED(StringCchCopyW(leaf+1,MAX_PATH-(size_t)(leaf+1-path),L"appearance-v1.dat"));
}
BOOL read_dark(void) {
    WCHAR path[MAX_PATH];
    if (!appearance_path(path,FALSE)) return TRUE;
    HANDLE h=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,NULL,OPEN_EXISTING,
                         FILE_FLAG_OPEN_REPARSE_POINT,NULL);
    if (h==INVALID_HANDLE_VALUE) return TRUE;
    char bytes[2]={0};
    DWORD n=0;
    BOOL light=ReadFile(h,bytes,sizeof(bytes),&n,NULL) && n==1 && bytes[0]=='L';
    CloseHandle(h);
    return !light;
}
BOOL save_dark(BOOL enabled) {
    WCHAR path[MAX_PATH],tmp[MAX_PATH];
    if (mode) return TRUE;
    if (!appearance_path(path,TRUE) ||
        FAILED(StringCchPrintfW(tmp,MAX_PATH,L"%s.%lu.tmp",path,GetCurrentProcessId()))) return FALSE;
    HANDLE h=CreateFileW(tmp,GENERIC_WRITE,0,NULL,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,NULL);
    if (h==INVALID_HANDLE_VALUE) return FALSE;
    DWORD n=0;
    BOOL ok=WriteFile(h,enabled ? "D" : "L",1,&n,NULL) && n==1;
    CloseHandle(h);
    if (ok && MoveFileExW(tmp,path,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) return TRUE;
    DeleteFileW(tmp);
    return FALSE;
}
static DWORD bytes_for(UINT count) { return (DWORD)(8 + count*MAX_PATH*sizeof(WCHAR)); }
static BOOL read_pins(const WCHAR *path, Pins *out) {
    ZeroMemory(out,sizeof(*out));
    out->magic=SIGNATURE;
    HANDLE h = CreateFileW(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,NULL,OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT,NULL);
    if (h==INVALID_HANDLE_VALUE) {
        DWORD error=GetLastError();
        return error==ERROR_FILE_NOT_FOUND || error==ERROR_PATH_NOT_FOUND;
    }
    LARGE_INTEGER size;
    DWORD read=0;
    BOOL ok = GetFileSizeEx(h,&size) && size.QuadPart>=8 && size.QuadPart<=(LONGLONG)sizeof(*out) &&
        ReadFile(h,out,(DWORD)size.QuadPart,&read,NULL) && read==size.QuadPart &&
        out->magic==SIGNATURE && out->count<=PIN_LIMIT && bytes_for(out->count)==read;
    CloseHandle(h);
    if (!ok) return FALSE;
    for (UINT i=0;i<out->count;++i)
        if (!out->keys[i][0] || out->keys[i][MAX_PATH-1]) return FALSE;
    return TRUE;
}
static BOOL save_pins(const WCHAR *path,const Pins *data) {
    WCHAR tmp[MAX_PATH];
    if (FAILED(StringCchPrintfW(tmp,MAX_PATH,L"%s.%lu.tmp",path,GetCurrentProcessId()))) return FALSE;
    HANDLE h=CreateFileW(tmp,GENERIC_WRITE,0,NULL,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,NULL);
    if (h==INVALID_HANDLE_VALUE) return FALSE;
    DWORD want=bytes_for(data->count), written=0;
    BOOL ok=WriteFile(h,data,want,&written,NULL) && written==want && FlushFileBuffers(h);
    CloseHandle(h);
    if (ok && MoveFileExW(tmp,path,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) return TRUE;
    DeleteFileW(tmp);
    return FALSE;
}
static UINT find_pin(const Pins *data,const WCHAR *key) {
    for (UINT i=0;i<data->count;++i) if (!wcscmp(key,data->keys[i])) return i;
    return data->count;
}
static void mark(Catalog *c) {
    for (UINT i=0;i<c->count;++i) c->items[i].pinned=find_pin(&pins,identity(&c->items[i])) < pins.count;
}
// Only the UI thread publishes catalogs or modifies pin flags. A refresh can
// replace every identity without changing the number of entries.
static uint64_t app_version;
API uint64_t desk_app_version(void) { return app_version; }
void load_pins(Catalog *c) {
    WCHAR path[MAX_PATH];
    int storage=location_for_pins(path,FALSE);
    if (storage) {
        Pins next;
        if (storage>0 && read_pins(path,&next)) pins=next;
        else StringCchCopyW(notice,128,L"Pins unavailable • saved file left intact");
    }
    mark(c);
    ++app_version;
}

API int desk_pin(UINT index) {
    if (mode==2 || tab!=1 || scanning || index>=active->count) return -1;
    const WCHAR *key=identity(&active->items[index]);
    if (!*key) return -1;
    WCHAR path[MAX_PATH];
    int storage=location_for_pins(path,TRUE);
    int result=-1;
    HANDLE lock=NULL;
    Pins next=pins;
    if (storage<0) goto fail;
    if (storage) {
        // Re-read under a per-user file lock to preserve other instances' pins.
        WCHAR lock_path[MAX_PATH];
        if (FAILED(StringCchPrintfW(lock_path,MAX_PATH,L"%s.lock",path))) goto fail;
        lock=CreateFileW(lock_path,GENERIC_WRITE|DELETE,0,NULL,CREATE_NEW,
                         FILE_FLAG_DELETE_ON_CLOSE|FILE_FLAG_OPEN_REPARSE_POINT,NULL);
        if (lock==INVALID_HANDLE_VALUE || !read_pins(path,&next)) goto fail;
    }
    UINT at=find_pin(&next,key);
    BOOL pin=!active->items[index].pinned;
    if (pin && at==next.count) {
        if (at==PIN_LIMIT) { StringCchCopyW(notice,128,L"64 pins • unpin an app first"); goto done; }
        StringCchCopyW(next.keys[next.count++],MAX_PATH,key);
    } else if (!pin && at<next.count) {
        --next.count;
        if (at!=next.count) memcpy(next.keys[at],next.keys[next.count],sizeof(next.keys[at]));
        ZeroMemory(next.keys[next.count],sizeof(next.keys[0]));
    }
    if (storage && !save_pins(path,&next)) goto fail;
    pins=next;
    mark(active);
    ++app_version;
    result=pin ? 1 : 0;
    goto done;
fail:
    StringCchCopyW(notice,128,L"Could not save pins • check file and retry");
done:
    if (lock && lock!=INVALID_HANDLE_VALUE) CloseHandle(lock);
    return result;
}
