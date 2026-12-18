# Blitter

A native, keyboard-driven two-sided file manager and integrated editor for macOS and Windows: in the tradition of
Directory Opus and Path Finder. Currently `0.6.0` (`VERSION` is the single source of truth); scope and order live in
the GitHub issues. This file is the ground rules and the decisions that hold; read it before starting any work.

## Ground rules

- **Dual native architecture (AI as the cross-platform layer):**
  - **macOS:** Swift and AppKit (`Sources/`). SwiftUI only for preferences and dialogs, never for the file list or tree.
  - **Windows:** C++20 and WinUI 3 (`windows/`). C++/WinRT + direct Win32/kernel APIs, never Qt/Electron.
  - **Shared logical spec:** `spec/features.md` classifies every feature as `cross-platform`, `platform-adapted`, `macos-only`, or `windows-only` and tracks parity. Shared conformance fixtures live in `spec/fixtures/` and are run by both platforms' test suites.
  - **Joint releases:** `VERSION` is the single source of the version for both platforms.
- **Module boundaries:** see Architecture. Core, Model and Git never import AppKit, Cocoa, SwiftUI, or WinUI/XAML headers; Model never touches views (`just check-boundaries` on macOS, `windows/scripts/check-boundaries.ps1` on Windows).
- **Every user action is a command in BlitterModel.** The UI calls commands and never changes file system state or
  model state directly. The automation socket (the `blitter` tool, MCP, Python) runs the same commands and actions.
- **Speed comes first:**
  - Enumerate with `getattrlistbulk`, not `FileManager` or per-file `URL` resource values.
  - Nothing blocking on the main thread. File system access runs in background tasks that can be cancelled.
  - The table views reuse cells. Avoid per-row allocations in hot paths.
  - Cloud and network folders must never stall the other side.
- **Safety:** deletes go to the Trash by default. Long operations go through the job queue with progress and cancel.
  Changes asked for over the automation socket need the user's Allow in Blitter.
- **Scope:** work on what the GitHub issues ask for. Record new ideas as issues (label `later` for ideas that wait
  for real use) instead of building them.
- **Manual:** a change users can see is not done until its page in `docs/manual/` says so (see Manual).

## Decisions

| Topic | Decision | Reason |
|---|---|---|
| Platform | Dual native: macOS + Windows | Native OS integration on each platform (macOS: APFS, FSEvents, File Provider, Quick Look; Windows: `FindFirstFileExW`, `ReadDirectoryChangesW`, OneDrive Files On-Demand, WinUI 3), kept in parity via `spec/features.md` and shared fixtures. |
| UI toolkit | macOS: AppKit (`NSTableView`, `NSOutlineView`, `NSSplitView`; SwiftUI only for settings/dialogs). Windows: C++20 / WinUI 3 (`ListView`, `TreeView`, custom `ScintillaWinUI`). | Smooth with 100k+ rows, native look and feel, and full keyboard control on both OSes. |
| Languages & deps | macOS: Swift + Obj-C++ bridge, Apple frameworks, TOMLKit, vendored Scintilla/Lexilla. Windows: C++20/WinRT + Win32, vendored Scintilla/Lexilla. | Direct kernel/OS API access with minimal third-party dependencies. |
| Automation | A local transport (Unix domain socket on macOS, per-user Named Pipe on Windows) with an MCP server, the `blitter` CLI and a Python module; no built-in scripting language | AI assistants and scripts can do more than a built-in scripting language. |
| Distribution | macOS: Developer ID signed and notarized DMG (not sandboxed). Windows: self-contained unpackaged MSI via MSIS (`just package`). | A sandboxed file manager isn't practical; it needs full filesystem access. |
| Name | Blitter | After the Amiga chip. The earlier working name was too close to an existing trademark. |
| Settings | One TOML file (`~/.config/blitter/settings.toml` on macOS, `%USERPROFILE%\.config\blitter\settings.toml` on Windows), also edited by the Settings window | Readable, diffable, travels between machines. |

