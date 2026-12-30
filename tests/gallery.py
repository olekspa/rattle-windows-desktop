"""Exercise the actual portable application on a disposable Win32 desktop."""
import ctypes as ct
import json
import math
import os
from pathlib import Path
import shutil
import struct
import subprocess as sp
import sys
import tempfile
import time
import win32api as api
import win32con as c
import win32gui as gui
import win32service
import win32ui
import isolated
from launcher import runtime_hashes
from smoke import capture, EXE, item, OUT, user, window
from workspace import click, wait, caption, settle

BUILD=EXE.parent


def bitmap(p,colors):
    # A deterministic 24-bit test chart. Nested stripes and curved boundaries
    # expose scaling, row-order and BGR errors as well as stale selections.
    w,h=600,400
    data=bytearray()
    for y in range(h):
        for x in range(w):
            k=int((y+31*math.sin(x/80)+17*math.sin(x/33))/83)
            r,g,b=colors[max(0,min(k,len(colors)-1))]
            data.extend((b,g,r))
    p.write_bytes(struct.pack('<2sIHHI',b'BM',54+len(data),0,0,54)+
                  struct.pack('<IiiHHIIiiII',40,w,h,1,24,0,len(data),0,0,0,0)+data)


def pdf(path):
    # A single-page PDF with a known cyan patch in the middle.
    draw=b'0.08 0.24 0.24 rg 0 0 360 240 re f\n0.3 0.65 0.69 rg 0 0 360 135 re f\n'
    draw+=b'1 0.96 0.88 rg BT /F1 35 Tf 18 172 Td (North Atlantic) Tj ET\n'
    draw+=b'0.06 0.24 0.25 rg BT /F1 13 Tf 18 22 Td (FIELD JOURNAL      /      No. 04) Tj ET\n'
    objects=[b'<< /Type /Catalog /Pages 2 0 R >>',b'<< /Type /Pages /Count 1 /Kids [3 0 R] >>',
             b'<< /Type /Page /Parent 2 0 R /MediaBox [0 0 360 240] /Contents 4 0 R /Resources << /Font << /F1 5 0 R >> >> >>',
             b'<< /Length %d >>\nstream\n'%len(draw)+draw+b'endstream',
             b'<< /Type /Font /Subtype /Type1 /BaseFont /Times-Italic >>']
    doc=b'%PDF-1.4\n'
    refs=[]
    for i,obj in enumerate(objects,1):
        refs.append(len(doc))
        doc+=b'%d 0 obj\n'%i+obj+b'\nendobj\n'
    offset=len(doc)
    doc+=b'xref\n0 6\n0000000000 65535 f \n'+b''.join(b'%010d 00000 n \n'%n for n in refs)
    doc+=b'trailer\n<< /Size 6 /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n'%offset
    path.write_bytes(doc)


def fixture(root):
    files=root/'Files'
    p=files/'Faroe Islands'
    p.mkdir(parents=True)
    proofs=p/'Print proofs'
    proofs.mkdir()
    # Different source colors, identical filename and byte size.
    dusk=[(27,32,71),(53,66,126),(103,96,173),(173,148,224),(225,201,255)]
    cold=[(17,43,76),(27,77,118),(39,128,166),(99,190,206),(184,233,243)]
    bitmap(p/'Atlantic cliffs.bmp',cold)
    bitmap(proofs/'Atlantic cliffs.bmp',dusk)
    pdf(p/'North Atlantic.pdf')
    (p/'Field notes.md').write_text('VÁGAR    /    20 JUN\n\nThe sea changed color just after six, turning the black shore a deep, soft blue.\n\nFrom the ridge we could see the last house in the valley and the coming rain.',encoding='utf8')
    bitmap(p/'Fjord at dusk.bmp',dusk)
    (p/'Itinerary.txt').write_text('FRIDAY    /    ROUTE 04\n\n06.30   Walk to the ridge\n10.00   Follow the coast\n19.00   Last light over the fjord\n\nMeet at the harbor.',encoding='utf8')
    (p/'Vágar.txt').write_text('FAROE ISLANDS\n\n62 degrees north\n7 degrees west\n\nLight wind from the east.\nSunset at 22.42.',encoding='utf8')
    (p/'Unfinished.jpg').write_bytes(b'bad image')
    bitmap(p/'Contact sheet.bmp', [cold[0], dusk[1], cold[2], dusk[3], cold[4]])
    for i in range(87):
        (proofs/f'A{i:03}.txt').write_text('proof')
    return p


