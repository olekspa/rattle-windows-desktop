#include "desktop.h"
#include "media.h"
#include <commctrl.h>
#include <windowsx.h>
#include <uxtheme.h>

HWND frame;
int mode;
WCHAR notice[128];
static HWND search, list, tabs[3], compact, slots[8], prevButton, nextButton, expand, older, newer, scope, pin, bars;
UINT strip;
static UINT strip_pos;
static WINDOWPLACEMENT saved;
static BOOL changing;
static RECT target;
static const WCHAR *names[] = { L"Windows", L"Apps", L"Folders" };
static HFONT body, captionFont, strong, heading, micro;
static HBRUSH bg, field;
static UINT dpi = 96, shown[LIMIT], count;
static HWINEVENTHOOK hooks[6];
static BOOL bars_dirty, bars_page;
static BOOL hotkey, waiting, quiet, dirty, folder_ready, initialized, com, composing;
static int command = -1;
static HWND tools[15], address, hover;
static BOOL editing_path;
static int list_width, search_left;
static HWND appearance;
BOOL dark=TRUE;
Theme palette;
// Neutral surfaces stay distinct even with transparency and animation disabled.
static const Theme night={
    RGB(239,242,248), RGB(180,188,201), RGB(132,193,255),
    RGB(25,27,32), RGB(44,48,56), RGB(62,68,79), RGB(35,61,92),
    RGB(31,34,41), RGB(37,42,52), RGB(34,37,44), RGB(50,56,66),
    RGB(137,146,160), RGB(181,196,218), RGB(189,178,255), RGB(91,164,255)
};
static const Theme day={
    RGB(27,31,40), RGB(76,86,102), RGB(10,78,164),
    RGB(253,254,255), RGB(237,241,247), RGB(210,217,229), RGB(215,232,255),
    RGB(242,245,250), RGB(233,239,249), RGB(246,248,252), RGB(226,232,242),
    RGB(110,119,136), RGB(70,85,108), RGB(89,60,168), RGB(16,102,211)
};
static COLORREF ink,muted,accent,base,surface,line,chosen,sidebar;
static void use_theme(BOOL night_mode) {
    if(dark!=night_mode)media_reset(TRUE);
    dark=night_mode;
    palette=dark ? night : day;
    ink=palette.ink; muted=palette.muted; accent=palette.accent; base=palette.base;
    surface=palette.surface; line=palette.line; chosen=palette.chosen; sidebar=palette.sidebar;
    if (bg) DeleteObject(bg);
    if (field) DeleteObject(field);
    bg=CreateSolidBrush(base);
    field=CreateSolidBrush(surface);
    if (!frame) return;
    DwmSetWindowAttribute(frame,20,&dark,sizeof(dark));
    DwmSetWindowAttribute(frame,35,&base,sizeof(base));
    DwmSetWindowAttribute(frame,36,&ink,sizeof(ink));
    SetWindowTheme(list,dark ? L"DarkMode_Explorer" : L"Explorer",NULL);
    SetWindowTextW(appearance,dark ? L"Light mode" : L"Dark mode");
    RedrawWindow(frame,NULL,NULL,RDW_FRAME|RDW_INVALIDATE|RDW_ALLCHILDREN);
    repaint_bars();
}
static const COLORREF shades[]={RGB(37,106,185), RGB(96,82,169), RGB(26,115,109), RGB(154,68,122)};

