"""Private pin fixtures and read-only comparison with Windows Get-StartApps.
Neither application names nor Windows IDs are printed or saved in reports.
"""
from pathlib import Path
import hashlib, json, tempfile, shutil, subprocess as sp, time
from contextlib import contextmanager
import psutil
import win32gui as gui, win32con as con
from smoke import ROOT, EXE, OUT, eventually, window, ready, item, view_name, user

def runtime_hashes():
    return {name:hashlib.sha256((EXE.parent/name).read_bytes()).hexdigest()
            for name in [EXE.name,'desktop_host.dll','folder_backend.exe']}

def compare_ids():
    sp.run(['cmd.exe','/d','/c',r'tests\check_apps.cmd'],cwd=ROOT,check=True)
    cmd = """$ErrorActionPreference='Stop'
[Console]::OutputEncoding=[Text.UTF8Encoding]::new($false)
$ids=@(Get-StartApps | ForEach-Object { $_.AppID } | Where-Object { $_ -match '!' })
ConvertTo-Json -InputObject $ids -Compress"""
    ids = set(json.loads(sp.check_output(['powershell.exe','-NoProfile','-NonInteractive','-Command',cmd],
                                         creationflags=sp.CREATE_NO_WINDOW).decode('utf8')))
    assert ids and all('\x00' not in x for x in ids)
    with tempfile.TemporaryDirectory(prefix='shell-identity-',dir=ROOT/'build') as d:
        data=('\x00'.join(sorted(ids))+'\x00').encode('utf-16le')
        p=sp.run([ROOT/'build/check_apps.exe'],input=data,stdout=sp.PIPE,cwd=d,timeout=25,check=True)
        return json.loads(p.stdout)

class Workspace:
    def __init__(self, directory, mode):
        self.exe=directory/EXE.name
        self.proc=sp.Popen([self.exe,mode],cwd=directory,creationflags=sp.CREATE_NO_WINDOW)
        self.h=0
    def start(self):
        self.h=eventually(lambda:window(self.proc))
        assert not gui.IsWindowVisible(self.h)
        # The frame exists before its children. Native GetDlgItem returns
        # NULL while they are being created, allowing the bounded retry.
        self.edit=eventually(lambda:user.GetDlgItem(self.h,20))
        self.box=eventually(lambda:user.GetDlgItem(self.h,21))
        eventually(lambda:self.count()>0)
    def key(self,k):
        gui.PostMessage(self.edit,con.WM_KEYDOWN,k,1)
    def section(self,idx):
        gui.PostMessage(self.h,con.WM_COMMAND,10+idx,gui.GetDlgItem(self.h,10+idx))
    def count(self):
        return gui.SendMessage(self.box,con.LB_GETCOUNT,0,0)
    def selected_label(self):
        pos=gui.SendMessage(self.box,con.LB_GETCURSEL,0,0)
        return item(self.box,pos) if pos>=0 else ''
    def wait(self,n):
        eventually(lambda:self.count()==n)
    def sample_apps(self):
        self.section(1)
        eventually(lambda:view_name(self.h).endswith('All apps') and self.count()==8)
        self.check_no_focus()
    def check_no_focus(self):
        import ctypes as ct
        import win32process
        class GuiInfo(ct.Structure):
            _fields_=[("size",ct.c_uint32),("flags",ct.c_uint32),("active",ct.c_void_p),
                      ("focus",ct.c_void_p),("other",ct.c_void_p*4),("caret",ct.c_int32*4)]
        data=GuiInfo()
        data.size=ct.sizeof(data)
        tid=win32process.GetWindowThreadProcessId(self.h)[0]
        assert user.GetGUIThreadInfo(tid,ct.byref(data))
        assert not data.active and not data.focus, "A hidden preview took keyboard focus"
    def child(self):
        for c in psutil.Process(self.proc.pid).children():
            try:
                if (Path(c.exe()).resolve()==self.exe.resolve() and
                    c.ppid()==self.proc.pid and c.cmdline()[1:2]==['--app-discovery']):
                    return c
            except (psutil.NoSuchProcess,psutil.AccessDenied):
                pass
    def close(self):
        if self.proc.poll() is not None: return
        if self.h: gui.PostMessage(self.h,con.WM_CLOSE,0,0)
        try: assert self.proc.wait(4)==0
        except sp.TimeoutExpired:
            self.proc.kill()
            self.proc.wait()
            raise

@contextmanager
def workspace(folder,mode='--sample'):
    app=Workspace(folder,mode)
    try:
        app.start()
        yield app
    finally:
        app.close()

