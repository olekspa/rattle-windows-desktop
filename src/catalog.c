#include "desktop.h"

static Catalog windows, programs, places, incoming;
static HANDLE worker;
static LONG stopping, finished;
static BOOL have_apps, have_complete_apps;
BOOL apps_stale;
Catalog *active;
BOOL scanning;
UINT tab;
BOOL this_display;
BOOL portable;
WCHAR portable_dir[MAX_PATH];
HMONITOR workspace_monitor;
API void desk_scope(UINT enabled) { this_display = enabled != 0; }

Item *append_item(Catalog *c) {
    if (c->count == LIMIT) { c->partial = TRUE; return NULL; }
    if (c->count == c->capacity) {
        UINT next = c->capacity ? c->capacity * 2 : 16;
        Item *p = realloc(c->items, sizeof(Item) * next);
        if (!p) { c->partial = TRUE; return NULL; }
        c->capacity = next;
        c->items = p;
    }
    Item *row = &c->items[c->count++];
    ZeroMemory(row, sizeof(*row));
    return row;
}

BOOL task_info(HWND h, Item *row) {
    DWORD pid = 0, tid = GetWindowThreadProcessId(h, &pid);
    if (!tid || pid == GetCurrentProcessId() || !IsWindowVisible(h) || h == GetShellWindow()) return FALSE;
    LONG_PTR style = GetWindowLongPtrW(h, GWL_EXSTYLE);
    if ((style & WS_EX_NOACTIVATE) || (!(style & WS_EX_APPWINDOW) &&
        ((style & WS_EX_TOOLWINDOW) || GetWindow(h, GW_OWNER)))) return FALSE;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return FALSE;
    if (!GetWindowTextW(h, row->name, TITLE)) return FALSE;
    row->window = h;
    row->pid = pid;
    row->tid = tid;
    row->iconic = IsIconic(h);
    return TRUE;
}

BOOL eligible(HWND h, Item *row) {
    if (!task_info(h,row)) return FALSE;
    WCHAR path[MAX_PATH];
    DWORD n = COUNT(path);
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, row->pid);
    if (process) {
        if (QueryFullProcessImageNameW(process, 0, path, &n)) {
            WCHAR *name = wcsrchr(path, L'\\');
            name = name ? name + 1 : path;
            WCHAR *dot = wcsrchr(name, L'.');
            if (dot) *dot = 0;
            StringCchCopyW(row->detail, COUNT(row->detail), name);
        }
        CloseHandle(process);
    }
    if (!*row->detail) StringCchCopyW(row->detail, COUNT(row->detail), L"Window");
    return TRUE;
}

static BOOL CALLBACK enumerate(HWND hwnd, LPARAM context) {
    Catalog *c = (Catalog *)context;
    HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    if (this_display && monitor != workspace_monitor) return TRUE;
    Item row = {0};
    if (eligible(hwnd, &row)) {
        MONITORINFOEXW info = {0};
        info.cbSize = sizeof(info);
        if (GetMonitorInfoW(monitor,(MONITORINFO *)&info)) {
            const WCHAR *number = info.szDevice + 11; // \\.\DISPLAY followed by its number
            if (!wcsncmp(info.szDevice,L"\\\\.\\DISPLAY",11) && *number &&
                wcslen(row.detail) + wcslen(number) + 13 < COUNT(row.detail)) {
                StringCchCatW(row.detail,COUNT(row.detail),L"  ·  Display ");
                StringCchCatW(row.detail,COUNT(row.detail),number);
            }
        }
        Item *added = append_item(c);
        if (!added) return FALSE;
        *added = row;
    }
    return TRUE;
}

BOOL current_window(const Item *item) {
    Item now = {0};
    return !mode && task_info(item->window, &now) && now.pid==item->pid && now.tid==item->tid;
}

BOOL activate_window(Item *item) {
    if (!current_window(item)) return FALSE;
    HWND target = GetLastActivePopup(item->window);
    DWORD pid = 0;
    if (!target || !IsWindowVisible(target) || !GetWindowThreadProcessId(target, &pid) || pid != item->pid)
        target = item->window;
    if (IsIconic(item->window)) ShowWindowAsync(item->window, SW_RESTORE);
    if (target!=item->window && IsIconic(target)) ShowWindowAsync(target, SW_RESTORE);
    return SetForegroundWindow(target);
}

