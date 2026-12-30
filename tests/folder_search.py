"""Exercise the packaged folder protocol and hidden UI with private synthetic data."""
import ctypes
import json
import struct
import subprocess
import sys
import tempfile
from pathlib import Path
import win32con as con
import win32gui as gui
import isolated
from stress import stress_runner
from launcher import runtime_hashes, view_name
from stress.stress_runner import SandboxApp, DESKTOP_BUILD, WORK, eventually


def ui():
    WORK.mkdir(parents=True, exist_ok=True)
    app = SandboxApp("full_search", file_count=200)
    def query_text():
        buf = ctypes.create_unicode_buffer(256)
        gui.SendMessage(app.edit, con.WM_GETTEXT, len(buf), buf)
        return buf.value
    try:
        (app.sample_dir / "Музика 234").mkdir()
        (app.sample_dir / "Музика 234" / "nested.txt").touch()
        (app.sample_dir / "Музика 234.mp3").touch()
        app.start()
        app.open_folders_tab()
        app.key(con.VK_RETURN)
        eventually(lambda: app.count() == 64)
        app.query("0199")
        eventually(lambda: app.count() == 1 and app.item_text(0) == "entry_0199.txt")
        app.query("TXT  entry")
        eventually(lambda: app.count() == 64 and app.item_text(0) == "entry_0000.txt")
        for first, size in [(64, 64), (128, 64), (192, 8)]:
            app.click_next()
            eventually(lambda: app.count() == size and app.item_text(0) == f"entry_{first:04d}.txt")
            assert query_text() == "TXT  entry"
        assert not gui.IsWindowEnabled(gui.GetDlgItem(app.hwnd, 35))
        app.click_prev()
        eventually(lambda: app.count() == 64 and app.item_text(0) == "entry_0128.txt")
        # An unchanged first row could let this check pass before F5 ran.
        # Remove one synthetic entry and verify that the offset is retained.
        app.created_files[128].unlink()
        app.key(con.VK_F5)
        eventually(lambda: app.count() == 64 and app.item_text(0) == "entry_0129.txt")
        app.query("234 МУЗИКА")
        eventually(lambda: app.count() == 2 and app.item_text(0) == "Музика 234")
        app.key(con.VK_F6)
        eventually(lambda: view_name(app.hwnd).endswith("Folders") and
                   app.count() == 1 and app.item_text(0) == "Музика 234")
        gui.PostMessage(app.hwnd, con.WM_COMMAND, 36, gui.GetDlgItem(app.hwnd, 36))
        eventually(lambda: view_name(app.hwnd).endswith("Files") and
                   app.count() == 1 and app.item_text(0) == "Музика 234.mp3")
        app.key(con.VK_F6)
        eventually(lambda: view_name(app.hwnd).endswith("All items") and app.count() == 2)
        app.key(con.VK_RETURN)
        eventually(lambda: app.count() == 1 and app.item_text(0) == "nested.txt")
        assert not query_text()
        app.key(con.VK_ESCAPE)
        eventually(lambda: app.count() == 64 and app.item_text(0) == "Музика 234")
        app.click_next()
        eventually(lambda: app.count() == 64 and app.item_text(0) == "entry_0063.txt")
        for q in ["0", "00", "000", "no-such-name", "0197", "0198", "0199"]:
            app.query(q)
        eventually(lambda: app.count() == 1 and app.item_text(0) == "entry_0199.txt")
        app.key(con.VK_ESCAPE)
        eventually(lambda: app.count() == 64 and app.item_text(0) == "entry_0063.txt")
        app.key(con.VK_ESCAPE)
        eventually(lambda: app.count() == 4)
        assert not gui.IsWindowVisible(app.hwnd)
        rc, _, survivors = app.close()
        assert rc == 0 and not survivors
    finally:
        app.cleanup()


