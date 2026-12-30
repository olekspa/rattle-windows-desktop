"""Private desktop. Use only the new test fixture or the caller's 100k tree."""
import ctypes as ct
import hashlib
import re
import json
import os
from pathlib import Path
import shutil
import subprocess as sp
import sys
import tempfile
import time
from types import SimpleNamespace

import psutil
import win32api as api
import win32con as c
import win32gui as gui
import win32service
import win32file
import pywintypes

import isolated
from launcher import runtime_hashes
from smoke import capture, EXE, item, OUT, user, window, eventually
from workspace import click, wait, caption, settle

BUILD = EXE.parent


def contrast():
    # Compare foreground/background roles in the actual compiled palettes.
    def luminance(rgb):
        channels = [int(v)/255 for v in rgb.split(",")]
        return sum(w*(c/12.92 if c<=.04045 else ((c+.055)/1.055)**2.4)
                   for w,c in zip((.2126,.7152,.0722),channels))
    def ratio(a,b): return (max(a,b)+.05)/(min(a,b)+.05)
    source=(BUILD.parent/"src/host.c").read_text(encoding="utf8")
    result={}
    for theme in ("night","day"):
        definition=source.split("Theme "+theme+"={")[1].split("};")[0]
        colors=[luminance(rgb) for rgb in re.findall(r"RGB\(([^)]+)\)",definition)]
        assert len(colors)==15
        ratios=[ratio(colors[f],colors[b]) for f in (0,1,2,13) for b in (3,4,6,7,8,9,10)]
        assert min(ratios)>=4.5 and ratio(colors[14],colors[4])>=3
        result[theme]=round(min(ratios),2)
    return result


def run(folder, large=False, runtime=BUILD):
    for name, digest in runtime_hashes().items():
        assert hashlib.sha256((runtime/name).read_bytes()).hexdigest() == digest
        shutil.copyfile(runtime/name, folder/name)
    tag = "tree" if large else "explorer"
    if isolated.run("explorer.py", str(folder), tag, timeout=45000):
        raise AssertionError((folder/"test.log").read_text(encoding="utf8"))
    return json.loads((folder/"result.json").read_text())


def fixture(folder):
    root = folder/"Files"
    d = root/"Design Library"
    d.mkdir(parents=True)
    for name in ("Brand assets", "Client reviews", "Illustrations"):
        (d/name).mkdir()
    names = ["Autumn palette.png", "Brand guidelines.pdf", "Campaign notes.txt", "Color samples.csv",
             "Contact sheet.jpg", "Editorial calendar.xlsx", "Field notes.md", "Launch brief.pdf",
             "Moodboard.png", "Packaging.zip", "Research.md", "Storyboard.pdf"]
    for i, name in enumerate(names):
        p = d/name
        with p.open("xb") as f:
            f.truncate(((i*113+197)%509+1)*1263)
        stamp = 1786100000-i*86520
        os.utime(p, (stamp, stamp))
    for i, name in enumerate(("Brand assets", "Client reviews", "Illustrations")):
        (d/name/f"Review {i+1}.pdf").write_bytes(b"private"*i)
        (d/name/"Shared.pdf").write_bytes(b"notes")
    return d


def observed_bytes(path):
    # A duplicate may still be in progress when its destination first appears.
    try:
        handle=win32file.CreateFile(str(path),c.GENERIC_READ,
                                    c.FILE_SHARE_READ|c.FILE_SHARE_WRITE|c.FILE_SHARE_DELETE,
                                    None,c.OPEN_EXISTING,0,None)
        try:
            return win32file.ReadFile(handle,32)[1]
        finally:
            handle.Close()
    except pywintypes.error as error:
        if error.winerror in (2,5,32): return None
        raise


def check_appearance(frame, folder, value):
    # Do not poll the destination during MoveFileExW. Even a FILE_SHARE_DELETE
    # reader can prevent replacement. Wait for the new caption and let the UI
    # thread finish the command before opening the file once.
    expected = "Light mode" if value == b"D" else "Dark mode"
    wait(lambda:caption(gui.GetDlgItem(frame,65))==expected)
    gui.SendMessage(frame,c.WM_NULL,0,0)
    assert (folder/"appearance-v1.dat").read_bytes()==value


