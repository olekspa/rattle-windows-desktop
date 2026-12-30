"""Exercise a fully shown window on a private, non-input Win32 desktop."""
import subprocess, sys, uuid, win32service, win32process, win32event, win32api
from pathlib import Path
root=Path(__file__).resolve().parents[1]
def run(script, *args, timeout=30000):
    name='RattleTest_'+uuid.uuid4().hex
    desk=win32service.CreateDesktop(name,0,0x01ff,None)
    try:
        start=win32process.STARTUPINFO()
        start.lpDesktop=name
        cmd=subprocess.list2cmdline([sys.executable,'-B',str(root/'tests'/script),'--isolated',name,*args])
        proc,thread,_,_=win32process.CreateProcess(sys.executable,cmd,None,None,False,0,None,str(root),start)
        try:
            if win32event.WaitForSingleObject(proc,timeout)!=win32event.WAIT_OBJECT_0:
                win32api.TerminateProcess(proc,1)
                raise TimeoutError(script)
            return win32process.GetExitCodeProcess(proc)
        finally:
            thread.Close()
            proc.Close()
    finally:
        desk.CloseDesktop()

if __name__=='__main__':
    sys.exit(run('smoke.py'))
