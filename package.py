"""Package checked Windows binaries and the independently buildable source tree."""
import hashlib
import json
import zipfile

from toolchain import ROOT, ensure_kit

DIST = ROOT / "dist"
RUNTIME = ("Rattle Desktop.exe", "desktop_host.dll", "folder_backend.exe")
REPORTS = ("workspace", "launcher", "discovery-cost", "stress", "folder-search", "speed",
           "desktop-speed", "memory", "smoke", "sample", "gallery", "explorer", "tree-search")
PREVIEW = "Rattle-Desktop-preview.zip"
SOURCE = "Rattle-Desktop-source.zip"


def sha(data):
    return hashlib.sha256(data).hexdigest()


def source_files():
    names = [".gitattributes", ".gitignore", ".github/workflows/windows.yml", "LICENSE", "NOTICE",
             "README.md", "build.py", "toolchain.py", "check.py", "package.py", "native.cmd",
             "requirements-test.txt", "tools/msvc.cmd"]
    # Only source locations, never build output, a local compiler, or the working directory.
    for subdir in ("src", "src/backend", "tests", "tests/baseline", "tests/client",
                   "tests/client/src", "tests/stress", "tests/stress/src", "docs", "docs/images"):
        for p in (ROOT / subdir).iterdir():
            if p.is_file() and p.suffix in {".md", ".txt", ".png", ".rt", ".c", ".h", ".cpp", ".py", ".cmd", ".ps1"}:
                names.append(p.relative_to(ROOT).as_posix())
    return {n: (ROOT / n).read_bytes() for n in names}


def preview_files():
    kit = ensure_kit()
    files = {name: (ROOT / "build" / name).read_bytes() for name in RUNTIME}
    for report in REPORTS:
        path = (ROOT / "tests/stress/results/stress_report.json" if report == "stress"
                else ROOT / "results" / (report + ".json"))
        data = path.read_bytes()
        result = json.loads(data)
        if report == "tree-search" and (result["files"], result["ordered_pages_checked"]) != (100000, 12504):
            raise ValueError("Run the full tree search test")
        if report == "stress":
            tests = result["tests"]
            hangs = tests["5_close_during_hung_backend"]
            broken = tests["6_broken_backends"]
            simple = [tests[k] for k in ("1_multi_page_and_rapid_burst", "2_directory_shrink_mid_page",
                      "3_close_during_real_read", "4_slow_backend_supersession", "7_deadline_and_retry")]
            if (set(hangs) != {"hang_close", "hang_startup"}
                    or any(t["rc"] or t["survivor_pids"] or t["hit_slow_shutdown_bug"] for t in hangs.values())
                    or set(broken) != {"crash_immediate", "truncated_header", "oversized_payload", "garbage_mode", "bad_rows"}
                    or any(t["status"] != "PASS" for t in simple + list(broken.values()))):
                raise ValueError("Stress tests incomplete")
        for name in RUNTIME:
            if result["inputs_sha256"][name] != sha(files[name]):
                raise ValueError(f"Stale {report} results for {name}. Run python check.py --full")
        files[f"results/{report}.json"] = data
    files["README.md"] = (ROOT / "docs/USAGE.md").read_bytes()
    files["LICENSE"] = (ROOT / "LICENSE").read_bytes()
    files["NOTICE"] = (ROOT / "NOTICE").read_bytes()
    files["docs/GLINT-LICENSE.txt"] = (ROOT / "docs/GLINT-LICENSE.txt").read_bytes()
    for p in (ROOT / "docs/images").glob("*.png"):
        files["images/" + p.name] = p.read_bytes()
    files["notices/Windows.txt"] = (kit / "NOTICE").read_bytes()
    files["notices/Rattle.txt"] = (kit / "notices/rattle/NOTICE").read_bytes()
    for p in (kit / "notices/rattle/library").rglob("*"):
        if p.is_file():
            files["notices/" + p.relative_to(kit / "notices/rattle").as_posix()] = p.read_bytes()
    files["sha256.txt"] = "".join(f"{sha(data)}  {name}\n" for name, data in sorted(files.items())).encode()
    return files


def archive(name, files):
    path = DIST / name
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for rel, data in sorted(files.items()):
            z.writestr("Rattle Desktop/" + rel, data)
    with zipfile.ZipFile(path) as z:
        if z.testzip() is not None or len(z.namelist()) != len(files):
            raise ValueError(name)
        for rel, data in files.items():
            if z.read("Rattle Desktop/" + rel) != data:
                raise ValueError(rel)
    return f"{sha(path.read_bytes())}  {name}\n"


if __name__ == "__main__":
    DIST.mkdir(exist_ok=True)
    sums = archive(PREVIEW, preview_files()) + archive(SOURCE, source_files())
    (DIST / "SHA256SUMS.txt").write_text(sums, encoding="ascii")
    print(sums, end="")