def check_explorer_start(folder):
    p=sp.Popen([folder/EXE.name,"--explorer"],cwd=folder,creationflags=sp.CREATE_NO_WINDOW)
    h=None
    try:
        h=wait(lambda:window(p))
        # The host creates the frame before its controls and shows it after layout.
        wait(lambda:gui.IsWindowVisible(h))
        box=gui.GetDlgItem(h,21)
        wait(lambda:gui.IsWindowVisible(box) and not gui.IsWindowVisible(gui.GetDlgItem(h,36))
             and 1<=gui.SendMessage(box,c.LB_GETCOUNT,0,0)<=7 and item(box,0)=="Desktop")
    finally:
        if h and gui.IsWindow(h):gui.PostMessage(h,c.WM_CLOSE,0,0)
        try:assert p.wait(5)==0
        except sp.TimeoutExpired:
            p.kill()
            p.wait()
            raise


def check_guard(folder, crash_loop=False):
    guard = sp.Popen([folder/EXE.name,"--guarded-portable"], cwd=folder, creationflags=sp.CREATE_NO_WINDOW)
    parent = psutil.Process(guard.pid)
    try:
        first = wait(lambda: next(iter(parent.children()), None))
        wait(lambda: window(SimpleNamespace(pid=first.pid,poll=lambda: None)))
        assert Path(first.exe()).resolve() == (folder/EXE.name).resolve()
        h=window(SimpleNamespace(pid=first.pid,poll=lambda: None))
        wait(lambda:gui.IsWindowVisible(h))
        if not crash_loop:
            wait(lambda:caption(gui.GetDlgItem(h,65))=="Dark mode")
            click(h,65)
            check_appearance(h,folder,b"D")
        first.kill()
        first.wait(4)
        second = wait(lambda: next((p for p in parent.children() if p.pid != first.pid), None))
        h = wait(lambda: window(SimpleNamespace(pid=second.pid,poll=lambda: None)))
        wait(lambda:gui.IsWindowVisible(h))
        wait(lambda:caption(gui.GetDlgItem(h,65))=="Light mode")
        if crash_loop:
            assert Path(second.exe()).resolve() == (folder/EXE.name).resolve()
            second.kill()
            second.wait(4)
        else:
            gui.PostMessage(h,c.WM_CLOSE,0,0)
        assert guard.wait(5)==0 and not parent.is_running()
    finally:
        if guard.poll() is None:
            children=parent.children()
            guard.kill()
            guard.wait()
            for proc in children:
                if proc.is_running(): proc.kill()


