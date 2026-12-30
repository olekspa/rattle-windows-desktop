// Thin C17 Win32 anonymous-pipe transport DLL for the Phase 9 directory backend.
// Holds zero folder-browser state; provides BOTH:
//   - Non-blocking UI integration: background reader thread + manual-reset wait HANDLE
//     (`folder_pipe_wait_handle()` for MsgWaitForMultipleObjects) + optional `PostMessageW`
//     notification (`folder_pipe_set_notify(hwnd, msg)`) + `folder_pipe_try_recv(...)`.
//   - Blocking headless recv (`folder_pipe_recv(...)`) backed by the same bounded queue.
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define API __declspec(dllexport)
#define QUEUE_CAP 64u
#define MAX_PAYLOAD (256u * 1024u)

typedef struct {
    uint64_t hdr[11];
    uint8_t *data;
    uint32_t len;
    int32_t  status; // 1 = ok, -2 = oversized
} Frame;

static HANDLE g_proc = NULL;
static HANDLE g_stdin_w = NULL;
static HANDLE g_stdout_r = NULL;
static HANDLE g_reader_thr = NULL;
static HANDLE g_ready_evt = NULL;  // manual-reset: signaled whenever queue non-empty or EOF
static DWORD  g_child_pid = 0;

static CRITICAL_SECTION g_lock;
static CONDITION_VARIABLE g_not_full;
static CONDITION_VARIABLE g_not_empty;
static int g_sync_init = 0;

static Frame    g_queue[QUEUE_CAP];
static uint32_t g_head = 0;
static uint32_t g_tail = 0;
static uint32_t g_count = 0;
static int      g_eof = 0;
static HWND     g_notify_hwnd = NULL;
static UINT     g_notify_msg = 0;

static void ensure_sync(void) {
    if (!g_sync_init) {
        InitializeCriticalSection(&g_lock);
        InitializeConditionVariable(&g_not_full);
        InitializeConditionVariable(&g_not_empty);
        g_sync_init = 1;
    }
}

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

static DWORD WINAPI reader_main(LPVOID param) {
    (void)param;
    for (;;) {
        uint8_t raw[88];
        if (!read_exact(g_stdout_r, raw, 88)) {
            break;
        }
        Frame fr;
        ZeroMemory(&fr, sizeof(fr));
        memcpy(fr.hdr, raw, 88);
        uint64_t plen = fr.hdr[3];
        if (plen > (uint64_t)MAX_PAYLOAD) {
            uint8_t sink[1024];
            uint64_t rem = plen;
            int ok = 1;
            while (rem > 0) {
                uint32_t chunk = rem > sizeof(sink) ? (uint32_t)sizeof(sink) : (uint32_t)rem;
                if (!read_exact(g_stdout_r, sink, chunk)) { ok = 0; break; }
                rem -= chunk;
            }
            if (!ok) break;
            fr.status = -2;
        } else {
            uint32_t want = (uint32_t)plen;
            if (want > 0) {
                fr.data = (uint8_t *)malloc(want);
                if (!fr.data || !read_exact(g_stdout_r, fr.data, want)) {
                    free(fr.data);
                    break;
                }
            }
            fr.len = want;
            fr.status = 1;
        }

        HWND notify_h = NULL;
        UINT notify_m = 0;
        EnterCriticalSection(&g_lock);
        while (g_count == QUEUE_CAP && !g_eof) {
            SleepConditionVariableCS(&g_not_full, &g_lock, INFINITE);
        }
        if (g_eof) {
            LeaveCriticalSection(&g_lock);
            free(fr.data);
            break;
        }
        g_queue[g_tail] = fr;
        g_tail = (g_tail + 1u) % QUEUE_CAP;
        g_count += 1u;
        if (g_ready_evt) SetEvent(g_ready_evt);
        notify_h = g_notify_hwnd;
        notify_m = g_notify_msg;
        WakeConditionVariable(&g_not_empty);
        LeaveCriticalSection(&g_lock);

        if (notify_h && notify_m) {
            PostMessageW(notify_h, notify_m, 0, 0);
        }
    }

    HWND notify_h = NULL;
    UINT notify_m = 0;
    EnterCriticalSection(&g_lock);
    g_eof = 1;
    if (g_ready_evt) SetEvent(g_ready_evt);
    notify_h = g_notify_hwnd;
    notify_m = g_notify_msg;
    WakeAllConditionVariable(&g_not_empty);
    LeaveCriticalSection(&g_lock);
    if (notify_h && notify_m) {
        PostMessageW(notify_h, notify_m, 0, 1);
    }
    return 0;
}

