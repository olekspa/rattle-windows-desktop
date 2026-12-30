"""Time real message-loop round trips without showing a window or invoking an entry."""
import hashlib
import ctypes as ct
from pathlib import Path
import sys
import isolated
import win32service
import win32api
import json
import statistics
import time
import os
import win32con as con
import win32gui as gui

from launcher import workspace, runtime_hashes, eventually, ready, view_name, item, EXE, OUT
from stress.stress_runner import SandboxApp, WORK



def until(predicate):
    # No fixed polling interval in the timed path. Yield between synchronous
    # messages so the target can process posted commands.
    deadline = time.monotonic() + 4
    while not predicate():
        if time.monotonic() > deadline:
            raise TimeoutError('Timed out at line '+str(predicate.__code__.co_firstlineno))
        time.sleep(0)


def prepare(app):
    app.section(1)
    eventually(lambda: view_name(app.h).endswith('All apps') and app.count() > 20 and not ready(app.h))
    eventually(lambda: ready(app.h) and not app.child(), 15)
    assert not gui.IsWindowVisible(app.h)
    return [item(app.box, i) for i in range(app.count())]


def measure(app, count):
    app.section(2)
    until(lambda: 0 < app.count() <= 7 and gui.SendMessage(app.box, con.LB_GETCURSEL, 0, 0) == 0)
    start = time.perf_counter_ns()
    app.section(1)
    until(lambda: app.count() == count and gui.SendMessage(app.box, con.LB_GETCURSEL, 0, 0) == 0)
    opened = time.perf_counter_ns()
    for q, expected in [('qZ76 no-match-1794', 0), ('', count)]:
        gui.SendMessage(app.edit, con.WM_SETTEXT, 0, q)
        gui.PostMessage(app.h, con.WM_NULL, 0, 0)
        until(lambda: app.count() == expected and
              (not expected or gui.SendMessage(app.box, con.LB_GETCURSEL, 0, 0) == 0))
    done = time.perf_counter_ns()
    assert not gui.IsWindowVisible(app.h)
    return dict(reopen_us=(opened-start)/1000, filter_clear_us=(done-opened)/1000)


def directory():
    WORK.mkdir(parents=True, exist_ok=True)
    app = SandboxApp("directory_speed", file_count=4096)
    try:
        app.start()
        app.open_folders_tab()
        app.key(con.VK_RETURN)
        until(lambda: app.count() == 64)
        times = []
        for i in range(54):
            number = 4095 - i
            name = f'entry_{number:04d}.txt'
            start = time.perf_counter_ns()
            app.query(name)
            until(lambda: app.count() == 1 and app.item_text(0) == name)
            if i >= 4:
                times.append((time.perf_counter_ns() - start)/1000)
        rc, _, children = app.close()
        assert rc == 0 and not children
        return dict(entries=4096, median_us=statistics.median(times), p95_us=sorted(times)[47], samples_us=times)
    finally:
        app.cleanup()


def paired(previous):
    samples = []
    with workspace(previous, '--probe') as a, workspace(EXE.parent, '--probe') as b:
        labels = prepare(a)
        if labels != prepare(b):
            raise AssertionError('The two app catalogs differ')
        for i in range(106):
            order = [('prior', a), ('candidate', b)]
            if i % 2:
                order.reverse()
            pair = {key: measure(app, len(labels)) for key, app in order}
            if i >= 6:
                samples.append(pair)
        for app in [a, b]:
            if labels != [item(app.box, i) for i in range(app.count())]:
                raise AssertionError('App list changed during timing')
    medians = {name: {key: statistics.median(pair[name][key] for pair in samples)
                      for key in samples[0][name]} for name in ('prior', 'candidate')}
    return labels,medians,samples


def main():
    hashes = runtime_hashes()
    # Set RWD_BASELINE to a trusted, extracted build for comparisons.
    # By default measure repeatability with two isolated copies of this build.
    previous = Path(os.environ.get("RWD_BASELINE", str(EXE.parent))).resolve()
    prior_hashes = {name: hashlib.sha256((previous/name).read_bytes()).hexdigest() for name in hashes}
    labels,medians,samples=paired(previous)
    assert prior_hashes == {name: hashlib.sha256((previous/name).read_bytes()).hexdigest() for name in hashes}
    folder = directory()
    assert hashes == runtime_hashes()
    report = dict(inputs_sha256=hashes, baseline_sha256=prior_hashes, same_build=prior_hashes==hashes, apps=len(labels),
                  medians=medians, pairs=samples, folder=folder)
    (OUT/'desktop-speed.json').write_text(json.dumps(report, indent=2)+'\n')
    print(len(labels), medians, 'directory us', folder['median_us'], folder['p95_us'])


if __name__ == '__main__':
    # Older binaries call SetFocus on the hidden preview. Keep both sides of
    # the paired experiment together on a non-input desktop.
    log=EXE.parent/"paired-desktop.log"
    if sys.argv[1:2]!=["--isolated"]:
        code=isolated.run("desktop_speed.py",timeout=90000)
        print(log.read_text(encoding="utf8"))
        raise SystemExit(code)
    sys.stdout=open(log,"w",encoding="utf8")
    sys.stderr=sys.stdout
    user=ct.WinDLL("user32")
    d=win32service.GetThreadDesktop(win32api.GetCurrentThreadId())
    name=ct.create_unicode_buffer(128)
    assert user.GetUserObjectInformationW(ct.c_void_p(int(d)),2,name,ct.sizeof(name),None)
    assert name.value.startswith("RattleTest_") and name.value==sys.argv[2]
    fixture=gui.CreateWindowEx(con.WS_EX_APPWINDOW,"STATIC","Benchmark window",
                               con.WS_OVERLAPPEDWINDOW|con.WS_VISIBLE,10,10,340,190,0,0,0,None)
    try:
        main()
    finally:
        gui.DestroyWindow(fixture)
