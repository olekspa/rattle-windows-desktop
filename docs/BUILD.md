# Build and test on Windows x64

Install Python 3.12 x64 and Visual Studio 2022 or later (the Build Tools edition works too). Select **Desktop development with C++**, the x64 compiler and a Windows SDK with the C++/WinRT headers. Open PowerShell in the extracted source or repository root. Keep the path short enough for traditional Windows paths.

## Build

```powershell
python -B build.py
& '.\build\Rattle Desktop.exe' --explorer
```

The build looks for an x64 Developer Command Prompt or the latest compatible installation through `vswhere.exe`. It compiles the C17 and C++20 host with MSVC and links both Rattle programs against it. The three runtime files must stay together. Quit any running copy from this directory before rebuilding.

The first run of [toolchain.py](../toolchain.py) downloads [Rattle-Windows-x64-v0.1.0-preview.1.zip](https://github.com/olekspa/rattle-windows-compiler/releases/download/v0.1.0-preview.1/Rattle-Windows-x64-v0.1.0-preview.1.zip) into `.tools`. The expected archive SHA-256 is `88e0e10a68ed05d95655baf5d0835b70a345d5e27f168d49a8d77be9abff5c4b`. For an offline build, place the same ZIP in `.tools` first. The build checks the pinned manifest and every extracted file before using the kit. If verification fails, move the damaged cache aside and restore a clean copy.

The Rattle programs use whole-program optimization. Allow several GB of free memory and commit space. A compiler note about baseline generation of `core::slice::words::read_lanes` is expected on this kit. The GUI uses the Windows subsystem, an 8 MiB stack reservation and a 2 MiB initial commitment. `--full-commit` retains the compiler's original commitment for measurement.

## Check a change

The app build needs no pip packages. Integration tests require pywin32 and psutil. Install them in a virtual environment.

```powershell
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install --only-binary=:all: -r requirements-test.txt
.\.venv\Scripts\python.exe -B check.py
```

Use the same Python interpreter for the commands below. Keep assertions enabled. Each check mode builds from source.

| Command | Coverage |
| --- | --- |
| `python -B check.py --headless` | Both native executables, Rattle logic, recursive search and the independent folder protocol client. Also runs on GitHub Actions. |
| `python -B check.py` | Adds isolated Windows UI checks, gallery, file operations, crash recovery and seven stress cases. Requires a signed-in desktop. |
| `python -B check.py --full` | Adds app discovery, two or more monitors, performance comparisons, the 100,000-file NTFS test, packaging and extracted-app checks. |

The full suite needs a populated Start menu with more than 20 shortcuts, packaged apps, Windows PowerShell with Get-StartApps, an active window, two displays and enough room to create 100,000 temporary files. It launches only test fixtures, creates disposable Win32 desktops and uses hidden windows for read-only measurements. It never switches the input desktop. Run one suite at a time. Reports go under `results`, `build` and `tests/stress/results`.

For focused checks run `python -B build.py test` or a script such as `python -B tests/gallery.py` after building. The benchmarks use a checked-in [Rattle baseline](../tests/baseline/search.rt) and a same-build comparison for GUI timing. Set `RWD_BASELINE` only to a trusted extracted build containing all three runtime files to compare another revision. These benchmarks execute that build.

## Package

After a full pass, `dist` holds a portable preview ZIP, an independent source ZIP and SHA256SUMS.txt. Run `python -B package.py` and `python -B tests/validate_zip.py` to repackage without rebuilding. Packaging rejects test results from a different executable, host DLL or folder helper. Validation checks the archive contents and hashes, then launches a temporary extracted copy and exercises the UI and search protocol.

The screenshot exporter in `tests/screenshots.ps1` writes local PNGs from synthetic test captures. Review them for machine-specific information before updating documentation.
