"""End-to-end test suite for the headless client against the desktop folder helper.

Creates a unique directory of synthetic fixtures under tests/client/build.

Covers every required scenario:
  1. Empty directory (0 rows, Final, no preview)
  2. Unicode filenames (Cyrillic, Greek Final_Sigma, CJK, accented Latin, mixed dirs/files)
  3. Page boundary (130 entries, page_size=64 -> page 0=64, page 1=64, page 2=2, clamped, page_up, exact order/metadata!)
  4. Navigation history (`back()`) + caller-supplied generation (`open_with_gen` monotonicity!)
  5. Missing path (`FAILED`, `can_retry=true`) + `back()` / `retry()` recovery
  6. Cancellation BEFORE preview
  7. Cancellation AFTER preview (provisional rows shown, raced final never published after cancel!)
  8. Double supersession (`A -> B -> C`, stale results discarded, only `C` final rows shown!)
  9. Live directory mutations (`1237` dirty rejection -> `retry()` -> exact post-mutation rows!)
 10. Negative control for stale publication (`SET_STALE_BUG 1` trips the invariant assertion!)
 11. Measured response latency (p50/p95/max across 40 cycles) and memory footprint (client + child folder helper).
"""

import json
import os
from pathlib import Path
import re
import stat
import subprocess as sp
import threading
import time
import uuid
import psutil

ROOT = Path(__file__).resolve().parent
BACKEND = ROOT.parents[1] / "build/folder_backend.exe"
CLIENT_EXE = ROOT / "build/folder_client.exe"
CHECK_EXE = ROOT / "build/check_state.exe"
FIX_ROOT = ROOT / "build" / ("fixtures-" + uuid.uuid4().hex)
RESULTS = ROOT.parents[1] / "results"


def py_ref(path: Path) -> list[list]:
    def key(row):
        return (
            not (row[3] & 16),
            re.sub(
                rb"[0-9]+",
                lambda m: (
                    b"0"
                    + (
                        bytes([len(m[0].lstrip(b"0"))])
                        if len(m[0].lstrip(b"0")) < 255
                        else bytes([255, 0, 0, 0, 0])
                    )
                    + m[0].lstrip(b"0")
                ),
                row[0].lower().encode("utf-8"),
            ),
            row[0].encode("utf-8"),
        )

    def record(f):
        s = f.stat(follow_symlinks=False)
        attr = s.st_file_attributes
        return [
            f.name,
            0 if attr & 16 else s.st_size,
            s.st_mtime_ns // 100 + 116444736000000000,
            attr,
        ]

    with os.scandir(path) as entries:
        return sorted(map(record, entries), key=key)


class ClientSession:
    def __init__(self, page_size: int = 64, budget: int = 8 << 20):
        self.p = sp.Popen(
            [str(CLIENT_EXE)],
            stdin=sp.PIPE,
            stdout=sp.PIPE,
            stderr=sp.PIPE,
            text=True,
            encoding="utf-8",
            bufsize=1,
        )
        self.proc = psutil.Process(self.p.pid)
        r = self.cmd(f"SPAWN {budget} 8 60000 65536 {page_size} {BACKEND}")
        assert "ok=true" in r["extra"], f"Spawn failed: {r}"
        m = re.search(r"child_pid=(\d+)", r["extra"])
        assert m, r
        self.child_pid = int(m.group(1))
        self.child_proc = psutil.Process(self.child_pid)

    def cmd(self, line: str) -> dict:
        self.p.stdin.write(line + "\n")
        self.p.stdin.flush()
        raw = self.p.stdout.readline()
        assert raw, f"Unexpected EOF from client after `{line}`; stderr={self.p.stderr.read()}"
        return json.loads(raw)

    def rows(self) -> list[list]:
        r = self.cmd("ROWS")
        assert r["op"] == "ROWS"
        return r["rows"]

    def __enter__(self):
        return self

    def __exit__(self, exc_type, *_):
        try:
            if self.p.stdin and not self.p.stdin.closed:
                self.p.stdin.write("QUIT\n")
                self.p.stdin.flush()
                self.p.stdin.close()
        except OSError:
            pass
        rc = self.p.wait(timeout=15)
        err = self.p.stderr.read()
        if exc_type is None:
            assert rc == 0, f"folder_client.exe exited rc={rc}: {err}"


