# Roadmap

Rattle Windows Desktop is an opt-in workspace today. Explorer still supplies the login shell, system notification area, desktop icons and some file actions.

## Next

- Exercise window focus, packaged app activation, physical monitor changes, mixed DPI, IME input, screen readers and full-screen games on real systems.
- Extend file operations beyond the current Duplicate action. Cover rename, move, recycle, cancellation and undo with collision and interrupted-operation tests.
- Test an optional reserved work area per monitor. Verify it recovers when a bar or its process exits unexpectedly.

## Before a sign-in shell trial

Provide desktop icons, wallpaper, notification and tray integration, virtual desktop behavior and an independent way to restore Explorer. Run sign-in, lock, display reset, forced exit and crash-loop recovery tests in a disposable Windows environment. The current optional guard only restarts the workspace once.

Keep the existing alongside-Explorer mode available throughout.