def test_pins(d):
    (d/'sample-pins.fixture').touch()
    file=d/'pins-v1.bin'
    with workspace(d) as a:
        a.sample_apps()
        a.key(con.VK_DOWN)
        eventually(lambda:a.selected_label()=='Designer')
        a.key(con.VK_F7)
        eventually(lambda:file.is_file() and item(a.box,0)=='Designer')
        assert file.stat().st_size==528
    with workspace(d) as a, workspace(d) as b:
        a.sample_apps()
        b.sample_apps()
        assert item(a.box,0)==item(b.box,0)=='Designer'
        a.key(con.VK_F6)
        a.wait(1)
        assert a.selected_label()=='Designer'
        b.key(con.VK_DOWN)
        eventually(lambda:b.selected_label()=='Notepad')
        b.key(con.VK_F7)
        eventually(lambda:file.stat().st_size==1048)
        # This second writer saw the first snapshot. Its unpin must preserve
        # the other instance's independent selection.
        a.key(con.VK_F7)
        eventually(lambda:file.stat().st_size==528 and a.selected_label()=='Notepad')
    with workspace(d) as a:
        a.sample_apps()
        a.key(con.VK_F6)
        a.wait(1)
        assert a.selected_label()=='Notepad'
        a.key(con.VK_F7)
        a.wait(0)
        assert file.stat().st_size==8
    damaged=b'RDP1'+bytes([1,0,0,0])+b'partial'
    file.write_bytes(damaged)
    with workspace(d) as a:
        a.sample_apps()
        a.key(con.VK_F7)
        a.key(con.VK_F6)
        a.wait(0)
        assert file.read_bytes()==damaged
    assert not list(d.glob('*.tmp')) and not list(d.glob('*.lock'))
    return dict(restart=True,second_writer_preserved=True,unpin=True,damaged_file_unchanged=True)

def test_discovery(d):
    # Pause only our known, private, non-activating catalog child. The job
    # object owned by the test process closes it on deadline or parent exit.
    with workspace(d,'--probe') as a:
        a.section(1)
        child=eventually(a.child)
        child.suspend()
        eventually(lambda:a.count()>8 and not ready(a.h))
        a.check_no_focus()
        shortcuts=a.count()
        a.key(con.VK_DOWN)
        eventually(lambda:gui.SendMessage(a.box,con.LB_GETCURSEL,0,0)==1)
        selected=a.selected_label()
        child.resume()
        eventually(lambda:ready(a.h),15)
        eventually(lambda:a.selected_label()==selected)
        full=a.count()
        assert full>=shortcuts and not child.is_running()
        a.key(con.VK_F5)
        child=eventually(a.child)
        child.suspend()
        assert a.count()==full
        a.section(2)
        eventually(lambda:0<a.count()<=7)
        a.section(1)
        eventually(lambda:a.count()==full)
        start=time.monotonic()
        a.close()
        eventually(lambda:not child.is_running(),2)
        elapsed=round(1000*(time.monotonic()-start),1)
        assert elapsed<1000
    with workspace(d,'--probe') as a:
        a.section(1)
        child=eventually(a.child)
        child.suspend()
        eventually(lambda:a.count()==shortcuts and not ready(a.h))
        start=time.monotonic()
        eventually(lambda:ready(a.h) and not child.is_running(),14)
        timeout=round(time.monotonic()-start,2)
        assert 8<timeout<14 and a.count()==shortcuts
        a.key(con.VK_F5)
        eventually(lambda:not ready(a.h))
        eventually(lambda:ready(a.h) and a.count()==full,15)
        # A crashed refresh must not wipe a usable, complete catalog.
        a.key(con.VK_F5)
        child=eventually(a.child)
        child.suspend()
        eventually(lambda:not ready(a.h))
        child.kill()
        eventually(lambda:ready(a.h) and not child.is_running(),5)
        assert a.count()==full, (a.count(),full)
        a.key(con.VK_F5)
        eventually(lambda:not ready(a.h))
        eventually(lambda:ready(a.h) and a.count()==full,15)
    return dict(shortcuts=shortcuts,complete=full,selection_preserved=True,
                quit_with_stalled_child_ms=elapsed,timeout_s=timeout,
                fallback_rows=shortcuts,refresh_recovered=True,failed_refresh_retained_snapshot=True)

if __name__=='__main__':
    report=dict(inputs_sha256=runtime_hashes(),reference=compare_ids())
    with tempfile.TemporaryDirectory(prefix='launcher-',dir=ROOT/'build') as tmp:
        folder=Path(tmp)
        for name in report['inputs_sha256']:
            shutil.copyfile(EXE.parent/name,folder/name)
            assert hashlib.sha256((folder/name).read_bytes()).hexdigest()==report['inputs_sha256'][name]
        report['pins']=test_pins(folder)
        report['discovery']=test_discovery(folder)
    print(json.dumps(report,indent=2))
    (OUT/'launcher.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf8')
