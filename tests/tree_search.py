"""End-to-end pipe test. The large run creates 100,000 independent NTFS files."""
import json
import os
from pathlib import Path
import statistics
import struct
import subprocess
import sys
import tempfile
import time
import psutil
from launcher import runtime_hashes

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"


class Engine:
    def __init__(self, root, runtime=BUILD):
        self.root = root
        self.process = subprocess.Popen([runtime / "folder_backend.exe"], stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE, creationflags=subprocess.CREATE_NO_WINDOW)

    def close(self):
        self.process.stdin.close()
        assert self.process.wait(5) == 0

    def page(self, query="", flags=6, skip=0, force=False, take=64, invalid=False):
        body = struct.pack("<BIIB", 13 if force else 12, skip, take, flags)
        body += str(self.root).encode() + b"\0" + query.encode()
        start = time.perf_counter_ns()
        self.process.stdin.write(struct.pack("<I", len(body)) + body)
        self.process.stdin.flush()
        h = struct.unpack("<11Q", self.process.stdout.read(88))
        assert h[3] <= 65536
        data = self.process.stdout.read(h[3])
        elapsed = (time.perf_counter_ns() - start) / 1e6
        assert len(data) == h[3]
        if invalid:
            assert h[0] == 12 and h[9] and not data, h
            return
        assert h[0] in (1, 2, 3) and h[9] == 0, h
        if flags&128:
            assert 2<=h[2]<=500003, h
            skip=h[2]//2-1
            assert skip%take==0 and (not skip or skip<h[1]), h
        else:
            assert h[2]<=1, h
        rows = []
        while data:
            n, size, modified, attr = struct.unpack_from("<IQQI", data)
            assert 0 < n <= len(data)-24
            rows.append((data[24:24+n].decode(), size, modified, attr))
            data = data[24+n:]
        assert len(rows) == min(take, max(0, h[1]-skip))
        return h, rows, elapsed


def small(runtime=BUILD):
    with tempfile.TemporaryDirectory(dir=BUILD, prefix="tree-unit-") as tmp:
        root = Path(tmp)
        d = root / "Музика"
        d.mkdir()
        (d / "Track 12.mp3").write_bytes(b"abc")
        (d / "Track 2.MP3").touch()
        (root / "Track 2.MP3").touch()
        engine = Engine(root, runtime)
        try:
            for flags in [3, 7, 64, 255]:
                engine.page(flags=flags, invalid=True)
            engine.page(take=65, invalid=True)
            engine.page("bad\0tail", invalid=True)
            assert engine.page("MP3", 2)[0][1] == 1
            assert engine.page("МУЗ", 5)[1][0][0] == d.name
            assert [r[0] for r in engine.page("track MP3")[1]] == [
                "Track 2.MP3", "Музика\\Track 2.MP3", "Музика\\Track 12.mp3"]
            for q, expected in [("track",3),("track 1",1),("track 12",1),("track 122",0),("track",3)]:
                assert engine.page(q)[0][1] == expected
            assert engine.page("bytes 3 track 12")[0][1] == 1
            assert engine.page("=Track 2.mp3")[0][1]==2
            assert engine.page("=Track 2")[0][1]==0
            assert engine.page("=Track 2.MP3")[0][1]==2
            assert engine.page("Музика MP3")[0][1]==2
            (d / "Vágar.md").touch()
            assert engine.page("vagar")[0][1]==1
            assert engine.page("=Vagar.md")[0][1]==0
            assert engine.page("=VÁGAR.md")[0][1]==1
            engine.page("x",134,invalid=True)
            engine.page("x\0",134,invalid=True)
            engine.page("x\0a\0b",134,invalid=True)
            for k in range(4):
                order=4|(k<<3)
                a=engine.page(flags=order,force=True)[1]
                b=engine.page(flags=order|32)[1]
                assert b[0][3]&16 and b==engine.page(flags=order|32,force=True)[1]
                assert engine.page(flags=order)[1]==a
            deep_query=engine.page("track")[1]
            engine.root=d
            assert engine.page("\0Track 12.mp3",128)[1][1][0]=="Track 12.mp3"
            engine.root=root
            h, restored, _=engine.page("track")
            assert h[0]==2 and restored==deep_query
            (d / "added.txt").touch()
            assert engine.page("added")[0][1] == 1
            (d / "added.txt").rename(d / "moved.txt")
            assert engine.page("added")[0][1] == 0
            (d / "moved.txt").unlink()
            assert engine.page("moved")[0][1] == 0
            # Within MAX_PATH for the directory, too long for a result file.
            deep=root/("x"*140)
            deep.mkdir()
            longpath="\\\\?\\"+str(deep/("n"*110))
            with open(longpath, "xb"): pass
            assert engine.page(force=True)[0][2] == 1
            os.unlink(longpath)
            deep.rmdir()
            d.rename(root / "renamed")
            assert any(r[0].startswith("renamed\\") for r in engine.page()[1])
            assert engine.page(skip=0xffffffff)[1] == []
        finally:
            engine.close()


