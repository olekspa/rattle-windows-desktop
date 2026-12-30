// Explorer interaction state belongs to the UI thread. Gallery and inspector
// reference the same 64-row native list the Rattle event loop indexes.
static HWND extras[20];
#define extra(i) extras[(i)-66]
static BOOL gallery, inspect_on=TRUE, quick, dense, thumbnails=TRUE;
static BOOL pane, show_grid;
static RECT viewport, inspector, query_box, preview_image, neighbors[3], monitor_boxes[32];
static UINT neighbors_at[3], monitor_count;
static HMONITOR monitor_ids[32];
static UINT first_band,columns=1;
static int pitch,band;
static int overlay,overlay_index,overlay_top;
static RECT choices[64];
static Item starred[64];
static UINT stars;
static WCHAR reveal_target[MAX_PATH];
static UINT restored=UINT_MAX, restored_top;
static WCHAR recent[16][MAX_PATH];
static HTHUMBNAIL live;
static HWND live_source;
static WCHAR operation[128];
static ULONGLONG operation_until;
static UINT hover_tile=UINT_MAX;
static BOOL drag_active;
static POINT down_at;
static UINT drag_index=UINT_MAX;
static int media_tick;
static BOOL explicit_view;
static UINT filter_kind(void) {
    WCHAR text[12];
    GetWindowTextW(search,text,COUNT(text));
    return !_wcsnicmp(text,L"kind:image ",11)?84:!_wcsnicmp(text,L"kind:doc ",9)?85:0;
}
static WCHAR view_path[MAX_PATH];
static void prefer_gallery(void) {
    if (!browsing || !count || folder_state || folder_skip || GetWindowTextLengthW(search) ||
        explicit_view || !wcscmp(current_path,view_path))return;
    StringCchCopyW(view_path,MAX_PATH,current_path);
    UINT images=0,regular=0;
    for(UINT i=0;i<count;++i) {
        const Item *f=&active->items[shown[i]];
        if(!f->reveal)continue;
        ++regular;
        const WCHAR *ext=wcsrchr(f->name,L'.');
        if(!ext)continue;
        const WCHAR *types[]={L".png",L".jpg",L".jpeg",L".webp",L".bmp",L".gif",L".heic",L".tif",L".tiff"};
        for(UINT k=0;k<COUNT(types);++k)if(!_wcsicmp(ext,types[k])){++images;break;}
    }
    gallery=images>=3 && images*2>=regular;
}
static const WCHAR *file_leaf(const WCHAR *p) {
    const WCHAR *s=wcsrchr(p,L'\\');
    return s?s+1:p;
}
static UINT here(void) {return (UINT)SendMessageW(list,LB_GETCURSEL,0,0);}
static Item *at_row(UINT pos) {
    return active && pos<count && shown[pos]<active->count ? &active->items[shown[pos]] : NULL;
}
static void inform(const WCHAR *s) {
    StringCchCopyW(operation,COUNT(operation),s);
    operation_until=GetTickCount64()+3500;
    SetTimer(frame,6,3600,NULL);
    InvalidateRect(frame,NULL,FALSE);
}
static void shorten(const Item *item,WCHAR *out,UINT len) {
    if (item->attrs&FILE_ATTRIBUTE_DIRECTORY) {StringCchCopyW(out,len,L"Folder");return;}
    const WCHAR *units[]={L"B",L"KB",L"MB",L"GB",L"TB",L"PB"};
    double amount=(double)item->bytes;
    int i=0;
    while (i<5 && amount>=1024) {amount/=1024;++i;}
    if (!i) StringCchPrintfW(out,len,L"%llu B",item->bytes);
    else StringCchPrintfW(out,len,L"%.1f %s",amount,units[i]);
}
static void date_label(const Item *f,WCHAR *out,UINT len) {
    FILETIME utc={(DWORD)f->modified,(DWORD)(f->modified>>32)},local;
    SYSTEMTIME t;
    StringCchCopyW(out,len,L"—");
    if (f->modified && FileTimeToLocalFileTime(&utc,&local) && FileTimeToSystemTime(&local,&t))
        GetDateFormatEx(LOCALE_NAME_USER_DEFAULT,0,&t,L"MMM d, yyyy",out,(int)len,NULL);
}
static int saved_index(const Item *f) {
    for(UINT i=0;f && i<stars;++i) if (!wcscmp(f->path,starred[i].path))return (int)i;
    return -1;
}
static void star_item(Item *f,BOOL add_only) {
    if (!f || !*f->path || (f->attrs&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))) {
        inform(L"Select a local file to add to Shortlist");return;
    }
    int k=saved_index(f);
    if (k>=0) {
        if (add_only) {inform(L"Already in Shortlist");return;}
        --stars;
        memmove(starred+k,starred+k+1,(stars-(UINT)k)*sizeof(Item));
        inform(L"Removed from Shortlist");
    } else {
        if (stars==COUNT(starred)) {inform(L"Shortlist full · Remove a file first");return;}
        starred[stars++]=*f;
        inform(L"Saved to Shortlist");
    }
    layout();
    InvalidateRect(list,NULL,FALSE);
}
void record_recent(const Item *f) {
    const WCHAR *id=f->app_id[0] ? f->app_id : f->path;
    if (!*id) return;
    UINT n=0;
    while(n+1<COUNT(recent) && wcscmp(recent[n],id))++n;
    memmove(recent+1,recent,n*sizeof(recent[0]));
    StringCchCopyW(recent[0],MAX_PATH,id);
}
API UINT desk_recent(UINT index) {
    if (tab!=1 || index>=active->count) return 0;
    const Item *f=&active->items[index];
    const WCHAR *id=f->app_id[0]?f->app_id:f->path;
    if (*id)for(UINT i=0;i<COUNT(recent);++i)if (!wcscmp(recent[i],id))return i+1;
    return 0;
}
API void desk_query(const WCHAR *s,UINT n) {
    WCHAR text[261]={0};
    if (n>260) return;
    if(n)memcpy(text,s,n*sizeof(*s));
    quiet=TRUE;SetWindowTextW(search,text);quiet=FALSE;
    SendMessageW(search,EM_SETSEL,n,n);
}
API UINT desk_cursor(UINT target_path,WCHAR *out,UINT *top) {
    const Item *row=at_row(here());
    const WCHAR *name=target_path ? reveal_target : row ? row->name : L"";
    *top=show_grid ? first_band*columns : (UINT)SendMessageW(list,LB_GETTOPINDEX,0,0);
    if(!browsing || wcslen(name)>=MAX_PATH)return 0;
    UINT n=(UINT)wcslen(name);
    memcpy(out,name,n*sizeof(*name));
    return n;
}
API void desk_restore(const WCHAR *name,UINT n,UINT top) {
    if(!n || n>=MAX_PATH)return;
    restored=0;
    restored_top=top;
    for(UINT i=0;i<active->count;++i) {
        const WCHAR *candidate=active->items[i].name;
        if (wcslen(candidate)==n && !memcmp(name,candidate,n*sizeof(WCHAR))) {restored=i;return;}
    }
    inform(L"The selected file is no longer in these results");
}
static const Media *preview(const Item *f,unsigned priority) {
    if (!f || !browsing || mode || !*f->path || (f->attrs&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_OFFLINE)) ||
        (!thumbnails && priority<4))return NULL;
    return media_get(frame,f->path,f->bytes,f->modified,priority,surface);
}
static void drop_live(void) {
    if(live)DwmUnregisterThumbnail(live);
    live=NULL;live_source=NULL;
}
static void window_preview(const Item *f,RECT r) {
    if(!f || !f->window || !current_window(f) || mode || !IsWindowVisible(frame)) {drop_live();return;}
    if(live_source!=f->window) {
        drop_live();
        if(FAILED(DwmRegisterThumbnail(frame,f->window,&live)))return;
        live_source=f->window;
    }
    SIZE size={0};
    if(FAILED(DwmQueryThumbnailSourceSize(live,&size)) || !size.cx || !size.cy) {drop_live();return;}
    int w=r.right-r.left,h=r.bottom-r.top;
    int tw=min(w,MulDiv(h,size.cx,size.cy)),th=min(h,MulDiv(w,size.cy,size.cx));
    r.left+=(w-tw)/2;r.top+=(h-th)/2;r.right=r.left+tw;r.bottom=r.top+th;
    DWM_THUMBNAIL_PROPERTIES props={0};
    props.dwFlags=DWM_TNP_VISIBLE|DWM_TNP_RECTDESTINATION|DWM_TNP_OPACITY;
    props.fVisible=TRUE;props.opacity=255;props.rcDestination=r;
    if(FAILED(DwmUpdateThumbnailProperties(live,&props)))drop_live();
}
static void picture(HDC dc,RECT r,const Item *f,const Media *m,BOOL cover) {
    int w=r.right-r.left,h=r.bottom-r.top;
    if(w<=0 || h<=0 || !f)return;
    int save=SaveDC(dc);
    HRGN clip=CreateRoundRectRgn(r.left,r.top,r.right+1,r.bottom+1,px(16),px(16));
    ExtSelectClipRgn(dc,clip,RGN_AND);DeleteObject(clip);
    fill(dc,r,palette.surface);
    if(m && m->pixels && m->width && m->height) {
        BITMAPINFO info={0};
        info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=(LONG)m->width;info.bmiHeader.biHeight=-(LONG)m->height;
        info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
        int dw=MulDiv(h,(int)m->width,(int)m->height),dh=MulDiv(w,(int)m->height,(int)m->width);
        if(cover && !m->pages){dw=max(w,dw);dh=max(h,dh);}
        else {dw=min(w,dw);dh=min(h,dh);}
        SetStretchBltMode(dc,HALFTONE);SetBrushOrgEx(dc,0,0,NULL);
        StretchDIBits(dc,r.left+(w-dw)/2,r.top+(h-dh)/2,dw,dh,0,0,(int)m->width,(int)m->height,
                      m->pixels,&info,DIB_RGB_COLORS,SRCCOPY);
    } else if(m && *m->text && h>px(42)) {
        fill(dc,r,surface);
        InflateRect(&r,-px(14),-px(12));
        HGDIOBJ old=SelectObject(dc,h>px(210)?body:captionFont);
        SetTextColor(dc,ink);SetBkMode(dc,TRANSPARENT);
        DrawTextW(dc,m->text,-1,&r,DT_NOPREFIX|DT_WORDBREAK|DT_EDITCONTROL|DT_END_ELLIPSIS);
        SelectObject(dc,old);
    } else {
        int x=(r.left+r.right)/2,y=(r.top+r.bottom)/2;
        const Media *logo=app_icon(f);
        if(logo && logo->icon && h>px(70))DrawIconEx(dc,x-px(30),y-px(30),logo->icon,px(60),px(60),0,NULL,DI_NORMAL);
        else if (browsing && h>px(64)) {
            const WCHAR *ext=wcsrchr(file_leaf(f->name),L'.');
            COLORREF tint=f->reveal ? file_tint(ext?ext+1:L"") : RGB(55,139,225);
            COLORREF from=blend(surface,tint,dark?21:10,100);
            wash(dc,r,from,blend(surface,tint,5,100));
            if(!f->reveal) {
                round_box(dc,(RECT){x-px(31),y-px(22),x-px(6),y-px(7)},4,tint,tint);
                round_box(dc,(RECT){x-px(31),y-px(16),x+px(31),y+px(23)},5,tint,tint);
                round_box(dc,(RECT){x-px(31),y-px(10),x+px(31),y+px(23)},5,RGB(99,174,246),RGB(99,174,246));
            } else {
                WCHAR kind[14]=L"FILE";
                if(ext && ext[1])StringCchCopyW(kind,COUNT(kind),ext+1);
                CharUpperBuffW(kind,(DWORD)wcslen(kind));
                round_box(dc,(RECT){x-px(20),y-px(26),x+px(20),y+px(26)},5,RGB(230,236,246),RGB(230,236,246));
                for(int k=0;k<3;++k)fill(dc,(RECT){x-px(12),y-px(17-k*5),x+px(12),y-px(16-k*5)},RGB(137,151,172));
                RECT tag={x-px(24),y+px(1),x+px(24),y+px(20)};
                round_box(dc,tag,3,tint,tint);label(dc,tag,captionFont,RGB(255,255,255),kind,DT_CENTER);
            }
        } else identity(dc,f,x-px(13),y-px(13));
    }
    RestoreDC(dc,save);
}
static int visible_bands(void) {return max(1,(viewport.bottom-viewport.top+px(8))/max(1,band));}
static UINT max_first(void) {
    int n=(int)((count+columns-1)/columns)-visible_bands();
    return n>0?(UINT)n:0;
}
static void ensure_visible(void) {
    UINT pos=here();
    if (pos>=count || !show_grid)return;
    UINT y=pos/columns,visible=(UINT)visible_bands();
    if(y<first_band)first_band=y;
    if(y>=first_band+visible)first_band=y-visible+1;
    first_band=min(first_band,max_first());
}
static RECT tile_rect(UINT i) {
    int x=viewport.left+px(5)+(int)(i%columns)*pitch;
    int y=viewport.top+px(6)+((int)(i/columns)-(int)first_band)*band;
    return (RECT){x,y,x+pitch-px(16),y+band-px(dense?48:58)};
}
static void paint_tiles(HDC dc) {
    int save=SaveDC(dc);
    IntersectClipRect(dc,viewport.left,viewport.top,viewport.right,viewport.bottom);
    UINT selected=here();
    for(UINT i=first_band*columns;i<count;++i) {
        RECT r=tile_rect(i);
        if(r.top>=viewport.bottom)break;
        Item *f=at_row(i);
        if(!f)continue;
        if(i==selected || i==hover_tile) {
            RECT edge=r;InflateRect(&edge,px(3),px(3));
            round_box(dc,edge,11,i==selected?accent:muted,i==selected?accent:muted);
            InflateRect(&edge,-px(2),-px(2));round_box(dc,edge,9,base,base);
        }
        picture(dc,r,f,preview(f,i==selected?3:2),TRUE);
        BOOL star=saved_index(f)>=0;
        if(star || (hover_tile==i && f->reveal)) {
            RECT badge={r.right-px(32),r.top+px(6),r.right-px(6),r.top+px(32)};
            round_box(dc,badge,7,surface,line);
            label(dc,badge,strong,star?accent:muted,star?L"★":L"☆",DT_CENTER);
        }
        const WCHAR *leaf=file_leaf(f->name);
        WCHAR info[TITLE],size[48],date[48];
        shorten(f,size,COUNT(size));date_label(f,date,COUNT(date));
        if(leaf!=f->name)StringCchPrintfW(info,COUNT(info),L"%.*s  ·  %s",(int)(leaf-f->name-1),f->name,size);
        else StringCchPrintfW(info,COUNT(info),L"%s  ·  %s",size,date);
        int y=r.bottom+px(dense?2:6);
        label(dc,(RECT){r.left,y,r.right,y+px(19)},strong,i==selected?accent:ink,leaf,DT_LEFT);
        label(dc,(RECT){r.left,y+px(19),r.right,y+px(36)},captionFont,muted,info,DT_LEFT);
    }
    if(max_first()) {
        int y=viewport.top+MulDiv(viewport.bottom-viewport.top-px(48),(int)first_band,(int)max_first());
        round_box(dc,(RECT){viewport.right-px(4),y,viewport.right,y+px(48)},2,line,line);
    }
    RestoreDC(dc,save);
}
static void prop(HDC dc,int x,int y,int end,const WCHAR *key,const WCHAR *value) {
    label(dc,(RECT){x,y,x+px(70),y+px(23)},captionFont,muted,key,DT_LEFT);
    label(dc,(RECT){x+px(69),y,end,y+px(23)},captionFont,ink,value,DT_RIGHT|DT_PATH_ELLIPSIS);
}
static BOOL compare_cards(HDC dc,const Item *f,int left,int y,int end,int floor) {
    if(!f->reveal || y+px(79)>=floor)return FALSE;
    UINT other=0;
    for(;other<count;++other) {
        Item *g=at_row(other);
        if(g && g!=f && g->reveal && !_wcsicmp(file_leaf(g->name),file_leaf(f->name)))break;
    }
    if(other==count)return FALSE;
    label(dc,(RECT){left,y,end,y+px(23)},strong,ink,L"Same filename",DT_LEFT);
    y+=px(28);
    UINT rendered=0;
    for(UINT step=0;step<=count && rendered<3 && y+px(48)<=floor;++step) {
        UINT index=step?step-1:here();
        Item *g=at_row(index);
        if(!g || (step && g==f) || !g->reveal || _wcsicmp(file_leaf(g->name),file_leaf(f->name)))continue;
        RECT box={left,y,end,y+px(46)};
        neighbors[rendered]=box;neighbors_at[rendered++]=index;
        round_box(dc,box,7,g==f?chosen:surface,g==f?chosen:surface);
        const Media *photo=preview(g,2);
        picture(dc,(RECT){left+px(6),y+px(7),left+px(54),y+px(39)},g,photo,TRUE);
        WCHAR parent[MAX_PATH],size[32],details[80];
        StringCchCopyW(parent,COUNT(parent),g->path);
        WCHAR *cut=wcsrchr(parent,L'\\');
        if(cut && cut>parent+2)*cut=0;
        shorten(g,size,COUNT(size));
        if(photo && photo->pixels && !photo->pages)StringCchPrintfW(details,COUNT(details),L"%u × %u  ·  %s",
            photo->source_width,photo->source_height,size);
        else StringCchCopyW(details,COUNT(details),size);
        label(dc,(RECT){left+px(62),y+px(2),end-px(5),y+px(23)},strong,g==f?accent:ink,
              cut==parent+2?current_path:file_leaf(parent),DT_LEFT);
        label(dc,(RECT){left+px(62),y+px(22),end-px(5),box.bottom},captionFont,muted,details,DT_LEFT);
        y+=px(50);
    }
    return TRUE;
}
static void paint_screen_map(HDC dc,RECT area,const Item *f);
static void paint_inspector(HDC dc) {
    RECT r=inspector;
    int x=r.left+px(17),end=r.right-px(17),w=end-x;
    int y=r.top+px(14),floor=r.bottom-px(62);
    Item *f=at_row(here());
    fill(dc,r,palette.stripe);
    fill(dc,(RECT){r.left,r.top,r.left+1,r.bottom},line);
    ZeroMemory(neighbors,sizeof(neighbors));
    SetRectEmpty(&preview_image);monitor_count=0;
    label(dc,(RECT){x,y,end-px(88),y+px(24)},strong,ink,quick ? L"Quick look" : tab==0 ? L"Window" : L"Preview",DT_LEFT);
    if (!f) {
        drop_live();
        label(dc,(RECT){x,y+px(46),end,floor},captionFont,muted,L"Select an item to inspect",DT_CENTER);
        return;
    }
    y+=px(36);
    const Media *m=preview(f,quick ? 4 : 3);
    int height=quick ? floor-y-px(48) : min(w*2/3,max(px(68),floor-y-px(144)));
    preview_image=(RECT){x,y,end,y+height};
    picture(dc,preview_image,f,m,FALSE);
    if(!tab)window_preview(f,preview_image);
    y+=height+px(10);
    WCHAR details[TITLE]={0},size[48],date[48],measure[64]=L"";
    const WCHAR *name=browsing?file_leaf(f->name):f->name;
    label(dc,(RECT){x,y,end,y+px(22)},strong,ink,name,DT_LEFT);
    y+=px(23);
    if(browsing) {
        shorten(f,size,COUNT(size));date_label(f,date,COUNT(date));
        if(m && m->pages) StringCchPrintfW(measure,COUNT(measure),L"Page 1 of %u",m->pages);
        else if(m && m->pixels)StringCchPrintfW(measure,COUNT(measure),L"%u × %u",m->source_width,m->source_height);
        else if(m && !*m->text)StringCchCopyW(measure,COUNT(measure),L"Preview unavailable");
        else if(!thumbnails && !quick)StringCchCopyW(measure,COUNT(measure),L"Thumbnails off");
        StringCchPrintfW(details,COUNT(details),L"%s%s%s",size,*measure ? L"  ·  " : L"",measure);
    } else StringCchCopyW(details,COUNT(details),f->detail);
    label(dc,(RECT){x,y,end,y+px(19)},captionFont,muted,details,DT_LEFT);
    if (quick)return;
    y+=px(32);
    fill(dc,(RECT){x,y,end,y+1},line);y+=px(9);
    if(!tab) {
        prop(dc,x,y,end,L"State",f->iconic ? L"Minimized" : IsZoomed(f->window)? L"Maximized" : L"Windowed");
        if(y+px(112)<floor)paint_screen_map(dc,(RECT){x,y+px(35),end,min(y+px(180),floor)},f);
        return;
    }
    if(tab==1) {
        prop(dc,x,y,end,L"Source",f->packaged ? L"Packaged app" : L"Start menu");
        prop(dc,x,y+px(28),end,L"Pinned",f->pinned ? L"Yes" : L"No");
        if(y+px(95)<floor)label(dc,(RECT){x,y+px(67),end,y+px(94)},captionFont,muted,L"Ctrl + Enter   Launch and stay here",DT_LEFT);
        return;
    }
    WCHAR parent[MAX_PATH]={0};
    if(*f->path) {
        size_t len=(size_t)(file_leaf(f->path)-f->path);
        if(len>0)StringCchCopyNW(parent,COUNT(parent),f->path,len>3?len-1:len);
    }
    prop(dc,x,y,end,L"Folder",parent);y+=px(27);
    if(y+px(24)<floor)prop(dc,x,y,end,L"Modified",date);
    y+=px(39);
    if(y+px(83)<floor) {
        fill(dc,(RECT){x,y,end,y+1},line);
        y+=px(10);
        if(compare_cards(dc,f,x,y,end,floor))return;
        UINT n=0;
        for(int pass=0;pass<2 && n<3;++pass)for(UINT k=0;k<count && n<3;++k) {
            Item *g=at_row(k);
            if(!g || f==g || !g->reveal || (g->attrs&FILE_ATTRIBUTE_REPARSE_POINT))continue;
            BOOL same=!_wcsicmp(file_leaf(g->name),name);
            if((pass==0)!=same)continue;
            if(!same && (size_t)(file_leaf(g->path)-g->path)!=(size_t)(file_leaf(f->path)-f->path))continue;
            if(!same && wcsncmp(g->path,f->path,(size_t)(file_leaf(f->path)-f->path)))continue;
            if(!n)label(dc,(RECT){x,y,end,y+px(22)},strong,ink,same?L"Same name on this page":L"More from this folder",DT_LEFT);
            if(n && !same && !_wcsicmp(file_leaf(at_row(neighbors_at[0])->name),name))break;
            int left=x+(int)n*(w+px(7))/3;
            neighbors_at[n]=k;
            neighbors[n]=(RECT){left,y+px(30),left+(w-px(14))/3,y+px(81)};
            picture(dc,neighbors[n++],g,preview(g,2),TRUE);
        }
        y+=px(92);
        if (n && y+px(22)<floor) label(dc,(RECT){x,y,end,y+px(20)},captionFont,muted,L"Select a thumbnail to inspect",DT_LEFT);
    }
}
static const WCHAR *settings[]={
    L"Appearance",L"Row spacing",L"File thumbnails",L"Preview panel",
    L"Gallery / list",L"Quick look",L"Shortlist",L"Same filename",L"Show in folder",
    L"Search subfolders",L"Previous / next page",L"Change location",L"Close this panel"
};
static const WCHAR *keys[]={L"F11",L"Compact",L"On",L"P",L"G / L",L"Space",L"S",L"Ctrl + M",L"Ctrl + R",L"Ctrl + Shift + F",L"Ctrl + PgUp / PgDn",L"Ctrl + L",L"Esc"};
static void paint_sheet(HDC dc) {
    RECT r=viewport;
    fill(dc,r,base);
    int x=r.left+px(14),end=r.right-px(14),y=r.top+px(6);
    ZeroMemory(choices,sizeof(choices));
    label(dc,(RECT){x,y,end,y+px(34)},heading,ink,overlay==1?L"Shortlist":L"Appearance and shortcuts",DT_LEFT);
    y+=px(41);
    label(dc,(RECT){x,y,end,y+px(23)},captionFont,muted,overlay==1?
        L"Enter  Show in folder     S  Remove     Esc  Close":L"Select a setting to change it. File shortcuts work outside the search field.",DT_LEFT);
    y+=px(30);
    if(overlay==1 && !stars)label(dc,(RECT){x,y,end,r.bottom},body,muted,L"Press S on a file or drag it to Shortlist to keep it here.",DT_CENTER);
    int rows=overlay==1?(int)stars:(int)COUNT(settings);
    int step=px(overlay==1?51:35);
    int visible=max(1,(r.bottom-y)/step);
    if(overlay_index<overlay_top)overlay_top=overlay_index;
    if(overlay_index>=overlay_top+visible)overlay_top=overlay_index-visible+1;
    for(int i=overlay_top;i<rows && i<overlay_top+visible;++i,y+=step) {
        RECT linebox={x,y,end,y+step-px(3)};
        choices[i]=linebox;
        if(overlay_index==i)round_box(dc,linebox,8,chosen,chosen);
        if(overlay==1) {
            Item *f=&starred[i];
            picture(dc,(RECT){x+px(6),y+px(6),x+px(59),y+px(42)},f,preview(f,1),TRUE);
            label(dc,(RECT){x+px(72),y,end-px(10),y+px(24)},strong,ink,file_leaf(f->path),DT_LEFT);
            label(dc,(RECT){x+px(72),y+px(22),end-px(10),y+px(46)},captionFont,muted,f->path,DT_LEFT|DT_PATH_ELLIPSIS);
        } else {
            const WCHAR *value=i==0?(dark?L"Dark  ·  F11":L"Light  ·  F11"):i==1?(dense?L"Compact":L"Comfortable"):
                  i==2?(thumbnails?L"On":L"Off"):i==3?(inspect_on?L"On  ·  P":L"Off  ·  P"):keys[i];
            label(dc,(RECT){x+px(12),y,end-px(150),linebox.bottom},body,ink,settings[i],DT_LEFT);
            label(dc,(RECT){end-px(150),y,end-px(10),linebox.bottom},captionFont,i<4?accent:muted,value,DT_RIGHT);
        }
    }
}
