"""Build and check the native Windows desktop in a single process pipeline."""
import argparse
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent


def run(script, *args):
    print(f"\n=== {script} {' '.join(args)} ===", flush=True)
    subprocess.run([sys.executable, "-X", "utf8", "-B", script, *args], cwd=ROOT, check=True, timeout=900)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--headless", action="store_true", help="Skip desktop integration tests")
    mode.add_argument("--full", action="store_true", help="Include multi-monitor, large directory and performance tests")
    args = parser.parse_args()
    run("build.py")
    run("build.py", "test")
    run("tests/tree_search.py")
    run("tests/client/run.py")
    if not args.headless:
        for suite in ("folder_search", "explorer", "gallery", "isolated", "stress/stress_runner"):
            run(f"tests/{suite}.py")
    if args.full:
        for suite in ("launcher", "workspace", "smoke", "memory", "discovery_cost", "speed", "desktop_speed"):
            run(f"tests/{suite}.py")
        run("tests/tree_search.py", "--100k")
        run("package.py")
        run("tests/validate_zip.py")
    print("All selected checks passed.", flush=True)


if __name__ == "__main__":
    main()