static BOOL local_directory(const WCHAR *path) {
    if (!path || !path[0] || path[1] != L':' || path[2] != L'\\') return FALSE;
    WCHAR drive[] = {path[0], L':', L'\\', 0};
    if (GetDriveTypeW(drive) != DRIVE_FIXED) return FALSE;
    DWORD attr = GetFileAttributesW(path);
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) && !(attr & FILE_ATTRIBUTE_REPARSE_POINT);
}

static void browse(const WCHAR *root, const WCHAR *origin, UINT depth, UINT *budget) {
    WCHAR pattern[MAX_PATH];
    if (depth > 8 || FAILED(StringCchPrintfW(pattern, COUNT(pattern), L"%s\\*", root))) {
        incoming.partial = TRUE; return;
    }
    WIN32_FIND_DATAW info;
    HANDLE cursor = FindFirstFileExW(pattern, FindExInfoBasic, &info, FindExSearchNameMatch, NULL, 0);
    if (cursor == INVALID_HANDLE_VALUE) {
        if (GetLastError() != ERROR_FILE_NOT_FOUND) incoming.partial = TRUE;
        return;
    }
    do {
        if (InterlockedCompareExchange(&stopping, 0, 0)) break;
        if (!*budget || incoming.count == LIMIT) { incoming.partial = TRUE; break; }
        --*budget;
        WCHAR *name = info.cFileName;
        if (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
        if (!wcscmp(name, L".") || !wcscmp(name, L"..")) continue;
        WCHAR full[MAX_PATH];
        if (FAILED(StringCchPrintfW(full, COUNT(full), L"%s\\%s", root, name))) { incoming.partial = TRUE; continue; }
        if (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            browse(full, origin, depth + 1, budget);
            continue;
        }
        size_t n = wcslen(name);
        if (n <= 4 || _wcsicmp(name + n - 4, L".lnk")) continue;
        Item *row = append_item(&incoming);
        if (!row) break;
        StringCchCopyNW(row->name, TITLE, name, n - 4);
        StringCchCopyW(row->path, COUNT(row->path), full);
        const WCHAR *parent = wcsrchr(root, L'\\');
        if (depth && parent) StringCchPrintfW(row->detail, COUNT(row->detail), L"%s  ·  %s", parent + 1, origin);
        else StringCchCopyW(row->detail, COUNT(row->detail), origin);
    } while (FindNextFileW(cursor, &info));
    FindClose(cursor);
}

static int by_name(const void *left, const void *right) {
    const Item *a = left, *b = right;
    int c = CompareStringOrdinal(a->name, -1, b->name, -1, TRUE);
    if (c != CSTR_EQUAL) return c - CSTR_EQUAL;
    int key = wcscmp(a->app_id,b->app_id);
    return key ? key : wcscmp(a->path,b->path);
}

static DWORD WINAPI complete_apps(void *unused) {
    (void)unused;
    if (!InterlockedCompareExchange(&stopping,0,0) && !discover_apps(&incoming,&stopping)) incoming.partial=TRUE;
    if (incoming.count > 1) qsort(incoming.items,incoming.count,sizeof(Item),by_name);
    InterlockedExchange(&finished,1);
    PostMessageW(frame,READY,0,0);
    return 0;
}
static DWORD WINAPI scan_apps(void *unused) {
    (void)unused;
    HRESULT co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    const KNOWNFOLDERID *folders[] = {&FOLDERID_Programs, &FOLDERID_CommonPrograms};
    UINT budget = 16384;
    if (portable) {
        WCHAR path[MAX_PATH];
        if (SUCCEEDED(StringCchPrintfW(path,MAX_PATH,L"%s\\Shortcuts",portable_dir)) &&
            local_directory(path)) browse(path,L"Portable",0,&budget);
        else incoming.partial=TRUE;
    }
    for (UINT i = 0; !portable && i < COUNT(folders); ++i) {
        PWSTR root = NULL;
        if (SUCCEEDED(SHGetKnownFolderPath(folders[i], KF_FLAG_DONT_VERIFY, NULL, &root)) && local_directory(root))
            browse(root, i ? L"All users" : L"Personal", 0, &budget);
        else incoming.partial = TRUE;
        CoTaskMemFree(root);
    }
    if (SUCCEEDED(co)) CoUninitialize();
    // Keep the previous full snapshot visible throughout an explicit refresh.
    if (have_apps && !portable) return complete_apps(NULL);
    if (incoming.count > 1) qsort(incoming.items, incoming.count, sizeof(Item), by_name);
    InterlockedExchange(&finished,1);
    PostMessageW(frame, READY, 0, 0);
    return 0;
}

// Do not replace an in-use catalog from a reentrant window callback.
void receive_apps(void) {
    if (!worker || !InterlockedExchange(&finished,0)) return;
    CloseHandle(worker);
    worker = NULL;
    scanning = FALSE;
    // A failed refresh must not discard a previously usable catalog. Keep
    // the stale badge across tab changes until a full retry succeeds.
    if (have_complete_apps && incoming.partial) {
        free(incoming.items);
        ZeroMemory(&incoming,sizeof(incoming));
        apps_stale=TRUE;
        if (tab==1) StringCchCopyW(notice,128,L"Refresh incomplete • keeping previous apps • F5 to retry");
        return;
    }
    apps_stale=FALSE;
    have_complete_apps=(have_apps || portable) && !incoming.partial;
    free(programs.items);
    programs = incoming;
    ZeroMemory(&incoming, sizeof(incoming));
    load_pins(&programs);
    if (!have_apps) {
        have_apps=TRUE;
        if (portable) return;
        // Show the shortcut list immediately, then enrich a private copy.
        if (programs.count) {
            incoming.items=malloc(programs.count*sizeof(Item));
            if (!incoming.items) { programs.partial=TRUE; return; }
            memcpy(incoming.items,programs.items,programs.count*sizeof(Item));
        }
        incoming.count=incoming.capacity=programs.count;
        incoming.partial=programs.partial;
        worker=CreateThread(NULL,0,complete_apps,NULL,0,NULL);
        scanning=worker!=NULL;
        if (!worker) {
            free(incoming.items);
            ZeroMemory(&incoming,sizeof(incoming));
            programs.partial=TRUE;
        }
    }
}

void retire_catalogs(void) {
    InterlockedExchange(&stopping, 1);
    if (worker) {
        // A shell extension can block. Do not hold the UI open waiting for it.
        // The worker only owns incoming, which process exit reclaims on timeout.
        if (WaitForSingleObject(worker,300)==WAIT_OBJECT_0) free(incoming.items);
        CloseHandle(worker);
        worker=NULL;
    }
    free(programs.items);
    free(windows.items);
    free(places.items);
}

static void fill_places(void) {
    if (portable) {
        WCHAR path[MAX_PATH];
        if (SUCCEEDED(StringCchPrintfW(path,MAX_PATH,L"%s\\Files",portable_dir)) && local_directory(path)) {
            Item *row=append_item(&places);
            if (row) {
                StringCchCopyW(row->name,TITLE,L"Portable files");
                StringCchCopyW(row->path,MAX_PATH,path);
                StringCchCopyW(row->detail,COUNT(row->detail),L"Local folder");
            }
        }
    }
    const KNOWNFOLDERID *folders[] = {&FOLDERID_Desktop, &FOLDERID_Downloads, &FOLDERID_Documents,
        &FOLDERID_Pictures, &FOLDERID_Music, &FOLDERID_Videos, &FOLDERID_Profile};
    const WCHAR *labels[] = {L"Desktop", L"Downloads", L"Documents", L"Pictures", L"Music", L"Videos", L"Home"};
    for (UINT i = 0; i < COUNT(folders); ++i) {
        PWSTR path = NULL;
        if (SUCCEEDED(SHGetKnownFolderPath(folders[i], KF_FLAG_DONT_VERIFY, NULL, &path)) &&
            wcslen(path) < MAX_PATH && path[1] == L':') {
            Item *row = append_item(&places);
            if (row) {
                StringCchCopyW(row->name, TITLE, labels[i]);
                StringCchCopyW(row->detail, COUNT(row->detail), path);
                StringCchCopyW(row->path, COUNT(row->path), path);
            }
        } else places.partial = TRUE;
        CoTaskMemFree(path);
    }
}

static void examples(void) {
    const WCHAR *titles[] = {L"Research notes — Windows desktop", L"Studio · Winter palette", L"Звіти — Грудень",
        L"Field recordings", L"Terminal — workspace", L"Budget review", L"Project calendar", L"Travel plans"};
    const WCHAR *apps[] = {L"Notepad", L"Designer", L"Documents", L"Music", L"Terminal", L"Spreadsheet", L"Calendar", L"Maps"};
    const WCHAR *folders[] = {L"Desktop", L"Downloads", L"Documents", L"Pictures"};
    UINT count = tab == 2 ? COUNT(folders) : COUNT(titles);
    for (UINT i = 0; i < count; ++i) {
        if (tab == 0 && this_display && i % 2) continue;
        Item *row = append_item(active);
        if (!row) break;
        row->iconic = !tab && (i == 2 || i == 4);
        row->pid = i + 1;
        if (tab == 1) {
            row->packaged = i==1 || i==3 || i==6;
            if (row->packaged) StringCchPrintfW(row->app_id,COUNT(row->app_id),L"Sample%u_123456789abcd!App",i);
            else StringCchPrintfW(row->path,COUNT(row->path),L"C:\\Sample\\App%u.lnk",i);
        }
        if (tab == 2) {
            DWORD n = GetModuleFileNameW(NULL,row->path,MAX_PATH);
            if (n && n < MAX_PATH) {
                WCHAR *base = wcsrchr(row->path,L'\\');
                if (base) StringCchCopyW(base+1, MAX_PATH-(size_t)(base+1-row->path),L"sample-files");
            }
        }
        StringCchCopyW(row->name, TITLE, !tab ? titles[i] : tab == 1 ? apps[i] : folders[i]);
        StringCchCopyW(row->detail, COUNT(row->detail), !tab ? apps[i] : tab == 1 ? L"Personal" : L"Local folder");
        if (row->packaged) StringCchCopyW(row->detail, COUNT(row->detail),L"Packaged  ·  Northwind");
        if (!tab) StringCchCatW(row->detail, COUNT(row->detail), i % 2 ? L"  ·  Display 2" : L"  ·  Display 1");
    }
}

API UINT desk_load(UINT section, UINT force) {
    if (browsing) *notice = 0;
    browsing = FALSE;
    tab = section;
    if (!tab) workspace_monitor = MonitorFromWindow(frame, MONITOR_DEFAULTTONEAREST);
    active = !tab ? &windows : tab == 1 ? &programs : &places;
    if (mode == 1) {
        active->count = 0;
        examples();
        if (tab==1) {
            // An alternate Cyrillic label for the exact same package.
            Item *alias=append_item(active);
            if (alias) {
                StringCchCopyW(alias->name,TITLE,L"Ілюстратор");
                StringCchCopyW(alias->app_id,COUNT(alias->app_id),L"Sample1_123456789abcd!App");
                StringCchCopyW(alias->path,MAX_PATH,L"C:\\Sample\\Designer.lnk");
            }
            load_pins(active);
        }
    }
    else if (tab == 1) {
        if ((!have_apps || force) && !worker) {
            worker = CreateThread(NULL, 0, scan_apps, NULL, 0, NULL);
            scanning = worker != NULL;
            if (!worker) programs.partial = TRUE;
        }
    } else {
        active->count = 0;
        active->partial = FALSE;
        if (!tab) EnumWindows(enumerate, (LPARAM)active);
        else fill_places();
    }
    update_hooks();
    return active->count;
}

API uint64_t desk_id(UINT index) {
    if (index >= active->count) return 0;
    Item *r = &active->items[index];
    return ((uint64_t)r->pid << 32) | (uint32_t)(uintptr_t)r->window;
}

API int desk_run(UINT index,UINT keep_open) {
    if (mode || index >= active->count) return 0;
    Item *row = &active->items[index];
    BOOL ok = FALSE;
    if (tab == 0) ok = activate_window(row);
    else if (tab == 1) { start_launch(row,keep_open!=0); return 1; }
    else if (!plain_parents(row->path)) { StringCchCopyW(notice,128,L"Location unavailable");return 0; }
    else if (row->reveal && *row->path) {
        PIDLIST_ABSOLUTE pidl = NULL;
        if (SUCCEEDED(SHParseDisplayName(row->path,NULL,&pidl,0,NULL))) {
            ok = SUCCEEDED(SHOpenFolderAndSelectItems(pidl,0,NULL,0));
            CoTaskMemFree(pidl);
        }
    } else {
        DWORD a = GetFileAttributesW(row->path);
        if (a != INVALID_FILE_ATTRIBUTES && (tab == 2 ? (a & (FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) == FILE_ATTRIBUTE_DIRECTORY :
            !(a & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))) {
            SHELLEXECUTEINFOW action = { sizeof(action) };
            action.hwnd = frame;
            action.lpVerb = L"open";
            action.lpFile = row->path;
            action.nShow = SW_SHOWNORMAL;
            action.fMask = SEE_MASK_FLAG_NO_UI;
            ok = ShellExecuteExW(&action);
        }
    }
    StringCchCopyW(notice, 128, ok ? L"" : tab == 0 ? L"Window unavailable or focus denied" : L"Could not open • F5 to refresh");
    if (ok && !strip) ShowWindow(frame, SW_SHOWMINNOACTIVE);
    return ok;
}
API UINT desk_count(void) { return active->count; }
API UINT desk_path(UINT index, WCHAR *buf, UINT cap) {
    if (index==UINT_MAX && tab==2 && !mode && cap>=MAX_PATH) {
        int n=GetWindowTextW(GetDlgItem(frame,22),buf,MAX_PATH);
        if (n>3 && buf[n-1]==L'\\') buf[--n]=0;
        if (n<3 || !plain_parents(buf) || !local_directory(buf)) {
            StringCchCopyW(notice,128,L"Enter a local folder path on a fixed drive");
            return 0;
        }
        return (UINT)n;
    }
    if (index>=0x80000000u && tab==2 && !browsing) {
        const WCHAR *favorites[]={L"Desktop",L"Downloads",L"Documents"};
        UINT i=index & 0x7fffffffu;
        if (i>=COUNT(favorites)) return 0;
        for (index=0; index<active->count; ++index) {
            if (!wcscmp(active->items[index].name,favorites[i])) break;
        }
    }
    if (tab != 2 || index >= active->count) return 0;
    Item *row = &active->items[index];
    if (row->reveal) return 0; // Files and reparse points are reveal-only.
    size_t n = wcslen(row->path);
    if (!n || n >= cap) return 0;
    memcpy(buf,row->path,n*sizeof(WCHAR));
    return (UINT)n;
}
API void desk_begin_page(void) {
    active = &places;
    places.count = 0;
    places.partial = FALSE;
    browsing = TRUE;
}
API int desk_add(const WCHAR *name, UINT n, const WCHAR *path, UINT len, UINT attrs, uint64_t bytes, uint64_t modified) {
    if (!n || n >= TITLE || !browsing) return 0;
    Item *row = append_item(&places);
    if (!row) return 0;
    row->attrs=attrs; row->bytes=bytes; row->modified=modified;
    memcpy(row->name,name,n*sizeof(WCHAR));
    if (len < MAX_PATH) memcpy(row->path,path,len*sizeof(WCHAR));
    row->reveal = (attrs & FILE_ATTRIBUTE_REPARSE_POINT) || !(attrs & FILE_ATTRIBUTE_DIRECTORY) || len >= MAX_PATH;
    if (len >= MAX_PATH) StringCchCopyW(row->detail, COUNT(row->detail), L"Long path • preview only");
    else if (attrs & FILE_ATTRIBUTE_REPARSE_POINT) StringCchCopyW(row->detail, COUNT(row->detail), L"Link");
    else if (!row->reveal) StringCchCopyW(row->detail, COUNT(row->detail), L"Folder");
    else StringCchPrintfW(row->detail, COUNT(row->detail), L"%llu bytes", bytes);
    return 1;
}
UINT folder_flags, folder_scope, folder_state, folder_total, folder_skip;
API void desk_page_status(UINT state, UINT skip, UINT total, UINT scope) {
    folder_skip=skip;
    folder_state = state;
    folder_flags = scope;
    folder_scope = scope & 3;
    folder_total = total;
    EnableWindow(GetDlgItem(frame,34), !state && skip > 0);
    EnableWindow(GetDlgItem(frame,35), !state && total > skip && total - skip > places.count);
    const WCHAR *escape = GetWindowTextLengthW(GetDlgItem(frame,20)) ? L"Esc  Clear" : L"Esc  Back";
    if (state == 1) StringCchPrintfW(notice,COUNT(notice),L"Loading folder…    %s",escape);
    else if (state == 2) StringCchPrintfW(notice,COUNT(notice),L"Cannot read folder    F5  Retry    %s",escape);
    else if (total<=64) StringCchPrintfW(notice,COUNT(notice),L"%s    ·    Ctrl + L  Location    ·    %s",
                            scope&4 ? L"Including subfolders" : L"This folder",escape);
    else StringCchPrintfW(notice,COUNT(notice),L"%u–%u of %u    Ctrl + PgUp / PgDn    %s",
                          total ? skip+1 : 0,skip+places.count,total,escape);
}
