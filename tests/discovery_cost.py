"""Sample both launcher processes on refresh. No app names, IDs or paths retained."""
import time, json, statistics
import psutil
import win32con as con
from launcher import workspace, EXE, OUT, eventually, ready, view_name, runtime_hashes

def capture():
    hashes=runtime_hashes()
    runs=[]
    with workspace(EXE.parent,'--probe') as a:
        parent=psutil.Process(a.proc.pid)
        a.section(1)
        eventually(lambda:view_name(a.h).endswith('All apps') and a.count()>20)
        eventually(lambda:ready(a.h),15)
        count=a.count()
        for i in range(6):
            start=time.perf_counter()
            a.key(con.VK_F5)
            child=eventually(a.child)
            samples=[]
            while time.perf_counter()-start<13:
                try:
                    main=parent.memory_info()
                    helper=child.memory_info()
                    samples.append((main.private+helper.private,helper.private))
                except psutil.NoSuchProcess:
                    break
                if not child.is_running(): break
                time.sleep(.005)
            eventually(lambda:ready(a.h) and not child.is_running(),2)
            assert a.count()==count and samples and not a.child()
            ms=round((time.perf_counter()-start)*1000,2)
            time.sleep(.25)
            runs.append(dict(samples=len(samples),observed_ms=ms,
                             peak_combined_private=max(x[0] for x in samples),
                             peak_helper_private=max(x[1] for x in samples),
                             settled_private=parent.memory_info().private,
                             handles=parent.num_handles()))
    assert hashes==runtime_hashes()
    return dict(inputs_sha256=hashes, rows=count, refreshes=runs,
                medians={k:statistics.median(row[k] for row in runs) for k in runs[0]},
                scope="Sampled process private bytes. Excludes section commit, shared pages, shell services and other processes.")

if __name__=='__main__':
    result=capture()
    (OUT/'discovery-cost.json').write_text(json.dumps(result,indent=2)+'\n',encoding='utf8')
    print(json.dumps(result,indent=2))
