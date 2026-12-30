// Shared geometry for the column buttons and list cells. The list's vertical
// scroll bar is reserved even when a search yields fewer than one page.
static int rail(int w) { return w>=px(930) ? px(184) : px(58); }
static BOOL explorer(void) {return browsing && tab==2 && !strip;}
static void geometry(int w,int h) {
    int left=rail(w)+px(18),right=w-px(18);
    pane=!strip && !overlay && (browsing || tab!=2) &&
         (quick || (inspect_on && w-rail(w)>=px(770) && h>=px(470)));
    int pane_w=min(px(322),max(px(266),(w-rail(w))*30/100));
    inspector=(RECT){quick?rail(w):w-pane_w,px(62),w,h};
    if(pane && !quick)right=inspector.left-px(18);
    show_grid=gallery && explorer() && !overlay && !quick;
    int top=px(browsing ? (show_grid?107:139) : tab==2 ? 76 : 108);
    viewport=(RECT){left,overlay?px(67):top,right,h-px(overlay?14:browsing?99:49)};
    list_width=right-left-GetSystemMetricsForDpi(SM_CXVSCROLL,dpi);
    int area=right-left;
    columns=(UINT)max(1,min(7,area/px(dense?148:192)));
    pitch=area/(int)columns;
    band=(pitch-px(16))*3/5+px(dense?48:58);
    if(show_grid)first_band=min(first_band,max_first());
    int sw=min(area-px(8),px(GetFocus()==search || GetWindowTextLengthW(search)?470:326));
    int sx=(left+right-sw)/2;
    query_box=browsing?(RECT){sx,h-px(90),sx+sw,h-px(49)}:
        (RECT){w-px(18)-min(px(308),(w-left-px(18))*44/100),px(14),w-px(18),px(52)};
    search_left=browsing ? w-px(302):query_box.left;
}