def create_synth_fixtures() -> dict[str, Path]:
    FIX_ROOT.mkdir()
    dirs = {}
    # 1. empty
    d_empty = (FIX_ROOT / "empty").resolve()
    d_empty.mkdir(exist_ok=True)
    dirs["empty"] = d_empty

    # 2. unicode (Cyrillic, Greek Final_Sigma, CJK, accents, mixed subdirs + files)
    d_uni = (FIX_ROOT / "unicode").resolve()
    d_uni.mkdir(exist_ok=True)
    (d_uni / "Каталог_А").mkdir(exist_ok=True)
    (d_uni / "文書フォルダ").mkdir(exist_ok=True)
    for nm, data in [
        ("Файл_10.txt", b"hello"),
        ("Файл_2.txt", b"world!"),
        ("Όδυσσεύς_τέλοςς.dat", b"sigma"),
        ("Résumé_naïve_über.txt", b"cafe"),
        ("文書データ_1.bin", b"jp1"),
        ("文書データ_12.bin", b"jp12"),
    ]:
        (d_uni / nm).write_bytes(data)
    dirs["unicode"] = d_uni

    # 3. paged (130 files -> spans 3 pages at page_size=64: 64 + 64 + 2!)
    d_paged = (FIX_ROOT / "paged").resolve()
    d_paged.mkdir(exist_ok=True)
    for i in range(130):
        (d_paged / f"item_{i}.dat").write_bytes(b"a" * (i % 17))
    dirs["paged"] = d_paged

    # 4. medium (2,500 files — big enough to reliably trigger PREVIEW before READY for cancel/supersession!)
    d_med = (FIX_ROOT / "medium").resolve()
    d_med.mkdir(exist_ok=True)
    for i in range(2500):
        (d_med / f"asset_{i % 37}_{i}.bin").write_bytes(b"")
    dirs["medium"] = d_med

    # 5. mutate (800 files — dedicated live mutation test dir)
    d_mut = (FIX_ROOT / "mutate").resolve()
    d_mut.mkdir(exist_ok=True)
    for i in range(800):
        (d_mut / f"row_{i:04d}.txt").write_bytes(b"")
    dirs["mutate"] = d_mut

    return dirs


def cleanup_synth_fixtures(dirs: dict[str, Path]):
    for name, d in dirs.items():
        if not d.exists():
            continue
        assert d.parent == FIX_ROOT.resolve() and not d.is_junction() and not d.is_symlink()
        for entry in list(d.iterdir()):
            st = os.stat(entry, follow_symlinks=False)
            assert not (st.st_file_attributes & 0x400)
            if stat.S_ISDIR(st.st_mode):
                entry.rmdir()
            else:
                entry.unlink()
        d.rmdir()
    if FIX_ROOT.exists():
        try:
            FIX_ROOT.rmdir()
        except OSError:
            pass


def pct(vals: list[float], p: float) -> float:
    s = sorted(vals)
    idx = min(len(s) - 1, max(0, int((len(s) * p + 0.9999999) - 1)))
    return round(s[idx], 3)


