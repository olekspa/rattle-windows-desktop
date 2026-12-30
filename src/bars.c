// One no-activate surface per display. Only the UI thread owns the task
// snapshot. Rattle chooses each display's task order and visible page.
#include "desktop.h"
#include <windowsx.h>
#include <commctrl.h>

#define DISPLAYS 32
#define SLOTS 8
#define BUTTONS (SLOTS+5)
typedef struct { HMONITOR id; MONITORINFOEXW info; } Screen;
typedef struct { Screen data[DISPLAYS]; UINT count; } Screens;
typedef struct {
    Screen screen;
    HWND window, buttons[BUTTONS];
    HFONT font;
    UINT dpi, width, page, pages;
    int step, wheel;
    Item task[SLOTS];
    BOOL current[SLOTS];
    HWND peek,hover;
    HTHUMBNAIL thumbnail;
    UINT visible;
} Bar;
static Bar bars[DISPLAYS];
static UINT number;
static Catalog tasks;
static UINT owner[LIMIT];
static BOOL layout_needed;
BOOL bars_on;
HMONITOR move_target;

static BOOL CALLBACK collect_screen(HMONITOR id,HDC dc,LPRECT bounds,LPARAM arg) {
    (void)dc; (void)bounds;
    Screens *screens=(Screens *)arg;
    if (screens->count>=DISPLAYS) return FALSE;
    Screen *s=&screens->data[screens->count];
    s->id=id;
    s->info.cbSize=sizeof(s->info);
    if (GetMonitorInfoW(id,(MONITORINFO *)&s->info)) ++screens->count;
    return TRUE;
}
static int by_position(const void *a,const void *b) {
    const Screen *x=a,*y=b;
    RECT p=x->info.rcMonitor,q=y->info.rcMonitor;
    if (p.left!=q.left) return p.left<q.left ? -1 : 1;
    if (p.top!=q.top) return p.top<q.top ? -1 : 1;
    return wcscmp(x->info.szDevice,y->info.szDevice);
}
static void screens_now(Screens *s) {
    s->count=0;
    EnumDisplayMonitors(NULL,NULL,collect_screen,(LPARAM)s);
    qsort(s->data,s->count,sizeof(Screen),by_position);
}
static Item *selected_window(UINT index) {
    if (mode || tab || !active || index>=active->count) return NULL;
    Item *item=&active->items[index];
    if (!current_window(item)) {
        StringCchCopyW(notice,128,L"Window no longer available");
        return NULL;
    }
    if (!IsWindowEnabled(item->window)) {
        StringCchCopyW(notice,128,L"Switch to the open dialog first");
        return NULL;
    }
    return item;
}
API void desk_min_restore(UINT index) {
    Item *item=selected_window(index);
    if (!item) return;
    HWND h=item->window;
    if (!ShowWindowAsync(h,IsIconic(h) ? SW_RESTORE : SW_MINIMIZE))
        StringCchCopyW(notice,128,L"Windows declined the request");
    request_refresh();
}
API void desk_max_restore(UINT index) {
    Item *item=selected_window(index);
    if (!item) return;
    HWND h=item->window;
    if (!IsZoomed(h) && !(GetWindowLongPtrW(h,GWL_STYLE)&WS_MAXIMIZEBOX)) {
        StringCchCopyW(notice,128,L"This window cannot be maximized");
        return;
    }
    if (!ShowWindowAsync(h,IsZoomed(h) ? SW_RESTORE : SW_MAXIMIZE))
        StringCchCopyW(notice,128,L"Windows declined the request");
    request_refresh();
}
BOOL window_icon(HDC dc,HWND window,int x,int y,int side) {
    // Borrow only a class icon, never synchronously message another process.
    HICON icon=(HICON)GetClassLongPtrW(window,GCLP_HICONSM);
    if (!icon) icon=(HICON)GetClassLongPtrW(window,GCLP_HICON);
    return icon && DrawIconEx(dc,x,y,icon,side,side,0,NULL,DI_NORMAL);
}
API int desk_bounds(UINT index,int *coords,UINT tiling) {
    HMONITOR wanted=move_target;
    move_target=NULL;
    Item *item=selected_window(index);
    if (!item) return 0;
    Screens s;
    screens_now(&s);
    HMONITOR id=MonitorFromWindow(item->window,MONITOR_DEFAULTTONEAREST);
    RECT r;
    if (s.count<2 && !tiling) { StringCchCopyW(notice,128,L"Connect another display to move this window"); return 0; }
    if (IsIconic(item->window) || IsZoomed(item->window) || !GetWindowRect(item->window,&r)) {
        StringCchCopyW(notice,128,L"Restore the window before moving it");
        return 0;
    }
    for (UINT i=0;i<s.count;++i) if (s.data[i].id==id) {
        UINT target=(i+1)%s.count;
        if (wanted && !tiling) {
            target=0;
            while(target<s.count && s.data[target].id!=wanted)++target;
            if(target==s.count || target==i)return 0;
        }
        RECT from=s.data[i].info.rcWork,to=s.data[target].info.rcWork;
        int values[]={r.left,r.top,r.right-r.left,r.bottom-r.top,from.left,from.top,from.right,from.bottom,
                      to.left,to.top,to.right,to.bottom};
        memcpy(coords,values,sizeof(values));
        return 1;
    }
    return 0;
}
API void desk_move(UINT index,int x,int y,int w,int h) {
    Item *item=selected_window(index);
    if (!item || w<=0 || h<=0) return;
    if (IsIconic(item->window) || IsZoomed(item->window) ||
        !SetWindowPos(item->window,NULL,x,y,w,h,SWP_NOACTIVATE|SWP_NOZORDER|SWP_ASYNCWINDOWPOS))
        StringCchCopyW(notice,128,L"Could not move this window");
    request_refresh();
}