static int px(int n) { return MulDiv(n, (int)dpi, 96); }
static HFONT face(int size, int weight) {
    return CreateFontW(-px(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
}
static void fonts(void) {
    if (body) { DeleteObject(body); DeleteObject(strong); DeleteObject(captionFont); DeleteObject(heading); DeleteObject(micro); }
    body = face(14, FW_NORMAL); strong = face(14, FW_SEMIBOLD);
    micro = face(9, FW_BOLD);
    captionFont = face(13, FW_NORMAL); heading = face(22, FW_SEMIBOLD);
    if (search) {
        SendMessageW(address, WM_SETFONT, (WPARAM)body, TRUE);
        SendMessageW(search, WM_SETFONT, (WPARAM)body, TRUE);
        SendMessageW(list, WM_SETFONT, (WPARAM)body, TRUE);
        SendMessageW(list, LB_SETITEMHEIGHT, 0, px(56));
    }
}
static void fill(HDC dc, RECT r, COLORREF c) {
    SetDCBrushColor(dc, c);
    FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
}
static void round_box(HDC dc, RECT r, int rad, COLORREF c, COLORREF edge) {
    HGDIOBJ old = SelectObject(dc, GetStockObject(DC_BRUSH));
    HGDIOBJ pen = SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, c); SetDCPenColor(dc, edge);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, px(rad * 2), px(rad * 2));
    SelectObject(dc, pen); SelectObject(dc, old);
}
static void label(HDC dc, RECT r, HFONT f, COLORREF color, const WCHAR *s, UINT flags) {
    HGDIOBJ old = SelectObject(dc, f);
    SetTextColor(dc, color); SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, s, -1, &r, flags | DT_NOPREFIX | DT_END_ELLIPSIS | DT_SINGLELINE | DT_VCENTER);
    SelectObject(dc, old);
}
static void stroke(HDC dc, int x, int y, int dx, int dy, COLORREF c) {
    HPEN p = CreatePen(PS_SOLID, px(2), c);
    HGDIOBJ old = SelectObject(dc, p);
    MoveToEx(dc, x, y, NULL); LineTo(dc, x + dx, y + dy);
    SelectObject(dc, old); DeleteObject(p);
}
static LRESULT CALLBACK hover_button(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data) {
    (void)id; (void)data;
    if (msg==WM_MOUSEMOVE && hover!=h) {
        TRACKMOUSEEVENT track={sizeof(track),TME_LEAVE,h,0};
        TrackMouseEvent(&track);
        if (hover) InvalidateRect(hover,NULL,FALSE);
        hover=h;
        InvalidateRect(h,NULL,FALSE);
    }
    if (msg==WM_MOUSELEAVE && hover==h) {hover=NULL;InvalidateRect(h,NULL,FALSE);}
    return DefSubclassProc(h,msg,wp,lp);
}
static void update_copy(void) {
    UINT at=(UINT)SendMessageW(list,LB_GETCURSEL,0,0);
    BOOL ok=browsing && at<count && shown[at]<active->count;
    if (ok) {
        const Item *row=&active->items[shown[at]];
        ok=row->path[0] && !(row->attrs&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY));
    }
    EnableWindow(tools[13],ok);
    EnableWindow(GetDlgItem(frame,80),ok);
    EnableWindow(GetDlgItem(frame,71),ok);
    EnableWindow(GetDlgItem(frame,73),ok);
    EnableWindow(GetDlgItem(frame,70),at<count);
    EnableWindow(GetDlgItem(frame,72),at<count);
    EnableWindow(GetDlgItem(frame,82),at<count && (at>0 || folder_skip>0));
    EnableWindow(GetDlgItem(frame,83),at<count && (at+1<count || folder_skip+count<folder_total));
}
API void desk_forward(UINT available) { EnableWindow(tools[6],available!=0); }
#include "art.h"
static void layout(void);
static void focus_control(HWND control);
#include "studio.h"
#include "panel.h"
#include "interact.h"

