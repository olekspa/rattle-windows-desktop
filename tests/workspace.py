"""Native UI integration on a temporary non-input desktop. No global input."""
import ctypes as ct
from pathlib import Path
import json, shutil, subprocess as sp, sys, tempfile, time, uuid
import win32api as api, win32con as c, win32gui as gui, win32service, win32process, win32event
import psutil, win32job
from smoke import ROOT, EXE, OUT, user, item, capture, window, eventually
from launcher import runtime_hashes

def run_isolated():
    name='RattleTest_'+uuid.uuid4().hex
    desk=win32service.CreateDesktop(name,0,0x01ff,None)
    start=win32process.STARTUPINFO()
    start.lpDesktop=name
    cmd=sp.list2cmdline([sys.executable,'-B',str(Path(__file__).resolve()),name])
    p,t,_,_=win32process.CreateProcess(sys.executable,cmd,None,None,False,0,None,str(ROOT),start)
    try:
        if win32event.WaitForSingleObject(p,60000)!=win32event.WAIT_OBJECT_0:
            win32process.TerminateProcess(p,1)
            raise TimeoutError('Timed out on private desktop (inspect results/workspace.log)')
        log=(OUT/'workspace.log').read_text(encoding='utf8')
        print(log)
        if win32process.GetExitCodeProcess(p): raise SystemExit(1)
    finally:
        t.Close()
        p.Close()
        desk.CloseDesktop()

def make_link(folder,name,token):
    import pythoncom
    from win32com.shell import shell
    path=folder/'Shortcuts'/name
    link=pythoncom.CoCreateInstance(shell.CLSID_ShellLink,None,pythoncom.CLSCTX_INPROC_SERVER,shell.IID_IShellLink)
    target=Path(sys.executable).with_name('pythonw.exe')
    assert target.is_file()
    link.SetPath(str(target))
    link.SetWorkingDirectory(str(folder/'Fixture files'))
    link.SetArguments(sp.list2cmdline(['-I','-B',str(folder/'receipt.py'),token]))
    link.QueryInterface(pythoncom.IID_IPersistFile).Save(str(path),0)
    return path

def wait(condition,timeout=5):
    def check():
        gui.PumpWaitingMessages()
        return condition()
    try: return eventually(check,timeout)
    except AssertionError: raise AssertionError('UI timeout at line '+str(condition.__code__.co_firstlineno)) from None

def settle(seconds=.22):
    end=time.monotonic()+seconds
    wait(lambda:time.monotonic()>end,seconds+1)

def display(h):
    return int(api.MonitorFromWindow(h,c.MONITOR_DEFAULTTONEAREST))

def rects():
    return {int(h):api.GetMonitorInfo(h)['Work'] for h,_,_ in api.EnumDisplayMonitors()}

def caption(h):
    title=ct.create_unicode_buffer(512)
    gui.SendMessage(h,c.WM_GETTEXT,512,title)
    return title.value

def names(h):
    controls=[user.GetDlgItem(h,105+i) for i in range(8)]
    return [caption(control) for control in controls if control and gui.IsWindowVisible(control)]

def click(h,ctrl):
    btn=gui.GetDlgItem(h,ctrl)
    assert gui.IsWindowVisible(btn) and gui.IsWindowEnabled(btn)
    gui.PostMessage(btn,c.BM_CLICK,0,0)

