// Small native illustrations. The sidebar and selected row carry the color,
// leaving the documents on neutral paper. Keep all measurements in DIPs.
static COLORREF blend(COLORREF a,COLORREF b,int step,int total) {
    return RGB(GetRValue(a)+(GetRValue(b)-GetRValue(a))*step/total,
               GetGValue(a)+(GetGValue(b)-GetGValue(a))*step/total,
               GetBValue(a)+(GetBValue(b)-GetBValue(a))*step/total);
}
static void wash(HDC dc,RECT r,COLORREF top,COLORREF bottom) {
    for (int y=r.top;y<r.bottom;++y)
        fill(dc,(RECT){r.left,y,r.right,y+1},blend(top,bottom,y-r.top,r.bottom-r.top));
}
static void dot(HDC dc,int x,int y,int size,COLORREF color) {
    HGDIOBJ brush=SelectObject(dc,GetStockObject(DC_BRUSH));
    HGDIOBJ pen=SelectObject(dc,GetStockObject(NULL_PEN));
    SetDCBrushColor(dc,color);
    Ellipse(dc,x,y,x+size,y+size);
    SelectObject(dc,pen); SelectObject(dc,brush);
}
static void mark(HDC dc,int x,int y) {
    const int heights[]={9,18,26,16,8};
    for (int i=0;i<5;++i) {
        int l=x+px(i*6), t=y+px((26-heights[i])/2);
        COLORREF c=accent;
        round_box(dc,(RECT){l,t,l+px(4),t+px(heights[i])},2,c,c);
    }
}
static void folder_icon(HDC dc,int x,int y) {
    round_box(dc,(RECT){x,y+px(2),x+px(13),y+px(11)},3,RGB(36,102,184),RGB(36,102,184));
    round_box(dc,(RECT){x,y+px(5),x+px(27),y+px(23)},3,RGB(36,102,184),RGB(36,102,184));
    fill(dc,(RECT){x+px(2),y+px(7),x+px(25),y+px(12)},RGB(215,245,255));
    round_box(dc,(RECT){x,y+px(9),x+px(27),y+px(24)},3,RGB(58,146,235),RGB(58,146,235));
    wash(dc,(RECT){x,y+px(11),x+px(27),y+px(21)},RGB(126,200,255),RGB(58,146,235));
}
static COLORREF file_tint(const WCHAR *ext) {
    if (!_wcsicmp(ext,L"pdf")) return RGB(189,54,65);
    if (!_wcsicmp(ext,L"csv") || !_wcsicmp(ext,L"xlsx")) return RGB(23,117,78);
    if (!_wcsicmp(ext,L"png") || !_wcsicmp(ext,L"jpg")) return RGB(136,77,194);
    if (!_wcsicmp(ext,L"zip")) return RGB(82,87,138);
    return RGB(49,113,200);
}
static void paper(HDC dc,int x,int y,const WCHAR *ext) {
    COLORREF tint=file_tint(ext);
    COLORREF edge=dark ? RGB(146,150,164) : blend(tint,base,55,100);
    round_box(dc,(RECT){x+px(4),y,x+px(24),y+px(26)},3,base,edge);
    for (int j=0;j<3;++j)
        fill(dc,(RECT){x+px(8),y+px(5+3*j),x+px(j==2?15:20),y+px(6+3*j)},edge);
    WCHAR tag[5]=L"FILE";
    if (*ext && wcslen(ext)<=4) {
        StringCchCopyW(tag,COUNT(tag),ext);
        CharUpperBuffW(tag,(DWORD)wcslen(tag));
    }
    RECT badge={x+px(1),y+px(13),x+px(27),y+px(25)};
    round_box(dc,badge,3,tint,tint);
    label(dc,badge,micro,RGB(255,255,255),tag,DT_CENTER);
}
static void glyph(HDC dc,int x,int y,UINT which,COLORREF c) {
    // Shape as well as color distinguishes windows, apps and folders.
    if (which==0 || which==3) {
        round_box(dc,(RECT){x,y+px(2),x+px(19),y+px(16)},3,c,c);
        fill(dc,(RECT){x+px(2),y+px(5),x+px(17),y+px(14)},base);
        if (which==3) stroke(dc,x+px(5),y+px(18),px(10),0,c);
        else fill(dc,(RECT){x+px(3),y+px(6),x+px(7),y+px(13)},c);
    } else if (which==1) {
        for (int i=0;i<4;++i) {
            int a=x+px(i%2*10), b=y+px(i/2*10);
            round_box(dc,(RECT){a,b,a+px(8),b+px(8)},2,c,c);
        }
    } else if (which==4) {
        stroke(dc,x+px(9),y,0,px(13),c);
        stroke(dc,x+px(3),y+px(7),px(6),px(6),c);
        stroke(dc,x+px(9),y+px(13),px(6),-px(6),c);
        stroke(dc,x+px(1),y+px(17),px(16),0,c);
    } else if (which==6) {
        round_box(dc,(RECT){x,y+px(2),x+px(19),y+px(17)},3,base,c);
        dot(dc,x+px(4),y+px(5),px(4),c);
        stroke(dc,x+px(3),y+px(14),px(4),-px(4),c);
        stroke(dc,x+px(7),y+px(10),px(3),px(3),c);
        stroke(dc,x+px(10),y+px(13),px(5),-px(5),c);
    } else if (which==5) {
        round_box(dc,(RECT){x+px(3),y,x+px(17),y+px(19)},2,base,c);
        for(int j=0;j<3;++j) fill(dc,(RECT){x+px(6),y+px(5+3*j),x+px(14),y+px(6+3*j)},c);
    } else {
        round_box(dc,(RECT){x,y+px(1),x+px(9),y+px(9)},2,c,c);
        round_box(dc,(RECT){x,y+px(4),x+px(20),y+px(18)},3,c,c);
        fill(dc,(RECT){x+px(2),y+px(6),x+px(18),y+px(7)},base);
    }
}
static const Media *app_icon(const Item *row) {
    if(tab!=1 || mode)return NULL;
    return media_get(frame,row->packaged?row->app_id:row->path,UINT64_MAX,row->packaged?1:0,2,surface);
}
static void identity(HDC dc,const Item *row,int x,int y) {
    const Media *icon=app_icon(row);
    if(icon && icon->icon && DrawIconEx(dc,x,y,icon->icon,px(27),px(27),0,NULL,DI_NORMAL))return;
    if (!tab && row->window && window_icon(dc,row->window,x,y,px(26))) return;
    if (tab==2) {
        const WCHAR *ext=wcsrchr(row->name,L'.');
        if (row->reveal) paper(dc,x,y,ext ? ext+1 : L"");
        else folder_icon(dc,x,y);
        return;
    }
    COLORREF color=shades[(row->name[0]+row->name[1])%COUNT(shades)];
    round_box(dc,(RECT){x,y,x+px(27),y+px(27)},7,color,color);
    WCHAR initial[2]={row->name[0],0};
    if (initial[0]>=0xD800 && initial[0]<=0xDFFF) initial[0]=L'•';
    label(dc,(RECT){x,y-px(1),x+px(27),y+px(26)},strong,RGB(255,255,255),initial,DT_CENTER);
}
