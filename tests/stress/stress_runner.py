"""Integrated copy of Neon's stress harness for Rattle Desktop (hidden --sample mode ONLY).

Strict safety contract:
  - Copies desktop/build/{Rattle Desktop.exe, desktop_host.dll, folder_backend.exe} into private
    fresh subdirectories under tests/stress/work/.
  - Runs strictly in hidden `--sample` mode (verifies `IsWindowVisible(h) == False` throughout!).
  - NEVER switches desktop, NEVER activates any user window, NEVER touches any user files.
  - All synthetic fixtures live exclusively under work/ and are verified & removed cleanly.

Tests:
  1. Multiple rapid page requests (200 entries = 4 pages: 64, 64, 64, 8; Prev/Next/F5/Back/Tab bursts)
  2. Directory shrink mid-page (195 -> 95 entries while on page 4 -> auto-reset to page 0, then 95 -> 0 empty!)
  3. Rapid WM_CLOSE during active real read (10 rounds, verifying clean exit & 0 orphan children)
  4. Deliberately slow child backend (`slow_250ms`): rapid F5/Esc/Tab supersession + `EN_CHANGE` overlap test
  5. Deliberately hung child backend (`hang_close` & `hang_startup`): WM_CLOSE during hung read ->
     measures exact shutdown latency & checks for zombie child processes!
  6. Deliberately broken child backends (`crash_immediate`, `truncated_header`, `oversized_payload`,
     `garbage_mode`, `bad_rows`): verifies UI never hangs/crashes, rejects invalid rows, and checks
     whether broken child stays alive on `garbage_mode`!
"""

import ctypes as ct
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess as sp
import time
import tempfile
import psutil
import win32con as con
import win32gui as gui
import win32process

ROOT = Path(__file__).resolve().parent
DESKTOP_BUILD = ROOT.parents[1] / "build"
FAULT_EXE = ROOT / "build/fault_backend.exe"
WORK = ROOT / "work"
RESULTS = ROOT / "results"

user = ct.WinDLL("user32", use_last_error=True)


def sha256(p: Path) -> str:
    return hashlib.sha256(p.read_bytes()).hexdigest()


def eventually(probe, timeout: float = 5.0):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        ans = probe()
        if ans:
            return ans
        time.sleep(0.005)
    raise AssertionError(f"Timeout waiting for condition after {timeout}s")


def find_window(proc: sp.Popen) -> int:
    if proc.poll() is not None:
        raise RuntimeError(f"Desktop exited early rc={proc.returncode:#x}")
    found = []

    def visit(h, _):
        if win32process.GetWindowThreadProcessId(h)[1] == proc.pid and gui.GetClassName(h) == "RattleDesktopWindow":
            found.append(h)
        return True

    gui.EnumWindows(visit, None)
    return found[0] if found else 0