def run_private(folder):
    family=win32job.CreateJobObject(None,'')
    process=sp.Popen([folder/EXE.name,'--portable'],cwd=folder,creationflags=sp.CREATE_NO_WINDOW)
    frame=None
    fixtures=[]
    def bars():
        result={}
        def enum(h,arg):
            if win32process.GetWindowThreadProcessId(h)[1]==process.pid and gui.GetClassName(h)=='RattleDisplayBar':
                if gui.IsWindowVisible(h):
                    assert display(h) not in result
                    result[display(h)]=h
            return True
        gui.EnumWindows(enum,None)
        return result
    def key(k):
        gui.PostMessage(edit,c.WM_KEYDOWN,k,1)
    def query(q):
        gui.SendMessage(edit,c.WM_SETTEXT,0,q)
        gui.PostMessage(frame,c.WM_NULL,0,0)
    def fixture(m,title):
        x,y,_,_=monitors[m]
        h=gui.CreateWindowEx(c.WS_EX_APPWINDOW,'STATIC',title,c.WS_OVERLAPPEDWINDOW|c.WS_VISIBLE,
                             x+30,y+40,370,180,0,0,0,None)
        fixtures.append(h)
        return h
    try:
        # Observe only the private test process family. No kill-on-close or
        # teardown policy here. The product's own jobs must stop the helpers.
        win32job.AssignProcessToJobObject(family,int(process._handle))
        frame=wait(lambda:window(process))
        wait(lambda:gui.IsWindowVisible(frame))
        edit=gui.GetDlgItem(frame,20)
        box=gui.GetDlgItem(frame,21)
        def count(): return gui.SendMessage(box,c.LB_GETCOUNT,0,0)
        result=dict(inputs_sha256=runtime_hashes())
        proc=psutil.Process(process.pid)
        def own_launcher():
            for pid in win32job.QueryInformationJobObject(family,win32job.JobObjectBasicProcessIdList):
                if pid==process.pid: continue
                try:
                    child=psutil.Process(pid)
                    if (child.ppid()==process.pid and Path(child.exe()).resolve()==(folder/EXE.name).resolve() and
                        child.cmdline()[1:2]==['--app-launch']):
                        return child
                except (psutil.NoSuchProcess,psutil.AccessDenied): pass
        def pause_launcher(timeout=5):
            # A missing link can finish before the regular 3 ms UI poll.
            # Keep the same child identity checks and require a live suspension.
            deadline = time.monotonic()+timeout
            while time.monotonic()<deadline:
                gui.PumpWaitingMessages()
                child = own_launcher()
                if child:
                    try:
                        child.suspend()
                    except (psutil.NoSuchProcess,psutil.AccessDenied):
                        if child.is_running(): raise
                        continue
                    if child.is_running(): return child
                time.sleep(0)
            if timeout>=5: raise AssertionError('Failed to suspend the private launch helper')
            return None
        def measurement():
            return dict(handles=proc.num_handles(),private=proc.memory_info().private,threads=proc.num_threads())
        monitors=rects()
        order=sorted(monitors,key=lambda m:monitors[m][:2])
        assert len(order)>=2,'Multimonitor acceptance needs two or more displays'
        titles=['Project notes','Studio session','Weekly schedule'] + ['Monitor '+str(n) for n in range(3,len(order))]
        main=[fixture(m,titles[i]) for i,m in enumerate(order)]
        query('Project notes')
        wait(lambda:count()==1)
        key(c.VK_F2)
        wait(lambda:gui.IsIconic(main[0]))
        key(c.VK_F2)
        wait(lambda:not gui.IsIconic(main[0]))
        result['minimize_restore']=True
        key(c.VK_F4)
        wait(lambda:gui.GetWindowPlacement(main[0])[1]==c.SW_SHOWMAXIMIZED)
        key(c.VK_F4)
        wait(lambda:gui.GetWindowPlacement(main[0])[1]==c.SW_SHOWNORMAL)
        result['maximize_restore']=True
        original=gui.GetWindowRect(main[0])
        x,y,r,b=monitors[order[0]]
        mid=x+(r-x)//2
        for button,expected in [(61,(x,y,mid,b)), (62,(mid,y,r,b))]:
            click(frame,button)
            wait(lambda:gui.GetWindowRect(main[0])==expected)
        result['tile_both_halves']=True
        gui.MoveWindow(main[0],original[0],original[1],370,180,True)
        # Use the centre of each monitor in the miniature, including layouts
        # where the desktop origin lies on the right or below the first panel.
        _,_,w,h=gui.GetClientRect(frame)
        dpi=user.GetDpiForWindow(frame)
        def px(n):return (n*dpi+48)//96
        bounds={int(m):api.GetMonitorInfo(m)['Monitor'] for m,_,_ in api.EnumDisplayMonitors()}
        left,top,right,bottom=[op(b[i] for b in bounds.values()) for i,op in enumerate((min,min,max,max))]
        pane=min(px(322),max(px(266),(w-px(184 if w>=px(930) else 58))*30//100))
        width=pane-2*px(17)
        y=px(62)+px(14)+px(36)
        floor=h-px(62)
        y+=min(width*2//3,max(px(68),floor-y-px(144)))+px(10)+px(23)+px(32)+px(9)
        if gui.IsWindowVisible(gui.GetDlgItem(frame,78)) and y+px(112)<floor:
            scale=min(width/(right-left),(min(floor,y+px(180))-y-px(35)-px(27))/(bottom-top))
            for target_display in (order[-1],order[0]):
                settle(.15)
                a,b,z,q=bounds[target_display]
                tx=w-pane+px(17)+round(((a+z)/2-left)*scale)
                ty=y+px(35)+px(27)+round(((b+q)/2-top)*scale)
                gui.PostMessage(frame,c.WM_LBUTTONDOWN,c.MK_LBUTTON,tx|(ty<<16))
                gui.PostMessage(frame,c.WM_LBUTTONUP,0,tx|(ty<<16))
                wait(lambda:display(main[0])==target_display)
            result['monitor_map_roundtrip']=True
        key(c.VK_F10)
        wait(lambda:set(bars())==set(monitors))
        surfaces=bars()
        for i,m in enumerate(order):
            h=surfaces[m]
            wait(lambda:names(h)==[titles[i]])
            l,t,r,b=gui.GetWindowRect(h)
            a,y,z,q=monitors[m]
            assert a<=l<r<=z and y<=t<b<=q
            assert gui.GetWindowLong(h,c.GWL_EXSTYLE)&0x08000000
        def floating_previews():
            windows=[]
            def check(h,unused):
                if (win32process.GetWindowThreadProcessId(h)[1]==process.pid and
                        gui.GetClassName(h).lower()=='static' and gui.IsWindowVisible(h)):
                    windows.append(h)
                return True
            gui.EnumWindows(check,None)
            return windows
        button=gui.GetDlgItem(surfaces[order[0]],105)
        gui.SendMessage(button,0x02A1,0,0) # WM_MOUSEHOVER
        settle(.1)
        floating=floating_previews()
        result['taskbar_hover_popup']=bool(floating)
        if floating:
            assert len(floating)==1 and gui.GetWindowLong(floating[0],c.GWL_EXSTYLE)&0x08000000
        gui.SendMessage(button,0x02A3,0,0) # WM_MOUSELEAVE
        wait(lambda:not floating_previews())
        result['monitors']=len(order)
        result['inside_work_areas']=True
        result['scoped_tasks']=True
        result['three_bars']=measurement()
        key(c.VK_F3)
        wait(lambda:display(main[0])==order[1])
        wait(lambda:not names(surfaces[order[0]]) and set(names(surfaces[order[1]]))==set(titles[:2]))
        assert count()==1 and caption(edit)=='Project notes'
        result['move_and_regroup']=True
        gui.SetWindowText(main[0],'Research workspace')
        wait(lambda:'Research workspace' in names(surfaces[order[1]]))
        wait(lambda:count()==0)
        query('')
        wait(lambda:count()==len(monitors))
        gui.ShowWindow(main[0],c.SW_MINIMIZE)
        wait(lambda:gui.IsIconic(main[0]))
        target=surfaces[order[1]]
        click(target,105+names(target).index('Research workspace'))
        wait(lambda:not gui.IsIconic(main[0]))
        result['task_button_restored']=True
        result['foreground_observed']=gui.GetForegroundWindow()==main[0]
        query('unrelated window filter')
        wait(lambda:count()==0)
        gui.ShowWindow(frame,c.SW_MINIMIZE)
        wait(lambda:gui.IsIconic(frame))
        extra=[fixture(order[1],f'Board {i+1:02d}') for i in range(10)]
        wait(lambda:gui.IsWindowEnabled(gui.GetDlgItem(target,103)))
        settle()
        initial=names(target)
        assert 1<=len(initial)<=8
        assert all(t in {'Studio session','Research workspace'} or t.startswith('Board ') for t in initial)
        capture(target,'display-bar')
        for i in range(3):
            gui.PostMessage(target,c.WM_MOUSEWHEEL,(-30 & 0xffff)<<16,0)
        settle()
        assert names(target)==initial
        gui.PostMessage(target,c.WM_MOUSEWHEEL,(-30 & 0xffff)<<16,0)
        wait(lambda:names(target)!=initial)
        assert not set(names(target)).intersection(initial)
        click(target,102)
        wait(lambda:names(target)==initial)
        click(target,103)
        wait(lambda:names(target)!=initial)
        for h in extra:
            gui.DestroyWindow(h)
            fixtures.remove(h)
        wait(lambda:set(names(target))=={'Research workspace','Studio session'})
        result['page_clamped_after_close']=True
        result['fractional_wheel']=True
        assert gui.IsIconic(frame)
        click(target,100)
        wait(lambda:not gui.IsIconic(frame) and display(frame)==order[1])
        wait(lambda:not caption(edit))
        result['fresh_taskbar_search']=True
        wait(lambda:count()==2 and item(box,0)=='Launch sample')
        assert not (folder/'receipt.txt').exists()
        # An entry can disappear after the scan. Dispatch must recheck it.
        old=folder/'Shortcuts'/'Missing sample.lnk'
        old.rename(old.with_suffix('.moved'))
        key(c.VK_DOWN)
        wait(lambda:gui.SendMessage(box,c.LB_GETCURSEL,0,0)==1)
        key(c.VK_RETURN)
        settle(.38)
        assert not gui.IsIconic(frame) and not (folder/'receipt.txt').exists()
        key(c.VK_F5)
        wait(lambda:count()==1 and item(box,0)=='Launch sample')
        result['missing_shortcut_rejected']=True
        # A refresh may replace the only item without changing the item count.
        original=folder/'Shortcuts'/'Launch sample.lnk'
        renamed=folder/'Shortcuts'/'Renamed sample.lnk'
        original.rename(renamed)
        key(c.VK_F5)
        wait(lambda:count()==1 and item(box,0)=='Renamed sample')
        query('Launch sample')
        wait(lambda:count()==0)
        query('Renamed')
        wait(lambda:count()==1 and item(box,0)=='Renamed sample')
        renamed.rename(original)
        key(c.VK_F5)
        wait(lambda:count()==0)
        query('')
        wait(lambda:count()==1 and item(box,0)=='Launch sample')
        result['same_size_refresh_reindexed']=True
        result['before_first_valid_launch']=measurement()
        # Only suspend our private launch copy. A new search must still work
        # and a late completion must never minimize a different view.
        key(c.VK_RETURN)
        helper=pause_launcher()
        try:
            query('no-match-4421')
            wait(lambda:count()==0)
            click(surfaces[order[0]],101)
            wait(lambda:display(frame)==order[0] and count()==len(monitors))
        finally:
            if helper.is_running(): helper.resume()
        wait(lambda:not helper.is_running())
        wait(lambda:(folder/'survived.txt').exists())
        assert not gui.IsIconic(frame)
        assert (folder/'receipt.txt').read_text(encoding='utf8').splitlines()==['document one • Звіт']
        result['responsive_during_stalled_launch']=True
        result['late_completion_kept_new_view']=True
        result['after_first_valid_launch']=measurement()
        (folder/'receipt.txt').unlink()
        (folder/'survived.txt').unlink()
        click(target,100)
        wait(lambda:display(frame)==order[1] and count()==1 and item(box,0)=='Launch sample')
        click(frame,76)
        wait(lambda:caption(gui.GetDlgItem(frame,36))=='Recent' and count()==1 and item(box,0)=='Launch sample')
        click(frame,76)
        wait(lambda:caption(gui.GetDlgItem(frame,36)).endswith('All apps') and count()==1)
        result['recent_successful_launch']=True
        result['before_launch']=measurement()
        key(c.VK_RETURN)
        key(c.VK_RETURN)
        gui.PostMessage(edit,c.WM_KEYDOWN,c.VK_RETURN,1 | (1<<30))
        wait(lambda:(folder/'receipt.txt').exists(),10)
        wait(lambda:gui.IsIconic(frame))
        wait(lambda:(folder/'survived.txt').exists(),5)
        assert not any(p.name()==EXE.name for p in proc.children())
        result['launched_app_outlived_helper']=True
        assert (folder/'receipt.txt').read_text(encoding='utf8').splitlines()==['document one • Звіт']
        result['real_shortcut_launch']=True
        result['arguments_and_working_directory']=True
        result['repeat_suppressed']=True
        result['after_launch']=measurement()
        click(surfaces[order[0]],101)
        wait(lambda:display(frame)==order[0] and not gui.IsIconic(frame) and count()==len(monitors))
        result['workspace_follows_bar']=True
        gui.PostMessage(frame,c.WM_DISPLAYCHANGE,32,0)
        wait(lambda:set(bars())==set(monitors) and all(h not in surfaces.values() for h in bars().values()))
        surfaces=bars()
        target=surfaces[order[1]]
        wait(lambda:set(names(target))=={'Research workspace','Studio session'})
        result['simulated_display_change']=True
        click(target,104)
        wait(lambda:not bars())
        settle()
        def resources():
            return [proc.num_handles(),user.GetGuiResources(int(handle),0),user.GetGuiResources(int(handle),1)]
        handle=api.OpenProcess(0x0400,False,process.pid)
        try:
            before=resources()
            for i in range(10):
                click(frame,38)
                wait(lambda:set(bars())==set(monitors))
                key(c.VK_F10)
                wait(lambda:not bars())
            settle()
            after=resources()
            assert all(y<=x+2 for x,y in zip(before,after)),(before,after)
            result['ten_toggle_cycles']={'handles_gdi_user_before':before,'after':after}
        finally: handle.Close()
        assert monitors==rects()
        result['work_areas_unchanged']=True
        key(c.VK_F10)
        wait(lambda:set(bars())==set(monitors))
        settle(.45)
        result['bars_settled']=measurement()
        cpu_start=sum(proc.cpu_times()[:2])
        settle(3)
        result['three_bars_idle_3s_cpu_ms']=round(1000*(sum(proc.cpu_times()[:2])-cpu_start),2)
        click(bars()[order[0]],100)
        wait(lambda:count()==1 and item(box,0)=='Launch sample')
        # Remove the only shortcut so even an unexpectedly quick helper can
        # never start anything while testing shutdown.
        (folder/'Shortcuts'/'Launch sample.lnk').rename(folder/'removed.lnk')
        # Windows may finish checking a missing shortcut between identifying
        # the child and suspending it. Retry only this inert missing-link case.
        for attempt in range(5):
            key(c.VK_RETURN)
            helper=pause_launcher(timeout=.75)
            if helper is not None: break
        assert helper is not None and helper.is_running()
        result['shutdown_fixture_attempts']=attempt+1
        started=time.monotonic()
        gui.PostMessage(frame,c.WM_CLOSE,0,0)
        assert process.wait(4)==0
        wait(lambda:not helper.is_running(),2)
        result['quit_with_blocked_launch_ms']=round(1000*(time.monotonic()-started),1)
        assert result['quit_with_blocked_launch_ms']<1000
        assert not bars()
        result['clean_exit']=True
        return result
    finally:
        if process.poll() is None:
            if frame: gui.PostMessage(frame,c.WM_CLOSE,0,0)
            try: process.wait(3)
            except sp.TimeoutExpired: process.kill();process.wait()
        for h in fixtures:
            if gui.IsWindow(h): gui.DestroyWindow(h)
        family.Close()

def private_main():
    d=win32service.GetThreadDesktop(api.GetCurrentThreadId())
    name=ct.create_unicode_buffer(128)
    assert user.GetUserObjectInformationW(ct.c_void_p(int(d)),2,name,ct.sizeof(name),None)
    assert name.value.startswith('RattleTest_') and name.value==sys.argv[1]
    with tempfile.TemporaryDirectory(prefix='taskbar-',dir=ROOT/'build') as tmp:
        folder=Path(tmp)
        for f in runtime_hashes(): shutil.copyfile(EXE.parent/f,folder/f)
        (folder/'Shortcuts').mkdir()
        (folder/'Fixture files').mkdir()
        (folder/'receipt.py').write_text("""from pathlib import Path
import sys
root=Path(__file__).resolve().parent
assert Path.cwd()==root/'Fixture files'
with (root/'receipt.txt').open('a',encoding='utf8') as f:
    print(sys.argv[1],file=f)
import time
time.sleep(.85)
(root/'survived.txt').touch()
""",encoding='utf8')
        make_link(folder,'Launch sample.lnk','document one • Звіт')
        make_link(folder,'Missing sample.lnk','incorrect')
        result=run_private(folder)
        print(json.dumps(result,indent=2))
        (OUT/'workspace.json').write_text(json.dumps(result,indent=2)+'\n',encoding='utf8')

if __name__=='__main__':
    if len(sys.argv)==1: run_isolated()
    else:
        sys.stderr=open(OUT/'workspace.log','w',encoding='utf8')
        sys.stdout=sys.stderr
        private_main()