def protocol(runtime=DESKTOP_BUILD):
    with tempfile.TemporaryDirectory(dir=DESKTOP_BUILD, prefix="filter-") as d:
        folder = Path(d)
        for n in range(415):
            (folder / f"needle-{n}.txt").write_bytes(b"abc")
        (folder / "new-folder").mkdir()
        (folder / "Робота 📁.md").touch()
        child = subprocess.Popen([runtime / "folder_backend.exe"], stdin=subprocess.PIPE,
                                 stdout=subprocess.PIPE, creationflags=subprocess.CREATE_NO_WINDOW)
        def send(extra, skip=0, take=64, force=False):
            body = struct.pack("<BII", 11 if force else 10, skip, take) + extra
            child.stdin.write(struct.pack("<I", len(body)) + body)
            child.stdin.flush()
            h = struct.unpack("<11Q", child.stdout.read(88))
            assert h[3] <= 65536
            data = child.stdout.read(h[3])
            assert len(data) == h[3]
            rows = []
            while data:
                n, size, _, attrs = struct.unpack_from("<IQQI", data)
                assert 0 < n <= len(data)-24
                rows.append((data[24:24+n].decode(), size, attrs))
                data = data[24+n:]
            return h, rows

        def check(query, expected, scope=0, force=False):
            for offset in range(0, len(expected)+64, 64):
                h, rows = send(bytes([scope]) + d.encode() + b"\0" + query.encode(), offset, force=force)
                assert 1 <= h[0] <= 11 and not h[9] and h[1] == len(expected), h
                assert [row[0] for row in rows] == expected[offset:offset+64]
                for name, size, attrs in rows:
                    assert size == (folder / name).stat().st_size
                    assert bool(attrs & 16) == (folder / name).is_dir()
        try:
            names = [f"needle-{n}.txt" for n in range(415)]
            check("NeEdLE txt", names)
            check("3 bytes needle", names, 2)
            check("📁 РОБОТА", ["Робота 📁.md"])
            check("   ", ["new-folder"], 1)
            check("NEEDLE", [], 1)
            check("missing", [])
            (folder / names[-1]).unlink()
            check("needle", names[:-1], force=True)
            (folder / "needle-500.txt").touch()
            check("needle", names[:-1] + ["needle-500.txt"])
            valid = b"\0" + d.encode() + b"\0needle"
            for bad, take in [(b"", 64), (b"\0no separator", 64), (valid, 65),
                              (valid, 0), (b"\3" + valid[1:], 64), (valid + b"\0", 64),
                              (valid + b"\xff", 64), (valid + b"x"*1024, 64)]:
                h, rows = send(bad, take=take)
                assert h[0] == 12 and h[9] and not rows, h
            check("needle 500", ["needle-500.txt"])
        finally:
            child.stdin.close()
            try:
                assert child.wait(4) == 0
            except subprocess.TimeoutExpired:
                child.kill()
                child.wait()
                raise


def private_ui(runtime=DESKTOP_BUILD, repeats=1):
    code = isolated.run("folder_search.py", str(runtime), str(repeats), timeout=30000+repeats*3000)
    if code:
        raise AssertionError((DESKTOP_BUILD / "folder-ui.log").read_text(encoding="utf8"))


if __name__ == "__main__" and sys.argv[1:2] == ["--isolated"]:
    import win32service, win32api
    sys.stderr = open(DESKTOP_BUILD / "folder-ui.log", "w", encoding="utf8")
    desktop = win32service.GetThreadDesktop(win32api.GetCurrentThreadId())
    name = ctypes.create_unicode_buffer(128)
    assert stress_runner.user.GetUserObjectInformationW(ctypes.c_void_p(int(desktop)), 2,
                                                        name, ctypes.sizeof(name), None)
    assert name.value.startswith("RattleTest_") and name.value == sys.argv[2]
    runtime = Path(sys.argv[3])
    for filename, digest in runtime_hashes().items():
        assert stress_runner.sha256(runtime / filename) == digest
    stress_runner.DESKTOP_BUILD = runtime
    for _ in range(int(sys.argv[4])):
        ui()
elif __name__ == "__main__":
    private_ui(repeats=5)
    protocol()
    result = dict(inputs_sha256=runtime_hashes(), private_desktop_runs=5, directory_rows=417,
                  malformed_requests=8, filtered_paging=True, refresh=True)
    (DESKTOP_BUILD.parent / "results/folder-search.json").write_text(json.dumps(result, indent=2)+"\n")
    print("Directory search, paging, scope, refresh, navigation and malformed requests passed")