def check_ui(folder, large):
    p = sp.Popen([folder/EXE.name,"--portable"],cwd=folder,creationflags=sp.CREATE_NO_WINDOW)
    frame = None
    report = {}
    try:
        frame = wait(lambda:window(p))
        wait(lambda:gui.IsWindowVisible(frame))
        edit,box=(gui.GetDlgItem(frame,i) for i in (20,21))
        def count(): return gui.SendMessage(box,c.LB_GETCOUNT,0,0)
        def key(code): gui.PostMessage(edit,c.WM_KEYDOWN,code,1)
        def query(text):
            gui.SendMessage(edit,c.WM_SETTEXT,0,text)
            gui.PostMessage(frame,c.WM_NULL,0,0)
        click(frame,12)
        wait(lambda: count() and item(box,0)=="Portable files"
             and gui.SendMessage(box,c.LB_GETCURSEL,0,0)==0)
        key(c.VK_RETURN)
        if large:
            wait(lambda:count()==10 and item(box,0)=="Collection 0")
            t = time.perf_counter_ns()
            click(frame,54)
            wait(lambda:count()==64 and "\\" in item(box,10), 12)
            report["ui_first_page_ms"]=(time.perf_counter_ns()-t)/1e6
            t = time.perf_counter_ns()
            query("987.pdf")
            wait(lambda:count()==64 and item(box,0).endswith("\\Study 987.pdf"))
            report["ui_query_ms"]=(time.perf_counter_ns()-t)/1e6
            click(frame,35)
            wait(lambda:count()==36 and item(box,35).endswith("Set 99\\Study 987.pdf"))
            report["ui_count"]=100
            def selected():return gui.SendMessage(box,c.LB_GETCURSEL,0,0)
            assert gui.SendMessage(box,c.LB_SETCURSEL,35,0)==35
            gui.PostMessage(frame,c.WM_COMMAND,21|(c.LBN_SELCHANGE<<16),box)
            t=time.perf_counter_ns()
            click(frame,73)
            wait(lambda:caption(edit)=="=Study 987.pdf" and count()==36 and selected()==35)
            report["ui_match_ms"]=(time.perf_counter_ns()-t)/1e6
            click(frame,72)
            wait(lambda:count()==40 and selected()==27 and item(box,27)=="Study 987.pdf")
            t=time.perf_counter_ns()
            click(frame,55)
            wait(lambda:caption(edit)=="=Study 987.pdf" and count()==36 and selected()==35)
            assert item(box,35).endswith("Set 99\\Study 987.pdf")
            report["ui_back_from_page_16_ms"]=(time.perf_counter_ns()-t)/1e6
            click(frame,68)
            wait(lambda:not gui.IsWindowVisible(gui.GetDlgItem(frame,70)))
            query("986.txt")
            wait(lambda:count()==64 and item(box,0).endswith("\\Study 986.txt"))
            click(frame,66)
            wait(lambda:not gui.IsWindowVisible(box))
            query("985.csv")
            wait(lambda:count()==64 and item(box,0).endswith("\\Study 985.csv"))
            report["ui_gallery_query"]=True
            report["ui_inspector_off_query"]=True
            # The initial sample includes first-use costs. Also exercise 30
            # distinct searches across the two views and the optional panel.
            import statistics
            timings={}
            for j,view in enumerate(('gallery','list','list_preview')):
                if j==1:
                    click(frame,67)
                    wait(lambda:gui.IsWindowVisible(box))
                if j==2:
                    click(frame,68)
                    wait(lambda:gui.IsWindowVisible(gui.GetDlgItem(frame,70)))
                elapsed=[]
                for k in range(10):
                    name=f"Study {802+j*50+k*5}.pdf"
                    t=time.perf_counter_ns()
                    query(name)
                    deadline=time.monotonic()+5
                    while count()!=64 or not item(box,0).endswith("\\"+name):
                        if time.monotonic()>deadline:raise AssertionError((view,name))
                        time.sleep(0)
                    elapsed.append((time.perf_counter_ns()-t)/1e6)
                timings[view]=dict(median_ms=statistics.median(elapsed),samples_ms=elapsed)
            report["ui_query_by_view"]=timings
            return report
        wait(lambda:count()==1 and item(box,0)=="Design Library")
        key(c.VK_RETURN)
        wait(lambda:count()==15 and item(box,0)=="Brand assets")
        click(frame,55)
        wait(lambda:count()==1 and item(box,0)=="Design Library")
        click(frame,56)
        wait(lambda:count()==15 and item(box,0)=="Brand assets")
        settle()
        capture(frame,"explorer")
        theme=gui.GetDlgItem(frame,65)
        assert caption(theme)=="Light mode" and not (folder/"appearance-v1.dat").exists()
        click(frame,65)
        wait(lambda:caption(theme)=="Dark mode")
        settle()
        capture(frame,"explorer-light")
        assert count()==15 and item(box,0)=="Brand assets"
        key(c.VK_F11)
        check_appearance(frame,folder,b"D")
        # Clicking the heading opens the same location editor as Ctrl+L.
        scale=user.GetDpiForWindow(frame)/96
        def address(path):
            gui.PostMessage(frame,c.WM_LBUTTONDOWN,1,round(320*scale)+(round(31*scale)<<16))
            field=gui.GetDlgItem(frame,22)
            wait(lambda:gui.IsWindowVisible(field))
            assert caption(field)==str(folder/"Files/Design Library")
            gui.SendMessage(field,c.WM_SETTEXT,0,str(path))
            gui.PostMessage(field,c.WM_KEYDOWN,c.VK_RETURN,1)
            wait(lambda:not gui.IsWindowVisible(field))
        address(folder/"Files/../Files")
        settle()
        assert count()==15
        address(folder/"Files/Design Library/Illustrations")
        wait(lambda:count()==2 and item(box,0)=="Review 3.pdf")
        click(frame,55)
        wait(lambda:count()==15 and item(box,0)=="Brand assets")
        assert not gui.IsWindowEnabled(gui.GetDlgItem(frame,63))
        click(frame,54)
        wait(lambda:count()==21)
        query("pdf")
        wait(lambda:count()==9)
        click(frame,52)
        wait(lambda:count()==9 and item(box,0)=="Launch brief.pdf")
        settle()
        capture(frame,"recursive")
        click(frame,52)
        wait(lambda:count()==9 and item(box,0)=="Brand assets\\Review 1.pdf")
        click(frame,50)
        wait(lambda:count()==9 and item(box,0)=="Brand guidelines.pdf")
        click(frame,50)
        wait(lambda:count()==9 and item(box,0)=="Storyboard.pdf")
        click(frame,57)
        wait(lambda:count()==21 and not caption(edit))
        query("Review 2.pdf")
        wait(lambda:count()==1 and item(box,0)=="Client reviews\\Review 2.pdf")
        click(frame,63)
        path=folder/"Files/Design Library/Client reviews/Review 2 - Copy.pdf"
        wait(lambda:observed_bytes(path)==b"private")
        settle()
        path.write_bytes(b"existing")
        click(frame,63)
        settle()
        assert path.read_bytes()==b"existing"
        assert path.with_name("Review 2.pdf").read_bytes()==b"private"
        x,y,_,_=gui.GetWindowRect(frame)
        dpi=user.GetDpiForWindow(frame)
        gui.MoveWindow(frame,x,y,round(560*dpi/96),round(475*dpi/96),True)
        settle()
        capture(frame,"narrow")
        assert gui.IsWindowVisible(gui.GetDlgItem(frame,54))
        assert not gui.IsWindowVisible(gui.GetDlgItem(frame,53))
        assert not gui.IsWindowVisible(gui.GetDlgItem(frame,63))
        click(frame,65)
        check_appearance(frame,folder,b"L")
        return dict(dark_default=True, live_theme_switch=True, restart_theme=True, history=True, address=True, recursive=True, sort_buttons=True, clear=True,
                    duplicate=True, collision_preserved=True, compact=True)
    finally:
        if frame and gui.IsWindow(frame): gui.PostMessage(frame,c.WM_CLOSE,0,0)
        try: assert p.wait(5)==0
        except sp.TimeoutExpired:
            p.kill()
            p.wait()
            raise


