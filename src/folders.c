// Pipe framing adapted from Neon's desktop-folders/src/pipe_host.c.
// One worker owns both ends of the protocol. The UI never reads or writes a pipe.
#include "desktop.h"
static HANDLE g_stdin_w, g_stdout_r, process, lifetime;
static int write_exact(HANDLE h, const uint8_t *buf, uint32_t len) {
    uint32_t off = 0;
    while (off < len) {
        DWORD wrote = 0;
        if (!WriteFile(h, buf + off, len - off, &wrote, NULL) || wrote == 0) {
            return 0;
        }
        off += wrote;
    }
    return 1;
}

static int read_exact(HANDLE h, uint8_t *buf, uint32_t len) {
    uint32_t off = 0;
    while (off < len) {
        DWORD got = 0;
        if (!ReadFile(h, buf + off, len - off, &got, NULL) || got == 0) {
            return 0;
        }
        off += got;
    }
    return 1;
}

static int32_t folder_pipe_send(uint8_t op, uint32_t x, uint32_t y, const uint8_t *extra, uint32_t extra_len) {
    if (!g_stdin_w) return 0;
    if (extra_len > 262135u) return 0;
    uint32_t body_len = 9u + extra_len;
    uint8_t hdr[13];
    memcpy(hdr + 0, &body_len, 4);
    hdr[4] = op;
    memcpy(hdr + 5, &x, 4);
    memcpy(hdr + 9, &y, 4);
    if (!write_exact(g_stdin_w, hdr, 13)) return 0;
    if (extra_len > 0 && extra != NULL) {
        if (!write_exact(g_stdin_w, extra, extra_len)) return 0;
    }
    return 1;
}

static int32_t folder_pipe_recv(uint64_t *header11, uint8_t *payload, uint32_t payload_cap, uint32_t *out_len) {
    if (!g_stdout_r || !header11 || !out_len) return 0;
    uint8_t raw[88];
    if (!read_exact(g_stdout_r, raw, 88)) return 0;
    memcpy(header11, raw, 88);
    uint64_t plen = header11[3];
    if (plen > (uint64_t)payload_cap) {
        // This instance is discarded. Never wait for an impossible payload to finish.
        *out_len = 0;
        return -2;
    }
    uint32_t want = (uint32_t)plen;
    if (want > 0) {
        if (!payload || !read_exact(g_stdout_r, payload, want)) return 0;
    }
    *out_len = want;
    return 1;
}

#define PAYLOAD (64 * 1024)
typedef struct {
    uint64_t generation;
    UINT skip, scope, units;
    BOOL force;
    WCHAR path[MAX_PATH], query[260], anchor[MAX_PATH];
} Request;
typedef struct { uint64_t generation; DWORD error; BOOL partial; uint32_t length; UINT total, skip; BYTE data[PAYLOAD]; } Reply;
static SRWLOCK lock = SRWLOCK_INIT;
static Request last;
static Reply published;
static HANDLE wake, reader;
static BOOL stop, expired, reset_child;
static WCHAR exe[MAX_PATH];
BOOL browsing;
WCHAR location[128],current_path[MAX_PATH];