class SandboxApp:
    """Private copy of Rattle Desktop.exe + desktop_host.dll + chosen folder_backend.exe in work/<name>/."""

    def __init__(self, name: str, use_fault: bool = False, fault_mode: str = "", file_count: int = 0):
        self.dir = Path(tempfile.mkdtemp(dir=WORK,prefix=f"run_{name}_")).resolve()
        assert self.dir.parent==WORK.resolve()
        for fn in ("Rattle Desktop.exe", "desktop_host.dll"):
            shutil.copyfile(DESKTOP_BUILD / fn, self.dir / fn)
        backend_src = FAULT_EXE if use_fault else (DESKTOP_BUILD / "folder_backend.exe")
        shutil.copyfile(backend_src, self.dir / "folder_backend.exe")

        self.sample_dir = self.dir / "sample-files"
        self.sample_dir.mkdir()
        self.created_files: list[Path] = []
        for i in range(file_count):
            fp = self.sample_dir / f"entry_{i:04d}.txt"
            fp.write_bytes(b"ok")
            self.created_files.append(fp)

        self.env = dict(os.environ)
        if use_fault and fault_mode:
            self.env["NEON_FAULT_MODE"] = fault_mode
        self.proc: sp.Popen | None = None
        self.ps: psutil.Process | None = None
        self.hwnd: int = 0
        self.edit: int = 0
        self.box: int = 0

    def start(self):
        self.proc = sp.Popen(
            [str(self.dir / "Rattle Desktop.exe"), "--sample"],
            cwd=self.dir,
            env=self.env,
            creationflags=sp.CREATE_NO_WINDOW,
        )
        self.ps = psutil.Process(self.proc.pid)
        self.hwnd = eventually(lambda: find_window(self.proc))
        # Strict safety check: MUST remain hidden (--sample mode)!
        assert not gui.IsWindowVisible(self.hwnd), "SAFETY VIOLATION: --sample window became visible!"
        self.edit = eventually(lambda: user.GetDlgItem(self.hwnd, 20))
        self.box = eventually(lambda: user.GetDlgItem(self.hwnd, 21))
        eventually(lambda: self.count() == 8)

    def count(self) -> int:
        return gui.SendMessage(self.box, con.LB_GETCOUNT, 0, 0)

    def selected(self) -> int:
        return gui.SendMessage(self.box, con.LB_GETCURSEL, 0, 0)

    def item_text(self, idx: int) -> str:
        # A new page can arrive between GETTEXTLEN and GETTEXT. Allocate
        # for the full title limit even when the previous row was short.
        buf = ct.create_unicode_buffer(512)
        if gui.SendMessage(self.box, con.LB_GETTEXT, idx, buf) < 0:
            return ""
        return buf.value

    def key(self, vk: int):
        gui.PostMessage(self.edit, con.WM_KEYDOWN, vk, 1)

    def section(self, idx: int):
        gui.PostMessage(self.hwnd, con.WM_COMMAND, 10 + idx, gui.GetDlgItem(self.hwnd, 10 + idx))

    def click_prev(self):
        gui.PostMessage(self.hwnd, con.WM_COMMAND, 34, gui.GetDlgItem(self.hwnd, 34))

    def click_next(self):
        gui.PostMessage(self.hwnd, con.WM_COMMAND, 35, gui.GetDlgItem(self.hwnd, 35))

    def query(self, s: str):
        gui.SendMessage(self.edit, con.WM_SETTEXT, 0, s)
        gui.PostMessage(self.hwnd, con.WM_NULL, 0, 0)

    def backend_children(self) -> list[psutil.Process]:
        if not self.ps or not self.ps.is_running():
            return []
        return [c for c in self.ps.children() if c.name().lower() == "folder_backend.exe"]

    def open_folders_tab(self):
        self.section(2)
        eventually(lambda: self.count() == 4)

    def close(self, timeout: float = 5.0) -> tuple[int, float, list[int]]:
        assert self.proc is not None
        child_pids_before = [c.pid for c in self.backend_children()]
        t0 = time.perf_counter_ns()
        if self.hwnd:
            gui.PostMessage(self.hwnd, con.WM_CLOSE, 0, 0)
        rc = self.proc.wait(timeout=timeout)
        elapsed_ms = round((time.perf_counter_ns() - t0) / 1e6, 2)
        # Verify NO orphan folder_backend.exe child survived!
        time.sleep(0.05)
        survivors = [pid for pid in child_pids_before if psutil.pid_exists(pid)]
        return rc, elapsed_ms, survivors

    def cleanup(self):
        if self.proc and self.proc.poll() is None:
            try:
                if self.hwnd:
                    gui.PostMessage(self.hwnd, con.WM_CLOSE, 0, 0)
                self.proc.wait(timeout=3)
            except Exception:
                self.proc.kill()
                self.proc.wait()
        # Verify & remove only our private sandbox under work/
        assert self.dir.parent==WORK.resolve() and self.dir.name.startswith("run_")
        for _ in range(10):
            try:
                shutil.rmtree(self.dir)
                break
            except PermissionError:
                time.sleep(0.1)


