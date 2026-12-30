// Child buttons keep their Win32 labels and command IDs in every layout.
static BOOL CALLBACK add_monitor(HMONITOR m,HDC dc,LPRECT bounds,LPARAM arg) {
    (void)dc;(void)arg;
    if(monitor_count>=COUNT(monitor_boxes))return FALSE;
    monitor_ids[monitor_count]=m;
    monitor_boxes[monitor_count++]=*bounds;
    return TRUE;
}
static void paint_screen_map(HDC dc,RECT area,const Item *f) {
    label(dc,(RECT){area.left,area.top,area.right,area.top+px(21)},strong,ink,L"Move to display",DT_LEFT);
    area.top+=px(27);
    EnumDisplayMonitors(NULL,NULL,add_monitor,0);
    if(!monitor_count)return;
    RECT all=monitor_boxes[0];
    for(UINT i=1;i<monitor_count;++i) UnionRect(&all,&all,&monitor_boxes[i]);
    int w=all.right-all.left,h=all.bottom-all.top;
    if(w<=0 || h<=0){monitor_count=0;return;}
    double scale=min((double)(area.right-area.left)/w,(double)(area.bottom-area.top)/h);
    for(UINT i=0;i<monitor_count;++i) {
        RECT b=monitor_boxes[i];
        RECT box={area.left+(int)((b.left-all.left)*scale),area.top+(int)((b.top-all.top)*scale),
                  area.left+(int)((b.right-all.left)*scale),area.top+(int)((b.bottom-all.top)*scale)};
        InflateRect(&box,-px(3),-px(3));
        monitor_boxes[i]=box;
        BOOL on=f->window && monitor_ids[i]==MonitorFromWindow(f->window,MONITOR_DEFAULTTONULL);
        round_box(dc,box,6,on?chosen:surface,on?accent:line);
        MONITORINFOEXW info={0};info.cbSize=sizeof(info);
        if(GetMonitorInfoW(monitor_ids[i],(MONITORINFO *)&info))
            label(dc,box,strong,on?accent:ink,wcslen(info.szDevice)>11 ? info.szDevice+11 : info.szDevice,DT_CENTER);
    }
}
static void redraw(void) {
    layout();
    RedrawWindow(frame,NULL,NULL,RDW_INVALIDATE|RDW_ALLCHILDREN);
}
static void on_select(void) {
    if(browsing)update_copy();
    if(strip)return;
    if(browsing && !mode) {
        UINT i=here();
        media_reset(FALSE);
        preview(at_row(i),quick ? 4:3);
        if(thumbnails && (pane || show_grid)) {
            if(i>0)preview(at_row(i-1),1);
            if(i<count)preview(at_row(i+1),1);
        }
    }
    ensure_visible();
    InvalidateRect(frame,NULL,FALSE);
    InvalidateRect(extra(71),NULL,FALSE);
}
static void pick(UINT i) {
    if(i>=count)return;
    SendMessageW(list,LB_SETCURSEL,i,0);
    on_select();
}
static int sheet_count(void) {return overlay==1?(int)stars:(int)COUNT(settings);}
static void sheet(int which) {
    overlay=which;overlay_index=0;overlay_top=0;
    quick=FALSE;
    if(which)focus_control(frame);
    redraw();
    if(!which)focus_control(show_grid?frame:list);
}
static void look(BOOL on) {
    if(on && (!browsing || !at_row(here())))return;
    quick=on;
    focus_control(frame);
    redraw();
    on_select();
    if(!on && !show_grid)focus_control(list);
}
static void open_parent(const Item *f) {
    if(!f || !*f->path)return;
    StringCchCopyW(reveal_target,MAX_PATH,f->path);
    overlay=0;quick=FALSE;
    command=56;
}
static void activate_choice(void) {
    if(overlay==1) {
        if((UINT)overlay_index<stars)open_parent(&starred[overlay_index]);
        return;
    }
    switch(overlay_index) {
    case 0:SendMessageW(frame,WM_COMMAND,65,0);focus_control(frame);break;
    case 1:dense=!dense;break;
    case 2:thumbnails=!thumbnails;media_reset(TRUE);break;
    case 3:inspect_on=!inspect_on;break;
    case 12:sheet(0);return;
    default:return;
    }
    redraw();
}
static void choose_sort(void) {
    HMENU menu=CreatePopupMenu();
    if(!menu)return;
    const WCHAR *labels[]={L"Name",L"Date modified",L"Size",L"Kind"};
    UINT index=(folder_flags>>3)&3;
    for(UINT i=0;i<4;++i)AppendMenuW(menu,MF_STRING|(index==i?MF_CHECKED:0),i+1,labels[i]);
    AppendMenuW(menu,MF_SEPARATOR,0,NULL);
    AppendMenuW(menu,MF_STRING,5,folder_flags&32?L"Sort ascending":L"Sort descending");
    RECT r;GetWindowRect(extra(79),&r);
    int n=(int)TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY,r.left,r.bottom,0,frame,NULL);
    DestroyMenu(menu);
    if(n>=1 && n<=5)command=n==5 ? 40+(int)index:39+n;
}
static void studio_action(UINT id) {
    if(id==74){sheet(overlay==2?0:2);return;}
    if(id==78) {
        if(overlay)sheet(0);
        else if(quick)look(FALSE);
        else {inspect_on=FALSE;redraw();}
        return;
    }
    if(id==81){inspect_on=!inspect_on;redraw();return;}
    if(id==76 && tab==1){command=58;return;}
    if(id==77 && !tab){command=30;return;}
    if(id==75){copy_cancel();return;}
    if(!browsing)return;
    Item *f=at_row(here());
    switch(id) {
    case 66:case 67:
        explicit_view=TRUE;gallery=id==66;
        focus_control(frame);redraw();ensure_visible();
        if(!gallery)focus_control(list);
        return;
    case 68:if(inspector.right-rail(inspector.right)<px(770) || inspector.bottom<px(470)){look(TRUE);return;}
        inspect_on=!inspect_on;redraw();ensure_visible();return;
    case 69:sheet(overlay==1?0:1);return;
    case 70:look(!quick);return;
    case 71:star_item(f,FALSE);break;
    case 72:open_parent(f);return;
    case 73:
        if(!f || !f->reveal || !*f->path || (f->attrs&FILE_ATTRIBUTE_REPARSE_POINT)) {
            inform(L"Select a regular file to compare its name");return;
        }
        quick=FALSE;
        command=57;return;
    case 84:case 85: {
        UINT kind=filter_kind();
        WCHAR old[261],value[260];
        GetWindowTextW(search,old,COUNT(old));
        const WCHAR *tail=old+(kind==84?11:kind==85?9:0);
        if(*tail==L'=')++tail;
        const WCHAR *prefix=kind==id?L"":id==84?L"kind:image ":L"kind:doc ";
        if(FAILED(StringCchPrintfW(value,COUNT(value),L"%s%s",prefix,tail))) {
            inform(L"Shorten your search before adding a filter");return;
        }
        SetWindowTextW(search,value);
        focus_control(search);
        SendMessageW(search,EM_SETSEL,wcslen(value),wcslen(value));
        return;
    }
    case 79:choose_sort();return;
    case 80:command=53;return;
    case 82:if(here()>0 && here()<count)pick(here()-1);else if(folder_skip)command=8;break;
    case 83:if(here()+1<count)pick(here()+1);else if(folder_skip+count<folder_total)command=9;break;
    }
    focus_control(show_grid || quick ? frame:list);
}
static BOOL studio_key(WPARAM key,BOOL ctrl,BOOL repeat) {
    if(strip)return FALSE;
    if(overlay) {
        int n=sheet_count();
        if(key==VK_ESCAPE || key==VK_F1)sheet(0);
        else if(key==VK_RETURN && !repeat)activate_choice();
        else if(key==VK_F11 && !repeat)SendMessageW(frame,WM_COMMAND,65,0);
        else if(overlay==1 && key=='S' && !repeat && n) {
            star_item(&starred[overlay_index],FALSE);
            overlay_index=max(0,min(overlay_index,(int)stars-1));
        } else if(key==VK_UP || key==VK_DOWN)overlay_index=max(0,min(n-1,overlay_index+(key==VK_UP?-1:1)));
        else if(key==VK_HOME)overlay_index=0;
        else if(key==VK_END)overlay_index=max(0,n-1);
        InvalidateRect(frame,NULL,FALSE);return TRUE;
    }
    if(key==VK_F1 && !repeat){sheet(2);return TRUE;}
    if(!browsing)return FALSE;
    BOOL typing=GetFocus()==search && !quick;
    if(key==VK_ESCAPE && quick) {look(FALSE);return TRUE;}
    if(quick && key==VK_RETURN){look(FALSE);return TRUE;}
    if(!ctrl && key==VK_SPACE && (!typing || !GetWindowTextLengthW(search))) {
        if(!repeat)look(!quick);
        return TRUE;
    }
    if(!ctrl && !typing && key==VK_OEM_2) {
        if(GetKeyState(VK_SHIFT)<0)sheet(2);
        else {if(quick)look(FALSE);focus_control(search);SendMessageW(search,EM_SETSEL,0,-1);}
        return TRUE;
    }
    if(ctrl && (key=='R' || key=='M')){if(!repeat)studio_action(key=='R'?72:73);return TRUE;}
    if(!ctrl && !typing && (key=='S' || key=='P' || key=='L' || key=='G')) {
        if(!repeat) {
            if(quick && key!='S')look(FALSE);
            studio_action(key=='S'?71:key=='P'?68:key=='G'?66:67);
        }
        return TRUE;
    }
    if((ctrl && (key=='F' || key=='L')) && quick)look(FALSE);
    if(!ctrl && (show_grid || quick) && (key==VK_UP || key==VK_DOWN || (!typing &&
        (key==VK_LEFT || key==VK_RIGHT || key==VK_HOME || key==VK_END || key==VK_PRIOR || key==VK_NEXT)))) {
        if(!count)return TRUE;
        int cols=quick?1:(int)columns;
        int delta=key==VK_LEFT?-1:key==VK_RIGHT?1:key==VK_UP?-cols:key==VK_DOWN?cols:
            key==VK_HOME?-(int)count:key==VK_END?(int)count:(key==VK_NEXT?1:-1)*cols*visible_bands();
        focus_control(frame);
        pick((UINT)max(0,min((int)count-1,(int)here()+delta)));
        return TRUE;
    }
    if(quick && !ctrl && key!=VK_F11)return TRUE;
    if(!ctrl && typing && key==VK_DOWN && count){focus_control(list);pick(0);return TRUE;}
    return FALSE;
}
static UINT tile_hit(POINT pt) {
    if(!show_grid || !PtInRect(&viewport,pt))return UINT_MAX;
    for(UINT i=first_band*columns;i<count;++i) {
        RECT r=tile_rect(i);r.bottom+=px(40);
        if(PtInRect(&r,pt))return i;
    }
    return UINT_MAX;
}
static void drag_start(UINT i,POINT pt) {
    drag_index=i;drag_active=FALSE;down_at=pt;
    if(show_grid)SetCapture(frame);
}
static void drag_move(POINT pt) {
    if(drag_index>=count)return;
    if(!drag_active && (abs(pt.x-down_at.x)>px(6) || abs(pt.y-down_at.y)>px(6))) {
        drag_active=TRUE;
        if(GetCapture()!=frame)SetCapture(frame);
    }
    if(drag_active) {
        SetCursor(LoadCursorW(NULL,IDC_HAND));
        RECT r;GetWindowRect(extra(69),&r);ClientToScreen(frame,&pt);
        hover=PtInRect(&r,pt)?extra(69):NULL;
        InvalidateRect(extra(69),NULL,FALSE);
    }
}
static void drag_end(POINT pt) {
    UINT i=drag_index;
    // A fast drag can end over the button before a move is dispatched.
    BOOL dropped=i<count && (drag_active || abs(pt.x-down_at.x)>px(6) || abs(pt.y-down_at.y)>px(6));
    drag_index=UINT_MAX;drag_active=FALSE;
    if(GetCapture()==frame)ReleaseCapture();
    if(dropped) {
        ClientToScreen(frame,&pt);
        RECT r;GetWindowRect(extra(69),&r);
        if(IsWindowVisible(extra(69)) && PtInRect(&r,pt))star_item(at_row(i),TRUE);
        hover=NULL;
        InvalidateRect(extra(69),NULL,FALSE);
    }
}
static LRESULT CALLBACK file_list(HWND h,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR ref) {
    (void)id;(void)ref;
    if(browsing && (msg==WM_LBUTTONDOWN || msg==WM_MOUSEMOVE || msg==WM_LBUTTONUP)) {
        POINT pt={GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        MapWindowPoints(h,frame,&pt,1);
        if(msg==WM_LBUTTONDOWN) {
            LRESULT hit=SendMessageW(h,LB_ITEMFROMPOINT,0,lp);
            if(!HIWORD(hit) && LOWORD(hit)<count)drag_start(LOWORD(hit),pt);
        } else if(msg==WM_LBUTTONUP)drag_end(pt);
        else if(wp&MK_LBUTTON)drag_move(pt);
    }
    return DefSubclassProc(h,msg,wp,lp);
}
static BOOL studio_click(POINT pt,BOOL twice) {
    if(strip)return FALSE;
    if(overlay) {
        for(int i=0;i<sheet_count();++i)if(PtInRect(&choices[i],pt)) {
            overlay_index=i;
            if(overlay==2 || twice)activate_choice();
            InvalidateRect(frame,NULL,FALSE);
            return TRUE;
        }
        return TRUE;
    }
    if(pane && PtInRect(&inspector,pt)) {
        if(!tab) {
            for(UINT i=0;i<monitor_count;++i)if(PtInRect(&monitor_boxes[i],pt)) {
                move_target=monitor_ids[i];command=30;return TRUE;
            }
        } else if(browsing && PtInRect(&preview_image,pt))look(!quick);
        else if(browsing)for(UINT i=0;i<3;++i)if(PtInRect(&neighbors[i],pt)) {pick(neighbors_at[i]);break;}
        return TRUE;
    }
    UINT i=tile_hit(pt);
    if(i<count) {
        focus_control(frame);pick(i);
        RECT r=tile_rect(i);
        if(pt.x>=r.right-px(33) && pt.y<r.top+px(33))star_item(at_row(i),FALSE);
        else if(twice)command=2;
        else drag_start(i,pt);
        return TRUE;
    }
    if(PtInRect(&query_box,pt)) {focus_control(search);return TRUE;}
    return FALSE;
}
static BOOL studio_wheel(int delta) {
    if(overlay) {
        overlay_index=max(0,min(sheet_count()-1,overlay_index+(delta>0?-1:1)));
        InvalidateRect(frame,NULL,FALSE);return TRUE;
    }
    if(!show_grid)return FALSE;
    first_band=(UINT)max(0,min((int)max_first(),(int)first_band+(delta>0?-1:1)));
    InvalidateRect(frame,NULL,FALSE);return TRUE;
}
static BOOL create_extra(HINSTANCE instance) {
    const WCHAR *names_extra[]={L"Gallery",L"List",L"Preview",L"Shortlist",L"Quick look",L"Star",
        L"Folder",L"Match",L"⚙   Settings    F1",L"Cancel",L"Recent",L"Move   F3",L"×",L"Sort",L"Duplicate",L"Preview",L"‹",L"›",L"Images",L"Documents"};
    for(UINT i=0;i<COUNT(extras);++i) {
        extras[i]=CreateWindowExW(0,L"BUTTON",names_extra[i],WS_CHILD|BS_OWNERDRAW,0,0,0,0,
                                  frame,(HMENU)(UINT_PTR)(i+66),instance,NULL);
        if(!extras[i])return FALSE;
    }
    SetWindowSubclass(list,file_list,3,0);
    return TRUE;
}
static void paint_buffered(HWND h,HDC dc) {
    RECT r;GetClientRect(h,&r);
    HDC buffer=CreateCompatibleDC(dc);
    HBITMAP copy=CreateCompatibleBitmap(dc,r.right,r.bottom);
    if(buffer && copy) {
        HGDIOBJ prior=SelectObject(buffer,copy);
        paint_frame(buffer);
        BitBlt(dc,0,0,r.right,r.bottom,buffer,0,0,SRCCOPY);
        SelectObject(buffer,prior);
    } else paint_frame(dc);
    if(copy)DeleteObject(copy);
    if(buffer)DeleteDC(buffer);
}
