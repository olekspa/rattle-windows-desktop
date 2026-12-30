// Windows shell extensions stay out of the workspace. One short-lived copy
// of the executable works on an unnamed, bounded section inherited at launch.
// The UI never waits for this process, and it cannot replace shortcut paths.
#include "desktop.h"
#define SCANNING_ID 0x31616452u
#define COMPLETE_ID 0x32616452u
typedef struct {
    DWORD tag;
    UINT count;
    BOOL partial;
    Item rows[LIMIT];
} Transfer;

void discovery_child(const WCHAR *number) {
    WCHAR *end=NULL;
    HANDLE section=(HANDLE)(UINT_PTR)wcstoull(number,&end,10);
    if (!section || end==number || *end) return;
    Transfer *t=MapViewOfFile(section,FILE_MAP_READ|FILE_MAP_WRITE,0,0,sizeof(Transfer));
    if (!t) return;
    LONG stop=0;
    if (t->tag==SCANNING_ID && t->count<=LIMIT) {
        Catalog data={t->rows,t->count,LIMIT,FALSE};
        for (UINT i=0;i<data.count;++i) {
            if (!data.items[i].path[0] || data.items[i].path[MAX_PATH-1]) goto done;
        }
        if (SUCCEEDED(CoInitializeEx(NULL,COINIT_APARTMENTTHREADED))) {
            scan_packages(&data,&stop);
            CoUninitialize();
            t->count=data.count;
            t->partial=data.partial;
            t->tag=COMPLETE_ID;
        }
    }
done:
    UnmapViewOfFile(t);
    CloseHandle(section);
}

// Only read back identities, display labels and source flags. Shortcuts
// retain the original paths from the parent, including any special arguments.
static BOOL merge_reply(Catalog *c,const Transfer *t) {
    if (t->tag!=COMPLETE_ID || t->count<c->count || t->count>LIMIT) return FALSE;
    for (UINT i=0;i<t->count;++i) {
        const Item *r=&t->rows[i];
        if (r->app_id[COUNT(r->app_id)-1]) return FALSE;
        if (i>=c->count && (!r->packaged || !*r->app_id || !*r->name ||
            r->name[TITLE-1] || r->detail[COUNT(r->detail)-1])) return FALSE;
    }
    UINT shortcuts=c->count;
    for (UINT i=0;i<t->count;++i) {
        const Item *r=&t->rows[i];
        Item *row=i<shortcuts ? &c->items[i] : append_item(c);
        if (!row) return FALSE;
        StringCchCopyW(row->app_id,COUNT(row->app_id),r->app_id);
        if (i>=shortcuts) {
            row->packaged=TRUE;
            StringCchCopyW(row->name,TITLE,r->name);
            StringCchCopyW(row->detail,COUNT(row->detail),r->detail);
        }
    }
    if (t->partial) c->partial=TRUE;
    return TRUE;
}

BOOL discover_apps(Catalog *c,LONG *stop) {
    if (c->count>LIMIT) return FALSE;
    SECURITY_ATTRIBUTES inherit={sizeof(inherit),NULL,TRUE};
    HANDLE section=CreateFileMappingW(INVALID_HANDLE_VALUE,&inherit,PAGE_READWRITE,0,sizeof(Transfer),NULL);
    if (!section) return FALSE;
    Transfer *t=MapViewOfFile(section,FILE_MAP_READ|FILE_MAP_WRITE,0,0,sizeof(Transfer));
    BOOL received=FALSE;
    if (t) {
        t->tag=SCANNING_ID; t->count=c->count;
        for (UINT i=0;i<c->count;++i) StringCchCopyW(t->rows[i].path,MAX_PATH,c->items[i].path);
        received=run_helper(section,stop,FALSE) && merge_reply(c,t);
        UnmapViewOfFile(t);
    }
    CloseHandle(section);
    return received;
}

BOOL run_helper(HANDLE section,LONG *stop,BOOL launch) {
    BOOL initialized=FALSE, ok=FALSE;
    STARTUPINFOEXW si={0};
    PROCESS_INFORMATION pi={0};
    HANDLE job=CreateJobObjectW(NULL,NULL);
    WCHAR exe[MAX_PATH], command[MAX_PATH+80];
    SIZE_T bytes=0;
    DWORD len=GetModuleFileNameW(NULL,exe,MAX_PATH);
    if (!job || !len || len>=MAX_PATH) goto done;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits={0};
    limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    // This private job owns only our launcher. Apps opened by the user
    // must outlive both the launcher and the workspace.
    if (launch) limits.BasicLimitInformation.LimitFlags|=JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK;
    if (!SetInformationJobObject(job,JobObjectExtendedLimitInformation,&limits,sizeof(limits))) goto done;
    InitializeProcThreadAttributeList(NULL,2,0,&bytes);
    si.lpAttributeList=malloc(bytes);
    if (!si.lpAttributeList || !InitializeProcThreadAttributeList(si.lpAttributeList,2,0,&bytes)) goto done;
    initialized=TRUE;
    if (!UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,&section,sizeof(section),NULL,NULL) ||
        !UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_JOB_LIST,&job,sizeof(job),NULL,NULL)) goto done;
    si.StartupInfo.cb=sizeof(si);
    if (FAILED(StringCchPrintfW(command,COUNT(command),L"\"%s\" %s %llu",exe,
               launch ? L"--app-launch" : L"--app-discovery",(UINT64)(UINT_PTR)section))) goto done;
    if (!CreateProcessW(exe,command,NULL,NULL,TRUE,CREATE_NO_WINDOW|EXTENDED_STARTUPINFO_PRESENT,
                        NULL,NULL,&si.StartupInfo,&pi)) goto done;
    ULONGLONG started=GetTickCount64();
    do {
        DWORD wait=WaitForSingleObject(pi.hProcess,50);
        if (wait==WAIT_OBJECT_0) {
            DWORD code=0;
            ok=GetExitCodeProcess(pi.hProcess,&code) && !code;
            break;
        }
        if (wait!=WAIT_TIMEOUT) break;
    } while (!InterlockedCompareExchange(stop,0,0) && GetTickCount64()-started<(launch ? 30000u : 10000u));
done:
    if (job) CloseHandle(job);
    if (pi.hThread) CloseHandle(pi.hThread);
    if (pi.hProcess) { WaitForSingleObject(pi.hProcess,100); CloseHandle(pi.hProcess); }
    if (initialized) DeleteProcThreadAttributeList(si.lpAttributeList);
    free(si.lpAttributeList);
    return ok;
}