def test_1_multi_page_and_rapid_burst() -> dict:
    app = SandboxApp("multi_page", use_fault=False, file_count=200)
    try:
        app.start()
        app.open_folders_tab()
        # Enter sample-files (200 entries -> 64, 64, 64, 8)
        app.key(con.VK_RETURN)
        eventually(lambda: app.count() == 64)
        assert app.item_text(0) == "entry_0000.txt"

        # Page 2 (64..128)
        app.click_next()
        eventually(lambda: app.count() == 64 and app.item_text(0) == "entry_0064.txt")
        # Page 3 (128..192)
        app.click_next()
        eventually(lambda: app.count() == 64 and app.item_text(0) == "entry_0128.txt")
        # Page 4 (192..200 -> 8 items!)
        app.click_next()
        eventually(lambda: app.count() == 8 and app.item_text(0) == "entry_0192.txt")
        # Extra Next click at end MUST stay at 8 items (no crash/error)
        app.click_next()
        time.sleep(0.08)
        assert app.count() == 8

        # Rapid multiple Prev/Next/F5/Back burst!
        for _ in range(5):
            app.click_prev()
            eventually(lambda: app.count() == 64)
            app.click_next()
            eventually(lambda: app.count() == 8)

        # Rapid back to folder list, re-enter, F5 refresh
        app.key(con.VK_ESCAPE)
        eventually(lambda: app.count() == 4)
        app.key(con.VK_RETURN)
        eventually(lambda: app.count() == 64)
        app.key(con.VK_F5)
        time.sleep(0.05)
        eventually(lambda: app.count() == 64)
        rc, close_ms, surv = app.close()
        assert rc == 0 and not surv, (rc, surv)
        return {"status": "PASS", "close_ms": close_ms, "survivors": len(surv)}
    finally:
        app.cleanup()


def test_2_directory_shrink_mid_page() -> dict:
    app = SandboxApp("dir_shrink", use_fault=False, file_count=195)
    try:
        app.start()
        app.open_folders_tab()
        app.key(con.VK_RETURN)
        eventually(lambda: app.count() == 64)
        # Advance to page 4 (offset=192 -> 3 items!)
        app.click_next()
        eventually(lambda: app.count() == 64 and app.item_text(0) == "entry_0064.txt")
        app.click_next()
        eventually(lambda: app.count() == 64 and app.item_text(0) == "entry_0128.txt")
        app.click_next()
        eventually(lambda: app.count() == 3 and app.item_text(0) == "entry_0192.txt")

        # Shrink directory mid-page: delete entries 95..195 (100 files removed -> 95 remain < offset 192!)
        for fp in app.created_files[95:]:
            fp.unlink()
        app.created_files = app.created_files[:95]

        # Press F5 while viewing offset=192 -> folders.rt MUST detect offset >= total (192 >= 95)
        # and automatically reload page 0 (64 items)!
        app.key(con.VK_F5)
        eventually(lambda: app.count() == 64 and app.item_text(0) == "entry_0000.txt")
        # Next page MUST show the exact remaining 31 items (64..95)!
        app.click_next()
        eventually(lambda: app.count() == 31 and app.item_text(0) == "entry_0064.txt")

        # Shrink all the way to EMPTY (0 files!) while viewing page 2 (offset=64)!
        for fp in app.created_files:
            fp.unlink()
        app.created_files.clear()
        app.key(con.VK_F5)
        time.sleep(0.2)
        assert app.count() == 0
        # Esc cleanly returns to 4 folder shortcuts
        app.key(con.VK_ESCAPE)
        eventually(lambda: app.count() == 4)
        rc, close_ms, surv = app.close()
        assert rc == 0 and not surv
        return {"status": "PASS", "shrink_195_to_95_page2": 31, "shrink_to_0": 0, "close_ms": close_ms}
    finally:
        app.cleanup()


def test_3_close_during_real_read() -> dict:
    times = []
    for i in range(10):
        app = SandboxApp(f"close_real_{i}", use_fault=False, file_count=150)
        try:
            app.start()
            app.open_folders_tab()
            app.key(con.VK_RETURN)
            time.sleep(0.002 * (i % 5))
            rc, close_ms, surv = app.close()
            assert rc == 0 and not surv, (i, rc, surv)
            times.append(close_ms)
        finally:
            app.cleanup()
    return {"status": "PASS", "rounds": 10, "max_close_ms": max(times), "median_close_ms": sorted(times)[5]}