def test(runtime=BUILD):
    with tempfile.TemporaryDirectory(dir=BUILD,prefix="explorer-") as tmp:
        folder=Path(tmp)
        fixture(folder)
        return run(folder, runtime=runtime)


if __name__=="__main__":
    if sys.argv[1:2]==["--isolated"]:
        d=win32service.GetThreadDesktop(api.GetCurrentThreadId())
        name=ct.create_unicode_buffer(128)
        assert user.GetUserObjectInformationW(ct.c_void_p(int(d)),2,name,ct.sizeof(name),None)
        assert name.value.startswith("RattleTest_") and name.value==sys.argv[2]
        root=Path(sys.argv[3]).resolve()
        assert root.parent==BUILD.resolve() and root.name.startswith(("tree-100k-", "explorer-"))
        sys.stderr=open(root/"test.log","w",encoding="utf8")
        large=sys.argv[4]=="tree"
        report=check_ui(root,large)
        if not large:
            check_explorer_start(root)
            report["explorer_switch"]=True
            check_guard(root)
            check_guard(root, crash_loop=True)
            report["restart_once"]=True
            report["crash_loop_stopped"]=True
        (root/"result.json").write_text(json.dumps(report))
    else:
        report=dict(inputs_sha256=runtime_hashes(), min_palette_text_contrast=contrast(), **test())
        print(json.dumps(report,indent=2))
        (OUT/"explorer.json").write_text(json.dumps(report,indent=2)+"\n")
