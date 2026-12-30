# Rattle Desktop for Windows

[Source and build instructions](https://github.com/olekspa/rattle-windows-desktop) · Windows x64 preview

Open **Rattle Desktop.exe** from the extracted preview folder. Keep **desktop_host.dll** and **folder_backend.exe** beside it. Close the window or press Alt+F4 to exit. The application runs alongside Explorer. It leaves the Windows shell, sign-in settings, taskbar, startup list and system shortcuts in place. It needs no administrator rights, background service or installer. This experimental build is unsigned.

**Start with Folders.** Run `& '.\Rattle Desktop.exe' --explorer` in PowerShell or press Ctrl+3 in the app. Press Ctrl+L and enter a local folder path. Click **Subfolders** to build an index of that folder and its descendants. Type a few words and click **Date modified**, **Size** or **Kind**. Click again to reverse the order. The location under each nested result distinguishes files with identical names.

![Rattle Gallery with the preview panel open](images/gallery.png)

**Try the gallery.** Open a folder of pictures, switch to **Gallery** and click a file. Press **Space** for [Quick look](images/quick-look.png) or drag a file onto [Shortlist](images/shortlist.png). Use **Match** to find [other versions with the same name](images/matched.png). Choose **Folder** to go to the selected file. Back restores the search and selection.

[Light gallery](images/gallery-light.png) · [Recursive list](images/recursive.png) · [Settings and keyboard shortcuts](images/settings.png)

Dark mode is the default. Press **F11** or click the appearance button in the lower left for light mode. The app remembers that choice in the same directory as its own pins. On a narrow window, look for the sun or moon at the bottom of the icon rail. [Light mode](images/explorer-light.png) and [compact layout](images/narrow.png) show the same native controls.

Press **F10** in the workspace to turn on one taskbar per display. Choose **Apps** or **Windows** on a bar to bring the workspace to that screen. Press F10 again or click × on any bar to dismiss them all.

![One display taskbar with synthetic task titles and its own page controls](images/display-bar.png)

![Apps with synthetic pinned and packaged entries](images/apps.png)

## Use it

| Action | How it works |
| --- | --- |
| Find a window | Type part of its title, the process name, or both. Terms may be in any order. For example, `research notepad` finds a Notepad window titled “Research notes”. Use the arrows to choose a row. Enter or double-click asks Windows to restore and focus it. |
| Manage a selected window | On Windows or the compact strip, F2 minimizes or restores, F3 moves a normal window to the next monitor, and F4 maximizes or restores. The preview panel shows a live thumbnail where Windows permits it. Click a display in the map to choose the destination. F3 cycles by horizontal position and then vertical position. Restore maximized or minimized windows before moving them. Tile left and Tile right use the selected window’s current monitor and respect its work area. Ctrl+Shift+Left and Ctrl+Shift+Right do the same. |
| Focus on one monitor | F6 switches between all displays and this display in the window list and task strip. The filter follows the workspace as it moves. You can also type a Windows display label such as `display 2` alongside a title or process. Press F5 if a window moved without notifying the app. |
| Switch sections | Press Tab or Shift+Tab, or use Ctrl+1 for Windows, Ctrl+2 for Apps and Ctrl+3 for Folders. Ctrl+F selects the query. It carries over between sections. |
| Open an application | Ctrl+2 shows Start Menu shortcuts first. Packaged apps appear in the background. Select a trusted result and press Enter or double-click. Ctrl+Enter keeps the launcher open. F5 refreshes the list. |
| Filter apps | Use the Pinned button to switch directly between pinned and all apps. In Apps, press F6 or click the view button to cycle through All apps, Pinned, Packaged and Shortcuts. Recent lists up to 16 apps successfully launched through this session. Search applies within each view. The icon comes from the Windows shell when available. |
| Pin a favorite | When discovery finishes, press F7 or click Pin / unpin. Stars mark saved choices. With a blank search, pins appear first. Typed searches rank by match quality. |
| Browse folders | Start at Desktop, Downloads, Documents, Pictures, Music, Videos or Home. Enter descends into a directory. Ctrl+Enter opens a directory in Explorer. A file or a link is selected in Explorer. Click the folder title or press Ctrl+L for a local address. Desktop, Downloads and Documents are also available from the sidebar. |
| Search a whole folder | Type any part of a name. Separate terms with spaces to require them all, in any order. The search covers the current directory, including entries on other pages. It also matches metadata such as `folder`, `link` and `5 bytes`. Click Subfolders or press Ctrl+Shift+F to include descendants. With two or more terms in a recursive search, some words can match the parent directory. For example, `proofs cliffs` finds Cliffs in Print proofs. Common accented Latin letters accept a plain spelling. Search skips file contents. |
| Filter images or documents | Use the sidebar buttons in a wide window, or type `kind:image` or `kind:doc` followed by optional search terms. Filtering uses extensions and applies before paging. Subfolders controls the search boundary. |
| Switch layouts | **G** shows Gallery, **L** shows List and **P** toggles the preview. Small windows use Quick look for previews. A new folder initially favors Gallery when at least three images make up half or more of the regular files on page one. A manual layout choice takes precedence for the session. |
| Inspect a file | Click a thumbnail, then use Space or Quick look to enlarge it. Arrows step through the page. Use the panel arrows to browse, and Esc to close. Single-letter shortcuts work outside text entry. Ctrl+F focuses search. |
| Compare and return | Ctrl+M or Match searches this folder tree for all files with the same full filename. The `=` prefix requests a case-insensitive exact name. The panel compares up to three on the current page. Identical names do not establish identical contents. Ctrl+R or Folder opens the parent and selects the matching file, including on later pages. |
| Keep a shortlist | Use S, the star or a drag onto Shortlist to save a regular file for the session. Open Shortlist and use Enter to locate a file, or S to remove it. There are 64 slots. Saving a reference leaves the original file in place. |
| Settings | F1 opens appearance, row spacing, thumbnail and preview controls. F11 switches between light and dark. The appearance persists. Other view options last until exit. |
| Sort | Click Name, Date modified, Size or Kind, or press Ctrl+4 through Ctrl+7. Folders stay first. Date and size start descending. Kind uses the file extension. The Kind column hides on narrow screens. |
| Duplicate | With a regular file selected, click Duplicate or press Ctrl+D. The copy goes beside the original with “ - Copy” added before the extension. Existing destinations are preserved. The footer shows progress. Use Cancel or press Esc while copying to request cancellation. Movement, renaming, recycling and a general undo queue remain future work. |
| Filter by kind | Press F6 or use the view button inside a folder to cycle through All items, Folders and Files. Changing the view starts on its first page. Entering a directory starts with All items. Going up restores the parent's view. |
| Navigate a large folder | Use Prev and Next or Ctrl+Page Up and Ctrl+Page Down. Each page holds up to 64 matches, with folders first and natural name order by default. The query stays in place. Esc clears it and returns to the page where you started searching. F5 requests a fresh scan. |
| Go back | Use the header arrows or Alt+Left and Alt+Right for directory history. Esc clears a search, returns to the previous directory or minimizes the workspace, in that order. Back and Forward restore the directory, page, query, sort order, scope and selected relative path when it remains available. Esc backs out to the unfiltered parent. |
| Open a compact task strip | F9 switches to a floating strip on the current monitor. Left and Right select a task. Page Up and Page Down change pages. Enter activates the selected task. Click Workspace or press Esc or F9 to return. |
| Use multiple displays | F10 toggles the display taskbars. Each shows its own windows and pages. Click a task to switch or restore. Click the active task to minimize. Use the arrows or mouse wheel for overflow. The Apps and Windows buttons start a fresh search on that monitor. |
| Summon the workspace | F8 optionally registers Ctrl+Alt+Space for the current instance. Press F8 again or quit to release it. This starts off and the app reports a shortcut conflict. |

![Floating task strip with synthetic windows](images/strip.png)

![Local directory sorted by name](images/explorer.png)

## Display taskbars

The bars start off. Enabling them creates a floating, topmost window at the bottom of each available work area, up to 32 displays. Each bar shows up to eight tasks at once. The active task has a blue underline. A violet mark identifies a minimized task. Hover for a DWM thumbnail where Windows permits it. The popup closes on mouse leave and requests no activation. Where available the bar draws the native window class icon without messaging the owning process. Each screen keeps its own page while the workspace is minimized or another section is open. The bars omit the workspace itself. Rattle orders each screen's tasks by window identity, so switching focus alone leaves their order unchanged.

The bars reserve no screen space. They can cover the lower edge of another application. A foreground window covering a full display should hide its bar. Full-screen games and physical display changes still need hands-on testing. Use F10 or × to turn off the bars. Exiting the workspace removes all of them. No setting persists across sessions.

## How Apps works

The Apps view reads the personal and shared Start Menu folders on demand. You can search and select shortcuts as soon as they appear. A short-lived copy of the workspace then reads Windows AppsFolder and checks package IDs. Discovery has a ten-second deadline and a private job object that closes the helper if the workspace exits. The workspace keeps shortcut paths under its own control.

Rattle combines an alternate shortcut name with a package only when Windows identifies that exact package as the link target and the link has no arguments. Both names remain searchable. Shortcuts with custom arguments and unrelated apps with identical labels stay separate. If the first scan is incomplete, the available list is marked **partial**. A failed refresh of a complete list leaves that list in place with a **stale** indicator. Press F5 to retry.

Pins belong to Rattle Desktop. They leave Windows Start and taskbar pins alone. The first change saves up to 64 shortcut paths or application IDs to `%LOCALAPPDATA%\Rattle Desktop\pins-v1.bin`. A pin can launch only a matching entry in the current catalog. The app reads the latest saved choices before replacing the file. If a damaged file prevents saving, close the workspace and move the file aside to preserve it before restarting. Uninstalled apps and moved shortcuts can leave inactive pins.

Launching uses a separate copy of the executable for each request. Only one request can be pending. The same entry has a short repeat guard. The helper leaves the application running after it exits. The workspace stays responsive to new searches while Windows processes a launch. A late response leaves a new view alone. After 30 seconds or a lost reply, check whether the app appeared before retrying.

### Optional portable launcher

Create a folder called `Shortcuts` beside the executable on a fixed local drive and put your own trusted Windows `.lnk` files there. From the extracted folder, run `& '.\Rattle Desktop.exe' --portable` in PowerShell. Apps will use only this folder and its ordinary subdirectories. Pins are saved beside the executable in `pins-v1.bin`, so choose a writable location. This mode skips discovery of the personal and common Start Menus and Windows packages. The Windows and Folders views still use the live session. An optional local folder called `Files` beside the executable appears first under Folders as “Portable files”. The default launch mode ignores both extra folders.

### Optional recovery

Launch with `--guarded` or `--guarded-portable` to have a separate process wait for this workspace. An abnormal exit starts it again once. Normal closure ends the guard. Explorer continues to run during the entire session. The guard neither installs itself nor restores another shell. A real sign-in replacement still needs an independent fallback, crash-loop handling, notification routing and recovery testing.

![Workspace with synthetic windows](images/sample.png)

This build expects ordinary directories on fixed local drives. It skips traversal of reparse points and has a classic Windows path length limit. The combined app catalog is capped at 4,096 raw entries before alias merging. Shortcut traversal stops at depth eight and a 16,384-entry budget. AppsFolder supplies visible packages with valid identities. Hidden or unregistered applications may be absent. Some system, cloaked or protected windows are omitted. Windows can [deny a focus request](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setforegroundwindow). The task strip neither reserves screen space nor stays above other windows.
