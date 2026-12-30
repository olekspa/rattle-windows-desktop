#pragma once
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define WINVER 0x0A00
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <appmodel.h>
#include <shellapi.h>
#include <shlobj.h>
#include <dwmapi.h>
#include <strsafe.h>
#include <stdint.h>
#include <stdlib.h>

#define API __declspec(dllexport)
#define COUNT(a) ((UINT)(sizeof(a) / sizeof((a)[0])))
#define COPY_PROGRESS (WM_APP + 17)
#define COPY_FINISHED (WM_APP + 18)
BOOL plain_parents(const WCHAR *path);
BOOL copy_cancel(void);
int copy_progress(void);
BOOL copy_event(BOOL done);
void stop_copy(void);
void guard_session(BOOL portable_child);
#define READY (WM_APP + 11)
#define LAUNCH_READY (WM_APP + 13)
#define BAR_REFRESH (WM_APP + 14)
#define BAR_OPEN (WM_APP + 15)
#define BAR_TOGGLE (WM_APP + 16)
#define LIMIT 4096
#define TITLE 448
typedef struct {
    WCHAR name[TITLE], detail[112], path[MAX_PATH];
    HWND window;
    DWORD pid, tid;
    BOOL iconic, reveal;
    UINT attrs;
    UINT64 bytes, modified;
    BOOL packaged, pinned;
    WCHAR app_id[APPLICATION_USER_MODEL_ID_MAX_LENGTH+1];
} Item;
void record_recent(const Item *item);
typedef struct {
    Item *items;
    UINT count, capacity;
    BOOL partial;
} Catalog;

typedef struct {
    COLORREF ink,muted,accent,base,surface,line,chosen,sidebar,top,stripe,hover,disabled,icons,highlight,focus;
} Theme;
extern Theme palette;
extern BOOL dark;
void repaint_bars(void);
BOOL read_dark(void);
BOOL save_dark(BOOL enabled);
extern HWND frame;
extern int mode; // 0 interactive, 1 synthetic, 2 live read-only
extern BOOL portable, bars_on;
extern WCHAR portable_dir[MAX_PATH];
void start_launch(const Item *item, BOOL stay);
void launch_finished(void);
void keep_workspace(void);
void stop_launch(void);
void toggle_bars(void);
void retire_bars(void);
void reflow_bars(void);
void request_refresh(void);
API UINT desk_strip(UINT enabled);
BOOL window_icon(HDC dc,HWND window,int x,int y,int side);
BOOL current_window(const Item *item);
extern UINT tab;
extern BOOL this_display;
extern HMONITOR workspace_monitor,move_target;
extern Catalog *active;
extern BOOL scanning;
extern BOOL apps_stale;
extern UINT strip;
extern WCHAR notice[128];
void update_hooks(void);
void retire_catalogs(void);
void receive_apps(void);
Item *append_item(Catalog *c);
void scan_packages(Catalog *c, LONG *stopping);
BOOL discover_apps(Catalog *c,LONG *stop);
void discovery_child(const WCHAR *number);
BOOL run_helper(HANDLE section,LONG *stop,BOOL launch);
void launch_child(const WCHAR *number);
BOOL activate_package(const WCHAR *id);
void load_pins(Catalog *c);
extern UINT app_view;
API uint64_t desk_app_version(void);
BOOL activate_window(Item *item);
BOOL eligible(HWND hwnd, Item *item);
BOOL task_info(HWND hwnd, Item *item);
#define FOLDER_READY (WM_APP + 12)
extern BOOL browsing;
extern UINT folder_flags, folder_scope, folder_state, folder_total, folder_skip;
extern WCHAR location[128],current_path[MAX_PATH];
void stop_pages(void);