void request_refresh(void) {
    if (waiting || (!bars_on && (tab || IsIconic(frame)))) return;
    waiting = SetTimer(frame, 1, 100, NULL) != 0;
}
static void CALLBACK changed(HWINEVENTHOOK hook, DWORD event, HWND h, LONG obj, LONG child, DWORD tid, DWORD when) {
    (void)hook; (void)tid; (void)when;
    if (quiet || !h || obj != OBJID_WINDOW || child != CHILDID_SELF || waiting ||
        (!bars_on && (tab || IsIconic(frame)))) return;
    if (event==EVENT_OBJECT_LOCATIONCHANGE && !bars_on && !this_display) return;
    if (event != EVENT_OBJECT_DESTROY && GetAncestor(h, GA_ROOT) != h) return;
    request_refresh();
}
void update_hooks(void) {
    const DWORD first[] = {EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_MINIMIZESTART, EVENT_OBJECT_DESTROY, EVENT_OBJECT_NAMECHANGE, EVENT_SYSTEM_MOVESIZEEND, EVENT_OBJECT_LOCATIONCHANGE};
    const DWORD last[] = {EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_MINIMIZEEND, EVENT_OBJECT_HIDE, EVENT_OBJECT_NAMECHANGE, EVENT_SYSTEM_MOVESIZEEND, EVENT_OBJECT_LOCATIONCHANGE};
    BOOL enable = mode != 1 && (bars_on || (!tab && !IsIconic(frame))) && !quiet;
    for (UINT i = 0; i < COUNT(hooks); ++i) {
        BOOL needed=enable && (first[i]!=EVENT_OBJECT_LOCATIONCHANGE || this_display || bars_on);
        if (needed && !hooks[i]) {
            hooks[i] = SetWinEventHook(first[i], last[i], NULL, changed, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
            if (!hooks[i]) StringCchCopyW(notice, COUNT(notice), L"Some notifications unavailable • F5 to refresh");
        } else if (!needed && hooks[i]) { UnhookWinEvent(hooks[i]); hooks[i] = NULL; }
    }
    if (!enable && waiting) { KillTimer(frame, 1); waiting = FALSE; }
}
// SetFocus can activate even a hidden top-level window. Sample and probe
// automation must never steal input from the user's foreground application.
static void focus_control(HWND control) {
    if (IsWindowVisible(frame)) SetFocus(control);
}
static void show_search(void) {
    keep_workspace();
    if (IsIconic(frame)) ShowWindow(frame, SW_RESTORE);
    SetForegroundWindow(frame);
    focus_control(search);
    SendMessageW(search, EM_SETSEL, 0, -1);
}
static void toggle_key(void) {
    if (mode || browsing) return;
    *notice = 0;
    if (hotkey) { UnregisterHotKey(frame, 1); hotkey = FALSE; }
    else {
        hotkey = RegisterHotKey(frame, 1, MOD_ALT | MOD_CONTROL | MOD_NOREPEAT, VK_SPACE);
        if (!hotkey) StringCchCopyW(notice, COUNT(notice), L"Ctrl + Alt + Space is unavailable");
    }
    InvalidateRect(frame, NULL, FALSE);
}
static void show_address(void) {
    if (mode || strip || tab!=2) return;
    SetWindowTextW(address,browsing ? current_path : L"");
    editing_path=TRUE;
    layout();
    SetWindowPos(address,HWND_TOP,0,0,0,0,SWP_NOSIZE|SWP_NOMOVE|SWP_SHOWWINDOW);
    focus_control(address);
    SendMessageW(address,EM_SETSEL,0,-1);
}
static LRESULT CALLBACK window_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case MEDIA_READY:
        media_receive();
        if(!media_tick)media_tick=SetTimer(h,7,25,NULL)!=0;
        return 0;
    case WM_MOUSEMOVE: {
        POINT pt={GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        if(wp&MK_LBUTTON)drag_move(pt);
        UINT i=tile_hit(pt);
        if(i!=hover_tile) {
            hover_tile=i;
            TRACKMOUSEEVENT track={sizeof(track),TME_LEAVE,h,0};
            TrackMouseEvent(&track);
            InvalidateRect(h,&viewport,FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE: hover_tile=UINT_MAX;InvalidateRect(h,&viewport,FALSE);return 0;
    case WM_CAPTURECHANGED:drag_active=FALSE;drag_index=UINT_MAX;return 0;
    case WM_MOUSEWHEEL:if(studio_wheel(GET_WHEEL_DELTA_WPARAM(wp)))return 0;break;
    case WM_LBUTTONUP:drag_end((POINT){GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});return 0;
    case WM_LBUTTONDBLCLK:
    case WM_LBUTTONDOWN:
        if (studio_click((POINT){GET_X_LPARAM(lp),GET_Y_LPARAM(lp)},msg==WM_LBUTTONDBLCLK))return 0;
        if (GET_Y_LPARAM(lp)>=px(10) && GET_Y_LPARAM(lp)<=px(54) && GET_X_LPARAM(lp)<search_left) {
            RECT r; GetClientRect(h,&r);
            if (GET_X_LPARAM(lp)>rail(r.right)+px(browsing?82:18)) show_address();
        }
        return 0;
    case WM_GETMINMAXINFO: {
        MINMAXINFO *m = (MINMAXINFO *)lp;
        if (strip || changing) return 0;
        m->ptMinTrackSize = (POINT){px(540), px(410)};
        return 0;
    }
    case WM_DPICHANGED: {
        dpi = HIWORD(wp);
        RECT *r = (RECT *)lp;
        fonts();
        SetWindowPos(h, NULL, r->left, r->top, r->right-r->left, r->bottom-r->top, SWP_NOACTIVATE|SWP_NOZORDER);
        layout(); return 0;
    }
    case WM_SIZE:
        if (initialized && !changing) {
            update_hooks();
            if (wp != SIZE_MINIMIZED) { layout(); if (!tab && mode != 1) request_refresh(); }
        }
        return 0;
    case WM_HOTKEY: if (!mode && hotkey) { if (strip) command = 20; show_search(); } return 0;
    case WM_WINDOWPOSCHANGED:
        if (initialized && !changing && !tab && this_display && mode != 1 &&
            workspace_monitor != MonitorFromWindow(h,MONITOR_DEFAULTTONEAREST)) request_refresh();
        break;
    case WM_DISPLAYCHANGE:
    case WM_SETTINGCHANGE:
        if (msg==WM_DISPLAYCHANGE || wp==SPI_SETWORKAREA) reflow_bars();
        if (strip && !changing && !IsIconic(frame)) command = 25;
        if (initialized && mode != 1) request_refresh();
        break;
    case COPY_PROGRESS:
    case COPY_FINISHED:
        if (copy_event(msg==COPY_FINISHED) && browsing) command=4;
        if(msg==COPY_FINISHED)inform(notice);
        layout();
        InvalidateRect(frame,NULL,FALSE);
        return 0;
    case FOLDER_READY: folder_ready = TRUE; return 0;
    case READY: if (scanning) dirty = TRUE; return 0;
    case LAUNCH_READY: launch_finished(); return 0;
    case BAR_REFRESH:
        if (wp == 1) bars_page=bars_on;
        else bars_dirty=bars_on;
        return 0;
    case BAR_TOGGLE:
        if (!mode) {
            toggle_bars();
            bars_dirty=!bars_on; // Enabling already posted a complete layout refresh.
            bars_page=FALSE;
            SetWindowTextW(bars,bars_on ? L"F10   Bars on" : L"F10   Taskbars");
            InvalidateRect(bars,NULL,FALSE);
            if (strip) command=25;
        }
        return 0;
    case BAR_OPEN:
        if (bars_on && !mode && wp<=1) {
            MONITORINFO m={sizeof(m)};
            if (!GetMonitorInfoW((HMONITOR)lp,&m)) return 0;
            if (strip) desk_strip(0);
            if (IsIconic(frame) || IsZoomed(frame)) ShowWindow(frame,SW_RESTORE);
            RECT r;
            GetWindowRect(frame,&r);
            RECT a=m.rcWork;
            int w=min(r.right-r.left,a.right-a.left),height=min(r.bottom-r.top,a.bottom-a.top);
            SetWindowPos(frame,NULL,a.left+(a.right-a.left-w)/2,a.top+(a.bottom-a.top-height)/2,w,height,
                         SWP_NOZORDER|SWP_NOACTIVATE);
            show_search();
            command=34+(int)wp;
        }
        return 0;
    case WM_ACTIVATE:
        if (initialized && LOWORD(wp) != WA_INACTIVE && !mode) { focus_control(strip ? frame : search); request_refresh(); }
        break;
    case WM_TIMER:
        if(wp==6){KillTimer(h,6);InvalidateRect(frame,NULL,FALSE);return 0;}
        if(wp==7){
            KillTimer(h,7);media_tick=0;
            InvalidateRect(frame,NULL,FALSE);
            if(tab==1 || (!show_grid && browsing))InvalidateRect(list,NULL,FALSE);
            return 0;
        }
        if (wp == 1 && waiting) {
            // A window appearing during a click must not move another task under the pointer.
            if (GetCapture()) return 0;
            KillTimer(h, 1); waiting = FALSE;
            if (bars_on) bars_dirty=TRUE;
            if (!tab && !IsIconic(frame) && command == -1) command = 5;
        }
        return 0;
    case WM_COMMAND: {
        UINT id = LOWORD(wp), code = HIWORD(wp);
        if (id>=66 && id<=85 && code==BN_CLICKED && !strip){studio_action(id);return 0;}
        if(code==BN_CLICKED && ((id>=10 && id<=12) || (id>=58 && id<=60))) {overlay=0;quick=FALSE;}
        if (id==65 && code==BN_CLICKED && !strip) {
            use_theme(!dark);
            if (!save_dark(dark)) StringCchCopyW(notice,128,L"Appearance changed for this session only");
            focus_control(search);
        }
        if (code==BN_CLICKED && id>=50 && id<=64 && !strip) {
            if (id==57) SetWindowTextW(search,L"");
            else if ((id<=56 && browsing) || (id>=58 && id<=60) || ((id==61 || id==62) && !tab) ||
                     (id==63 && browsing) || (id==64 && tab==1)) command=(int)id-10;
            focus_control(search);
        }
        if (browsing && code == BN_CLICKED && (id == 34 || id == 35) &&
            IsWindowEnabled(id == 34 ? older : newer)) command = (int)id - 26;
        if (code == BN_CLICKED && (id == 30 || id == 31)) command = 20;
        if (!tab && id == 36 && code == BN_CLICKED) { command = 26; focus_control(search); }
        if (tab==1 && id==36 && code==BN_CLICKED) { command=27; focus_control(search); }
        if (browsing && id==36 && code==BN_CLICKED) { command=33; focus_control(search); }
        if (tab==1 && id==37 && code==BN_CLICKED && count) { command=28; focus_control(search); }
        if (!tab && id==38 && code==BN_CLICKED) { PostMessageW(h,BAR_TOGGLE,0,0); focus_control(search); }
        if (strip && code == BN_CLICKED) {
            if (id == 32 || id == 33) command = (int)id - 11;
            if (id >= 40 && id < 40 + strip) {
                UINT at = strip_pos / strip * strip + id - 40;
                if (at < count) { strip_pos = at; command = 2; }
            }
        }
        if (id >= 10 && id <= 12 && code == BN_CLICKED) { command = (int)id; focus_control(search); }
        if (id == 20 && code == EN_CHANGE && !quiet) command = 1;
        if (id == 20 && (code == EN_SETFOCUS || code == EN_KILLFOCUS) && initialized && !changing) layout();
        if (id==21 && code==LBN_SELCHANGE) on_select();
        if (id==22 && code==EN_KILLFOCUS) {
            editing_path=FALSE;
            ShowWindow(address,SW_HIDE);
            InvalidateRect(h,NULL,FALSE);
        }
        if (id == 21 && code == LBN_DBLCLK) command = 2;
        return 0;
    }
    case WM_CTLCOLOREDIT: SetTextColor((HDC)wp, ink); SetBkColor((HDC)wp, surface); return (LRESULT)field;
    case WM_CTLCOLORLISTBOX: SetBkColor((HDC)wp, base); return (LRESULT)bg;
    case WM_DRAWITEM: item_draw((DRAWITEMSTRUCT *)lp); return TRUE;
    case WM_MEASUREITEM: ((MEASUREITEMSTRUCT *)lp)->itemHeight = (UINT)px(56); return TRUE;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        paint_buffered(h,dc); EndPaint(h, &ps); return 0;
    }
    case WM_PRINTCLIENT: paint_frame((HDC)wp); return 0;
    case WM_CLOSE: command = 0; PostQuitMessage(0); return 0;
    case WM_DESTROY: command = 0; return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static LRESULT CALLBACK prompt(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data) {
    (void)id; (void)data;
    if (msg == WM_IME_STARTCOMPOSITION) composing = TRUE;
    if (msg == WM_IME_ENDCOMPOSITION || msg == WM_KILLFOCUS) composing = FALSE;
    LRESULT ret = DefSubclassProc(h,msg,wp,lp);
    if (h==search && !composing && (msg == WM_PAINT || msg == WM_PRINTCLIENT) && !GetWindowTextLengthW(h)) {
        HDC dc = msg == WM_PAINT ? GetDC(h) : (HDC)wp;
        RECT r;
        GetClientRect(h,&r);
        r.left += px(4);
        label(dc,r,body,muted,tab == 0 ? L"Find a window" : tab == 1 ? L"Find an app" : browsing ? (folder_flags&4 ? L"Search subfolders" : L"Search this folder") : L"Find a folder",DT_LEFT);
        if (msg == WM_PAINT) ReleaseDC(h,dc);
    }
    return ret;
}

API int desk_open(void) {
    int argc = 0;
    LPWSTR *args = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (args && argc==2 && (!wcscmp(args[1],L"--guarded") || !wcscmp(args[1],L"--guarded-portable"))) {
        guard_session(!wcscmp(args[1],L"--guarded-portable"));
        LocalFree(args);
        return 0;
    }
    if (args && argc==3 && !wcscmp(args[1],L"--app-launch")) {
        launch_child(args[2]);
        LocalFree(args);
        return 0;
    }
    if (args && argc==3 && !wcscmp(args[1],L"--app-discovery")) {
        discovery_child(args[2]);
        LocalFree(args);
        return 0;
    }
    if (args && argc == 2) {
        if (!wcscmp(args[1], L"--explorer")) command=12;
        if (!wcscmp(args[1], L"--sample")) mode = 1;
        if (!wcscmp(args[1], L"--probe")) mode = 2;
        if (!wcscmp(args[1], L"--portable")) {
            DWORD len=GetModuleFileNameW(NULL,portable_dir,MAX_PATH);
            WCHAR *sep=len && len<MAX_PATH ? wcsrchr(portable_dir,L'\\') : NULL;
            if (!sep) { LocalFree(args); return 0; }
            *sep=0;
            portable=TRUE;
        }
    }
    LocalFree(args);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    com = SUCCEEDED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED));
    HINSTANCE instance = GetModuleHandleW(NULL);
    WNDCLASSW cls = {0};
    cls.lpfnWndProc = window_proc;
    cls.style=CS_DBLCLKS;
    cls.hInstance = instance;
    cls.hCursor = LoadCursorW(NULL, IDC_ARROW);
    cls.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    cls.lpszClassName = L"RattleDesktopWindow";
    if (!RegisterClassW(&cls)) return 0;
    dpi = GetDpiForSystem();
    use_theme(read_dark());
    POINT pt = {0};
    GetCursorPos(&pt);
    MONITORINFO monitor = {sizeof(monitor)};
    GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY), &monitor);
    RECT m = monitor.rcWork;
    DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    RECT bounds = {0, 0, px(1220), px(760)};
    AdjustWindowRectExForDpi(&bounds, style, FALSE, 0, dpi);
    int w = min(m.right-m.left, bounds.right-bounds.left), h = min(m.bottom-m.top, bounds.bottom-bounds.top);
    frame = CreateWindowExW(0, cls.lpszClassName, L"Rattle Desktop", style, m.left + (m.right-m.left-w)/2,
                 m.top + (m.bottom-m.top-h)/2, w, h, NULL, NULL, instance, NULL);
    if (!frame) return 0;

    dpi = GetDpiForWindow(frame);
    DWORD child = WS_VISIBLE | WS_CHILD;
    search = CreateWindowExW(0, L"EDIT", L"", child | ES_AUTOHSCROLL, 0,0,0,0,frame,(HMENU)20,instance,NULL);
    list = CreateWindowExW(0, L"LISTBOX", L"", child | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOTIFY |
                           LBS_NOINTEGRALHEIGHT | WS_VSCROLL, 0,0,0,0,frame,(HMENU)21,instance,NULL);
    address=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|ES_AUTOHSCROLL,0,0,0,0,frame,(HMENU)22,instance,NULL);
    if (!search || !list || !address) return 0;
    SendMessageW(address,EM_SETLIMITTEXT,MAX_PATH-1,0);
    SetWindowSubclass(address,prompt,2,0);
    for (UINT i = 30; i < 48; ++i) {
        if (i==39) continue;
        const WCHAR *title = i == 30 ? L"F9   Task strip" : i == 31 ? L"Workspace" : i == 32 ? L"‹" : i == 33 ? L"›" : i == 34 ? L"‹ Prev" : i == 35 ? L"Next ›" : L"";
        HWND button = CreateWindowExW(0, L"BUTTON", title, WS_CHILD | BS_OWNERDRAW, 0,0,0,0,frame,(HMENU)(UINT_PTR)i,instance,NULL);
        if (!button) return 0;
        if (i == 30) { compact = button; ShowWindow(button, SW_SHOWNA); }
        else if (i == 31) expand = button;
        else if (i == 32) prevButton = button;
        else if (i == 33) nextButton = button;
        else if (i == 34) older = button;
        else if (i == 35) newer = button;
        else if (i == 36) scope = button;
        else if (i == 37) { pin = button; SetWindowTextW(pin,L"F7   Pin / unpin"); }
        else if (i == 38) { bars = button; SetWindowTextW(bars,L"F10   Taskbars"); }
        else slots[i - 40] = button;
    }
    for (UINT i = 0; i < 3; ++i) {
        tabs[i] = CreateWindowExW(0, L"BUTTON", names[i], child | BS_OWNERDRAW, 0,0,0,0,frame,(HMENU)(UINT_PTR)(10+i),instance,NULL);
        if (!tabs[i]) return 0;
    }
    const WCHAR *actions[]={L"Name",L"Date modified",L"Size",L"Kind",L"Subfolders",L"‹",L"›",L"×",
                            L"Desktop",L"Downloads",L"Documents",L"Tile left",L"Tile right",L"Duplicate",L"★   Pinned"};
    for (UINT i=0;i<COUNT(tools);++i) {
        tools[i]=CreateWindowExW(0,L"BUTTON",actions[i],WS_CHILD|BS_OWNERDRAW,0,0,0,0,frame,(HMENU)(UINT_PTR)(50+i),instance,NULL);
        if (!tools[i]) return 0;
    }
    appearance=CreateWindowExW(0,L"BUTTON",L"",WS_CHILD|BS_OWNERDRAW,0,0,0,0,frame,(HMENU)65,instance,NULL);
    if (!appearance || !create_extra(instance)) return 0;
    use_theme(dark);
    for (int id=10;id<=85;++id) {
        HWND control=GetDlgItem(frame,id);
        if (control && (id<13 || id>=30)) SetWindowSubclass(control,hover_button,1,0);
    }
    SendMessageW(search, EM_SETLIMITTEXT, 259, 0);
    SetWindowSubclass(search, prompt, 1, 0);
    fonts();
    for (size_t i=0;i<COUNT(last_place);++i) last_place[i].visible=-1;
    layout();
    initialized = TRUE;
    return 1;
}