static int column(int w,int n) {
    if (!n) return 0;
    if (n==1) return w-px(w>=px(570)?318:222);
    if (n==2) return w-px(w>=px(570)?165:86);
    if (n==3) return w-px(w>=px(570)?80:0);
    return w;
}
static void cells(HDC dc,RECT r,const Item *row,BOOL selected) {
    int w=list_width;
    int nameEnd=column(w,1);
    const WCHAR *leaf=wcsrchr(row->name,L'\\');
    const WCHAR *name=leaf ? leaf+1 : row->name;
    WCHAR path[TITLE]={0},date[48]=L"—",size[48]=L"—",kind[32]=L"File";
    const WCHAR *ext=wcsrchr(name,L'.');
    if (leaf) StringCchCopyNW(path,COUNT(path),row->name,(size_t)(leaf-row->name));
    if (row->attrs&FILE_ATTRIBUTE_REPARSE_POINT) StringCchCopyW(kind,COUNT(kind),L"Link");
    else if (row->attrs&FILE_ATTRIBUTE_DIRECTORY) StringCchCopyW(kind,COUNT(kind),L"Folder");
    else {
        if (ext && ext!=name && ext[1]) {
            StringCchCopyW(kind,COUNT(kind),ext+1);
            CharUpperBuffW(kind,(DWORD)wcslen(kind));
        }
        if (row->bytes<1024) StringCchPrintfW(size,COUNT(size),L"%llu B",row->bytes);
        else {
            double value=(double)row->bytes;
            const WCHAR *units[]={L"B",L"KB",L"MB",L"GB",L"TB",L"PB"};
            int i=0;
            while (value>=1024 && i<5) {value/=1024;++i;}
            StringCchPrintfW(size,COUNT(size),L"%.1f %s",value,units[i]);
        }
    }
    FILETIME utc={(DWORD)row->modified,(DWORD)(row->modified>>32)},local;
    SYSTEMTIME t;
    if (row->modified && FileTimeToLocalFileTime(&utc,&local) && FileTimeToSystemTime(&local,&t))
        StringCchPrintfW(date,COUNT(date),L"%04u-%02u-%02u   %02u:%02u",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute);
    int mid=(r.top+r.bottom)/2;
    const Media *image=preview(row,selected?3:2);
    if (image && image->pixels)picture(dc,(RECT){px(7),mid-px(12),px(42),mid+px(12)},row,image,TRUE);
    else identity(dc,row,px(12),mid-px(13));
    if (saved_index(row)>=0) label(dc,(RECT){px(27),mid,px(48),mid+px(18)},captionFont,accent,L"★",DT_CENTER);
    label(dc,(RECT){px(49),r.top,nameEnd-px(10),(leaf || (folder_flags&4))?mid+px(2):r.bottom},selected?strong:body,ink,name,DT_LEFT);
    if (leaf || (folder_flags&4)) label(dc,(RECT){px(49),mid-px(2),nameEnd-px(10),r.bottom},captionFont,muted,leaf?path:location,DT_LEFT);
    label(dc,(RECT){nameEnd+px(6),r.top,column(w,2)-px(5),r.bottom},captionFont,muted,date,DT_LEFT);
    label(dc,(RECT){column(w,2),r.top,column(w,3)-px(11),r.bottom},captionFont,muted,size,DT_RIGHT);
    if (w>=px(570)) label(dc,(RECT){column(w,3)+px(8),r.top,w-px(3),r.bottom},captionFont,muted,kind,DT_LEFT);
}
static void sidebar_button(DRAWITEMSTRUCT *d,UINT which) {
    HDC dc=d->hDC;
    RECT r=d->rcItem;
    BOOL on=which==tab;
    WCHAR text[64];
    GetWindowTextW(d->hwndItem,text,COUNT(text));
    fill(dc,r,sidebar);
    if (d->hwndItem==hover && !on) round_box(dc,r,9,palette.hover,palette.hover);
    if (on || (d->itemState & ODS_SELECTED)) round_box(dc,r,9,chosen,chosen);
    glyph(dc,px(11),(r.bottom-px(19))/2,which,on ? accent : which<3 ? palette.icons : muted);
    if (r.right>px(60)) {
        r.left=px(42);
        label(dc,r,on ? strong : body,on ? accent : ink,text,DT_LEFT);
        if (which<3) {
            WCHAR key[12];
            StringCchPrintfW(key,COUNT(key),L"Ctrl %u",which+1);
            r.right-=px(12);
            label(dc,r,captionFont,muted,key,DT_RIGHT);
        }
    }
}
static void item_draw(DRAWITEMSTRUCT *d) {
    HDC dc=d->hDC;
    RECT r=d->rcItem;
    if (d->CtlType==ODT_BUTTON) {
        UINT id=d->CtlID;
        if (id>=10 && id<=12) {sidebar_button(d,id-10);return;}
        if (id>=58 && id<=60) {sidebar_button(d,id-55);return;}
        WCHAR text[TITLE];
        GetWindowTextW(d->hwndItem,text,TITLE);
        BOOL task=id>=40 && id<48,pressed=(d->itemState&ODS_SELECTED)!=0;
        BOOL on=task ? strip && id-40==strip_pos%strip :
            (id==36 && (browsing ? folder_scope!=0 : tab==1 ? app_view!=0 : this_display)) ||
            (id==54 && (folder_flags&4)) || (id==38 && bars_on) || (id==64 && app_view==1);
        fill(dc,r,id==30 || id==65 ? sidebar : id==57 ? surface : base);
        if (hover==d->hwndItem && !(d->itemState&ODS_DISABLED)) round_box(dc,r,7,palette.hover,palette.hover);
        if (id>=66) {
            BOOL rail_button=id==69 || id==74 || id>=84;
            BOOL selected=(id==66 && gallery) || (id==67 && !gallery) || ((id==68 || id==81) && pane) ||
                (id==69 && overlay==1) || (id==74 && overlay==2) || (id==76 && app_view==4) || (id>=84 && filter_kind()==id);
            BOOL saved_star=id==71 && saved_index(at_row(here()))>=0;
            fill(dc,r,rail_button?sidebar:pane && (id==78 || id>=82 || (id>=70 && id<=73))?palette.stripe:base);
            if (id==69)StringCchPrintfW(text,COUNT(text),r.right<px(60)?L"★":L"★    Shortlist     %u",stars);
            if (id==74 && r.right<px(60))StringCchCopyW(text,COUNT(text),L"⚙");
            if (id==71)StringCchCopyW(text,COUNT(text),saved_star?L"★":L"☆");
            if (id==70 && quick)StringCchCopyW(text,COUNT(text),L"Close quick look");
            if (id==79) {
                const WCHAR *sorts[]={L"Name",L"Modified",L"Size",L"Kind"};
                StringCchPrintfW(text,COUNT(text),L"%s   %s",sorts[(folder_flags>>3)&3],folder_flags&32 ? L"↓":L"↑");
            }
            COLORREF face_color=id==70 && !(d->itemState&ODS_DISABLED)?accent:selected || pressed?chosen:hover==d->hwndItem?palette.hover:
                rail_button?sidebar:id==78 || id>=82 ?palette.stripe:surface;
            round_box(dc,r,8,face_color,face_color);
            COLORREF text_color=(d->itemState&ODS_DISABLED)?palette.disabled:id==70?base: selected || saved_star?accent:ink;
            if(id==66 || id==67 || id==68) {
                int x=px(9),y=(r.bottom-px(13))/2;
                if(id==66)for(int i=0;i<4;++i) {
                    int a=x+px(i%2*7),b=y+px(i/2*7);
                    round_box(dc,(RECT){a,b,a+px(5),b+px(5)},1,text_color,text_color);
                }
                else if(id==67)for(int i=0;i<3;++i)fill(dc,(RECT){x,y+px(i*5),x+px(13),y+px(i*5)+px(2)},text_color);
                else {
                    round_box(dc,(RECT){x,y,x+px(14),y+px(12)},2,face_color,text_color);
                    fill(dc,(RECT){x+px(9),y,x+px(10),y+px(12)},text_color);
                }
                r.left+=px(19);
            }
            if ((id==69 || id==74 || id>=84) && r.right>px(60)) {
                RECT icon={px(11),0,px(31),r.bottom};
                r.left=px(42);
                if(id==69 || id==74) {
                    label(dc,icon,body,text_color,id==69?L"★":L"⚙",DT_CENTER);
                    WCHAR value[12]=L"F1";
                    if(id==69)StringCchPrintfW(value,COUNT(value),L"%u",stars);
                    r.right-=px(12);
                    label(dc,r,captionFont,text_color,id==69?L"Shortlist":L"Settings",DT_LEFT);
                    label(dc,r,captionFont,selected?accent:muted,value,DT_RIGHT);
                } else {
                    glyph(dc,icon.left,(r.bottom-px(19))/2,id==84?6:5,selected?accent:muted);
                    label(dc,r,selected?strong:body,text_color,text,DT_LEFT);
                }
                return;
            }
            label(dc,r,id==71 || id==78 || id>=82?strong:captionFont,text_color,text,DT_CENTER);
            return;
        }
        if (id==65) {
            int x=px(12),y=(r.bottom-px(16))/2;
            if (dark) {
                dot(dc,x+px(4),y+px(4),px(9),palette.icons);
                for (int a=-1;a<=1;++a) for (int b=-1;b<=1;++b)
                    if (a || b) dot(dc,x+px(7+a*(b?6:8)),y+px(7+b*(a?6:8)),px(3),palette.icons);
            } else {
                dot(dc,x,y,px(17),accent);
                dot(dc,x+px(6),y-px(2),px(15),d->hwndItem==hover ? palette.hover : sidebar);
            }
            if (r.right>px(60)) {
                r.left=px(42);r.right-=px(12);
                label(dc,r,captionFont,ink,text,DT_LEFT);
                label(dc,r,captionFont,muted,L"F11",DT_RIGHT);
            }
            return;
        }
        if (id>=50 && id<54) {
            BOOL sorted=((folder_flags>>3)&3)==id-50;
            if (sorted) StringCchCatW(text,COUNT(text),folder_flags&32 ? L"  ↓" : L"  ↑");
            r.left+=px(id==50 ? 49 : 6);r.right-=px(10);
            label(dc,r,captionFont,sorted ? accent : muted,text,id==52?DT_RIGHT:DT_LEFT);
            return;
        }
        if (pressed || on) round_box(dc,r,8,chosen,chosen);
        else if (hover!=d->hwndItem && (task || id==36 || id==54 || (id>=61 && id<=64))) round_box(dc,r,8,surface,surface);
        if (task) {
            UINT index=strip ? strip_pos/strip*strip+id-40 : 0;
            if (active && index<count && shown[index]<active->count) {
                const Item *row=&active->items[shown[index]];
                dot(dc,px(8),px(17),px(6),row->iconic ? muted : accent);
                if (row->window && window_icon(dc,row->window,px(19),px(10),px(20))) r.left+=px(24);
            }
            r.left+=px(20);r.right-=px(8);
        }
        COLORREF c=(d->itemState&ODS_DISABLED) ? palette.disabled : on || id==31 || id==37 ? accent : muted;
        if(id==30 && r.right>px(60)) {
            RECT icon={px(11),0,px(31),r.bottom};
            label(dc,icon,body,muted,L"☷",DT_CENTER);
            r.left=px(42);r.right-=px(12);
            label(dc,r,captionFont,ink,L"Task strip",DT_LEFT);
            label(dc,r,captionFont,muted,L"F9",DT_RIGHT);
            return;
        }
        label(dc,r,(id==55 || id==56) ? heading : id==57 || id==32 || id==33 ? strong : captionFont,c,text,task?DT_LEFT:DT_CENTER);
        return;
    }
    fill(dc,r,base);
    if (!active || d->itemID>=count || shown[d->itemID]>=active->count) return;
    Item *row=&active->items[shown[d->itemID]];
    BOOL on=(d->itemState&ODS_SELECTED)!=0;
    r.top+=px(1);r.bottom-=px(1);
    if (on) round_box(dc,r,8,chosen,chosen);
    else if (browsing && d->itemID%2) round_box(dc,r,6,palette.stripe,palette.stripe);
    if (browsing) {cells(dc,r,row,on);return;}
    int mid=(r.top+r.bottom)/2;
    identity(dc,row,px(12),mid-px(13));
    int end=r.right-px(102);
    label(dc,(RECT){px(51),mid-px(21),end,mid+px(2)},strong,ink,row->name,DT_LEFT);
    label(dc,(RECT){px(51),mid, end,mid+px(21)},captionFont,muted,row->detail,DT_LEFT);
    const WCHAR *verb=tab==1 ? (row->pinned ? L"★  Pinned" : L"Launch") : tab==2 ? L"Browse" :
                      row->iconic ? L"Restore" : L"Switch";
    if (row->pinned || on || row->iconic)
        label(dc,(RECT){end, r.top,r.right-px(15),r.bottom},captionFont,row->pinned ? palette.highlight : on?accent:muted,verb,DT_RIGHT);
}
// Moving a child triggers Win32 sizing and repaint messages even when its
// bounds are unchanged. Remember the placement until the next view or resize.
typedef struct {BOOL visible;int x,y,w,h;} Placement;
static Placement last_place[86];
static void show_control(HWND h,BOOL show,int x,int y,int w,int height) {
    Placement *p=&last_place[GetDlgCtrlID(h)];
    if (p->visible==show && (!show || (p->x==x && p->y==y && p->w==w && p->h==height))) return;
    *p=(Placement){show,x,y,w,height};
    if (show) MoveWindow(h,x,y,w,height,FALSE);
    ShowWindow(h,show ? SW_SHOWNA : SW_HIDE);
}
static void layout(void) {
    if (!list || changing || !extra(66)) return;
    RECT r;
    GetClientRect(frame,&r);
    int w=r.right,h=r.bottom,bar=rail(w),left=bar+px(18),right=w-px(18);
    BOOL wide=bar>px(60),present=!strip;
    if (!browsing || strip) {quick=FALSE;if(overlay==1)overlay=0;}
    if(strip)overlay=0;
    geometry(w,h);
    if (!pane || tab || overlay)drop_live();
    BOOL work=present && !overlay && !quick;
    BOOL files=work && browsing;
    int edge=viewport.right;
    static const WCHAR *views[]={L"F6   All apps",L"F6   Pinned",L"F6   Packaged",L"F6   Shortcuts",L"Recent"};
    static const WCHAR *folders[]={L"All items",L"Folders",L"Files"};
    show_control(scope,work && (tab!=2 || browsing),edge-px(112),px(68),px(112),px(30));
    const WCHAR *scope_text=browsing ? folders[folder_scope] : tab==1 ? views[app_view] :
                   this_display ? L"F6   This display" : L"F6   All displays";
    static const WCHAR *previous;
    if (scope_text!=previous) {SetWindowTextW(scope,scope_text);previous=scope_text;}
    show_control(pin,work && tab==1,edge-px(134),h-px(40),px(134),px(32));
    show_control(bars,work && !tab && !mode,edge-px(134),h-px(40),px(134),px(32));
    show_control(older,files && folder_total>64,edge-px(146),h-px(40),px(72),px(32));
    show_control(newer,files && folder_total>64,edge-px(72),h-px(40),px(72),px(32));
    show_control(appearance,present,px(9),h-px(44),bar-px(18),px(34));
    show_control(compact,present && wide && h>=px(560),px(12),h-px(120),bar-px(24),px(32));
    for (int i=0;i<3;++i) {
        show_control(tabs[i],present,px(9),px(93+i*39),bar-px(18),px(36));
        show_control(tools[8+i],present && h>=px(490),px(9),px(248+i*37),bar-px(18),px(34));
    }
    for (int i=0;i<4;++i)
        show_control(tools[i],files && !show_grid && (i!=3 || list_width>=px(570)),left+column(list_width,i),
                     px(104),column(list_width,i+1)-column(list_width,i),px(30));
    show_control(tools[4],files,edge-px(230),px(68),px(110),px(30));
    for (int i=0;i<2;++i) {
        show_control(tools[5+i],files,left+px(31*i),px(15),px(30),px(36));
        show_control(tools[11+i],work && tab==0 && !mode,left+px(90*i),px(68),px(84),px(30));
    }
    show_control(tools[13],files && !mode && w-left>px(570) && !show_grid,edge-px(331),px(68),px(93),px(30));
    show_control(tools[14],work && tab==1,left,px(68),px(97),px(30));
    RECT q=query_box;
    show_control(tools[7],work && GetWindowTextLengthW(search)>0,q.right-px(32),q.top+px(7),px(25),px(25));
    show_control(extra(66),files,right-px(231),px(15),px(79),px(33));
    show_control(extra(67),files,right-px(151),px(15),px(57),px(33));
    show_control(extra(68),files,right-px(88),px(15),px(88),px(33));
    show_control(extra(69),present && browsing,px(9),px(h>=px(490)?365:231),bar-px(18),px(36));
    for(int i=0;i<2;++i)show_control(extra(84+i),files && wide && h>=px(638),px(9),px(440+36*i),bar-px(18),px(34));
    show_control(extra(74),present,px(9),h-px(82),bar-px(18),px(34));
    show_control(extra(75),work && copy_progress()>=0,left,h-px(41),px(76),px(32));
    show_control(extra(76),work && tab==1,left+px(104),px(68),px(84),px(30));
    show_control(extra(77),work && tab==0 && !mode && edge-left>=px(408),left+px(182),px(68),px(98),px(30));
    show_control(extra(78),present && (pane || overlay),right-px(28),overlay?px(74):px(72),px(28),px(30));
    show_control(extra(82),pane && browsing,right-px(98),px(72),px(29),px(30));
    show_control(extra(83),pane && browsing,right-px(65),px(72),px(29),px(30));
    show_control(extra(79),files && show_grid,edge-px(337),px(68),px(101),px(30));
    show_control(extra(80),files && show_grid && !mode && edge-left>px(570),left+px(140),px(68),px(84),px(30));
    show_control(extra(81),work && tab!=2 && edge-left>px(491),edge-px(200),px(68),px(80),px(30));
    BOOL actions=pane && browsing;
    int ax=inspector.left+px(12),aw=w-ax-px(12);
    show_control(extra(70),actions,ax,h-px(49),aw-px(161),px(36));
    show_control(extra(71),actions,ax+aw-px(155),h-px(49),px(38),px(36));
    show_control(extra(72),actions,ax+aw-px(112),h-px(49),px(55),px(36));
    show_control(extra(73),actions,ax+aw-px(53),h-px(49),px(53),px(36));
    if (!present) return;
    if (editing_path) MoveWindow(address,left,px(14),right-left,px(38),TRUE);
    show_control(search,work,q.left+px(33),q.top+px(9),q.right-q.left-px(GetWindowTextLengthW(search)?70:93),px(23));
    int row=px(browsing ? (folder_flags&4 ? (dense?40:49) : (dense?31:41)) : (dense?45:56));
    if (SendMessageW(list,LB_GETITEMHEIGHT,0,0)!=row) SendMessageW(list,LB_SETITEMHEIGHT,0,row);
    static RECT old;
    if (!EqualRect(&old,&viewport)) {
        MoveWindow(list,left,viewport.top,edge-left,max(1,viewport.bottom-viewport.top),FALSE);
        old=viewport;
    }
    BOOL list_on=work && !show_grid && count;
    if (!!(GetWindowLongW(list,GWL_STYLE)&WS_VISIBLE)!=list_on)ShowWindow(list,list_on?SW_SHOWNA:SW_HIDE);
    InvalidateRect(frame,NULL,FALSE);
}
static void paint_frame(HDC dc) {
    RECT r;
    GetClientRect(frame,&r);
    fill(dc,r,base);
    if (strip) {
        if (!count) label(dc,r,body,muted,L"No windows to switch to",DT_CENTER);
        return;
    }
    int w=r.right,h=r.bottom,bar=rail(w),left=bar+px(18),right=w-px(18);
    fill(dc,(RECT){0,0,bar,h},sidebar);
    wash(dc,(RECT){0,0,bar,px(85)},palette.top,sidebar);
    fill(dc,(RECT){bar-1,0,bar,h},line);
    mark(dc,px(16),px(21));
    if (bar>px(60)) {
        label(dc,(RECT){px(55),px(12),bar,px(54)},heading,ink,L"Rattle",DT_LEFT);
        label(dc,(RECT){px(20),px(63),bar,px(90)},captionFont,muted,L"Workspace",DT_LEFT);
        if (h>=px(490)) label(dc,(RECT){px(20),px(218),bar,px(246)},captionFont,muted,L"Favorites",DT_LEFT);
    }
    if(bar>px(60) && h>=px(638) && browsing && !quick && !overlay)
        label(dc,(RECT){px(20),px(410),bar,px(438)},captionFont,muted,L"Filter results",DT_LEFT);
    const WCHAR *title=browsing ? location : tab==1 ? L"Applications" : tab==2 ? L"Folders" : L"Windows";
    label(dc,(RECT){left+px(browsing && !overlay && !quick?68:4),px(9),browsing ? right-px(242):search_left-px(10),px(55)},heading,ink,title,DT_LEFT);
    fill(dc,(RECT){bar,px(61),w,px(61)+1},line);
    if(overlay){paint_sheet(dc);return;}
    if(pane)paint_inspector(dc);
    if(quick)return;
    right=viewport.right;
    RECT q=query_box;
    round_box(dc,q,12,surface,GetFocus()==search ? palette.focus : line);
    HGDIOBJ old=SelectObject(dc,GetStockObject(HOLLOW_BRUSH));
    HPEN p=CreatePen(PS_SOLID,px(2),muted);
    HGDIOBJ pen=SelectObject(dc,p);
    Ellipse(dc,q.left+px(12),q.top+px(12),q.left+px(24),q.top+px(24));
    SelectObject(dc,pen);SelectObject(dc,old);DeleteObject(p);
    stroke(dc,q.left+px(22),q.top+px(22),px(5),px(5),muted);
    if (!GetWindowTextLengthW(search)) label(dc,(RECT){q.right-px(58),q.top,q.right-px(10),q.bottom},captionFont,muted,L"Ctrl F",DT_RIGHT);
    if (browsing) {
        WCHAR status[72];
        StringCchPrintfW(status,COUNT(status),L"%u %s%s",folder_total,folder_total==1 ? L"item" : L"items",
            folder_flags&64 ? L"  ·  partial" : L"");
        label(dc,(RECT){left+px(4),px(68),min(left+px(138),right-px(show_grid||(!mode && w-left>px(570))?341:236)),px(98)},captionFont,
              folder_flags&64 ? palette.highlight : muted,folder_state ? folder_state==1 ? L"Reading…" : L"Unavailable" : status,DT_LEFT);
        if (!show_grid)fill(dc,(RECT){left,px(135),right,px(135)+1},line);
        else paint_tiles(dc);
    }
    if (!count) {
        const WCHAR *msg=browsing && folder_state==1 ? (folder_flags&4 ? L"Indexing subfolders…" : L"Searching folder…") :
            browsing && folder_state==2 ? L"Cannot read this folder. Press F5 to retry." :
            tab==1 && scanning ? L"Finding apps and shortcuts…" :
            GetWindowTextLengthW(search) ? L"No matches. Press Esc to clear your search." :
            tab==1 && app_view==1 ? L"No pins yet. Press F6 to find an app, then F7 to pin it." :
            tab==1 && app_view==4 ? L"Recently launched apps appear here. Press F6 to browse." : L"No items here. Press F5 to refresh.";
        label(dc,viewport,body,muted,msg,DT_CENTER);
    }
    fill(dc,(RECT){left,h-px(45),right,h-px(45)+1},line);
    WCHAR status[180];
    StringCchPrintfW(status,COUNT(status),L"%u %s%s     ·     %s",count,count==1 ? L"result" : L"results",
        tab==1 && apps_stale ? L"  ·  stale" : active && active->partial ? L"  ·  partial" : L"",
        tab==1 ? L"Enter  Launch     Ctrl + Enter  Keep open" : tab==2 ? L"Enter  Browse     Ctrl + L  Location" :
        L"F2  Minimize     F3  Move display     F4  Maximize");
    int progress=copy_progress();
    if(progress>=0) {
        left+=px(82);
        int end=left+px(100);
        RECT track={left,h-px(25),end,h-px(20)};
        round_box(dc,track,2,line,line);
        track.right=left+px(progress);
        if(progress)round_box(dc,track,2,accent,accent);
        left=end+px(6);
    }
    const WCHAR *footer=GetTickCount64()<operation_until ? operation : *notice ? notice : status;
    label(dc,(RECT){left+px(4),h-px(45),right-px(tab==2 && (!browsing || folder_total<=64) ? 0 : 147),h},captionFont,muted,footer,DT_LEFT);
}