def test_4_slow_backend_supersession_and_enchange() -> dict:
    app = SandboxApp("slow_250ms", use_fault=True, fault_mode="slow_250ms", file_count=10)
    try:
        app.start()
        app.open_folders_tab()
        # Enter folder (slow_250ms takes 250ms). While waiting, spam F5 and Next!
        app.key(con.VK_RETURN)
        time.sleep(0.05)
        app.click_next()  # should be ignored while waiting
        app.key(con.VK_F5)  # supersedes gen 1 -> gen 2!
        eventually(lambda: app.count() == 64 and app.item_text(0) == "synth_item_0000.txt", timeout=5.0)

        # Page 2 -> Page 3 (150 items: 64 + 64 + 22)
        app.click_next()
        eventually(lambda: app.count() == 64 and app.item_text(0) == "synth_item_0064.txt", timeout=5.0)
        app.click_next()
        eventually(lambda: app.count() == 22 and app.item_text(0) == "synth_item_0128.txt", timeout=5.0)

        # Test Esc while slow request is in flight (leaves browsing before reply arrives -> must NOT corrupt Folders tab!)
        app.click_prev()
        time.sleep(0.05)
        app.key(con.VK_ESCAPE)
        eventually(lambda: app.count() == 4)
        time.sleep(0.4)  # Let slow reply finish in background -> MUST stay on 4 folder shortcuts!
        assert app.count() == 4, f"Stale slow reply corrupted folder list: count={app.count()}"

        # Test concurrent search EN_CHANGE while slow reply is arriving
        app.key(con.VK_RETURN)
        for ch in ("s", "sy", "syn", ""):
            time.sleep(0.06)
            app.query(ch)
        stuck_on_enchange = False
        try:
            eventually(lambda: app.count() == 64, timeout=1.5)
        except AssertionError:
            stuck_on_enchange = True

        rc, close_ms, surv = app.close()
        assert rc == 0 and not surv
        assert not stuck_on_enchange
        return {
            "status": "PASS" if not stuck_on_enchange else "REPRODUCED_FINDING_2_STUCK_LOADING",
            "stale_after_esc_blocked": True,
            "stuck_on_concurrent_enchange": stuck_on_enchange,
            "close_ms": close_ms,
        }
    finally:
        app.cleanup()


def test_5_close_during_hung_backend() -> dict:
    out = {}
    for mode in ("hang_close", "hang_startup"):
        app = SandboxApp(mode, use_fault=True, fault_mode=mode, file_count=5)
        try:
            app.start()
            app.open_folders_tab()
            app.key(con.VK_RETURN)
            # Wait until fault_backend.exe is spawned and stuck in Sleep(10000)
            eventually(lambda: len(app.backend_children()) == 1, timeout=3.0)
            time.sleep(0.08)
            rc, close_ms, surv = app.close(timeout=5.0)
            assert rc == 0, (mode, rc)
            assert not surv and close_ms < 500, (mode, surv, close_ms)
            out[mode] = {
                "rc": rc,
                "close_ms": close_ms,
                "survivor_pids": surv,
                "hit_slow_shutdown_bug": close_ms > 500.0,
            }
        finally:
            app.cleanup()
    return out


def test_6_broken_backends() -> dict:
    out = {}
    for mode in ("crash_immediate", "truncated_header", "oversized_payload", "garbage_mode", "bad_rows"):
        app = SandboxApp(f"broken_{mode}", use_fault=True, fault_mode=mode, file_count=5)
        try:
            app.start()
            app.open_folders_tab()
            app.key(con.VK_RETURN)
            time.sleep(0.25)
            # UI MUST still be alive, count MUST be 0 (never published bad/partial rows!),
            # and Esc MUST return cleanly to the 4 folder shortcuts!
            assert app.proc.poll() is None, f"Desktop crashed on {mode}!"
            cnt_after_err = app.count()
            assert cnt_after_err == 0, f"Unexpected rows published on broken backend {mode}: {cnt_after_err}"
            children_after_err = len(app.backend_children())
            assert children_after_err == 0, (mode, children_after_err)
            app.key(con.VK_ESCAPE)
            eventually(lambda: app.count() == 4)
            rc, close_ms, surv = app.close()
            assert rc == 0 and not surv
            out[mode] = {
                "status": "PASS",
                "rows_published": cnt_after_err,
                "backend_still_alive_after_error": children_after_err,
                "close_ms": close_ms,
                "survivors": len(surv),
            }
        finally:
            app.cleanup()
    return out


