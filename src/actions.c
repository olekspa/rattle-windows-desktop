#include "desktop.h"

// Verify every directory on the path again before a privileged action such as
// opening a result in Explorer or creating a sibling. No UNC or device paths.
BOOL plain_parents(const WCHAR *path) {
    WCHAR part[MAX_PATH],drive[]={path[0],L':',L'\\',0};
    if (!path[0] || path[1]!=L':' || path[2]!=L'\\' || GetDriveTypeW(drive)!=DRIVE_FIXED ||
        FAILED(StringCchCopyW(part,COUNT(part),path))) return FALSE;
    WCHAR *start=part+3;
    for (WCHAR *p=start;*p;++p) {
        if (*p==L'/' || *p==L':' || *p==L'?' || *p==L'*' || *p<32) return FALSE;
        if (*p!=L'\\') continue;
        if (p==start || p[-1]==L'.' || p[-1]==L' ') return FALSE;
        *p=0;
        DWORD a=GetFileAttributesW(part);
        *p=L'\\';
        if (a==INVALID_FILE_ATTRIBUTES || !(a&FILE_ATTRIBUTE_DIRECTORY) || (a&FILE_ATTRIBUTE_REPARSE_POINT)) return FALSE;
        start=p+1;
    }
    size_t n=wcslen(path);
    return path[n-1]!=L'.' && path[n-1]!=L' ';
}

static struct {
    HANDLE worker;
    Item row;
    LONG cancel, percent;
    DWORD error;
} copy;

static DWORD CALLBACK progress(LARGE_INTEGER total,LARGE_INTEGER current,LARGE_INTEGER stream,
                               LARGE_INTEGER moved,DWORD number,DWORD reason,HANDLE src,HANDLE dest,LPVOID context) {
    (void)stream;(void)moved;(void)number;(void)reason;(void)src;(void)dest;(void)context;
    LONG percent=total.QuadPart ? (LONG)(100.0*(double)current.QuadPart/(double)total.QuadPart) : 100;
    if (InterlockedExchange(&copy.percent,percent)!=percent) PostMessageW(frame,COPY_PROGRESS,0,0);
    return InterlockedCompareExchange(&copy.cancel,0,0) ? PROGRESS_CANCEL : PROGRESS_CONTINUE;
}
static DWORD duplicate(void) {
    const WCHAR *path=copy.row.path;
    if (!plain_parents(path)) return ERROR_BAD_PATHNAME;
    const WCHAR *leaf=wcsrchr(path,L'\\')+1;
    const WCHAR *suffix=wcsrchr(leaf,L'.');
    if (!suffix || suffix==leaf) suffix=path+wcslen(path);
    WCHAR dest[MAX_PATH];
    if (FAILED(StringCchPrintfW(dest,COUNT(dest),L"%.*s - Copy%s",(int)(suffix-path),path,suffix)))
        return ERROR_FILENAME_EXCED_RANGE;
    HANDLE h=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,NULL);
    if (h==INVALID_HANDLE_VALUE) return GetLastError();
    BY_HANDLE_FILE_INFORMATION info;
    DWORD result=ERROR_FILE_INVALID;
    if (GetFileInformationByHandle(h,&info) && !(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY)) &&
        (((UINT64)info.nFileSizeHigh<<32)|info.nFileSizeLow)==copy.row.bytes &&
        (((UINT64)info.ftLastWriteTime.dwHighDateTime<<32)|info.ftLastWriteTime.dwLowDateTime)==copy.row.modified) {
        result=CopyFileExW(path,dest,progress,NULL,NULL,COPY_FILE_FAIL_IF_EXISTS) ? 0 : GetLastError();
    }
    CloseHandle(h);
    return result;
}
static DWORD WINAPI copy_loop(void *unused) {
    (void)unused;
    copy.error=duplicate();
    PostMessageW(frame,COPY_FINISHED,0,0);
    return 0;
}
API void desk_duplicate(UINT index) {
    if (mode || tab!=2 || !browsing || index>=active->count || copy.worker) return;
    Item *item=&active->items[index];
    if (!item->path[0] || (item->attrs&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))) {
        StringCchCopyW(notice,128,L"Select a local file to duplicate");
        return;
    }
    copy.row=*item;
    copy.cancel=0; copy.percent=-1;
    copy.worker=CreateThread(NULL,0,copy_loop,NULL,0,NULL);
    StringCchCopyW(notice,128,copy.worker ? L"Copying…    Esc  Cancel" : L"Cannot start copy");
}
int copy_progress(void) {
    return copy.worker ? (int)max(0,InterlockedCompareExchange(&copy.percent,0,0)) : -1;
}
BOOL copy_cancel(void) {
    if (!copy.worker) return FALSE;
    InterlockedExchange(&copy.cancel,1);
    return TRUE;
}
void stop_copy(void) {
    if (copy_cancel()) {
        WaitForSingleObject(copy.worker,INFINITE);
        CloseHandle(copy.worker);
        copy.worker=NULL;
    }
}
BOOL copy_event(BOOL done) {
    if (!copy.worker) return FALSE;
    if (!done) {
        StringCchPrintfW(notice,128,L"Copying  %ld%%    Esc  Cancel",InterlockedCompareExchange(&copy.percent,0,0));
        return FALSE;
    }
    WaitForSingleObject(copy.worker,INFINITE);
    CloseHandle(copy.worker);
    copy.worker=NULL;
    StringCchCopyW(notice,128,!copy.error ? L"Copy created" : copy.error==ERROR_REQUEST_ABORTED ? L"Copy cancelled" :
        (copy.error==ERROR_FILE_EXISTS || copy.error==ERROR_ALREADY_EXISTS) ? L"Copy already exists. No file changed." :
        L"Could not duplicate this file. Press F5 to refresh.");
    return copy.error==0;
}

// An explicit launch mode. Never modify Winlogon, terminate Explorer or loop
// on an unstable build. A regular close ends the guard immediately.
void guard_session(BOOL portable_child) {
    WCHAR path[MAX_PATH];
    DWORD len=GetModuleFileNameW(NULL,path,COUNT(path));
    if (!len || len>=COUNT(path)) return;
    for (int attempt=0;attempt<2;++attempt) {
        STARTUPINFOW start={sizeof(start)};
        PROCESS_INFORMATION child={0};
        WCHAR args[MAX_PATH+32];
        StringCchPrintfW(args,COUNT(args),L"\"%s\"%s",path,portable_child ? L" --portable" : L"");
        if (!CreateProcessW(path,args,NULL,NULL,FALSE,0,NULL,NULL,&start,&child)) return;
        CloseHandle(child.hThread);
        DWORD code=0;
        WaitForSingleObject(child.hProcess,INFINITE);
        BOOL known=GetExitCodeProcess(child.hProcess,&code);
        CloseHandle(child.hProcess);
        if (!known || !code) return;
    }
}