API void folder_pipe_set_notify(void *hwnd, uint32_t msg) {
    ensure_sync();
    EnterCriticalSection(&g_lock);
    g_notify_hwnd = (HWND)hwnd;
    g_notify_msg = (UINT)msg;
    LeaveCriticalSection(&g_lock);
}

API void *folder_pipe_wait_handle(void) {
    return (void *)g_ready_evt;
}

API int32_t folder_pipe_send(uint8_t op, uint32_t x, uint32_t y, const uint8_t *extra, uint32_t extra_len) {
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

static int32_t pop_frame(int block, uint64_t *header11, uint8_t *payload, uint32_t payload_cap, uint32_t *out_len) {
    if (!g_sync_init || !header11 || !out_len) return -1;
    EnterCriticalSection(&g_lock);
    while (g_count == 0 && !g_eof) {
        if (!block) {
            LeaveCriticalSection(&g_lock);
            *out_len = 0;
            return 0;
        }
        SleepConditionVariableCS(&g_not_empty, &g_lock, INFINITE);
    }
    if (g_count == 0) {
        LeaveCriticalSection(&g_lock);
        *out_len = 0;
        return -1;
    }
    Frame fr = g_queue[g_head];
    g_head = (g_head + 1u) % QUEUE_CAP;
    g_count -= 1u;
    if (g_count == 0 && !g_eof && g_ready_evt) {
        ResetEvent(g_ready_evt);
    }
    WakeConditionVariable(&g_not_full);
    LeaveCriticalSection(&g_lock);

    memcpy(header11, fr.hdr, 88);
    if (fr.status != 1 || fr.len > payload_cap) {
        free(fr.data);
        *out_len = 0;
        return -2;
    }
    if (fr.len > 0 && payload) {
        memcpy(payload, fr.data, fr.len);
    }
    *out_len = fr.len;
    free(fr.data);
    return 1;
}

// Non-blocking drain for UI threads: returns 1 (got frame), 0 (queue empty), -1 (EOF), -2 (buf too small).
API int32_t folder_pipe_try_recv(uint64_t *header11, uint8_t *payload, uint32_t payload_cap, uint32_t *out_len) {
    return pop_frame(0, header11, payload, payload_cap, out_len);
}

// Blocking recv for headless adapters: returns 1 (got frame), 0/-1 (EOF), -2 (buf too small).
API int32_t folder_pipe_recv(uint64_t *header11, uint8_t *payload, uint32_t payload_cap, uint32_t *out_len) {
    int32_t rc = pop_frame(1, header11, payload, payload_cap, out_len);
    return rc == -1 ? 0 : rc;
}

API int32_t folder_pipe_peek(void) {
    if (!g_sync_init) return -1;
    EnterCriticalSection(&g_lock);
    int32_t res = g_count > 0 ? 1 : (g_eof ? -1 : 0);
    LeaveCriticalSection(&g_lock);
    return res;
}

API uint32_t folder_pipe_child_pid(void) {
    return (uint32_t)g_child_pid;
}

API void folder_pipe_close(void) {
    if (g_stdin_w) {
        CloseHandle(g_stdin_w);
        g_stdin_w = NULL;
    }
    if (g_sync_init) {
        EnterCriticalSection(&g_lock);
        g_eof = 1;
        WakeAllConditionVariable(&g_not_full);
        WakeAllConditionVariable(&g_not_empty);
        LeaveCriticalSection(&g_lock);
    }
    if (g_proc) {
        WaitForSingleObject(g_proc, 10000);
        CloseHandle(g_proc);
        g_proc = NULL;
    }
    if (g_reader_thr) {
        WaitForSingleObject(g_reader_thr, 10000);
        CloseHandle(g_reader_thr);
        g_reader_thr = NULL;
    }
    if (g_stdout_r) {
        CloseHandle(g_stdout_r);
        g_stdout_r = NULL;
    }
    if (g_ready_evt) {
        CloseHandle(g_ready_evt);
        g_ready_evt = NULL;
    }
    if (g_sync_init) {
        EnterCriticalSection(&g_lock);
        while (g_count > 0) {
            free(g_queue[g_head].data);
            g_queue[g_head].data = NULL;
            g_head = (g_head + 1u) % QUEUE_CAP;
            g_count -= 1u;
        }
        g_head = 0;
        g_tail = 0;
        g_eof = 0;
        LeaveCriticalSection(&g_lock);
    }
    g_child_pid = 0;
}

API int32_t folder_pipe_spawn(
    const uint8_t *exe_utf8,
    uint32_t exe_len,
    uint32_t budget,
    uint32_t slots,
    uint32_t ttl_ms,
    uint32_t watch_buf
) {
    ensure_sync();
    folder_pipe_close();
    if (!exe_utf8 || exe_len == 0 || exe_len > 4096) return 0;

    int wlen = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (LPCCH)exe_utf8, (int)exe_len, NULL, 0);
    if (wlen <= 0 || wlen >= 2048) return 0;
    WCHAR wpath[2048];
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (LPCCH)exe_utf8, (int)exe_len, wpath, wlen) != wlen) {
        return 0;
    }
    wpath[wlen] = 0;

    SECURITY_ATTRIBUTES sa;
    ZeroMemory(&sa, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE in_r = NULL, in_w = NULL, out_r = NULL, out_w = NULL;
    if (!CreatePipe(&in_r, &in_w, &sa, 0)) return 0;
    if (!SetHandleInformation(in_w, HANDLE_FLAG_INHERIT, 0)) {
        CloseHandle(in_r); CloseHandle(in_w); return 0;
    }
    if (!CreatePipe(&out_r, &out_w, &sa, 0)) {
        CloseHandle(in_r); CloseHandle(in_w); return 0;
    }
    if (!SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0)) {
        CloseHandle(in_r); CloseHandle(in_w); CloseHandle(out_r); CloseHandle(out_w); return 0;
    }

    STARTUPINFOW si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = in_r;
    si.hStdOutput = out_w;
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);

    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(pi));
    BOOL ok = CreateProcessW(wpath, NULL, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(in_r);
    CloseHandle(out_w);
    if (!ok) {
        CloseHandle(in_w);
        CloseHandle(out_r);
        return 0;
    }
    CloseHandle(pi.hThread);
    g_proc = pi.hProcess;
    g_child_pid = pi.dwProcessId;
    g_stdin_w = in_w;
    g_stdout_r = out_r;
    g_ready_evt = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!g_ready_evt) {
        folder_pipe_close();
        return 0;
    }

    g_reader_thr = CreateThread(NULL, 262144, reader_main, NULL, 0, NULL);
    if (!g_reader_thr) {
        folder_pipe_close();
        return 0;
    }

    // Configure backend (op 5: budget, slots, ttl_ms, watch_buf)
    uint8_t cfg[8];
    memcpy(cfg + 0, &ttl_ms, 4);
    memcpy(cfg + 4, &watch_buf, 4);
    if (!folder_pipe_send(5, budget, slots, cfg, 8)) {
        folder_pipe_close();
        return 0;
    }
    uint64_t hdr[11];
    uint32_t olen = 0;
    if (folder_pipe_recv(hdr, NULL, 0, &olen) != 1 || hdr[0] != 0) {
        folder_pipe_close();
        return 0;
    }
    return 1;
}
