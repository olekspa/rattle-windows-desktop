# Rattle Windows Desktop

[![Windows build and tests](https://github.com/olekspa/rattle-windows-desktop/actions/workflows/windows.yml/badge.svg)](https://github.com/olekspa/rattle-windows-desktop/actions/workflows/windows.yml)

Find a running window, launch an app or search a folder from one native Windows workspace. Give each monitor its own taskbar, move windows between displays, or browse images and documents with a preview.

**Experimental Windows x64 preview.** The long-term goal is a complete desktop shell. Today the app runs alongside Explorer. Closing it removes the extra bars. It leaves your sign-in shell, startup list, existing taskbar and Windows pins in place.

**[Download Preview 1 for Windows x64](https://github.com/olekspa/rattle-windows-desktop/releases/download/v0.1.0-preview.1/Rattle-Desktop-preview.zip)** · [Release notes and checksums](https://github.com/olekspa/rattle-windows-desktop/releases/tag/v0.1.0-preview.1)

Choose **Extract All**, open the extracted **Rattle Desktop** folder and double-click **Rattle Desktop.exe**. Keep the two companion files beside it. The preview is unsigned. No installer, compiler or Python installation is needed.

![Rattle Desktop showing a gallery of sample files with a preview and shortlist](docs/images/gallery.png)

[Using the desktop](docs/USAGE.md) · [Build and tests](docs/BUILD.md) · [How it works](docs/ARCHITECTURE.md) · [Roadmap](docs/ROADMAP.md)

## Build and run

Use Windows 11 x64, Python 3.12 x64 and Visual Studio 2022 or later (the Build Tools edition works too) with **Desktop development with C++**, the x64 MSVC tools and a Windows SDK with C++/WinRT headers. Run in PowerShell from a local folder.

```powershell
git clone https://github.com/olekspa/rattle-windows-desktop.git
cd rattle-windows-desktop
python -B build.py
& '.\build\Rattle Desktop.exe'
```

The first build downloads the [public Rattle Windows x64 compiler kit](https://github.com/olekspa/rattle-windows-compiler/releases/tag/v0.1.0-preview.1) and verifies its SHA-256 before extraction. Subsequent builds use the verified local cache. A source ZIP works too. No other checkout, compiler build, Rust installation or WSL is required.

To run on a second Windows machine, copy **Rattle Desktop.exe**, **desktop_host.dll** and **folder_backend.exe** from `build` into the same folder. The app runs without the compiler, Python, administrator rights or a service. For redistribution use the [checked package](docs/BUILD.md) with its notices. The Windows build is unsigned and uses Rattle's `--unproved` mode.

## Try it

| Keys | Action |
| --- | --- |
| Ctrl+1 | Find windows by title or process. Tile a window or move it to another monitor. |
| Ctrl+2 | Search shortcuts and packaged apps. F7 pins a result inside Rattle. |
| Ctrl+3, Ctrl+L | Enter a local folder. Select **Subfolders** to search the tree. |
| G, L, Space | Switch between Gallery and List, or open Quick Look. |
| F8 | Toggle Ctrl+Alt+Space for this session. A conflict leaves the shortcut unregistered. |
| F9, F10 | Toggle the compact task strip or the per-monitor taskbars. |
| F11 | Switch between dark and light themes. |
| Alt+F4 | Close the workspace and its taskbars. |

![Taskbar for one display with sample running windows](docs/images/display-bar.png)

For a folder browser window, run `& '.\build\Rattle Desktop.exe' --explorer`. The file index is held in memory. The gallery handles images, the first page of a PDF and short text previews. Some file actions still use Explorer. The optional taskbars float over other windows and do not reserve space.

## Search measurements

On one Windows 11 x64 machine, the [100,000-file test](tests/tree_search.py) checked 12,504 ordered result pages across four columns in both directions. Building the initial index and returning the first page took 70 ms. The median of 25 rotating queries was 1.81 ms in the helper, and ten list-view queries took 12.61 ms at the median until the correct rows and count were available.

These measurements used synthetic NTFS files with a warm filesystem cache. They exclude final painting and thumbnail decoding. Run `python -B tests/tree_search.py --100k` after building and installing test dependencies to measure another system.

## Contributing

Start with a small change and the [matching test](docs/BUILD.md). Include the Windows version, steps to reproduce and observed result for a bug. Use synthetic files in screenshots and leave personal paths, app lists and window titles out of reports. Changes that affect the sign-in shell need a separate recovery plan and isolated testing.

Original project code is licensed under [Apache 2.0](LICENSE). See [NOTICE](NOTICE) and the [Glint notice](docs/GLINT-LICENSE.txt). This is an independent project.