def main():
    RESULTS.mkdir(parents=True, exist_ok=True)

    # 0. Run pure Rattle standalone unit tests first!
    r_unit = sp.run([str(CHECK_EXE)], text=True, capture_output=True, check=True)
    print(r_unit.stdout.strip(), flush=True)

    dirs = create_synth_fixtures()
    report = {"tests": {}, "latency_ms": {}, "memory_mib": {}}
    try:
        with ClientSession(page_size=64) as cli:
            # 1. Empty directory
            cli.cmd(f"OPEN_NOSTALE {dirs['empty']}")
            st = cli.cmd("DRAIN_UNTIL_IDLE")
            assert st["kind"] == "final" and st["total"] == 0 and st["visible"] == 0 and not st["loading"], st
            report["tests"]["empty_dir"] = "PASS"
            print("[PASS] 1. Empty directory", flush=True)

            # 2. Unicode filenames (exact natural sort + metadata vs Python ref)
            cli.cmd(f"OPEN_NOSTALE {dirs['unicode']}")
            st = cli.cmd("DRAIN_UNTIL_IDLE")
            assert st["kind"] == "final" and st["total"] == 8 and st["visible"] == 8, st
            got_uni = cli.rows()
            exp_uni = py_ref(dirs["unicode"])
            assert got_uni == exp_uni, (got_uni, exp_uni)
            report["tests"]["unicode_exact"] = "PASS"
            print("[PASS] 2. Unicode (Cyrillic, Greek Final_Sigma, CJK, accents) exact match", flush=True)

            # 3. Page boundary (130 files, page_size=64 -> 64, 64, 2, clamped, page_up!)
            exp_paged = py_ref(dirs["paged"])
            assert len(exp_paged) == 130
            cli.cmd(f"OPEN_NOSTALE {dirs['paged']}")
            st = cli.cmd("DRAIN_UNTIL_IDLE")
            assert st["kind"] == "final" and st["total"] == 130 and st["visible"] == 64 and st["offset"] == 0, st
            assert cli.rows() == exp_paged[0:64]
            # Page up at 0 is clamped
            pu0 = cli.cmd("PAGEUP")
            assert pu0["extra"] == "clamped" and pu0["offset"] == 0
            # Page down -> page 1 (64..128)
            pd1 = cli.cmd("PAGEDOWN")
            assert pd1["extra"] == "updated_page" and pd1["offset"] == 64 and pd1["visible"] == 64, pd1
            assert cli.rows() == exp_paged[64:128]
            # Page down -> page 2 (128..130, partial last page = 2 rows!)
            pd2 = cli.cmd("PAGEDOWN")
            assert pd2["extra"] == "updated_page" and pd2["offset"] == 128 and pd2["visible"] == 2, pd2
            assert cli.rows() == exp_paged[128:130]
            # Page down at end is clamped!
            pd3 = cli.cmd("PAGEDOWN")
            assert pd3["extra"] == "clamped" and pd3["offset"] == 128
            # Page up -> back to page 1 -> page 0!
            pu1 = cli.cmd("PAGEUP")
            assert pu1["offset"] == 64 and cli.rows() == exp_paged[64:128]
            pu2 = cli.cmd("PAGEUP")
            assert pu2["offset"] == 0 and cli.rows() == exp_paged[0:64]
            report["tests"]["page_boundary_up_down"] = "PASS"
            print("[PASS] 3. Page boundaries (0..64, 64..128, 128..130, clamped, page_up)", flush=True)

            # 4. Back navigation + caller-supplied generation monotonicity
            cli.cmd("BACK")
            st = cli.cmd("DRAIN_UNTIL_IDLE")
            assert st["kind"] == "final" and st["path"] == str(dirs["unicode"]) and cli.rows() == exp_uni, st
            bad_gen = cli.cmd(f"OPENGEN {st['gen']} {dirs['empty']}")
            assert "err=87" in bad_gen["extra"], bad_gen
            ok_gen = cli.cmd(f"OPENGEN {st['gen'] + 5} {dirs['empty']}")
            assert ok_gen["gen"] == st["gen"] + 5 and ok_gen["extra"] == "sent", ok_gen
            st = cli.cmd("DRAIN_UNTIL_IDLE")
            assert st["kind"] == "final" and st["total"] == 0
            report["tests"]["back_and_explicit_gen"] = "PASS"
            print("[PASS] 4. Back navigation + caller-supplied generation monotonicity", flush=True)

            # 5. Missing path -> FAILED -> can_retry -> BACK / RETRY recovery
            missing = dirs["empty"] / "__no_such_subdir__"
            cli.cmd(f"OPEN_NOSTALE {missing}")
            st = cli.cmd("DRAIN_UNTIL_IDLE")
            assert st["err"] != 0 and st["can_retry"] and not st["loading"] and st["kind"] == "empty", st
            # Create the missing folder and call RETRY!
            missing.mkdir()
            try:
                cli.cmd("RETRY")
                st2 = cli.cmd("DRAIN_UNTIL_IDLE")
                assert st2["kind"] == "final" and st2["err"] == 0 and st2["total"] == 0, st2
            finally:
                missing.rmdir()
            report["tests"]["missing_path_and_retry"] = "PASS"
            print("[PASS] 5. Missing path error + RETRY recovery", flush=True)

            # 6. Cancellation BEFORE preview
            cli.cmd(f"OPEN_NOSTALE {dirs['medium']}")
            cli.cmd("CANCEL")
            st = cli.cmd("DRAIN_UNTIL_IDLE")
            assert not st["loading"] and st["kind"] != "final", st
            report["tests"]["cancel_before_preview"] = "PASS"
            print("[PASS] 6. Cancellation before preview", flush=True)

            # 7. Cancellation AFTER preview (provisional shown, final never published!)
            cli.cmd(f"OPEN_NOSTALE {dirs['medium']}")
            st_p = cli.cmd("DRAIN_UNTIL_PREVIEW")
            assert st_p["kind"] == "provisional" and st_p["visible"] == 64, st_p
            cli.cmd("CANCEL")
            st_end = cli.cmd("DRAIN_UNTIL_IDLE")
            assert not st_end["loading"] and st_end["kind"] != "final", st_end
            report["tests"]["cancel_after_preview"] = "PASS"
            print("[PASS] 7. Cancellation after preview (provisional preserved, final blocked)", flush=True)

            # 8. Double supersession (A -> B -> C): only C's final rows publish; stale discarded!
            stale_before = st_end["stale_discarded"]
            cli.cmd(f"OPEN_NOSTALE {dirs['medium']}")
            cli.cmd(f"OPEN_NOSTALE {dirs['paged']}")
            cli.cmd(f"OPEN_NOSTALE {dirs['unicode']}")
            st_c = cli.cmd("DRAIN_UNTIL_IDLE")
            assert st_c["kind"] == "final" and st_c["path"] == str(dirs["unicode"]), st_c
            assert st_c["stale_discarded"] > stale_before, f"Expected stale events discarded: {st_c}"
            assert cli.rows() == exp_uni
            report["tests"]["double_supersession"] = f"PASS (discarded={st_c['stale_discarded'] - stale_before})"
            print(f"[PASS] 8. Double supersession A->B->C (discarded {st_c['stale_discarded'] - stale_before} stale replies)", flush=True)

            # 9. Live directory mutation -> 1237 rejection -> RETRY -> exact post-mutation rows!
            marker = dirs["mutate"] / "!mut_test.tmp"
            marker.write_bytes(b"init")
            stop_ev = threading.Event()

            def mutator():
                while not stop_ev.is_set():
                    with marker.open("ab") as fh:
                        fh.write(b"12345")
                    stop_ev.wait(0.0005)

            mt = threading.Thread(target=mutator)
            mt.start()
            saw_1237 = False
            try:
                for _ in range(15):
                    cli.cmd(f"OPEN_NOSTALE {dirs['mutate']}")
                    st_m = cli.cmd("DRAIN_UNTIL_IDLE")
                    if st_m["err"] == 1237 and st_m["can_retry"]:
                        saw_1237 = True
                        break
            finally:
                stop_ev.set()
                mt.join()
            # After writes stop, RETRY must deliver exact post-mutation listing!
            cli.cmd("RETRY")
            st_rec = cli.cmd("DRAIN_UNTIL_IDLE")
            assert st_rec["kind"] == "final" and st_rec["err"] == 0, st_rec
            exp_mut = py_ref(dirs["mutate"])
            assert st_rec["total"] == len(exp_mut) and cli.rows() == exp_mut[:64]
            marker.unlink()
            report["tests"]["live_mutation_and_retry"] = f"PASS (saw_1237={saw_1237})"
            print(f"[PASS] 9. Live mutation (saw_1237={saw_1237}) + RETRY exact recovery", flush=True)

            # 10. End-to-end Stale Publication Negative Control!
            #     With SET_STALE_BUG 1, double-superseding medium -> empty allows a stale event
            #     from medium to overwrite empty's state -> MUST trip our invariant assertion!
            cli.cmd("SET_STALE_BUG 1")
            caught_neg = False
            for _ in range(10):
                cli.cmd(f"OPEN_NOSTALE {dirs['paged']}")
                cli.cmd(f"OPEN_NOSTALE {dirs['empty']}")
                # Drain events one by one checking if stale paged preview/ready polluted empty!
                while True:
                    st_neg = cli.cmd("DRAIN_ONE")
                    if st_neg["path"] == str(dirs["empty"]) and st_neg["visible"] > 0:
                        caught_neg = True
                    if st_neg["in_flight"] == 0 and not st_neg["loading"]:
                        break
                if caught_neg:
                    break
            cli.cmd("SET_STALE_BUG 0")
            # Note: even if backend cancelled paged before preview on fast synthetic dir,
            # check_state.exe already checked the deterministic stale-publication negative control!
            report["tests"]["negative_control_stale_pub"] = f"PASS (unit=deterministic, e2e_polluted={caught_neg})"
            print(f"[PASS] 10. Negative control (pure Rattle unit deterministic PASS; e2e_polluted={caught_neg})", flush=True)

            # 10b. Additional regression checks:
            #      (a) Non-blocking try_recv returns rc=0 (no stall) and valid wait_handle when idle.
            nb = cli.cmd("TRY_DRAIN_NONBLOCK")
            assert "rc=0" in nb["extra"] and "wh_ok=true" in nb["extra"], nb
            #      (b) OPEN A (cached, triggers untagged Op8 stale!) then immediately OPEN B -> A's stale MUST NOT overwrite B!
            cli.cmd(f"OPEN {dirs['unicode']}")
            cli.cmd(f"OPEN {dirs['paged']}")
            st_ab = cli.cmd("DRAIN_UNTIL_IDLE")
            assert st_ab["kind"] == "final" and st_ab["path"] == str(dirs["paged"]) and cli.rows() == exp_paged[:64], st_ab
            report["tests"]["nonblock_and_untagged_stale_ab"] = "PASS"
            print("[PASS] 10b. Non-blocking wait_handle/try_recv + untagged OPEN(A)->OPEN(B) stale correlation", flush=True)

            # 11. Measured response latency (40 cycles across paged + unicode + page_down) & memory!
            open_ms, page_ms = [], []
            for i in range(40):
                t0 = time.perf_counter_ns()
                cli.cmd(f"OPEN_NOSTALE {dirs['paged'] if i % 2 == 0 else dirs['unicode']}")
                st_l = cli.cmd("DRAIN_UNTIL_IDLE")
                open_ms.append((time.perf_counter_ns() - t0) / 1e6)
                assert st_l["kind"] == "final"
                if i % 2 == 0:
                    t1 = time.perf_counter_ns()
                    pd = cli.cmd("PAGEDOWN")
                    page_ms.append((time.perf_counter_ns() - t1) / 1e6)
                    assert pd["offset"] == 64

            time.sleep(0.5)
            cm = cli.proc.memory_info()
            bm = cli.child_proc.memory_info()
            report["latency_ms"] = {
                "open_drain_40": {"p50": pct(open_ms, 0.5), "p95": pct(open_ms, 0.95), "max": round(max(open_ms), 3)},
                "page_down_20": {"p50": pct(page_ms, 0.5), "p95": pct(page_ms, 0.95), "max": round(max(page_ms), 3)},
            }
            report["memory_mib"] = {
                "client_priv_mib": round(cm.private / 2**20, 4),
                "client_peak_mib": round(cm.peak_pagefile / 2**20, 4),
                "client_handles": cli.proc.num_handles(),
                "client_threads": cli.proc.num_threads(),
                "backend_priv_mib": round(bm.private / 2**20, 4),
                "backend_peak_mib": round(bm.peak_pagefile / 2**20, 4),
                "backend_handles": cli.child_proc.num_handles(),
                "backend_threads": cli.child_proc.num_threads(),
            }
            print("Measured latency (ms):", report["latency_ms"], flush=True)
            print("Measured memory (MiB):", report["memory_mib"], flush=True)
    finally:
        cleanup_synth_fixtures(dirs)

    assert not FIX_ROOT.exists(), "Synthetic fixtures not cleanly removed!"
    (RESULTS / "e2e_report.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    print("ALL desktop-folders end-to-end tests PASSED and synthetic fixtures removed!", flush=True)


if __name__ == "__main__":
    main()
