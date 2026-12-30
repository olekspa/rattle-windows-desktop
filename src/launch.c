// One immutable request per explicit launch. A shell verb may invoke an
// extension or wait for another process, so it never runs on the UI thread.
#include "desktop.h"

typedef struct {
    Item item;
    HWND target;
    BOOL ok;
    DWORD error;
    LONG done;
} Launch;
static Launch request;
static HANDLE worker;
static BOOL stay_open;
static ULONGLONG last_success;
static LONG stopping;
#define LAUNCH_REQUEST 0x4C415531u
#define LAUNCH_REPLY 0x4C415532u
typedef struct {
    DWORD tag;
    HWND parent;
    WCHAR key[MAX_PATH];
    BOOL packaged,ok;
    DWORD error;
} Message;

void launch_child(const WCHAR *number) {
    WCHAR *end=NULL;
    HANDLE section=(HANDLE)(UINT_PTR)wcstoull(number,&end,10);
    if (!section || end==number || *end || !SetHandleInformation(section,HANDLE_FLAG_INHERIT,0)) return;
    Message *shared=MapViewOfFile(section,FILE_MAP_READ|FILE_MAP_WRITE,0,0,sizeof(Message));
    CloseHandle(section);
    if (!shared) return;
    Message m=*shared;
    if (m.tag!=LAUNCH_REQUEST || !*m.key || m.key[MAX_PATH-1] || !IsWindow(m.parent)) goto done;
    if (!m.packaged) {
        size_t n=wcslen(m.key);
        if (n<=4 || m.key[1]!=L':' || m.key[2]!=L'\\' || _wcsicmp(m.key+n-4,L".lnk")) goto done;
    }
    HRESULT hr=CoInitializeEx(NULL,COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(hr)) {
        if (m.packaged) {
            m.ok=activate_package(m.key);
        } else {
            DWORD attr=GetFileAttributesW(m.key);
            if (attr==INVALID_FILE_ATTRIBUTES) m.error=GetLastError();
            else if (!(attr & (FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))) {
                // Keep the link intact. Windows owns quoting, its working
                // directory, arguments, target selection and security prompts.
                SHELLEXECUTEINFOW info={sizeof(info)};
                info.hwnd=m.parent;
                info.lpVerb=L"open";
                info.lpFile=m.key;
                info.nShow=SW_SHOWNORMAL;
                info.fMask=SEE_MASK_NOASYNC|SEE_MASK_FLAG_NO_UI;
                m.ok=ShellExecuteExW(&info);
                if (!m.ok) m.error=GetLastError();
            }
        }
        CoUninitialize();
    }
    shared->ok=m.ok;
    shared->error=m.error;
    shared->tag=LAUNCH_REPLY;
done:
    UnmapViewOfFile(shared);
}

static DWORD WINAPI dispatch(void *param) {
    Launch *r=param;
    SECURITY_ATTRIBUTES inherit={sizeof(inherit),NULL,TRUE};
    HANDLE section=CreateFileMappingW(INVALID_HANDLE_VALUE,&inherit,PAGE_READWRITE,0,sizeof(Message),NULL);
    if (section) {
        Message *m=MapViewOfFile(section,FILE_MAP_READ|FILE_MAP_WRITE,0,0,sizeof(Message));
        if (m) {
            m->tag=LAUNCH_REQUEST;
            m->parent=r->target;
            m->packaged=r->item.packaged;
            if (SUCCEEDED(StringCchCopyW(m->key,MAX_PATH,m->packaged ? r->item.app_id : r->item.path)) &&
                run_helper(section,&stopping,TRUE) && m->tag==LAUNCH_REPLY) {
                r->ok=m->ok;
                r->error=m->error;
            } else r->error=ERROR_TIMEOUT;
            UnmapViewOfFile(m);
        }
        CloseHandle(section);
    }
    HWND target=r->target;
    InterlockedExchange(&r->done,1);
    PostMessageW(target,LAUNCH_READY,0,0);
    return 0;
}

void start_launch(const Item *row,BOOL stay) {
    if (mode || tab!=1) return;
    if (worker) {
        StringCchCopyW(notice,128,L"Waiting for Windows to finish launching");
        return;
    }
    if (last_success && GetTickCount64()-last_success<700 &&
        row->packaged==request.item.packaged &&
        !wcscmp(row->packaged ? row->app_id : row->path,
                row->packaged ? request.item.app_id : request.item.path)) {
        StringCchCopyW(notice,128,L"Launch already requested");
        return;
    }
    last_success=0;
    ZeroMemory(&request,sizeof(request));
    request.item=*row;
    request.target=frame;
    stay_open=stay;
    worker=CreateThread(NULL,0,dispatch,&request,0,NULL);
    StringCchCopyW(notice,128,worker ? L"Launching…" : L"Could not start launch worker");
}

void keep_workspace(void) { if (worker) stay_open=TRUE; }

void launch_finished(void) {
    if (!worker || !InterlockedCompareExchange(&request.done,0,0)) return;
    CloseHandle(worker);
    worker=NULL;
    if (request.ok) { last_success=GetTickCount64(); record_recent(&request.item); }
    if (tab!=1 || strip) return;
    if (request.ok) {
        StringCchCopyW(notice,128,L"Launch requested");
        if (!stay_open) ShowWindow(frame,SW_SHOWMINNOACTIVE);
    } else if (request.error==ERROR_FILE_NOT_FOUND || request.error==ERROR_PATH_NOT_FOUND) {
        StringCchCopyW(notice,128,L"Shortcut missing • F5 to refresh");
    } else if (request.error==ERROR_CANCELLED) {
        StringCchCopyW(notice,128,L"Launch cancelled");
    } else if (request.error==ERROR_TIMEOUT) {
        StringCchCopyW(notice,128,L"Launch unconfirmed • check before retrying");
    } else if (request.error) {
        StringCchPrintfW(notice,128,L"Launch failed • Windows error %lu • F5 to refresh",request.error);
    } else StringCchCopyW(notice,128,L"Launch failed • F5 to refresh");
    InvalidateRect(frame,NULL,FALSE);
}

void stop_launch(void) {
    InterlockedExchange(&stopping,1);
    if (worker) { WaitForSingleObject(worker,250); CloseHandle(worker); worker=NULL; }
}
