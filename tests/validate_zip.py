"""Validate archive bytes and launch only the workspace-built preview in hidden sample mode."""
import argparse, hashlib, json, re, tempfile, zipfile
from pathlib import Path, PurePosixPath
import sys, posixpath
import smoke
import folder_search
import explorer
import gallery
import tree_search

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root))
from package import DIST, PREVIEW, SOURCE, preview_files, source_files


def check():
    if not __debug__:
        raise SystemExit("Enable Python assertions for validation")
    lines = (DIST/"SHA256SUMS.txt").read_text(encoding="ascii").splitlines()
    assert len(lines) == 2
    for line, archive, contents in zip(lines, (PREVIEW, SOURCE), (preview_files, source_files)):
        digest, name = line.split("  ", 1)
        assert name == archive and hashlib.sha256((DIST/name).read_bytes()).hexdigest() == digest
        with zipfile.ZipFile(DIST/name) as z:
            assert z.testzip() is None
            expected = contents()
            assert len(z.namelist()) == len(expected)
            for rel, data in expected.items():
                assert z.read("Rattle Desktop/" + rel) == data
                if rel.endswith(".py"):
                    compile(data, rel, "exec")
                if rel.endswith(".md"):
                    for url in re.findall(r'\]\(([^)]+)\)', data.decode("utf8")):
                        if "://" in url or url.startswith("#"):
                            continue
                        path = posixpath.normpath(posixpath.join(posixpath.dirname(rel), url.split("#")[0]))
                        assert path in expected, (rel, url)
    with tempfile.TemporaryDirectory(prefix='portable-',dir=root/'build') as d:
        with zipfile.ZipFile(DIST/PREVIEW) as z:
            assert z.testzip() is None
            for item in z.namelist():
                path = PurePosixPath(item)
                assert not path.is_absolute() and '..' not in path.parts and ':' not in item and '\\' not in item
                assert path.parts[0]=='Rattle Desktop'
            z.extractall(d)
        runtime = Path(d)/'Rattle Desktop'
        lines = (runtime/'sha256.txt').read_text(encoding='utf8').splitlines()
        assert len(lines)==len([p for p in runtime.rglob('*') if p.is_file()])-1
        for line in lines:
            digest, name = line.split('  ',1)
            path=(runtime/name).resolve()
            assert runtime.resolve() in path.parents
            assert hashlib.sha256(path.read_bytes()).hexdigest()==digest, name
        for name in ('Rattle Desktop.exe','desktop_host.dll','folder_backend.exe'):
            assert (root/'build'/name).read_bytes()==(runtime/name).read_bytes()
            reports=['workspace','launcher','discovery-cost','stress','folder-search','speed','desktop-speed',
                     'memory','smoke','sample','gallery','explorer','tree-search']
            for report in reports:
                tested=json.loads((runtime/'results'/(report+'.json')).read_text(encoding='utf8'))
                assert tested['inputs_sha256'][name]==hashlib.sha256((runtime/name).read_bytes()).hexdigest()
        smoke.EXE=runtime/'Rattle Desktop.exe'
        smoke.args=argparse.Namespace(isolated=None)
        result = smoke.exercise(True)
        folder_search.private_ui(runtime)
        folder_search.protocol(runtime)
        tree_search.small(runtime)
        assert explorer.test(runtime)["restart_once"]
        assert gallery.test(runtime)["drag_to_shortlist"]
        print(json.dumps(dict(matched_files=len(lines),sample=result,folder_search=True,gallery=True),indent=2))
if __name__=='__main__':
    check()