def test_7_timeout_and_retry() -> dict:
    app = SandboxApp("deadline", use_fault=True, fault_mode="hang_close", file_count=5)
    try:
        app.start()
        app.open_folders_tab()
        start = time.monotonic()
        app.key(con.VK_RETURN)
        eventually(lambda: len(app.backend_children()) == 1)
        eventually(lambda: not app.backend_children(), timeout=14)
        seconds = round(time.monotonic() - start, 2)
        assert 9 <= seconds < 14 and app.count() == 0
        # Replace only this sandbox's exited fault injector with the real helper.
        shutil.copyfile(DESKTOP_BUILD / "folder_backend.exe", app.dir / "folder_backend.exe")
        app.key(con.VK_F5)
        eventually(lambda: app.count()==5 and app.item_text(0)=="entry_0000.txt")
        rc, close_ms, surv = app.close()
        assert rc == 0 and not surv
        return dict(status="PASS", timeout_s=seconds, retried_rows=5, close_ms=close_ms)
    finally:
        app.cleanup()


def main():
    RESULTS.mkdir(parents=True, exist_ok=True)
    WORK.mkdir(parents=True, exist_ok=True)
    # Build fault_backend.exe (/W4 /WX)
    sp.run(["cmd.exe", "/d", "/c", "build_fault.cmd"], cwd=ROOT, check=True)
    assert FAULT_EXE.exists()

    summary = {
        "inputs_sha256": {
            "Rattle Desktop.exe": sha256(DESKTOP_BUILD / "Rattle Desktop.exe"),
            "desktop_host.dll": sha256(DESKTOP_BUILD / "desktop_host.dll"),
            "folder_backend.exe": sha256(DESKTOP_BUILD / "folder_backend.exe"),
            "fault_backend.exe": sha256(FAULT_EXE),
        },
        "tests": {},
    }

    for name, fn in [
        ("1_multi_page_and_rapid_burst", test_1_multi_page_and_rapid_burst),
        ("2_directory_shrink_mid_page", test_2_directory_shrink_mid_page),
        ("3_close_during_real_read", test_3_close_during_real_read),
        ("4_slow_backend_supersession", test_4_slow_backend_supersession_and_enchange),
        ("5_close_during_hung_backend", test_5_close_during_hung_backend),
        ("6_broken_backends", test_6_broken_backends),
        ("7_deadline_and_retry", test_7_timeout_and_retry),
    ]:
        res = fn()
        summary["tests"][name] = res
        print(f"[{name}] {json.dumps(res)}", flush=True)

    (RESULTS / "stress_report.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")
    # Confirm zero leftover run_* folders in work/
    leftovers = list(WORK.glob("run_*"))
    assert not leftovers, f"Leftover sandboxes: {leftovers}"
    print("\nALL desktop-stress tests completed cleanly -> results/stress_report.json", flush=True)


if __name__ == "__main__":
    import sys
    import win32api
    import win32service
    sys.path.insert(0, str(ROOT.parent))
    import isolated
    # Never mix a posted Enter/Esc with the input desktop's modifier state.
    log=DESKTOP_BUILD/"isolated-stress.log"
    if sys.argv[1:2]!=["--isolated"]:
        result=isolated.run("stress/stress_runner.py", timeout=150000)
        print(log.read_text(encoding="utf8"))
        sys.exit(result)
    sys.stdout=open(log,"w",encoding="utf8")
    sys.stderr=sys.stdout
    desktop=win32service.GetThreadDesktop(win32api.GetCurrentThreadId())
    name=ct.create_unicode_buffer(128)
    assert user.GetUserObjectInformationW(ct.c_void_p(int(desktop)),2,name,ct.sizeof(name),None)
    assert name.value.startswith("RattleTest_") and name.value==sys.argv[2]
    main()
