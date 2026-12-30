"""Build the separate headless client and run it against the public desktop backend."""
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1]))
from build import compile_rt


if __name__ == "__main__":
    build = HERE / "build"
    build.mkdir(exist_ok=True)
    compile_rt(HERE / "src/check_state.rt", build / "check_state.exe")
    subprocess.run(["cmd.exe", "/d", "/c", "native.cmd"], cwd=HERE, check=True)
    compile_rt(HERE / "src/client.rt", build / "folder_client.exe", build / "folder_pipe.dll")
    subprocess.run([sys.executable, "-X", "utf8", "-B", str(HERE / "e2e_test.py")],
                   cwd=HERE, timeout=120, check=True)
