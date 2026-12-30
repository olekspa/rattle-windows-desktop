"""Exercise only the synthetic workspace or read-only probe, tracing timeouts."""
import sys, time, ctypes as ct
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parent/'stress'))
import stress_runner as t
import win32con as con, win32gui as gui, psutil
t.WORK.mkdir(exist_ok=True,parents=True)
def one(mode, i):
    a=t.SandboxApp(f'repeat_{i}',file_count=82)
    j=0
    try:
        a.start()
        if mode=='pages':
            a.open_folders_tab()
            for j in range(12):
                a.key(con.VK_RETURN)
                t.eventually(lambda:a.count()==64,2)
                a.key(con.VK_ESCAPE)
                t.eventually(lambda:a.count()==4,2)
        elif mode=='query':
            for j in range(250):
                a.query('missing')
                t.eventually(lambda:a.count()==0,2)
                a.query('')
                t.eventually(lambda:a.count()==8,2)
        rc,tm,alive=a.close()
        assert rc==0 and not alive
    except Exception as ex:
        print(mode,i,j,'exit',a.proc.poll(),'hwnd',gui.IsWindow(a.hwnd),flush=True)
        if a.proc.poll() is None:
            print('rows',a.count(),'selection',a.selected(),'query length',gui.SendMessage(a.edit,con.WM_GETTEXTLENGTH,0,0),
                   'helpers',len(a.backend_children()),'ctrl',t.user.GetKeyState(con.VK_CONTROL),'focus',gui.IsIconic(a.hwnd),flush=True)
            gui.PostMessage(a.hwnd,con.WM_NULL,0,0)
            time.sleep(.15)
            print('after wake',a.count(),flush=True)
        raise
    finally:
        a.cleanup()
if __name__=='__main__':
    mode=sys.argv[1]
    for i in range(int(sys.argv[2])):
        one(mode,i)
        print(i,'ok',flush=True)
