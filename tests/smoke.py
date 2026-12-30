"""Exercise the real native message loop. Never activate a live entry or store a live title."""
import argparse, ctypes as ct, json, statistics as stats, subprocess, time
from pathlib import Path
import win32gui as gui, win32con as con, win32process, win32ui, psutil

ROOT = Path(__file__).resolve().parents[1]
EXE = ROOT/'build/Rattle Desktop.exe'
OUT = ROOT/'results'
CLOCK = time.perf_counter_ns
user = ct.WinDLL('user32',use_last_error=True)
user.SetProcessDpiAwarenessContext(ct.c_void_p(-4))

def eventually(probe, timeout=5):
    end = time.monotonic()+timeout
    while time.monotonic()<end:
        answer = probe()
        if answer: return answer
        time.sleep(.003)
    raise AssertionError(f'no response at line {probe.__code__.co_firstlineno}')

def window(process):
    if process.poll() is not None:
        raise RuntimeError(f'desktop exited {process.returncode:#x}')
    found = []
    def visit(h, _):
        if win32process.GetWindowThreadProcessId(h)[1]==process.pid and gui.GetClassName(h)=='RattleDesktopWindow':
            found.append(h)
        return True
    gui.EnumWindows(visit, None)
    return found[0] if found else 0

def ready(h):
    return gui.GetWindowText(h)=='Rattle Desktop'

def view_name(h):
    label=ct.create_unicode_buffer(64)
    gui.SendMessage(gui.GetDlgItem(h,36),con.WM_GETTEXT,64,label)
    return label.value

def item(box, index):
    # Only the caller's isolated test or in-memory equality checks use this.
    label=ct.create_unicode_buffer(512)
    if gui.SendMessage(box,con.LB_GETTEXT,index,label)<0: return ''
    return label.value