static void close_backend(void) {
    AcquireSRWLockExclusive(&lock);
    HANDLE job = lifetime;
    lifetime = NULL;
    ReleaseSRWLockExclusive(&lock);
    if (g_stdin_w) CloseHandle(g_stdin_w);
    if (g_stdout_r) CloseHandle(g_stdout_r);
    // Allow a normal EOF exit, then retire only the private job before waiting.
    if (process) WaitForSingleObject(process, 30);
    if (job) CloseHandle(job);
    if (process) { WaitForSingleObject(process, 100); CloseHandle(process); }
    g_stdin_w = g_stdout_r = process = NULL;
}
static BOOL start_backend(void) {
    SECURITY_ATTRIBUTES sa = {sizeof(sa), NULL, TRUE};
    HANDLE in = NULL, out = NULL, err = NULL, job = NULL;
    STARTUPINFOEXW si = {0};
    PROCESS_INFORMATION pi = {0};
    SIZE_T bytes = 0;
    BOOL initialized = FALSE;
    if (!CreatePipe(&in,&g_stdin_w,&sa,0) || !CreatePipe(&g_stdout_r,&out,&sa,0) ||
        !SetHandleInformation(g_stdin_w,HANDLE_FLAG_INHERIT,0) || !SetHandleInformation(g_stdout_r,HANDLE_FLAG_INHERIT,0))
        goto done;
    err = CreateFileW(L"NUL",GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,NULL);
    if (err == INVALID_HANDLE_VALUE) goto done;
    HANDLE allow[] = {in, out, err};
    // The backend is ours. It may never outlive the desktop, even if the UI crashes.
    job = CreateJobObjectW(NULL,NULL);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION policy = {0};
    policy.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!job || !SetInformationJobObject(job,JobObjectExtendedLimitInformation,&policy,sizeof(policy))) goto done;
    InitializeProcThreadAttributeList(NULL,2,0,&bytes);
    si.lpAttributeList = malloc(bytes);
    if (!si.lpAttributeList || !InitializeProcThreadAttributeList(si.lpAttributeList,2,0,&bytes)) goto done;
    initialized = TRUE;
    if (!UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,allow,sizeof(allow),NULL,NULL)) goto done;
    if (!UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_JOB_LIST,&job,sizeof(job),NULL,NULL)) goto done;
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = in; si.StartupInfo.hStdOutput = out; si.StartupInfo.hStdError = err;
    if (!CreateProcessW(exe,NULL,NULL,NULL,TRUE,CREATE_NO_WINDOW|EXTENDED_STARTUPINFO_PRESENT,
        NULL,NULL,&si.StartupInfo,&pi)) goto done;
    CloseHandle(pi.hThread);
    AcquireSRWLockExclusive(&lock);
    // If shutdown raced CreateProcess, do not start a blocking handshake.
    if (!stop && !expired) {
        process = pi.hProcess;
        lifetime = job;
        job = NULL;
    } else CloseHandle(pi.hProcess);
    ReleaseSRWLockExclusive(&lock);
