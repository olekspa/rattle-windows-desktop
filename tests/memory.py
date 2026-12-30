"""Paired hidden GUI runs measuring commitment and working set, never window titles."""
from pathlib import Path
import csv, json, statistics, shutil, struct, subprocess, tempfile, time
import psutil
import win32gui as gui,win32con as con
import smoke
from launcher import runtime_hashes

def one(root, i, variant):
    exe=root/'Rattle Desktop.exe'
    launch=time.perf_counter_ns()
    p=subprocess.Popen([exe,'--probe'],cwd=root,creationflags=subprocess.CREATE_NO_WINDOW)
    frame=None
    try:
        frame=smoke.eventually(lambda: smoke.window(p))
        box=smoke.eventually(lambda: smoke.user.GetDlgItem(frame,21))
        count=lambda: gui.SendMessage(box,con.LB_GETCOUNT,0,0)
        smoke.eventually(lambda: count()>0)
        first=time.perf_counter_ns()
        gui.PostMessage(frame,con.WM_COMMAND,11,gui.GetDlgItem(frame,11))
        # The initial Windows view also has the normal title. Require a real
        # discovery interval before timing the transition back to ready.
        smoke.eventually(lambda: smoke.view_name(frame).endswith('All apps') and
                         count()>20 and not smoke.ready(frame))
        first_rows=time.perf_counter_ns()
        smoke.eventually(lambda: smoke.ready(frame),15)
        apps=time.perf_counter_ns()
        time.sleep(.3)
        process=psutil.Process(p.pid)
        assert not process.children() and smoke.ready(frame)
        assert gui.SendMessage(gui.GetDlgItem(frame,20),con.WM_GETTEXTLENGTH,0,0)==0, "Unexpected input during a hidden measurement"
        mem=process.memory_info()
        return dict(pair=i,version=variant,apps=count(),private=mem.private,working_set=mem.rss,
                    first_ms=(first-launch)/1e6,shortcut_ms=(first_rows-first)/1e6,catalog_ms=(apps-first)/1e6)
    finally:
        if frame: gui.PostMessage(frame,con.WM_CLOSE,0,0)
        try: assert p.wait(4)==0
        except subprocess.TimeoutExpired: p.kill();p.wait();raise

def main():
    data=[]
    with tempfile.TemporaryDirectory(dir=smoke.ROOT/'build',prefix='pairs-') as scratch:
        root=Path(scratch)
        # Identical executable with just the PE SizeOfStackCommit field changed.
        exe=smoke.EXE
        raw=bytearray(exe.read_bytes())
        addr=struct.unpack_from('<I',raw,60)[0]+104
        assert struct.unpack_from('<Q',raw,addr)[0]==2097152
        struct.pack_into('<Q',raw,addr,8380416)
        (root/exe.name).write_bytes(raw)
        shutil.copyfile(exe.parent/'desktop_host.dll',root/'desktop_host.dll')
        for i in range(10):
            runs=[(root,'full'),(exe.parent,'2MiB')]
            if i%2: runs.reverse()
            for directory,variant in runs:
                data.append(one(directory,i,variant))
    counts = [r['apps'] for r in data]
    assert len(set(counts))==1, counts
    with (smoke.OUT/'memory.csv').open('w',newline='') as out:
        writer=csv.DictWriter(out,fieldnames=data[0].keys())
        writer.writeheader()
        writer.writerows(data)
    report={variant:{k:statistics.median(row[k] for row in data if row['version']==variant)
             for k in ['private','working_set','first_ms','shortcut_ms','catalog_ms','apps']} for variant in ['full','2MiB']}
    report['inputs_sha256']=runtime_hashes()
    print(json.dumps(report,indent=2))
    (smoke.OUT/'memory.json').write_text(json.dumps(report,indent=2)+'\n')
if __name__=='__main__': main()