def capture(h,name="sample"):
    # Print the synthetic window to a memory DC. No desktop or other window is captured.
    assert gui.GetClassName(h)=='RattleDesktopWindow' or (name=='display-bar' and gui.GetClassName(h)=='RattleDisplayBar')
    _,_,w,height=gui.GetClientRect(h)
    ref = gui.GetDC(h)
    dc = win32ui.CreateDCFromHandle(ref)
    mem = dc.CreateCompatibleDC()
    bitmap = win32ui.CreateBitmap()
    bitmap.CreateCompatibleBitmap(dc,w,height)
    prev = mem.SelectObject(bitmap)
    try:
        assert user.PrintWindow(ct.c_void_p(h),ct.c_void_p(mem.GetSafeHdc()),1)
        if name is None:
            # Copy the status area explicitly. DDB row order is device-dependent.
            crop=dc.CreateCompatibleDC()
            footer=win32ui.CreateBitmap()
            footer.CreateCompatibleBitmap(dc,w//2,40)
            old=crop.SelectObject(footer)
            try:
                crop.BitBlt((0,0),(w//2,40),mem,(0,height-40),con.SRCCOPY)
                return footer.GetBitmapBits(True)
            finally:
                crop.SelectObject(old)
                gui.DeleteObject(footer.GetHandle())
                crop.DeleteDC()
        bitmap.SaveBitmapFile(mem,str(OUT/(name+'.bmp')))
    finally:
        mem.SelectObject(prev)
        gui.DeleteObject(bitmap.GetHandle())
        mem.DeleteDC()

        gui.ReleaseDC(h,ref)

def exercise(sample):
    if args.isolated:
        import win32service,win32api
        desktop=win32service.GetThreadDesktop(win32api.GetCurrentThreadId())
        buf=ct.create_unicode_buffer(128)
        assert user.GetUserObjectInformationW(ct.c_void_p(int(desktop)), 2,buf,ct.sizeof(buf),None)
        assert buf.value==args.isolated and buf.value.startswith('RattleTest_')
    started=CLOCK()
    p = subprocess.Popen([EXE,'--sample' if sample else '--probe'],cwd=ROOT,creationflags=subprocess.CREATE_NO_WINDOW)
    h = None
    result = {}
    try:
        h=eventually(lambda: window(p))
        assert not gui.IsWindowVisible(h)
        process = psutil.Process(p.pid)
        edit=eventually(lambda: user.GetDlgItem(h,20))
        box=eventually(lambda: user.GetDlgItem(h,21))
        def count(): return gui.SendMessage(box,con.LB_GETCOUNT,0,0)
        def key(k): gui.PostMessage(edit,con.WM_KEYDOWN,k,1)
        def section(i): gui.PostMessage(h,con.WM_COMMAND,10+i,gui.GetDlgItem(h,10+i))
        def query(s):
            gui.SendMessage(edit,con.WM_SETTEXT,0,s)
            gui.PostMessage(h,con.WM_NULL,0,0)
        def wait_count(n):
            try:
                eventually(lambda: count()==n)
            except AssertionError:
                if p.poll() is not None:
                    raise RuntimeError(f'desktop exited {p.returncode:#x}')
                size = gui.SendMessage(edit,con.WM_GETTEXTLENGTH,0,0)
                raise AssertionError(f'expected {n}, got {count()}, query length {size}, selected {selected()}')
        def selected(): return gui.SendMessage(box,con.LB_GETCURSEL,0,0)
        def resources():
            return dict(handles=process.num_handles(),threads=process.num_threads(),
                        private=process.memory_info().private,working_set=process.memory_info().rss,
                        gdi=user.GetGuiResources(ct.c_void_p(proc_handle),0))
        import win32api
        handle=win32api.OpenProcess(0x0400,False,p.pid)
        proc_handle=int(handle)
        eventually(lambda: count()>0)
        result['start_to_first_nonempty_ms']=(CLOCK()-started)/1e6
        result['windows']=count()
        if sample:
            wait_count(8)
            if args.isolated:
                gui.ShowWindow(h,con.SW_SHOWNOACTIVATE)
                gui.UpdateWindow(h)
                time.sleep(.12)
                capture(h)
                before=gui.GetWindowRect(h)
                key(con.VK_F9)
                eventually(lambda: gui.IsWindowVisible(gui.GetDlgItem(h,40)))
                assert not gui.IsWindowVisible(edit)
                assert gui.GetWindowText(gui.GetDlgItem(h,40)).startswith('Research notes')
                time.sleep(.1)
                capture(h,'strip')
                key(con.VK_RIGHT)
                key(con.VK_ESCAPE)
                eventually(lambda: gui.IsWindowVisible(edit))
                eventually(lambda: selected()==1)
                assert gui.GetWindowRect(h)==before
                key(con.VK_UP)
                eventually(lambda: selected()==0)
                for _ in range(12):
                    key(con.VK_F9)
                    eventually(lambda: not gui.IsWindowVisible(edit))
                    key(con.VK_F9)
                    eventually(lambda: gui.IsWindowVisible(edit))
                result['strip_round_trips']=13
                key(con.VK_F6)
                wait_count(4)
                query('display 2')
                wait_count(0)
                key(con.VK_F6)
                wait_count(4)
                key(con.VK_ESCAPE)
                wait_count(8)
                result['scope_and_display_query']=True
            eventually(lambda: selected()==0)
            key(con.VK_DOWN)
            eventually(lambda: selected()==1)
            key(con.VK_F5)
            time.sleep(.04)
            assert selected()==1
            query('Notepad research')
            wait_count(1)
            key(con.VK_ESCAPE)
            wait_count(8)
            query('ГРУДЕНЬ звіти')
            wait_count(1)
            query('not present')
            wait_count(0)
            key(con.VK_RETURN)
            key(con.VK_ESCAPE)
            wait_count(8)
            query('studio')
            wait_count(1)
            section(1)
            wait_count(0)
            key(con.VK_ESCAPE)
            wait_count(8)
            query('NOTEpad')
            wait_count(1)
            key(con.VK_ESCAPE)
            wait_count(8)
            query('ілюстратор')
            wait_count(1)
            assert item(box,0)=='Designer'
            key(con.VK_ESCAPE)
            wait_count(8)
            if args.isolated:
                key(con.VK_DOWN)
                eventually(lambda:selected()==1)
                key(con.VK_F7)
                eventually(lambda:item(box,0)=='Designer' and selected()==0)
                query('Terminal')
                wait_count(1)
                gui.PostMessage(h,con.WM_COMMAND,37,gui.GetDlgItem(h,37))
                eventually(lambda:(EXE.parent/'pins-v1.bin').stat().st_size==1048)
                key(con.VK_ESCAPE)
                wait_count(8)
                assert item(box,1)=='Terminal'
                key(con.VK_DOWN)
                eventually(lambda:selected()==1)
                key(con.VK_F5)
                time.sleep(.1)
                assert item(box,selected())=='Terminal'
                capture(h,'apps')
                gui.PostMessage(h,con.WM_COMMAND,64,gui.GetDlgItem(h,64))
                wait_count(2)
                assert view_name(h).endswith("Pinned")
                gui.PostMessage(h,con.WM_COMMAND,64,gui.GetDlgItem(h,64))
                wait_count(8)
                result['pinned_button']=True
                for name,n in [('Pinned',2),('Packaged',3),('Shortcuts',5),('All apps',8)]:
                    key(con.VK_F6)
                    eventually(lambda:view_name(h).endswith(name))
                    wait_count(n)
                result['pin_and_catalog_views']=True
            key(con.VK_TAB)
            wait_count(4)
            if args.isolated:
                # Only data created under our private temporary binary directory.
                # Confirming IME candidates must not also invoke the selected row.
                gui.SendMessage(edit,0x010D,0,0)  # WM_IME_STARTCOMPOSITION
                key(con.VK_RETURN)
                time.sleep(.2)
                assert count()==4, "IME confirmation opened a folder"
                gui.SendMessage(edit,0x010E,0,0)  # WM_IME_ENDCOMPOSITION
                result['ime_confirmation_suppressed']=True
                footer = capture(h,None)
                key(con.VK_RETURN)
                wait_count(64)
                assert capture(h,None) != footer, 'folder page indicator did not appear'
                prev=gui.GetDlgItem(h,34)
                next_page=gui.GetDlgItem(h,35)
                assert not gui.IsWindowEnabled(prev) and gui.IsWindowEnabled(next_page)
                def backend():
                    return next((c for c in process.children() if c.name()=='folder_backend.exe'), None)
                helper = eventually(backend)
                assert Path(helper.exe()).resolve()==EXE.parent/'folder_backend.exe'
                query('File-')
                eventually(lambda: count()==64 and item(box,0)=='File-0.txt')
                assert gui.IsWindowEnabled(next_page)
                capture(h,'folder-search')
                gui.PostMessage(h,con.WM_COMMAND,35,next_page)
                eventually(lambda: count()==5 and item(box,4)=='File-68.txt')
                key(con.VK_ESCAPE)
                eventually(lambda: count()==64 and item(box,0)=='000 Музика')
                result['full_folder_query']=True
                gui.PostMessage(h,con.WM_COMMAND,35,gui.GetDlgItem(h,35))
                wait_count(6)
                assert gui.IsWindowEnabled(prev) and not gui.IsWindowEnabled(next_page)
                gui.PostMessage(h,con.WM_COMMAND,34,gui.GetDlgItem(h,34))
                wait_count(64)
                query('Музика')
                wait_count(1)
                key(con.VK_RETURN)
                wait_count(3)
                key(con.VK_ESCAPE)
                wait_count(64)
                key(con.VK_ESCAPE)
                wait_count(4)
                assert capture(h,None) == footer, 'folder page indicator survived exit'
                result['footer_restored']=True
                key(con.VK_RETURN)
                section(0)
                wait_count(8)
                time.sleep(.15)
                assert count()==8
                section(2)
                wait_count(4)
                result['pages_and_supersession']='passed'
                idle=time.monotonic()
                eventually(lambda: not helper.is_running(),20)
                result['folder_idle_release_s']=round(time.monotonic()-idle,2)
                assert backend() is None
                key(con.VK_RETURN)
                wait_count(64)
                assert eventually(backend) != helper
                key(con.VK_ESCAPE)
                wait_count(4)
                result['folder_restart']=True
            query('Down')
            wait_count(1)
            query('')
            wait_count(4)
            section(0)
            wait_count(8)
            result['synthetic_cases']='passed'
        else:
            section(2)
            eventually(lambda: count()>0 and count()<=7)
            time.sleep(.1)
            result['folders']=count()
            assert 1<=count()<=7
            t=CLOCK()
            section(1)
            eventually(lambda: count()>7 and not ready(h),15)
            result['first_results_ms']=(CLOCK()-t)/1e6
            eventually(lambda: ready(h),15)
            result['full_catalog_ms']=(CLOCK()-t)/1e6
            result['apps']=count()
            n=count()
            for label in ['Pinned','Packaged','Shortcuts','All apps']:
                key(con.VK_F6)
                eventually(lambda: view_name(h).endswith(label))
                time.sleep(.025)
                result[label.lower()]=count()
            assert result['pinned']==0 and result['all apps']==n
            assert result['packaged']+result['shortcuts']==n
            assert not any(c.name()=='Rattle Desktop.exe' for c in process.children())
            before=resources()
            latencies=[]
            for _ in range(100):
                t=CLOCK()
                query('qZ76 no-match-1794')
                wait_count(0)
                query('')
                wait_count(n)
                latencies.append((CLOCK()-t)/1e6)
            result['filter_clear_100_ms']={'median':stats.median(latencies),'p95':sorted(latencies)[94],'max':max(latencies)}
            result['before']=before
            result['after']=resources()
            for k in ['handles','gdi','threads']:
                assert result['after'][k] <= before[k]+2, k
            def cpu():
                usage=process.cpu_times()
                return usage.system+usage.user
            time.sleep(.2)
            t=CLOCK()
            start=cpu()
            time.sleep(3)
            result['idle_cpu_ms']=(cpu()-start)*1e3
            result['idle_interval_ms']=(CLOCK()-t)/1e6
            section(0)
            eventually(lambda: 0<count()<n)
            result['windows_after']=count()
        handle.Close()
        gui.PostMessage(h,con.WM_CLOSE,0,0)
        assert p.wait(5)==0
        return result
    finally:
        if p.poll() is None:
            if h: gui.PostMessage(h,con.WM_CLOSE,0,0)
            try: p.wait(3)
            except subprocess.TimeoutExpired: p.kill(); p.wait()

def check_windows():
    # Only the disposable desktop created by isolated.py can reach this branch.
    assert args.isolated and args.isolated.startswith("RattleTest_")
    import win32api
    title="Rattle temporary window 8576"
    style=con.WS_OVERLAPPEDWINDOW|con.WS_VISIBLE
    fixture=gui.CreateWindowEx(con.WS_EX_APPWINDOW,"STATIC",title,style,10,10,340,190,0,0,0,None)
    proc=subprocess.Popen([EXE],cwd=EXE.parent,creationflags=subprocess.CREATE_NO_WINDOW)
    h=None
    others=[]
    def pump(test):
        gui.PumpWaitingMessages()
        return test()
    try:
        h=eventually(lambda: window(proc))
        eventually(lambda: gui.IsWindowVisible(h))
        search=gui.GetDlgItem(h,20)
        box=gui.GetDlgItem(h,21)
        def count(): return gui.SendMessage(box,con.LB_GETCOUNT,0,0)
        def find():
            gui.SendMessage(search,con.WM_SETTEXT,0,title)
            gui.PostMessage(h,con.WM_NULL,0,0)
            eventually(lambda: count()==1)
        find()
        gui.SetWindowText(fixture,"No longer matches")
        eventually(lambda: pump(lambda: count()==0))
        gui.SetWindowText(fixture,title)
        eventually(lambda: pump(lambda: count()==1))
        gui.ShowWindow(fixture,con.SW_MINIMIZE)
        eventually(lambda: gui.IsIconic(fixture))
        gui.PostMessage(search,con.WM_KEYDOWN,con.VK_RETURN,1)
        eventually(lambda: pump(lambda: not gui.IsIconic(fixture)))
        result=dict(name_change=True,restore=True,foreground=gui.GetForegroundWindow()==fixture)
        gui.ShowWindow(h,con.SW_RESTORE)
        gui.DestroyWindow(fixture)
        fixture=0
        eventually(lambda: pump(lambda: count()==0))
        result['removed']=True
        # One distinct synthetic window per monitor, all on this private desktop.
        monitors=win32api.EnumDisplayMonitors()
        for i,(monitor,_,rect) in enumerate(monitors):
            x,y,right,bottom=rect
            other=gui.CreateWindowEx(con.WS_EX_APPWINDOW,"STATIC",f"Rattle display fixture 9541 number{i}",
                    style,x+20,y+20,340,190,0,0,0,None)
            others.append(other)
        def scope_count(n):
            eventually(lambda:pump(lambda: count()==n))
        def query_scope(s):
            gui.SendMessage(search,con.WM_SETTEXT,0,s)
            gui.PostMessage(h,con.WM_NULL,0,0)
        def matches_monitor(i):
            if count()!=1: return False
            title_buffer=ct.create_unicode_buffer(512)
            gui.SendMessage(box,con.LB_GETTEXT,0,title_buffer)
            return title_buffer.value==f"Rattle display fixture 9541 number{i}"
        query_scope('9541')
        gui.PostMessage(search,con.WM_KEYDOWN,con.VK_F5,1)
        scope_count(len(monitors))
        gui.PostMessage(search,con.WM_KEYDOWN,con.VK_F6,1)
        scope_count(1)
        for i,(monitor,_,rect) in enumerate(monitors):
            x,y,right,bottom=rect
            # Move only this app under test on the non-input desktop.
            gui.SetWindowPos(h,0,x+12,y+12,min(980,right-x-24),min(780,bottom-y-24),
                             con.SWP_NOACTIVATE|con.SWP_NOZORDER)
            eventually(lambda:pump(lambda:matches_monitor(i)))
            device=win32api.GetMonitorInfo(monitor)['Device']
            number=device.split("DISPLAY")[-1]
            query_scope(f"9541 number{i} display {number}" if number.isdigit() else f"9541 number{i}")
            eventually(lambda:pump(lambda:matches_monitor(i)))
            if len(monitors)>1:
                query_scope(f"9541 number{(i+1)%len(monitors)}")
                scope_count(0)
            query_scope("9541")
            scope_count(1)
        gui.PostMessage(search,con.WM_KEYDOWN,con.VK_F6,1)
        scope_count(len(monitors))
        result['isolated_displays']=len(monitors)
        return result
    finally:
        for other in others: gui.DestroyWindow(other)
        if fixture: gui.DestroyWindow(fixture)
        if h: gui.PostMessage(h,con.WM_CLOSE,0,0)
        try: proc.wait(3)
        except subprocess.TimeoutExpired: proc.kill();proc.wait()

if __name__=='__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('--sample-only',action='store_true')
    parser.add_argument('--isolated')
    args=parser.parse_args()
    if args.isolated:
        import sys
        sys.stderr=open(OUT/'isolated.log','w',encoding='utf-8')
        sys.stdout=sys.stderr
        args.sample_only=True
    if args.isolated:
        import shutil,tempfile
        with tempfile.TemporaryDirectory(dir=ROOT/'build',prefix='fixture-') as d:
            for f in (EXE.name,'desktop_host.dll','folder_backend.exe'):
                shutil.copyfile(EXE.parent/f,Path(d)/f)
            EXE=Path(d)/EXE.name
            (Path(d)/'sample-pins.fixture').touch()
            directory=Path(d)/'sample-files'
            directory.mkdir()
            sub=directory/'000 Музика'
            sub.mkdir()
            for i in range(69): (directory/f'File-{i}.txt').write_bytes(b'check')
            for i in range(3): (sub/f'нота {i}.txt').write_bytes(b'check')
            result={'sample':exercise(True)}
            result['disposable_window']=check_windows()
    else:
        result={'sample':exercise(True)}
    if not args.sample_only: result['probe']=exercise(False)
    import hashlib
    result['inputs_sha256']={name:hashlib.sha256((ROOT/'build'/name).read_bytes()).hexdigest()
                             for name in ['Rattle Desktop.exe','desktop_host.dll','folder_backend.exe']}
    print(json.dumps(result,indent=2))
    (OUT/('sample.json' if args.sample_only else 'smoke.json')).write_text(json.dumps(result,indent=2)+'\n')