done:
    if (job) CloseHandle(job);
    if (initialized) DeleteProcThreadAttributeList(si.lpAttributeList);
    free(si.lpAttributeList);
    if (in) CloseHandle(in);
    if (out) CloseHandle(out);
    if (err && err != INVALID_HANDLE_VALUE) CloseHandle(err);
    uint64_t h[11];
    uint32_t settings[] = {30000,65536}, size = 0;
    if (!process || !folder_pipe_send(5,8*1024*1024,4,(const BYTE *)settings,sizeof(settings)) ||
        folder_pipe_recv(h,NULL,0,&size)!=1 || h[0]!=0 || h[9]!=0) { close_backend(); return FALSE; }
    return TRUE;
}
static DWORD read_page(Request *r, Reply *answer) {
    WCHAR drive[] = {r->path[0], L':', L'\\', 0};
    if (r->path[1] != L':' || r->path[2] != L'\\' || GetDriveTypeW(drive) != DRIVE_FIXED) return ERROR_BAD_PATHNAME;
    if (!plain_parents(r->path)) return ERROR_BAD_PATHNAME;
    DWORD attrs = GetFileAttributesW(r->path);
    if (attrs == INVALID_FILE_ATTRIBUTES) return GetLastError();
    if (!(attrs & FILE_ATTRIBUTE_DIRECTORY) || (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) return ERROR_DIRECTORY;
    char body[2 + MAX_PATH*12];
    body[0] = (char)r->scope;
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, r->path, -1, body+1, MAX_PATH*4, NULL, NULL);
    if (!n) return ERROR_NO_UNICODE_TRANSLATION;
    int q = 0;
    if (r->units) {
        q = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, r->query, (int)r->units,
                                body+1+n, MAX_PATH*4, NULL, NULL);
        if (!q) return ERROR_NO_UNICODE_TRANSLATION;
    }
    BOOL anchored=r->anchor[0]!=0;
    if (anchored) {
        body[0]=(char)(r->scope|128);
        body[1+n+q++]=0;
        int bytes=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,r->anchor,-1,body+1+n+q,MAX_PATH*4,NULL,NULL);
        if (!bytes) return ERROR_NO_UNICODE_TRANSLATION;
        q+=bytes-1;
    }
    BOOL filtered = q || r->scope;
    BOOL indexed = r->scope >= 4 || anchored || (r->units>1 && r->query[0]==L'=');
    BYTE op = (BYTE)((indexed ? 12 : filtered ? 10 : 0) + r->force);
    if (!process && !start_backend()) return ERROR_OPEN_FAILED;
    uint64_t h[11];
    if (!folder_pipe_send(op,r->skip,64,(const BYTE *)body + (filtered ? 0 : 1),
                          filtered ? (UINT)(1+n+q) : (UINT)n-1) ||
        folder_pipe_recv(h,answer->data,PAYLOAD,&answer->length)!=1) {
        close_backend(); return ERROR_BROKEN_PIPE;
    }
    if (h[0] == 12 && h[9] && h[9] <= MAXDWORD) return (DWORD)h[9];
    if (h[0] < 1 || h[0] > 11 || h[1] > UINT_MAX || h[9]) {
        close_backend();
        return ERROR_INVALID_DATA;
    }
    answer->skip=r->skip;
    if (anchored) {
        if (h[2]<2 || h[2]>500003) {close_backend();return ERROR_INVALID_DATA;}
        answer->skip=(UINT)(h[2]/2-1);
        if (answer->skip%64 || (answer->skip && answer->skip>=h[1])) {close_backend();return ERROR_INVALID_DATA;}
        h[2]&=1;
    }
    if (indexed && (h[0]>3 || h[2]>1)) { close_backend(); return ERROR_INVALID_DATA; }
    answer->partial = indexed && h[2]!=0;
    answer->total = (UINT)h[1];
    return 0;
}
// The timer owns no pipe. It can only stop the private job for this read.
static void CALLBACK deadline(PTP_CALLBACK_INSTANCE instance, void *context, PTP_TIMER timer) {
    (void)instance; (void)context; (void)timer;
    AcquireSRWLockExclusive(&lock);
    expired = TRUE;
    if (lifetime) TerminateJobObject(lifetime, ERROR_TIMEOUT);
    ReleaseSRWLockExclusive(&lock);
}
static DWORD WINAPI page_loop(void *unused) {
    (void)unused;
    PTP_TIMER timer = CreateThreadpoolTimer(deadline,NULL,NULL);
    for (;;) {
        DWORD state = WaitForSingleObject(wake, process ? 15000 : INFINITE);
        if (state == WAIT_TIMEOUT) { close_backend(); continue; }
        if (state != WAIT_OBJECT_0) break;
        AcquireSRWLockExclusive(&lock);
        Request request = last;
        BOOL closing = stop;
        BOOL discard = reset_child;
        reset_child = FALSE;
        expired = FALSE;
        ResetEvent(wake);
        ReleaseSRWLockExclusive(&lock);
        if (closing) break;
        if (discard) close_backend();
        if (!request.generation) continue;
        Reply reply = {0};
        reply.generation = request.generation;
        if (!timer) reply.error = ERROR_NOT_ENOUGH_MEMORY;
        else {
            LARGE_INTEGER delay;
            delay.QuadPart = -100000000LL; // 10 s in relative 100 ns units
            FILETIME due = {delay.LowPart, (DWORD)delay.HighPart};
            SetThreadpoolTimer(timer,&due,0,0);
            reply.error = read_page(&request,&reply);
            SetThreadpoolTimer(timer,NULL,0,0);
            WaitForThreadpoolTimerCallbacks(timer,TRUE);
            if (expired) { close_backend(); reply.error = ERROR_TIMEOUT; }
        }
        AcquireSRWLockExclusive(&lock);
        if (!stop && last.generation == request.generation) {
            published = reply;
            PostMessageW(frame,FOLDER_READY,0,0);
        }
        ReleaseSRWLockExclusive(&lock);
    }
    if (timer) CloseThreadpoolTimer(timer);
    close_backend();
    return 0;
}
API int desk_request(uint64_t id, const WCHAR *path, UINT len, UINT skip, UINT force,
                     const WCHAR *query, UINT units, UINT scope, const WCHAR *anchor, UINT anchor_len) {
    if (anchor_len>=MAX_PATH || mode == 2 || !id || len < 3 || len >= MAX_PATH || units > COUNT(last.query) || scope > 63 || (scope & 3)==3) return 0;
    if (!reader) {
        DWORD n = GetModuleFileNameW(NULL,exe,MAX_PATH);
        if (!n || n>=MAX_PATH) return 0;
        WCHAR *base = wcsrchr(exe,L'\\');
        if (!base || FAILED(StringCchCopyW(base+1,MAX_PATH-(size_t)(base+1-exe),L"folder_backend.exe"))) return 0;
        wake = CreateEventW(NULL,TRUE,FALSE,NULL);
        if (!wake) return 0;
        reader = CreateThread(NULL,0,page_loop,NULL,0,NULL);
        if (!reader) { CloseHandle(wake); return 0; }
    }
    AcquireSRWLockExclusive(&lock);
    last.generation = id; last.skip = skip; last.force = force != 0;
    last.scope = scope; last.units = units;
    if (anchor_len) memcpy(last.anchor,anchor,anchor_len*sizeof(WCHAR));
    last.anchor[anchor_len]=0;
    if (units) memcpy(last.query,query,units*sizeof(WCHAR));
    memcpy(last.path,path,len*sizeof(WCHAR)); last.path[len] = 0;
    StringCchCopyW(current_path,MAX_PATH,last.path);
    const WCHAR *name = wcsrchr(last.path,L'\\');
    StringCchCopyW(location, COUNT(location), name && name[1] ? name+1 : last.path);
    SetEvent(wake);
    ReleaseSRWLockExclusive(&lock);
    return 1;
}
API int desk_take(uint64_t id, BYTE *dst, UINT capacity, UINT *len, UINT *total, UINT *skip) {
    int result = 0;
    AcquireSRWLockExclusive(&lock);
    if (id && published.generation == id) {
        result = published.error || published.length > capacity ? -1 : published.partial ? 2 : 1;
        if (result > 0) {
            *len = published.length; *total = published.total; *skip=published.skip;
            memcpy(dst,published.data,*len);
        }
        published.generation = 0;
    }
    ReleaseSRWLockExclusive(&lock);
    return result;
}
// The Rattle decoder found an invalid row in an otherwise complete frame.
// Only the worker may close pipes. Preserve a subsequent retry racing the wake.
API void desk_reject(uint64_t id) {
    AcquireSRWLockExclusive(&lock);
    if (id && id == last.generation && !stop) {
        reset_child = TRUE;
        last.generation = 0;
        SetEvent(wake);
    }
    ReleaseSRWLockExclusive(&lock);
}
void stop_pages(void) {
    if (!reader) return;
    AcquireSRWLockExclusive(&lock);
    stop = TRUE;
    if (lifetime) TerminateJobObject(lifetime, ERROR_CANCELLED);
    SetEvent(wake);
    ReleaseSRWLockExclusive(&lock);
    if (WaitForSingleObject(reader,100)==WAIT_TIMEOUT) CancelSynchronousIo(reader);
    if (WaitForSingleObject(reader,1800)==WAIT_OBJECT_0) CloseHandle(wake);
    CloseHandle(reader);
}
