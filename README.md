# Blitter

A fast, keyboard-driven, two-sided file manager and integrated editor for macOS and Windows.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/manual/images/readme-dark.png">
  <img alt="Blitter: two sides, each with its folder tree and file list" src="docs/manual/images/readme-light.png">
</picture>

Blitter is a native file manager (Swift/AppKit on macOS, C++20/WinUI 3 on Windows) in the tradition of Directory Opus
and the Amiga: two sides next to each other, each with tabs, a folder tree and detailed file list — or an integrated
Scintilla/Lexilla code editor. The active side is the source, the other side the destination: copy, move, compare, and
edit go from one to the other, and nearly everything is a keystroke away. The name comes from the Amiga's Blitter chip,
whose job was moving blocks of memory around very fast.

It exists because Path Finder became unusable, and nothing else offers a fast, native, two-sided, keyboard-driven
workflow across both macOS and Windows.

## Download

- **[Blitter for macOS](https://github.com/gersonkurz/blitter/releases/latest)**: open the DMG and drag Blitter to
  Applications. Releases are signed with a Developer ID and notarized by Apple. Needs macOS 15 or later, on Apple
  silicon or Intel.
- **[Blitter for Windows](https://github.com/gersonkurz/blitter/releases/latest)**: run the x64 MSI installer
  (`blitter-<version>-x64.msi`). Needs Windows 10/11 (x64 or ARM64).

## What it does

- **Two sides, tabs, pane modes, several windows.** Each side has per-side tabs, independent history and recent folders,
  and can switch between `Files` and `Editor` modes with customizable per-mode split ratios and single-pane toggle.
- **Integrated Scintilla / Lexilla editor.** Multi-document tabs, syntax highlighting synced with Base16 themes, async
  large-file loading, modeless Find/Replace, in-place Filter Lines, and a dockable Output / Find-in-Files pane.
- **Fast with large folders.** Listings come straight from the kernel (`getattrlistbulk` on macOS, `FindFirstFileExW` on
  Windows), nothing blocks the window, and cloud or network folders never stall the other side.
- **Find things.** Type to highlight or filter names (fast filter), select by pattern, or search names and contents
  below a folder.
- **File operations as jobs.** Copy, move, rename, batch rename and Trash/Recycle Bin run in the background with progress
  and Cancel; Undo takes back the last one.
- **Git built in.** Working copies and their changes are colored; Log, Commit, Sync, Clone and Clean, and any change
  in your diff tool.
- **Yours to shape.** Tools, menus, shortcuts and toolbar buttons in the settings file or the Settings window;
  color schemes (Base16/Base24) for light and dark mode; separate UI and fixed-width fonts.
- **Native through and through.** macOS: Quick Look, iCloud Drive/CloudStorage, `.app` packages, Finder drag and drop.
  Windows: drives/UNC/WSL roots, OneDrive Files On-Demand, Taskbar Jump List, WinUI 3 Mica chrome.

## From the terminal, scripts and AI assistants

Blitter → **Install Command-Line Tool…** puts `blitter` on your PATH:

```
blitter .                  the active side shows the folder you are in
blitter ~/a ~/b            the left side shows ~/a, the right side ~/b
blitter --new ~/a          a new window
blitter state              both sides, as JSON
blitter mcp                an MCP server for Claude Code or Codex
```

Scripts (and a Python module) can read what each side shows, go to folders, select items and run actions. Nothing
changes files without your **Allow** in Blitter.

## The manual

**[gersonkurz.github.io/blitter](https://gersonkurz.github.io/blitter/)**: getting started, the two sides,
navigation, file operations, Find, Git, settings, tools and menus, the keyboard, automation. Its pictures are
made from Blitter itself, so they show the current version.

## Version history

The details of each release are in its [release notes](https://github.com/gersonkurz/blitter/releases).

- **0.6.0** (in progress): dual-native Windows port (C++20 / WinUI 3 + MSI installer); per-side tabs, `Files` / `Editor`
  pane modes, and customizable per-mode split ratios; integrated Scintilla/Lexilla editor with modeless Find/Replace,
  Filter Lines, and Output / Find-in-Files pane; upgraded Git Log & Git Sync windows.
- **0.5.0** (2026-11-17): drag and drop copies or moves as you choose (⇧⌘M switches); Open With and Always
  Open With in the context menu; toolbar buttons with the icons of their apps, and an icon picker; file jobs take
  turns instead of all running at once, and a Jobs window shows what runs and waits; Select Differences between
  the two sides; the version in the window title.
- **0.4.0** (2026-11-15): the first notarized release. Several windows, the `blitter` command in the terminal, a
  configurable toolbar, recent folders in the path field's menu, color schemes tried out live.
- **0.2.0** (2026-11-09): finding things (fast filter, Select by Pattern, the Find panel), Undo, Batch Rename,
  folder sizes, Git (log, commit, sync, clone, clean), the settings file and Settings window, colors and fonts,
  automation (the `blitter` tool, an MCP server, Python), and the manual.
- **0.1.0** (2026-11-01): the first version, tagged but not published as a download: two sides with folder trees
  and file lists, fast listings, live updates, copy, move, Trash and rename as background jobs, Quick Look and
  drag and drop.

There was no 0.3.0.

## Building

- **macOS:** Swift + AppKit + Obj-C++ Scintilla/Lexilla bridge. You need Xcode and
  [`just`](https://github.com/casey/just), [XcodeGen](https://github.com/yonaskolb/XcodeGen),
  [xcbeautify](https://github.com/cpisciotta/xcbeautify), SwiftFormat and SwiftLint (all in Homebrew).
- **Windows:** C++20 + WinUI 3 (`windows/Blitter.sln`) with Visual Studio 2022/2026 and Windows App SDK.

```
just run        # build and start the Debug app (macOS or Windows)
just verify     # boundary checks, build, and all tests
just            # every recipe
```

Work is coordinated in the [issues](https://github.com/gersonkurz/blitter/issues).

## License

MIT, see [LICENSE](LICENSE).