def pixels(h,points):
    _,_,w,height=gui.GetClientRect(h)
    ref=gui.GetDC(h)
    dc=win32ui.CreateDCFromHandle(ref)
    mem=dc.CreateCompatibleDC()
    bitmap=win32ui.CreateBitmap()
    bitmap.CreateCompatibleBitmap(dc,w,height)
    prior=mem.SelectObject(bitmap)
    try:
        assert user.PrintWindow(ct.c_void_p(h),ct.c_void_p(mem.GetSafeHdc()),1)
        return [gui.GetPixel(mem.GetSafeHdc(),x,y) for x,y in points]
    finally:
        mem.SelectObject(prior)
        gui.DeleteObject(bitmap.GetHandle())
        mem.DeleteDC()
        gui.ReleaseDC(h,ref)


def private(root):
    d=win32service.GetThreadDesktop(api.GetCurrentThreadId())
    name=ct.create_unicode_buffer(128)
    assert user.GetUserObjectInformationW(ct.c_void_p(int(d)),2,name,ct.sizeof(name),None)
    assert name.value.startswith('RattleTest_') and name.value==sys.argv[2]
    assert root.parent==BUILD.resolve() and root.name.startswith('gallery-')
    app=sp.Popen([root/EXE.name,'--portable'],cwd=root,creationflags=sp.CREATE_NO_WINDOW)
    h=None
    try:
        h=wait(lambda:window(app))
        wait(lambda:gui.IsWindowVisible(h))
        box=gui.GetDlgItem(h,21)
        edit=gui.GetDlgItem(h,20)
        def n():return gui.SendMessage(box,c.LB_GETCOUNT,0,0)
        def visible(i):return gui.IsWindowVisible(gui.GetDlgItem(h,i))
        def at():return gui.SendMessage(box,c.LB_GETCURSEL,0,0)
        def key(k):gui.PostMessage(h,c.WM_KEYDOWN,k,1)
        def query(s):
            gui.SendMessage(edit,c.WM_SETTEXT,0,s)
            gui.PostMessage(h,c.WM_NULL,0,0)
        def select(i):
            assert gui.SendMessage(box,c.LB_SETCURSEL,i,0)==i
            gui.PostMessage(h,c.WM_COMMAND,21|(c.LBN_SELCHANGE<<16),box)
        def row(s):
            return next((i for i in range(n()) if item(box,i)==s),-1)
        def pick(s):
            wait(lambda:row(s)>=0)
            select(row(s))
        click(h,12)
        wait(lambda:n()>0 and item(box,0)=='Portable files')
        key(c.VK_RETURN)
        wait(lambda:n()==1 and item(box,0)=='Faroe Islands')
        key(c.VK_RETURN)
        wait(lambda:n()==9 and visible(66))
        click(h,84)
        wait(lambda:n()==4 and row('Unfinished.jpg')>=0)
        click(h,85)
        wait(lambda:n()==4 and row('North Atlantic.pdf')>=0 and row('Unfinished.jpg')<0)
        click(h,85)
        wait(lambda:n()==9 and not caption(edit))
        click(h,66)
        wait(lambda:not visible(21) and visible(79))
        scale=user.GetDpiForWindow(h)/96
        _,_,w,height=gui.GetClientRect(h)
        def rgb(r,g,b):return r|(g<<8)|(b<<16)
        x=w-round(min(322*scale,max(266*scale,(w-round(184*scale))*.30))*.5)
        y=round((62+14+36)*scale)+(w-x-round(17*scale))*2//3
        def pixel():return pixels(h,[(x,y)])[0]
        def has_color(colors):
            color=pixel()
            return any(all(abs(((color>>s)&255)-((wanted>>s)&255))<=3 for s in (0,8,16)) for wanted in colors)
        ocean=[rgb(39,128,166),rgb(27,77,118),rgb(99,190,206)]
        violet=[rgb(103,96,173),rgb(53,66,126),rgb(173,148,224)]
        pick('Atlantic cliffs.bmp')
        wait(lambda:has_color(ocean))
        pick('North Atlantic.pdf')
        wait(lambda:has_color([rgb(77,166,176),rgb(76,165,175)]))
        pick('Field notes.md')
        def text_ink():
            # Look for the light glyphs within the first two lines. A blank
            # preview surface or a generic icon cannot satisfy this check.
            x0=w-round(min(322*scale,max(266*scale,(w-round(184*scale))*.30)))+round(32*scale)
            points=[(x0+dx,round(125*scale)+dy) for dy in range(0,round(24*scale),2)
                    for dx in range(0,round(140*scale),3)]
            return sum(all((v>>shift)&255>155 for shift in (0,8,16)) for v in pixels(h,points))>8
        wait(lambda:has_color([rgb(44,48,56)]) and text_ink())
        pick('Fjord at dusk.bmp')
        wait(lambda:has_color(violet))
        click(h,71)
        settle(.2)
        # Drag the second tile directly to the sidebar, then open the saved
        # item from the second Shortlist row. A missing drop opens Fjord.
        pane_w=round(min(322*scale,max(266*scale,(w-round(184*scale))*.30)))
        width=w-pane_w-round(220*scale)
        cols=max(1,min(7,width//round(192*scale)))
        start=round(207*scale+1.5*width/cols) | (round(150*scale)<<16)
        l,t,r,b=gui.GetWindowRect(gui.GetDlgItem(h,69))
        dx,dy=gui.ScreenToClient(h,((l+r)//2,(t+b)//2))
        drop=dx|(dy<<16)
        gui.PostMessage(h,c.WM_LBUTTONDOWN,c.MK_LBUTTON,start)
        wait(lambda:at()==1)
        settle(.05)
        gui.SendMessage(h,c.WM_MOUSEMOVE,c.MK_LBUTTON,drop)
        settle(.05)
        gui.SendMessage(h,c.WM_LBUTTONUP,0,drop)
        wait(lambda:at()==1)
        click(h,69)
        wait(lambda:visible(78) and not visible(20))
        settle()
        capture(h,'shortlist')
        key(c.VK_DOWN)
        key(c.VK_RETURN)
        wait(lambda:visible(20) and n()==9 and item(box,at())=='Atlantic cliffs.bmp')
        pick('Atlantic cliffs.bmp')
        settle(.6)
        capture(h,'gallery')
        click(h,70)
        wait(lambda:not visible(20) and visible(70))
        settle(.15)
        capture(h,'quick-look')
        key(c.VK_RIGHT)
        wait(lambda:at()==2)
        key(c.VK_ESCAPE)
        wait(lambda:visible(20))
        click(h,67)
        wait(lambda:visible(21))
        click(h,54)
        wait(lambda:n()==64 and row('Print proofs\\A000.txt')>=0)
        query('Atlantic cliffs')
        wait(lambda:n()==2)
        pick('Print proofs\\Atlantic cliffs.bmp')
        wait(lambda:has_color(violet))
        click(h,73)
        wait(lambda:caption(edit)=='=Atlantic cliffs.bmp' and n()==2 and at()==1)
        settle()
        capture(h,'matched')
        click(h,72)
        wait(lambda:n()==24 and item(box,at())=='Atlantic cliffs.bmp' and at()==23)
        click(h,55)
        wait(lambda:n()==2 and at()==1 and caption(edit)=='=Atlantic cliffs.bmp')
        wait(lambda:has_color(violet))
        for i in range(20): select(i%2)
        select(0)
        wait(lambda:has_color(ocean))
        click(h,55)
        wait(lambda:n()==2 and caption(edit)=='Atlantic cliffs' and at()==1)
        key(c.VK_ESCAPE)
        wait(lambda:n()==64 and not caption(edit))
        query('unfinished')
        wait(lambda:n()==1)
        settle()
        assert not has_color(ocean+violet)
        query('Vagar')
        wait(lambda:n()==1 and item(box,0)=='Vágar.txt')
        query('Fjord')
        wait(lambda:n()==1 and has_color(violet))
        src=root/'Files/Faroe Islands/Fjord at dusk.bmp'
        target=root/'Files/Faroe Islands/Atlantic cliffs.bmp'
        shutil.copyfile(target,src)
        os.utime(src,(1786012345,1786012345))
        key(c.VK_F5)
        wait(lambda:n()==1 and has_color(ocean))
        click(h,74)
        wait(lambda:visible(78) and not visible(20))
        capture(h,'settings')
        def row_height():return gui.SendMessage(box,c.LB_GETITEMHEIGHT,0,0)
        normal=row_height()
        for _ in range(3):
            key(c.VK_DOWN)
            key(c.VK_RETURN)
        key(c.VK_ESCAPE)
        wait(lambda:visible(20) and not visible(70) and row_height()<normal)
        click(h,68)
        wait(lambda:visible(70))
        settle()
        assert not has_color(ocean)
        click(h,70)
        hero=((w+round(184*scale))//2,height//2)
        wait(lambda:not visible(20) and pixels(h,[hero])[0] in ocean)
        key(c.VK_ESCAPE)
        wait(lambda:visible(20))
        key(c.VK_F1)
        wait(lambda:not visible(20))
        for _ in range(2):
            key(c.VK_DOWN)
            key(c.VK_RETURN)
        key(c.VK_ESCAPE)
        wait(lambda:visible(20) and row_height()==normal and has_color(ocean))
        click(h,65)
        wait(lambda:caption(gui.GetDlgItem(h,65))=='Dark mode')
        click(h,66)
        wait(lambda:visible(79))
        query('cliffs')
        wait(lambda:n()==2)
        settle()
        capture(h,'gallery-light')
        return dict(photos=True,settings_toggles=True,kind_filters=True,pdf_first_page=True,text_preview=True,corrupt_fallback=True,refresh_changed_color=True,
                    quick_look=True,shortlist=True,drag_to_shortlist=True,gallery=True,recursive_match=True,anchored_reveal_page=2,
                    back_restored_query_and_selection=True,fast_selection_changes=20,accent_search=True)
    finally:
        if h and gui.IsWindow(h):gui.PostMessage(h,c.WM_CLOSE,0,0)
        try:assert app.wait(6)==0
        except sp.TimeoutExpired:
            app.kill()
            app.wait()
            raise


def test(runtime=BUILD):
    hashes=runtime_hashes()
    with tempfile.TemporaryDirectory(dir=BUILD,prefix='gallery-') as tmp:
        root=Path(tmp)
        fixture(root)
        for name in hashes:shutil.copyfile(runtime/name,root/name)
        if isolated.run('gallery.py',str(root),timeout=45000):
            raise AssertionError((root/'gallery.log').read_text(encoding='utf8'))
        result=json.loads((root/'result.json').read_text())
    assert hashes==runtime_hashes()
    return dict(inputs_sha256=hashes,**result)


if __name__=='__main__':
    if sys.argv[1:2]==['--isolated']:
        root=Path(sys.argv[3]).resolve()
        sys.stderr=open(root/'gallery.log','w',encoding='utf8')
        (root/'result.json').write_text(json.dumps(private(root)))
    else:
        data=test()
        print(json.dumps(data,indent=2))
        (OUT/'gallery.json').write_text(json.dumps(data,indent=2)+'\n')
