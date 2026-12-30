"""Compile a pinned prior version and the candidate with the same compiler and driver."""
import hashlib
import json
from pathlib import Path
import statistics
import subprocess as sp
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from build import compile_rt
from launcher import runtime_hashes

BASE = 'cd974118de6b114c80b03c9de222f524a89ade3b'
KINDS = ['search', 'pinned_search', 'group_16_displays', 'join_apps', 'group_3_displays']
OLD = {
    'apps': '''
pub fn matches(apps: &[App], data: &[Entry], q: &[u16], scope: u32) -> Vec<u32> {
    view(apps, &crate::search::matches(data,q), scope, q.is_empty())
}
''',
    'taskbar': '''
pub fn groups(snapshot: &[(u32,u64,u32)], displays: u32) -> Vec<Vec<u32>> {
    let mut result = Vec::new();
    for d in 0..displays { result.push(tasks(snapshot,d)); }
    result
}
'''}


def prepare(folder, prior):
    folder.mkdir()
    for module in ('search', 'apps', 'taskbar'):
        name = f'src/{module}.rt'
        if prior:
            raw = (ROOT/'tests/baseline'/f'{module}.rt').read_bytes()
            raw += OLD.get(module, '').encode()
        else:
            raw = (ROOT/name).read_bytes()
        (folder/(module+'.rt')).write_bytes(raw)
    src, exe = folder/'speed.rt', folder/'speed.exe'
    src.write_bytes((ROOT/'tests/speed.rt').read_bytes())
    compile_rt(src, exe)
    return exe


def sample(exe):
    rows = {}
    for line in sp.check_output([exe], timeout=30, creationflags=sp.CREATE_NO_WINDOW).splitlines():
        n, kind, ops, ns, digest = map(int, line.split())
        rows[f'{KINDS[kind]}_{n}'] = dict(us=ns/ops/1000, digest=digest, ops=ops)
    assert len(rows) == len(KINDS)*2
    return rows


def main():
    with tempfile.TemporaryDirectory(dir=ROOT/'build', prefix='speed-') as directory:
        root = Path(directory)
        exes = {name: prepare(root/name, name == 'prior') for name in ('prior', 'candidate')}
        runs = []
        for i in range(12):
            order = list(exes) if i%2 == 0 else list(reversed(exes))
            pair = {name: sample(exes[name]) for name in order}
            for key, row in pair['prior'].items():
                for field in ('ops', 'digest'):
                    assert row[field] == pair['candidate'][key][field], (key, field, pair)
            if i >= 2:
                runs.append(pair)
        medians = {}
        for key in runs[0]['prior']:
            a, b = (statistics.median(pair[name][key]['us'] for pair in runs) for name in exes)
            medians[key] = dict(prior_us=round(a,3), candidate_us=round(b,3), ratio=round(a/b,3))
            print(f'{key:26s} {a:9.3f} -> {b:9.3f} us   {a/b:.2f}x')
        report = dict(baseline=BASE, inputs_sha256=runtime_hashes(), medians=medians, pairs=runs,
                      drivers_sha256={key: hashlib.sha256(exe.read_bytes()).hexdigest()
                                      for key, exe in exes.items()})
        (ROOT/'results/speed.json').write_text(json.dumps(report, indent=2)+'\n')


if __name__ == '__main__':
    main()