API UINT desk_text(UINT index, WCHAR *out, UINT size) {
    WCHAR query[261];
    const WCHAR *src;
    if (index == UINT_MAX) { GetWindowTextW(search, query, COUNT(query)); src = query; }
    else if ((index & 0x7fffffffu) < active->count) {
        Item *row = &active->items[index & 0x7fffffffu];
        src = (index & 0x80000000u) ? row->detail : row->name;
    }
    else return 0;
    if (!*src || !size) return 0;
    if (index == UINT_MAX && browsing) {
        UINT n = (UINT)wcslen(query);
        if (n > size) return 0;
        memcpy(out,query,n*sizeof(WCHAR));
        return n;
    }
    int n = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, src, -1, out, (int)size, NULL, NULL, 0);
    return n > 0 ? (UINT)n - 1 : 0;
}
API void desk_show(const UINT *indices, UINT n, UINT current) {
    static BOOL app_list;
    if (strip) {
        app_list=FALSE;
        layout();
        count = min(n, LIMIT);
        strip_pos = current < count ? current : 0;
        for (UINT i = 0; i < count; ++i) shown[i] = indices[i];
        UINT start = strip_pos / strip * strip;
        int available = (target.right - target.left) - px(224);
        for (UINT i = 0; i < COUNT(slots); ++i) {
            if (i >= strip || start + i >= count || shown[start + i] >= active->count) {
                ShowWindow(slots[i], SW_HIDE); continue;
            }
            int w = available / (int)strip;
            MoveWindow(slots[i], px(160) + (int)i * w, px(7), w - px(5), px(40), FALSE);
            SetWindowTextW(slots[i], active->items[shown[start + i]].name);
            ShowWindow(slots[i], SW_SHOWNA);
        }
        EnableWindow(prevButton, count > strip);
        EnableWindow(nextButton, count > strip);
        RedrawWindow(frame, NULL, NULL, RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
        return;
    }
    int first = (int)SendMessageW(list, LB_GETTOPINDEX, 0, 0);
    if(browsing && !n){media_reset(FALSE);first_band=0;drag_index=UINT_MAX;}
    if(restored!=UINT_MAX && browsing && n) {
        current=restored;
        first=(int)restored_top;
        first_band=restored_top/columns;
        restored=UINT_MAX;
    }
    if(!browsing)restored=UINT_MAX;
    // App discovery and pins advance the catalog version. Reuse its unchanged
    // row prefix when refining a query without dropping Win32 string support.
    static UINT64 list_version;
    UINT same=0;
    if(tab==1 && app_list && list_version==desk_app_version()) {
        while(same<count && same<n && shown[same]==indices[same])++same;
    }
    app_list=tab==1;
    if(app_list)list_version=desk_app_version();
    BOOL replace=!same || same!=count || same!=n;
    // Even hidden list boxes recompute their scroll range on every insertion
    // unless redraw is suspended. The final layout restores actual visibility.
    if(replace) {
        SendMessageW(list,WM_SETREDRAW,FALSE,0);
        if(!same || count-same>16) {
            SendMessageW(list,LB_RESETCONTENT,0,0);
            count=0;
        } else {
            while(count>same)SendMessageW(list,LB_DELETESTRING,--count,0);
        }
        if(n>=64 && n<=LIMIT && n>count)SendMessageW(list,LB_INITSTORAGE,n-count,(LPARAM)(n-count)*64);
        for(UINT i=count;i<n && i<LIMIT;++i) {
            if(indices[i]>=active->count)break;
            if(SendMessageW(list,LB_ADDSTRING,0,(LPARAM)active->items[indices[i]].name)<0)break;
            shown[count++]=indices[i];
        }
    }
    if (count) {
        if (first >= 0 && (UINT)first < count && (UINT)first <= current)
            SendMessageW(list, LB_SETTOPINDEX, (WPARAM)first, 0);
        SendMessageW(list, LB_SETCURSEL, current < count ? current : 0, 0);
    }
    if(replace)SendMessageW(list,WM_SETREDRAW,TRUE,0);
    if (browsing) update_copy();
    if (tab==1) {
        EnableWindow(pin,count!=0 && mode!=2 && !scanning);
        if((GetWindowTextLengthW(frame)>14)!=!!scanning)
            SetWindowTextW(frame,scanning ? L"Rattle Desktop · Finding apps" : L"Rattle Desktop");
    } else if (GetWindowTextLengthW(frame)>14) SetWindowTextW(frame,L"Rattle Desktop");
    prefer_gallery();
    layout();
    ensure_visible();
    if(browsing && count && pane)preview(at_row(here()),3);
    if (!count && GetFocus()==list) focus_control(search);
    if (!mode && !IsWindowVisible(frame)) { ShowWindow(frame, SW_SHOWNORMAL); focus_control(search); }
    // Let Win32 combine edits, ready replies and preview completions in the
    // next paint instead of rendering an empty intermediate page synchronously.
    RedrawWindow(frame,NULL,NULL,RDW_INVALIDATE|RDW_ALLCHILDREN);
}
API UINT desk_selection(void) { return strip ? strip_pos : (UINT)SendMessageW(list, LB_GETCURSEL, 0, 0); }
API void desk_clear(void) {
    quiet = TRUE;
    SetWindowTextW(search, L"");
    quiet = FALSE;
}
API void desk_minimize(void) { if (!mode) ShowWindow(frame, SW_MINIMIZE); }
static BOOL keyboard(MSG *msg) {
    if ((msg->message==WM_KEYDOWN || msg->message==WM_SYSKEYDOWN) && msg->wParam==VK_F10 &&
        !mode && !composing && GetKeyState(VK_SHIFT)>=0 && GetKeyState(VK_MENU)>=0) {
        if (!(msg->lParam & (1LL<<30))) PostMessageW(frame,BAR_TOGGLE,0,0);
        return TRUE;
    }
    if (browsing && !composing && msg->message==WM_SYSKEYDOWN && (msg->lParam&(1LL<<29)) &&
        (msg->wParam==VK_LEFT || msg->wParam==VK_RIGHT)) { command=msg->wParam==VK_LEFT ? 45 : 46;return TRUE; }
    if (msg->message != WM_KEYDOWN) return FALSE;
    // Enter, Escape and navigation belong to the input method until it finishes.
    if (composing && (msg->hwnd==search || msg->hwnd==address)) return FALSE;
    WPARAM key = msg->wParam;
    BOOL ctrl = GetKeyState(VK_CONTROL) < 0;
    if (editing_path) {
        if (key!=VK_ESCAPE && key!=VK_RETURN) return FALSE;
        focus_control(search);
        if (key==VK_RETURN) command=55;
        return TRUE;
    }
    if (studio_key(key,ctrl,(msg->lParam&(1LL<<30))!=0))return TRUE;
    if (key==VK_F5 && tab)media_reset(TRUE);
    if (!strip && key==VK_F11 && !(msg->lParam & (1LL<<30))) {
        SendMessageW(frame,WM_COMMAND,65,(LPARAM)appearance);
        return TRUE;
    }
    if (!mode && !strip && tab==2 && ctrl && key=='L') {
        show_address();
        return TRUE;
    }
    if (key == VK_F9 && !(msg->lParam & (1LL << 30))) command = 20;
    else if (strip && key == VK_LEFT) command = 23;
    else if (strip && key == VK_RIGHT) command = 24;
    else if (strip && key == VK_PRIOR) command = 21;
    else if (strip && key == VK_NEXT) command = 22;
    else if (strip && (key == VK_ESCAPE || (ctrl && key == 'F'))) command = 20;
    else if (ctrl && key >= '1' && key <= '3') command = 10 + (int)key - '1';
    else if (browsing && ctrl && key=='F' && GetKeyState(VK_SHIFT)<0) command=44;
    else if (browsing && ctrl && key=='D' && !mode && !(msg->lParam&(1LL<<30))) command=53;
    else if (browsing && ctrl && key>='4' && key<='7') command=40+(int)key-'4';
    else if (!tab && ctrl && GetKeyState(VK_SHIFT)<0 && (key==VK_LEFT || key==VK_RIGHT)) command=key==VK_LEFT ? 51 : 52;
    else if (ctrl && key == 'F') { focus_control(search); SendMessageW(search, EM_SETSEL, 0, -1); }
    else if (key == VK_TAB) command = 10 + (int)((tab + (GetKeyState(VK_SHIFT) < 0 ? 2 : 1)) % 3);
    else if (browsing && ctrl && key == VK_PRIOR) command = 8;
    else if (browsing && ctrl && key == VK_NEXT) command = 9;
    else if (key == VK_F5) command = 4;
    else if (!tab && key==VK_F2 && !(msg->lParam & (1LL<<30))) command=29;
    else if (!tab && key==VK_F3 && !(msg->lParam & (1LL<<30))) command=30;
    else if (!tab && key==VK_F4 && !(msg->lParam & (1LL<<30))) command=31;
    else if (!tab && key == VK_F6 && !(msg->lParam & (1LL << 30))) command = 26;
    else if (tab==1 && key==VK_F6 && !(msg->lParam & (1LL << 30))) command=27;
    else if (browsing && key==VK_F6 && !(msg->lParam & (1LL << 30))) command=33;
    else if (tab==1 && key==VK_F7 && !scanning && !(msg->lParam & (1LL << 30))) command=28;
    else if (key == VK_F8 && !(msg->lParam & (1LL << 30))) toggle_key();
    else if (key == VK_ESCAPE) { if (!copy_cancel()) command = 3; }
    else if (key == VK_RETURN) { if (!(msg->lParam & (1LL << 30))) command = ctrl ? 7 : 2; }
    else if (key == VK_UP || key == VK_DOWN || key == VK_PRIOR || key == VK_NEXT ||
            ((key == VK_HOME || key == VK_END) && (ctrl || GetFocus() == list))) {
        SendMessageW(list, WM_KEYDOWN, key, msg->lParam);
    } else {
        if ((GetFocus() == list || (show_grid && GetFocus()==frame)) && !ctrl && key >= VK_SPACE && key != VK_DELETE) {
            focus_control(search);
            msg->hwnd = search;
        }
        return FALSE;
    }
    return TRUE;
}
API int desk_next(void) {
    MSG msg;
    for (;;) {
        if (command >= 0) {
            int code = command;
            command = -1;
            if (code!=5 && code!=2 && code!=7) keep_workspace();
            if (code==4 && bars_on) bars_dirty=TRUE;
            if (code != 5 && (!browsing || code >= 10)) *notice = 0;
            return code;
        }
        // Completion can arrive in a nested movement or resize loop. An edit
        // in that loop must never overwrite the notification for a ready page.
        if (folder_ready) {
            folder_ready = FALSE;
            if (browsing) return 6;
        }
        if (dirty && !GetCapture()) {
            dirty = FALSE;
            receive_apps();
            if (tab == 1) return 5;
        }
        if ((bars_dirty || bars_page) && !GetCapture()) {
            BOOL refresh=bars_dirty;
            bars_dirty=bars_page=FALSE;
            if (refresh) return 32; // Also drop the old snapshot after F10 turns bars off.
            if (bars_on) return 36;
        }
        if (GetMessageW(&msg, NULL, 0, 0) <= 0) return 0;
        if (keyboard(&msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}
API void desk_close(void) {
    quiet = TRUE;
    initialized = FALSE;
    drop_live();
    media_stop();
    retire_bars();
    stop_copy();
    stop_launch();
    update_hooks();
    if (hotkey) UnregisterHotKey(frame, 1);
    stop_pages();
    retire_catalogs();
    DestroyWindow(frame);
    DeleteObject(bg); DeleteObject(field);
    DeleteObject(body); DeleteObject(strong); DeleteObject(captionFont); DeleteObject(heading); DeleteObject(micro);
    if (com) CoUninitialize();
}


// A normal, non-topmost window. No work area reservation or persistent shell state.
API UINT desk_strip(UINT enabled) {
    changing = TRUE;
    // Strip mode also changes control visibility directly.
    for (size_t i=0;i<COUNT(last_place);++i) last_place[i].visible=-1;
    if (enabled) {
        if (!strip) {
            saved.length = sizeof(saved);
            GetWindowPlacement(frame, &saved);
            if (IsZoomed(frame)) ShowWindow(frame, SW_RESTORE);
            focus_control(frame);
            ShowWindow(search, SW_HIDE); ShowWindow(list, SW_HIDE); ShowWindow(compact, SW_HIDE);
            for (UINT i = 0; i < 3; ++i) ShowWindow(tabs[i], SW_HIDE);
            SetWindowLongPtrW(frame, GWL_STYLE, (GetWindowLongPtrW(frame,GWL_STYLE) & ~WS_OVERLAPPEDWINDOW) | WS_POPUP);
        }
        MONITORINFO m = {sizeof(m)};
        GetMonitorInfoW(MonitorFromWindow(frame, MONITOR_DEFAULTTONEAREST), &m);
        int w = min(px(1410), m.rcWork.right - m.rcWork.left - px(16));
        int x = (m.rcWork.left + m.rcWork.right - w) / 2;
        int y = m.rcWork.bottom - px(bars_on ? 122 : 64);
        strip = (UINT)max(1, min(8, (w - px(224)) / px(145)));
        target = (RECT){x, y, x+w, y+px(54)};
        SetWindowPos(frame, NULL, x, y, w, px(54), SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        MoveWindow(expand, px(6),px(7),px(108),px(40),TRUE);
        MoveWindow(prevButton, px(116),px(7),px(40),px(40),TRUE);
        MoveWindow(nextButton, w-px(52),px(7),px(44),px(40),TRUE);
        ShowWindow(expand, SW_SHOWNA); ShowWindow(prevButton, SW_SHOWNA); ShowWindow(nextButton, SW_SHOWNA);
    } else if (strip) {
        strip = 0;
        ShowWindow(expand, SW_HIDE); ShowWindow(prevButton, SW_HIDE); ShowWindow(nextButton, SW_HIDE);
        for (UINT i = 0; i < COUNT(slots); ++i) ShowWindow(slots[i], SW_HIDE);
        SetWindowLongPtrW(frame, GWL_STYLE, (GetWindowLongPtrW(frame,GWL_STYLE) & ~WS_POPUP) | WS_OVERLAPPEDWINDOW);
        SetWindowPos(frame, NULL,0,0,0,0, SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOZORDER|SWP_FRAMECHANGED);
        SetWindowPlacement(frame, &saved);
        for (UINT i = 0; i < COUNT(tabs); ++i) ShowWindow(tabs[i], SW_SHOWNA);
        ShowWindow(search, SW_SHOWNA); ShowWindow(compact, SW_SHOWNA);
        focus_control(search);
    }
    changing = FALSE;
    layout();
    return strip;
}