**Releases:** `VERSION` is the single source of the version for both platforms (synced to `MARKETING_VERSION` in `project.yml` on macOS and `BLITTER_VERSION_STR` in `windows/Directory.Build.props` on Windows).
On macOS, a release runs `just package` (signs with `$MACOS_CODESIGN_IDENTITY`) and `just notarize` (keychain profile
`blitter-notary`; notarizes and staples the app, then the DMG); on Windows, `just package` builds the x64 MSI and `just check-msi` validates it. Tag the release (`v0.6.0`) and publish the artifacts and `checksums.txt` as a GitHub release with notes. README.md's Version history turns its Unreleased line into the new version's, in a few words (the details stay in the release notes).

## Architecture

```
BlitterApp (AppKit: windows, views, menus)
   ↓
BlitterGit (the Git windows' models)     BlitterCLI (the `blitter` tool: CLI, MCP)
   ↓                                        ↓
BlitterModel (state and commands)          │
   ↓                                        │
BlitterCore (file system, jobs, FSEvents, automation socket; no AppKit)
```

- **BlitterCore:** `getattrlistbulk` enumeration, FSEvents watching, the job queue (copy, move, Trash, delete,
  rename), cloud placeholders, git processes, the automation socket and its client.
- **BlitterModel:** each window's `Workspace` (its two sides: location, history, selection, sort, tree, active
  side) and the commands that act on it. What all windows share (the settings and their file, notices, the job
  queue and its undo journal, the colors being tried) is one `AppModel`; a change there is a change for every
  window.
- **BlitterGit:** Log, Commit, Sync, Clone and Clean as models the app's windows render. Core and Model never
  import it.
- **BlitterApp:** views and controllers. They render model state and call commands.
- One deliberate exception to "every action is a command": **Install Command-Line Tool…** changes the Mac, not the
  workspace, and asks for an administrator's password. It is an app menu item only, so automation can never trigger
  that prompt; its file-system work still runs off the main thread.

## Not doing

| What | Why |
|---|---|
| Archives as folders | The owner doesn't trust it and never uses it. |
| A built-in scripting language | Automation goes through the socket: AI assistants, the CLI, Python. |
| App Store, sandbox | A sandboxed file manager isn't practical. |
| A Markdown viewer of its own | Quick Look extensions (QLMarkdown) preview in place with Space; a viewer app can be a tool. |

> **Architecture evolution (Tabs, Pane Modes & Integrated Editor):** Blitter originally deferred tabs, but now supports per-side tabs, pane modes (`Files` and `Editor`), and customizable per-mode split ratios so the same workspace seamlessly serves dual-pane file management (`Files | Files`), navigator + editor (`Files | Editor`), side-by-side editing (`Editor | Editor`), and single-pane full-width layouts.

## Manual

English Markdown in `docs/manual/`, one page per area; a GitHub Actions workflow publishes only `docs/manual/` to
GitHub Pages (https://gersonkurz.github.io/blitter/).

- Screenshots are generated, never taken by hand: `just screenshots` builds each scene from demo folders (fixed
  sizes, dates and window size; light and dark) and writes `docs/manual/images/`, so a UI change shows up as changed
  images. Restore re-rendered images that did not visibly change.
- Open menus come from the real app: `just menu-screenshots` runs Blitter isolated (`BLITTER_PROFILE`) on demo
  folders and opens each menu over the automation socket. It needs Screen Recording for the terminal and the Mac to
  itself while it runs.
- The reference pages (settings file, actions, shortcuts) are generated from the code with `just manual`, so they
  cannot drift.
- README.md's picture is a screenshot scene too (`readme-light.png`, `readme-dark.png`).

## Commands

Everything goes through the `justfile` (`just` with no arguments lists the recipes).

## Workflow

- Work is coordinated through GitHub issues on `gersonkurz/blitter`. Prefix issue titles with `[WIN]`, `[MAC]`, or `[GENERAL]` so platform-specific work is immediately clear; assign issues while working on them and close them via `Fixes #N` in commit messages.
- Git: work directly on `main`, one task per commit. Commit messages reference the issue (`Fixes #N`). Commit and push only after `just verify` (macOS) or `windows/scripts/verify.ps1` (Windows) passes; pushing verified commits to `main` needs no further confirmation. Experimental or risky work goes on a short-lived branch that is merged or deleted afterwards. Releases are tagged (`v0.6.0`).
