"""Build the Rattle executables and their Win32 host on Windows x64."""
import argparse
from pathlib import Path
import struct
import subprocess as sp
from toolchain import ROOT, ensure_kit

BUILD = ROOT / 'build'
LIBS = 'core,os,access,heap,global,alloc,std'


def compile_rt(src, exe, image=None, *, gui=False, full_commit=False):
    kit = ensure_kit()
    flags = ['--target', 'x86_64-windows', '--library-crates', LIBS, '--crate-name', 'app']
    deps = [v for name in LIBS.split(',') for k in ('interface', 'codegen-interface')
            for v in ('--'+k, kit/'std'/(name+'.'+k))]
    libs = [kit/'lib'/(name+'.rtb') for name in LIBS.split(',')]
    obj = exe.with_suffix('.object')
    bodies = exe.with_suffix('.bodies')

    def step(action, path, *args):
        sp.run([kit/'rattle.exe', action, *flags, '--output', path, *args],
               cwd=exe.parent, check=True)

    step('bodies', bodies, *deps, src)
    step('object', obj, *deps, '-O3', '--whole-program', '--no-fallback', bodies, *libs)
    step('link', exe, '--unproved', '--table-space', '1048576',
         *(['--image', image] if image else []), obj)
    if gui:
        data = bytearray(exe.read_bytes())
        header = struct.unpack_from('<I', data, 60)[0]
        if (data[header:header+4] != b'PE\0\0' or struct.unpack_from('<H', data, header+24)[0] != 0x20b
                or struct.unpack_from('<H', data, header+92)[0] != 3):
            raise ValueError('Expected Windows console PE32+')
        struct.pack_into('<H', data, header+92, 2)
        # Preserve the stack reservation. The runtime reads StackLimit from the TEB.
        if struct.unpack_from('<QQ', data, header+96) != (8388608, 8380416):
            raise ValueError('Unexpected PE stack settings')
        if not full_commit:
            struct.pack_into('<Q', data, header+104, 2097152)
        exe.write_bytes(data)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('target', choices=['all', 'test', 'backend', 'desktop'], default='all', nargs='?')
    parser.add_argument('--full-commit', action='store_true', help='Keep original GUI stack commit for benchmarking')
    args = parser.parse_args()
    BUILD.mkdir(exist_ok=True)
    (ROOT/'results').mkdir(exist_ok=True)
    ensure_kit()
    if args.target == 'test':
        compile_rt(ROOT/'src/check.rt', BUILD/'check.exe')
        sp.run([BUILD/'check.exe'], check=True)
        return
    sp.run(['cmd.exe', '/d', '/c', 'native.cmd'], cwd=ROOT, check=True)
    image = BUILD/'desktop_host.dll'
    if args.target in ('all', 'backend'):
        compile_rt(ROOT/'src/backend/main.rt', BUILD/'folder_backend.exe', image)
    if args.target in ('all', 'desktop'):
        compile_rt(ROOT/'src/main.rt', BUILD/'Rattle Desktop.exe', image, gui=True, full_commit=args.full_commit)


if __name__ == '__main__':
    main()