def reversals(engine):
    """All samples here change direction only, never the primary column."""
    data={}
    for key,name in enumerate(("name","date","size","kind")):
        flags=6|(key<<3)
        engine.page(flags=flags)
        times=[]
        for n in range(10):
            h, rows, elapsed=engine.page(flags=flags | (32 if n%2==0 else 0))
            assert h[:3]==(2,100000,0) and len(rows)==64
            times.append(elapsed)
        data[name]=statistics.median(times)
    return data


def large():
    hashes = runtime_hashes()
    with tempfile.TemporaryDirectory(dir=BUILD, prefix="tree-100k-") as tmp:
        root = Path(tmp)/"Files"
        exts = ("csv", "txt", "pdf", "png", "md")
        entries = []
        print("Creating 100,000 files", flush=True)
        for batch in range(100):
            folder = root / f"Collection {batch//10}" / f"Set {batch:02}"
            folder.mkdir(parents=True)
            for i in range(1000):
                number = 1000*batch+i
                size = number % 73
                extension = exts[i % len(exts)]
                path = folder / f"Study {i}.{extension}"
                with path.open("xb") as f:
                    f.write(b"x"*size)
                timestamp = 1700000000 + (number * 7937) % 100000
                os.utime(path, (timestamp, timestamp))
                entries.append((str(path.relative_to(root)), i, size, extension, timestamp))
        print("Checking cold build, pagination, and all sort directions", flush=True)
        engine = Engine(root)
        try:
            h, _, cold = engine.page()
            assert h[:3] == (1, 100000, 0), h
            sorts = {}
            # Natural tie order is always ascending, even for descending metadata.
            # Verify every ID across the page boundaries for the default order.
            base = sorted(entries, key=lambda e:(e[1], e[0]))
            pages = []
            for offset in range(0, 100000, 64):
                h, rows, ms = engine.page(skip=offset)
                assert h[:3] == (2, 100000, 0)
                assert [(r[0],r[1],r[2]) for r in rows] == [
                    (p, s, (t+11644473600)*10000000) for p, _, s, _, t in base[offset:offset+64]]
                pages.append(ms)
            checked=0
            for order, field in enumerate([1, 4, 2, 3]):
                for rev in (False, True):
                    flags = 6 | order << 3 | int(rev) << 5
                    expected = sorted(base, key=lambda e:e[field], reverse=rev)
                    for offset in [*range(0,100000,64),63,17056,50000,99950]:
                        if offset%64==0: checked+=1
                        h, rows, ms = engine.page(flags=flags, skip=offset)
                        assert h[:3] == (2, 100000, 0)
                        assert [r[0] for r in rows] == [e[0] for e in expected[offset:offset+64]]
                        if offset == 0:
                            sorts[f"{['name','date','size','kind'][order]}_{'desc' if rev else 'asc'}"] = ms
            assert checked==8*len(pages)
            # The same filename in 100 folders straddles a page boundary.
            exact=[]
            for i in range(200):
                q=i*5+2
                h, matched, timing=engine.page(f"=STUDY {q}.pdf")
                assert h[:3]==(2,100,0) and len(matched)==64
                assert [row[0] for row in matched]==[entries[1000*j+q][0] for j in range(64)]
                exact.append(timing)
            last=entries[99987][0]
            h, rows, _=engine.page("=Study 987.pdf\0"+last,134)
            assert h[1:3]==(100,130) and rows[-1][0]==last and len(rows)==36
            h, rows, _=engine.page("\0"+last,134)
            assert last in [r[0] for r in rows] and (h[2]//2-1)%64==0
            assert engine.page("Set 99 987.pdf")[0][1]==1
            assert engine.page("kind:imag")[0][1]==0
            assert engine.page("kind:image")[0][1]==20000
            assert engine.page("kind:doc 987.pdf")[0][1]==100
            # Rotate all eight orders so every measured request must resort.
            # A previously reused ascending order must never count as a sort.
            samples = {key: [] for key in sorts}
            for _ in range(5):
                for i, key in enumerate(samples):
                    flags = 6 | ((i//2)<<3) | ((i%2)<<5)
                    h, _, ms = engine.page(flags=flags)
                    assert h[:3] == (2, 100000, 0)
                    samples[key].append(ms)
            engine.page()
            queries = []
            for i in range(5):
                for q, n in (("study", 100000), ("STUDY .csv", 20000), ("987.png", 0),
                             ("Study 987.pdf", 100), ("not-found", 0)):
                    h, rows, ms = engine.page(q)
                    assert h[:3] == (2, n, 0), (h, q)
                    queries.append(ms)
            flips=reversals(engine)
            peak = psutil.Process(engine.process.pid).memory_info().peak_wset
            baseline=Path(os.environ["RWD_BASELINE"]).resolve() if "RWD_BASELINE" in os.environ else None
            prior_times=None
            prior_hash=None
            if baseline is not None:
                import hashlib
                prior_hash=hashlib.sha256((baseline/"folder_backend.exe").read_bytes()).hexdigest()
                old=Engine(root,baseline)
                try:
                    prior_times=reversals(old)
                finally:
                    old.close()
            # Direction trials end on Kind. Return to Name before timing the
            # watched edit so the sample doesn't also include a column change.
            assert engine.page("Study 5.csv")[0][:3]==(2,10000,0)
            target = root / entries[1005][0]
            target.write_bytes(b"updated")
            h, rows, patch = engine.page("Study 5.csv")
            assert h[:3] == (3, 10000, 0) and dict((r[0],r[1]) for r in rows)[entries[1005][0]] == 7, h
            # A new row at the beginning invalidates every old ID in that folder.
            changed = target.with_name("A new first file.csv")
            changed.touch()
            h, rows, _ = engine.page()
            assert h[1] == 100001 and rows[0][0] == str(changed.relative_to(root))
            changed.unlink()
            for order in range(4):
                flags = 6 | order << 3
                engine.page(flags=flags)
                target.write_bytes(b"updated" * (order+2))
                live, got, _ = engine.page(flags=flags)
                check, reference, _ = engine.page(flags=flags, force=True)
                assert live[1:3] == check[1:3] and got == reference
            h, _, forced = engine.page(force=True)
            assert h[:3] == (1, 100000, 0)
            scan = []
            for _ in range(5):
                start = time.perf_counter_ns()
                matches = [f for _, _, files in os.walk(root) for f in files if "987.pdf" in f.lower()]
                scan.append((time.perf_counter_ns()-start)/1e6)
                assert len(matches) == 100
            single = []
            for _ in range(15):
                engine.page("not-found")
                h, _, ms = engine.page("987.pdf")
                assert h[:3] == (2, 100, 0)
                single.append(ms)
        finally:
            engine.close()
        import explorer
        ui = explorer.run(Path(tmp), large=True)
    assert hashes == runtime_hashes()
    report = dict(**ui, inputs_sha256=hashes, files=100000, subdirectories=110, pages_checked=len(pages),
                  ordered_pages_checked=checked, exact_median_ms=statistics.median(exact),
                  direction_change_ms=flips, previous_direction_change_ms=prior_times,
                  previous_backend_sha256=prior_hash,
                  cold_ms=cold, forced_ms=forced, sort_ms={k:statistics.median(v) for k,v in samples.items()}, sort_trials_ms=samples,
                  distinct_query_median_ms=statistics.median(queries),
                  page_median_ms=statistics.median(pages), update_ms=patch, peak_working_set_bytes=peak,
                  os_walk_987_pdf_ms=statistics.median(scan), indexed_987_pdf_ms=statistics.median(single))
    print(json.dumps(report, indent=2))
    (ROOT/"results/tree-search.json").write_text(json.dumps(report, indent=2)+"\n")


if __name__ == "__main__":
    small()
    if "--100k" in sys.argv:
        large()
    print("Tree search passed")