static int unit(const Bar *b,int n) { return MulDiv(n,(int)b->dpi,96); }
void repaint_bars(void) {
    for (UINT i=0;i<number;++i) {
        if (bars[i].window) RedrawWindow(bars[i].window,NULL,NULL,RDW_INVALIDATE|RDW_ALLCHILDREN);
    }
}
static void dismiss(Bar *b) {
    if(b->thumbnail)DwmUnregisterThumbnail(b->thumbnail);
    if(b->peek)DestroyWindow(b->peek);
    b->thumbnail=NULL;b->peek=NULL;b->hover=NULL;
}
static void show_task(Bar *b,HWND button,UINT i) {
    if(i>=b->visible || !current_window(&b->task[i]) || !IsWindowVisible(button))return;
    dismiss(b);
    RECT r;GetWindowRect(button,&r);
    RECT area=b->screen.info.rcWork;
    int w=unit(b,244),h=unit(b,153);
    int x=max(area.left,min(area.right-w,(r.left+r.right-w)/2));
    b->peek=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_TOPMOST|WS_EX_TRANSPARENT,
        L"STATIC",L"",WS_POPUP|SS_BLACKRECT,x,r.top-unit(b,12)-h,w,h,NULL,NULL,GetModuleHandleW(NULL),NULL);
    if(!b->peek)return;
    b->hover=button;
    if(FAILED(DwmRegisterThumbnail(b->peek,b->task[i].window,&b->thumbnail))) {dismiss(b);return;}
    SIZE sz;
    if(FAILED(DwmQueryThumbnailSourceSize(b->thumbnail,&sz)) || sz.cx<=0 || sz.cy<=0) {dismiss(b);return;}
    int tw=min(w,MulDiv(h,sz.cx,sz.cy)),th=min(h,MulDiv(w,sz.cy,sz.cx));
    DWM_THUMBNAIL_PROPERTIES props={0};
    props.dwFlags=DWM_TNP_VISIBLE|DWM_TNP_RECTDESTINATION;
    props.fVisible=TRUE;props.rcDestination=(RECT){(w-tw)/2,(h-th)/2,(w+tw)/2,(h+th)/2};
    if(FAILED(DwmUpdateThumbnailProperties(b->thumbnail,&props))) {dismiss(b);return;}
    ShowWindow(b->peek,SW_SHOWNOACTIVATE);
}
static LRESULT CALLBACK task_hover(HWND h,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data) {
    Bar *b=(Bar *)data;
    if(msg==WM_MOUSEMOVE && b->hover!=h) {
        TRACKMOUSEEVENT track={sizeof(track),TME_HOVER|TME_LEAVE,h,380};
        TrackMouseEvent(&track);
    } else if(msg==WM_MOUSEHOVER)show_task(b,h,(UINT)id);
    else if((msg==WM_MOUSELEAVE || msg==WM_LBUTTONDOWN || msg==WM_SHOWWINDOW) && b->hover==h)dismiss(b);
    return DefSubclassProc(h,msg,wp,lp);
}
static void paint_button(Bar *b,DRAWITEMSTRUCT *d) {
    HDC dc=d->hDC;
    RECT r=d->rcItem;
    UINT i=d->CtlID-100;
    if (i>=BUTTONS) return;
    BOOL task=i>=5, on=task && b->current[i-5];
    BOOL enabled=!(d->itemState & ODS_DISABLED);
    COLORREF base=palette.sidebar, accent=palette.accent;
    SetDCBrushColor(dc,base);
    FillRect(dc,&r,(HBRUSH)GetStockObject(DC_BRUSH));
    COLORREF back=(d->itemState&ODS_SELECTED) ? palette.hover :
        on || !i ? palette.chosen : task ? palette.surface : base;
    HGDIOBJ brush=SelectObject(dc,GetStockObject(DC_BRUSH));
    HGDIOBJ pen=SelectObject(dc,GetStockObject(NULL_PEN));
    SetDCBrushColor(dc,back);
    RoundRect(dc,0,0,r.right,r.bottom,unit(b,14),unit(b,14));
    if (task) {
        BOOL minimized=b->task[i-5].iconic;
        SetDCBrushColor(dc,minimized ? palette.highlight : on ? accent : palette.icons);
        RECT mark={unit(b,9),unit(b,11),unit(b,12),r.bottom-unit(b,11)};
        FillRect(dc,&mark,(HBRUSH)GetStockObject(DC_BRUSH));
        if(on) {
            RECT active_line={r.right/2-unit(b,11),r.bottom-unit(b,4),r.right/2+unit(b,11),r.bottom-unit(b,2)};
            SetDCBrushColor(dc,accent);
            FillRect(dc,&active_line,(HBRUSH)GetStockObject(DC_BRUSH));
        }
        r.left+=unit(b,19); r.right-=unit(b,7);
        if (window_icon(dc,b->task[i-5].window,r.left,(r.bottom-unit(b,20))/2,unit(b,20))) r.left+=unit(b,26);
    }
    SelectObject(dc,brush); SelectObject(dc,pen);
    WCHAR label[TITLE];
    GetWindowTextW(d->hwndItem,label,TITLE);
    SetBkMode(dc,TRANSPARENT);
    SetTextColor(dc,!enabled ? palette.disabled : !i || on ? accent :
                 task ? palette.ink : palette.muted);
    HGDIOBJ old=SelectObject(dc,b->font);
    DrawTextW(dc,label,-1,&r,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX|(task ? DT_LEFT : DT_CENTER));
    SelectObject(dc,old);
}
static void button(Bar *b,UINT i) {
    if (i<2) {
        PostMessageW(frame,BAR_OPEN,i ? 0 : 1,(LPARAM)b->screen.id);
    } else if (i==4) {
        PostMessageW(frame,BAR_TOGGLE,0,0);
    } else if (i==2 || i==3) {
        b->step=i==2 ? -1 : 1;
        PostMessageW(frame,BAR_REFRESH,1,0);
    } else if (i>=5 && i-5<b->visible) {
        Item *t=&b->task[i-5];
        if (current_window(t) && MonitorFromWindow(t->window,MONITOR_DEFAULTTONEAREST)==b->screen.id) {
            if (GetForegroundWindow()==t->window && !IsIconic(t->window) && IsWindowEnabled(t->window))
                ShowWindowAsync(t->window,SW_MINIMIZE);
            else if (!activate_window(t)) {
                StringCchCopyW(notice,128,L"Windows declined focus • use Alt + Tab");
                InvalidateRect(frame,NULL,FALSE);
            }
        }
        request_refresh();
    }
}
static LRESULT CALLBACK bar_proc(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
    if (msg==WM_NCCREATE) SetWindowLongPtrW(h,GWLP_USERDATA,(LONG_PTR)((CREATESTRUCTW *)lp)->lpCreateParams);
    Bar *b=(Bar *)GetWindowLongPtrW(h,GWLP_USERDATA);
    if (!b) return DefWindowProcW(h,msg,wp,lp);
    switch (msg) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_CLOSE: PostMessageW(frame,BAR_TOGGLE,0,0); return 0;
    case WM_DPICHANGED: reflow_bars(); return 0;
    case WM_COMMAND:
        if (HIWORD(wp)==BN_CLICKED && LOWORD(wp)>=100 && LOWORD(wp)<100+BUTTONS &&
            b->buttons[LOWORD(wp)-100]==(HWND)lp && IsWindowEnabled((HWND)lp)) button(b,LOWORD(wp)-100);
        return 0;
    case WM_MOUSEWHEEL:
        b->wheel+=GET_WHEEL_DELTA_WPARAM(wp);
        if (b->wheel>=WHEEL_DELTA || b->wheel<=-WHEEL_DELTA) {
            button(b,b->wheel>0 ? 2 : 3);
            b->wheel%=WHEEL_DELTA;
        }
        return 0;
    case WM_DRAWITEM: paint_button(b,(DRAWITEMSTRUCT *)lp); return TRUE;
    case WM_PAINT:
    case WM_PRINTCLIENT: {
        PAINTSTRUCT ps;
        HDC dc=msg==WM_PAINT ? BeginPaint(h,&ps) : (HDC)wp;
        RECT r; GetClientRect(h,&r);
        SetDCBrushColor(dc,palette.sidebar);
        FillRect(dc,&r,(HBRUSH)GetStockObject(DC_BRUSH));
        if (b->font && r.right>=unit(b,580)) {
            WCHAR summary[64];
            if (b->pages>1) StringCchPrintfW(summary,COUNT(summary),L"%u / %u",b->page+1,b->pages);
            else StringCchPrintfW(summary,COUNT(summary),L"%u %s",b->visible,b->visible==1 ? L"task" : L"tasks");
            r.left=r.right-unit(b,196); r.right-=unit(b,113);
            HGDIOBJ old=SelectObject(dc,b->font);
            SetBkMode(dc,TRANSPARENT);
            SetTextColor(dc,palette.muted);
            DrawTextW(dc,summary,-1,&r,DT_CENTER|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX);
            SelectObject(dc,old);
        }
        if (msg==WM_PAINT) EndPaint(h,&ps);
        return 0;
    }
    }
    return DefWindowProcW(h,msg,wp,lp);
}
static void release_bar(Bar *b) {
    dismiss(b);
    if (b->window) DestroyWindow(b->window);
    if (b->font) DeleteObject(b->font);
    ZeroMemory(b,sizeof(*b));
}
static BOOL make_bar(Bar *b,const Screen *s) {
    static const WCHAR *labels[]={L"Apps",L"Windows",L"‹",L"›",L"×"};
    RECT work=s->info.rcWork;
    b->screen=*s;
    HINSTANCE inst=GetModuleHandleW(NULL);
    b->window=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_TOPMOST,L"RattleDisplayBar",
        s->info.szDevice,WS_POPUP|WS_CLIPCHILDREN,work.left,work.top,4,4,NULL,NULL,inst,b);
    if (!b->window) return FALSE;
    b->dpi=GetDpiForWindow(b->window);
    b->font=CreateFontW(-unit(b,14),0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
                         CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
    if (!b->font) return FALSE;
    int w=min(unit(b,1560),work.right-work.left-unit(b,16)),h=unit(b,50);
    if (w<unit(b,340) || h+unit(b,8)>work.bottom-work.top) return FALSE;
    SetWindowPos(b->window,HWND_TOPMOST,work.left+(work.right-work.left-w)/2,work.bottom-h-unit(b,8),
                 w,h,SWP_NOACTIVATE);
    BOOL roomy=w>=unit(b,580);
    int available=w-unit(b,roomy ? 420 : 298);
    b->width=(UINT)max(1,min(SLOTS,available/unit(b,150)));
    for (UINT i=0;i<5+b->width;++i) {
        const int x[]={6,84,184,0,0}, size[]={74,96,34,34,34};
        int left=i>=5 ? unit(b,roomy ? 188 : 222)+(int)(i-5)*available/(int)b->width :
                 i==2 && roomy ? w-unit(b,110) :
                 i>=3 ? w-unit(b,i==3 ? 74 : 38) : unit(b,x[i]);
        int wide=i>=5 ? available/(int)b->width-unit(b,4) : unit(b,size[i]);
        b->buttons[i]=CreateWindowExW(0,L"BUTTON",i<5 ? labels[i] : L"",WS_CHILD|BS_OWNERDRAW|(i<5 ? WS_VISIBLE : 0),
            left,unit(b,6),wide,h-unit(b,12),b->window,(HMENU)(UINT_PTR)(100+i),inst,NULL);
        if (!b->buttons[i]) return FALSE;
        if(i>=5)SetWindowSubclass(b->buttons[i],task_hover,i-5,(DWORD_PTR)b);
    }
    return TRUE;
}
void retire_bars(void) {
    bars_on=FALSE;
    while (number) release_bar(&bars[--number]);
    free(tasks.items);
    ZeroMemory(&tasks,sizeof(tasks));
}
void reflow_bars(void) {
    if (bars_on) {
        layout_needed=TRUE;
        PostMessageW(frame,BAR_REFRESH,0,0);
    }
}
void toggle_bars(void) {
    if (mode) return;
    if (bars_on) retire_bars();
    else {
        WNDCLASSW cls={0};
        cls.lpfnWndProc=bar_proc;
        cls.hInstance=GetModuleHandleW(NULL);
        cls.hCursor=LoadCursorW(NULL,IDC_ARROW);
        cls.lpszClassName=L"RattleDisplayBar";
        if (!RegisterClassW(&cls) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) {
            StringCchCopyW(notice,128,L"Display taskbars unavailable");
            return;
        }
        bars_on=TRUE;
        reflow_bars();
    }
    update_hooks();
}
static BOOL CALLBACK add_task(HWND window,LPARAM arg) {
    (void)arg;
    Item row={0};
    if (!task_info(window,&row)) return TRUE;
    HMONITOR screen=MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST);
    for (UINT d=0;d<number;++d) if (bars[d].screen.id==screen) {
        Item *item=append_item(&tasks);
        if (!item) return FALSE;
        *item=row; owner[tasks.count-1]=d;
        break;
    }
    return TRUE;
}
static BOOL covered(Bar *b,HWND fg) {
    if (!fg || fg==GetShellWindow() || fg==GetDesktopWindow() || IsIconic(fg) || !IsWindowVisible(fg)) return FALSE;
    RECT r,m=b->screen.info.rcMonitor;
    if (FAILED(DwmGetWindowAttribute(fg,DWMWA_EXTENDED_FRAME_BOUNDS,&r,sizeof(r))) && !GetWindowRect(fg,&r)) return FALSE;
    return r.left<=m.left && r.top<=m.top && r.right>=m.right && r.bottom>=m.bottom;
}
API UINT desk_collect(UINT *total) {
    *total=0;
    if (!bars_on) return 0;
    if (layout_needed) {
        layout_needed=FALSE;
        Screens list;
        screens_now(&list);
        while (number) release_bar(&bars[--number]);
        for (UINT i=0;i<list.count;++i) {
            if (make_bar(&bars[number],&list.data[i])) ++number;
            else release_bar(&bars[number]);
        }
        if (number<list.count || !number) {
            StringCchCopyW(notice,128,L"Some display bars unavailable • check screen size");
            InvalidateRect(frame,NULL,FALSE);
        }
    }
    tasks.count=0; tasks.partial=FALSE;
    EnumWindows(add_task,0);
    *total=tasks.count;
    return number;
}
API uint64_t desk_task(UINT index,UINT *display) {
    if (index>=tasks.count) return 0;
    *display=owner[index];
    Item *row=&tasks.items[index];
    return ((uint64_t)row->pid<<32)|(UINT)(UINT_PTR)row->window;
}
API UINT desk_width(UINT d,UINT *page,int *step) {
    if (d>=number) return 0;
    Bar *b=&bars[d];
    *page=b->page; *step=b->step; b->step=0;
    return b->width;
}
API void desk_publish(UINT d,const UINT *rows,UINT n,UINT page) {
    if (d>=number || n>tasks.count) return;
    Bar *b=&bars[d];
    if (!b->width || (page && (!n || page>(n-1)/b->width))) return;
    UINT pages=n ? 1+(n-1)/b->width : 0;
    BOOL status_changed=b->page!=page || b->pages!=pages;
    b->page=page;
    b->pages=pages;
    UINT first=page*b->width;
    UINT visible=min(n-first,b->width);
    HWND focus=GetForegroundWindow();
    if (focus) focus=GetAncestor(focus,GA_ROOTOWNER);
    for (UINT i=0;i<b->width;++i) {
        HWND btn=b->buttons[5+i];
        if (i>=visible || rows[first+i]>=tasks.count || owner[rows[first+i]]!=d) {
            if (i<b->visible) { ShowWindow(btn,SW_HIDE); SetWindowTextW(btn,L""); }
            continue;
        }
        Item *t=&tasks.items[rows[first+i]];
        BOOL selected=t->window==focus;
        BOOL redraw=i>=b->visible || selected!=b->current[i] || b->task[i].iconic!=t->iconic;
        BOOL rename=i>=b->visible || wcscmp(b->task[i].name,t->name);
        if(b->hover==btn && b->task[i].window!=t->window)dismiss(b);
        b->task[i]=*t; b->current[i]=selected;
        if (rename) SetWindowTextW(btn,t->name);
        if (i>=b->visible) ShowWindow(btn,SW_SHOWNA);
        if (redraw || rename) InvalidateRect(btn,NULL,FALSE);
    }
    if (status_changed || b->visible!=visible) InvalidateRect(b->window,NULL,FALSE);
    b->visible=visible;
    EnableWindow(b->buttons[2],n>b->width);
    EnableWindow(b->buttons[3],n>b->width);
    BOOL show=!covered(b,GetForegroundWindow());
    if(!show && b->peek)dismiss(b);
    if (!!IsWindowVisible(b->window)!=show) ShowWindow(b->window,show ? SW_SHOWNOACTIVATE : SW_HIDE);
}
