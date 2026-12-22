# Blitter — Cross-Platform Logical Specification & Parity Matrix

This document is the **shared logical source of truth** for Blitter on both **macOS** (Swift / AppKit) and **Windows** (C++20 / WinUI 3).

Rather than sharing a lowest-common-denominator UI toolkit (such as Qt or Electron), Blitter uses **AI-maintained dual native implementations** anchored by:
1. This feature matrix and logical specification (`spec/features.md`).
2. Shared conformance test fixtures in `spec/fixtures/` executed by both `Tests/` (Swift) and `windows/BlitterTests/` (C++).
3. Shared external contracts: `settings.toml` schema, action IDs, Base16/Base24 themes, and the JSON-RPC 2.0 automation protocol (`docs/AUTOMATION.md`).

## Classification Legend

| Scope | Meaning |
|---|---|
| `cross-platform` | Same logical behavior, action ID, and settings across macOS and Windows. Must be kept in parity for joint releases. |
| `platform-adapted` | Same user-facing concept and logical action ID, implemented with native OS paradigms, shortcuts, and APIs. |
| `macos-only` | Specific to macOS (APFS, Quick Look, iCloud/File Provider, `.app` packages, Apple notarization). |
| `windows-only` | Specific to Windows (drive letters / This PC, UNC shares, WSL `\\wsl$\`, OneDrive Files On-Demand, MSIX/winget). |

## Status Legend

- `✓` Implemented & verified
- `WIP` Partial / vertical slice implemented
- `Planned` Scheduled for future release
- `—` Not applicable on this platform

---

## 1. Layout & Windows

| ID | Feature | Scope | Logical Behavior | macOS | Windows |
|---|---|---|---|---|---|
| `two-sides` | Two-sided workspace | `cross-platform` | Two side-by-side listers (`left`, `right`), each with a folder tree + detailed file list, path bar, and status bar. Active side is source; opposite side is destination. `Tab` switches active side. | ✓ | ✓ |
| `multi-window` | Multiple windows | `cross-platform` | Each window owns an independent `Workspace`; all windows share one `AppModel` (settings, job queue, undo journal, notices). Window layouts restore on launch. | ✓ | ✓ |
| `window-title-version` | Version in window title | `cross-platform` | Title displays `Blitter <VERSION>` from the shared `VERSION` file. | ✓ | ✓ |
| `splitter-holding` | Independent side splitters | `cross-platform` | Moving a side's tree/list splitter resizes only that side's tree vs. list; it does not push the center divider between left and right sides. | ✓ | ✓ |
| `pane-tabs` | Per-side tabs | `cross-platform` | Each side (`left`, `right`) maintains an ordered list of tabs with an active tab (`Ctrl+T`/`⌘T` new tab, `Ctrl+W`/`⌘W` close tab, `Ctrl+Tab`/`Ctrl+Shift+Tab` cycle, `Ctrl+1..9`/`⌘1..9` select). Each file tab keeps independent location, history, sort, selection, and quick filter. | ✓ | ✓ |
| `pane-modes` | Pane modes (`Files` / `Editor`) | `cross-platform` | Each side has a `PaneMode` (`Files` or `Editor`) enabling `Files \| Files`, `Files \| Editor`, `Editor \| Files`, and `Editor \| Editor` workflows while keeping focus and keyboard routing cleanly separated. | ✓ | ✓ |
| `custom-split-ratios` | Customizable split layout & ratios | `cross-platform` | Supports `Dual`, `SingleLeft`, and `SingleRight` layouts (`Ctrl+\`/`⌘\` toggles single/dual pane) and draggable center split ratio persisted independently per `(leftMode, rightMode)` pair, with presets (30/70, 50/50, 70/30) and double-click/shortcut reset. | ✓ | ✓ |

## 2. Navigation & Locations

| ID | Feature | Scope | Logical Behavior | macOS | Windows |
|---|---|---|---|---|---|
| `nav-history` | Per-side back/forward history | `cross-platform` | Each side maintains independent `backStack` and `forwardStack`. Navigating to a new folder pushes current location to `backStack` and clears `forwardStack`. | ✓ | ✓ |
| `nav-parent` | Go to parent folder | `cross-platform` | Moves up one directory level and sets `pendingSelection` to the child folder we came from. Stops at root (`/` on macOS; drive root / UNC root on Windows). | ✓ | ✓ |
| `nav-recent` | Recent folders & smart path dropdown | `cross-platform` | Per-side dropdown at the path bar (`⌘Y` / `Ctrl+Y`) combining Favorites, deduplicated Recent Locations (excluding current path and breadcrumb ancestors), and quick path/favorites actions. | ✓ | ✓ |
| `nav-breadcrumbs` | Clickable path breadcrumbs & star toggle | `cross-platform` | Path bar renders clickable ancestor segments; clicking empty space or using Go to Folder enters text edit mode (Escape/Return/blur exits). Inline star button toggles Favorite status for the current folder. | ✓ | ✓ |
| `nav-favorites` | Favorites in tree & Go menu | `platform-adapted` | Ordered list of favorite folders in `[favorites].folders` with optional custom display names (`"Name\|path"`). Default favorites adapt to OS (`~/Desktop`, `~/Documents`, `~/Downloads`, plus `/Applications` on macOS or drives on Windows). | ✓ | ✓ |
| `nav-drives-roots` | Drive roots, UNC & WSL | `windows-only` | Folder tree root shows drives (`C:\`, `D:\`, etc.), network shares (`\\server\share`), and WSL roots (`\\wsl$\`). | — | ✓ |
| `nav-volumes-eject` | Volumes & Eject (`eject`) | `platform-adapted` | Lists mounted volumes in tree; `eject` unmounts non-system volumes (DiskArbitration on macOS; Safely Remove / `IOCTL_STORAGE_EJECT_MEDIA` on Windows). | ✓ | ✓ |

## 3. File List, Sorting & Filtering

| ID | Feature | Scope | Logical Behavior | macOS | Windows |
|---|---|---|---|---|---|
| `fast-listing` | Non-blocking kernel-speed listing | `platform-adapted` | Never blocks UI thread; cancellable per side; slow cloud/network folders never stall the opposite side. Uses `getattrlistbulk` on macOS, `FindFirstFileExW` (`FindExInfoBasic` + `FIND_FIRST_EX_LARGE_FETCH`) on Windows. | ✓ | ✓ |
| `live-updates` | Live folder watching | `platform-adapted` | Watches displayed folders for external changes and refreshes without losing selection. Uses `FSEvents` on macOS, overlapped `ReadDirectoryChangesW` on Windows. | ✓ | ✓ |
| `sorting` | Stable folder-first sorting | `cross-platform` | Folders always sort before files in both ascending and descending directions. Sort columns: `name`, `size`, `modified`, `kind`, `permissions`. Ties break by natural case-insensitive name order (`StrCmpLogicalW` on Windows). | ✓ | ✓ |
| `hidden-files` | Toggle hidden files (`toggle-hidden-files`) | `platform-adapted` | Shared across sides. macOS: leading `.` or `UF_HIDDEN`. Windows: `FILE_ATTRIBUTE_HIDDEN` or leading `.`. | ✓ | ✓ |
| `columns` | Configurable columns | `cross-platform` | `name` (always shown), `size`, `modified`, `kind`, `permissions`, `git`. Configurable in `[files].columns`. | ✓ | ✓ |
| `row-spacing` | Configurable vertical row spacing | `cross-platform` | `[files].row_spacing` (`low`, `medium`, `high`) controls vertical row density for both file lists and folder trees with live updates from Settings. | ✓ | ✓ |
| `quick-filter` | Fast filter (highlight / filter) | `cross-platform` | Matches case-insensitive substrings / wildcard patterns (`*`, `?`); `Escape` clears it. Verified against `spec/fixtures/quick-filter-cases.tsv`. | ✓ | ✓ |
| `pattern-selection` | Select by Pattern | `cross-platform` | Select items matching glob patterns (e.g., `*.cpp`, `IMG_*.jpg`). | ✓ | ✓ |
| `select-differences` | Select Differences (`select-differences`) | `cross-platform` | Compares left and right folders and selects items missing or newer/different on the opposite side. | ✓ | ✓ |
| `folder-sizes` | Calculate Folder Sizes (`folder-sizes`) | `cross-platform` | Background recursive size calculation for selected folders (or all folders when none selected), feeding into the Size column. | ✓ | ✓ |
| `status-bar` | Side status bar | `cross-platform` | Shows item count / selected count, byte totals, active git branch/ahead-behind, and free disk space on the side's volume. | ✓ | ✓ |

## 4. File Operations, Jobs & Undo

| ID | Feature | Scope | Logical Behavior | macOS | Windows |
|---|---|---|---|---|---|
| `job-queue` | Queued background jobs | `cross-platform` | Single-worker FIFO job queue: file operations take turns off the UI thread with progress and Cancel. | ✓ | ✓ |
| `jobs-window` | Jobs strip & Jobs dialog | `cross-platform` | Bottom strip appears only while jobs are active; Jobs dialog shows running, waiting, and finished jobs. | ✓ | ✓ |
| `copy-move-other` | Copy (`F5`) & Move (`F6`) to other side | `cross-platform` | `copy-to-other-side` and `move-to-other-side` act from active side to opposite side via the job queue. | ✓ | ✓ |
| `rename-inline` | Rename (`F2`) | `cross-platform` | Renames one selected item, pre-selecting stem without extension by default. | ✓ | ✓ |
| `batch-rename` | Batch Rename (`Shift+F2`) | `cross-platform` | Multi-item rename with find/replace, regex, prefix/suffix, numbering, case transforms, conflict detection, and live preview. | ✓ | ✓ |
| `new-folder` | New Folder (`new-folder`) | `cross-platform` | Creates a new folder in the active side (`Shift+⌘N` / `Ctrl+Shift+N`) and records Undo. | ✓ | ✓ |
| `safe-delete` | Safe Delete (`move-to-trash`) | `platform-adapted` | Default delete action. macOS: Trash (`⌘⌫`). Windows: Recycle Bin (`Del`, `SHFileOperationW` with `FOF_ALLOWUNDO`). | ✓ | ✓ |
| `delete-immediate` | Delete Immediately | `platform-adapted` | Permanent delete with optional confirmation (`[files].confirm_delete`), `Shift+Del` on Windows / `⌥⌘⌫` on macOS. | ✓ | ✓ |
| `undo` | Undo journal (`undo`) | `cross-platform` | Reverses the last file operation (move, rename, batch rename, copy, new folder). | ✓ | ✓ |
| `drag-drop` | Native Drag & Drop | `platform-adapted` | Configurable default (`[files].drag_drop = "move" | "copy"`), with OS modifier overrides. | ✓ | ✓ |
| `clipboard` | Native Clipboard (`copy-path`, `copy-name`) | `platform-adapted` | Copies paths or names to the OS clipboard (`NSPasteboard` / Win32 `CF_UNICODETEXT`). | ✓ | ✓ |

## 5. Find

| ID | Feature | Scope | Logical Behavior | macOS | Windows |
|---|---|---|---|---|---|
| `find-panel` | Find panel (name & content search) | `cross-platform` | Searches names and text contents below the active folder in the background; double-click result to navigate; cancellable. | ✓ | ✓ |

## 6. Git Integration

| ID | Feature | Scope | Logical Behavior | macOS | Windows |
|---|---|---|---|---|---|
| `git-status-colors` | Working copy colors & Git column | `cross-platform` | Colors tracked clean (green), modified (red), ahead/behind (orange) items and parent folders; Git column shows status and `↑N ↓M`. Disabled completely when `[files].git_colors = false`. | ✓ | ✓ |
| `git-log` | Git Log (`git-log`) & Git Blame (`git-blame`) | `cross-platform` | Commit history for repo/folder with All Branches / ref picker, branch/tag badges, smart filter syntax, changed files with inline diff preview, external diff export, Compare Two Selected Commits, Create Branch/Tag, Revert Commit, Reset Branch (soft/mixed/hard), multi-select Cherry-Pick, plus line-by-line `Git Blame…` viewer. | ✓ | ✓ |
| `git-commit` | Git Commit (`git-commit`) & Git Diff (`git-diff`) | `cross-platform` | Changed + untracked files with checkboxes, inline syntax-colored unified diff preview, Revert/Discard changes (Trash for untracked), Amend last commit, commit message, Commit and Commit & Push, plus standalone `Git Diff…` working-tree viewer. | ✓ | ✓ |
| `git-sync` | Git Sync (`git-sync`) & Branch/Merge Manager | `cross-platform` | Branch & remote-tracking switcher, Create/Rename/Delete/Merge branch, remote URL, upstream, ahead/behind, Outgoing & Incoming commits, Fetch, Pull (rebase), Pull (merge), Fetch & Rebase, Push (never `--force`), Abort Rebase & Abort Merge. | ✓ | ✓ |
| `git-clone` | Git Clone (`git-clone`) | `cross-platform` | Clones repository URL/path as a background job, auto-derives folder name. | ✓ | ✓ |
| `git-clean` | Git Clean (`git-clean`) | `cross-platform` | Previews `git clean -n` (`-d`, `-x` toggles), moves exact previewed list to Trash/Recycle Bin or permanent delete. | ✓ | ✓ |
| `git-stash` | Git Stash (`git-stash`) | `cross-platform` | Stash Save (optional message + `--include-untracked`), stash stack browser with inline unified diff preview, Apply, Pop, and Drop (with confirmation). | ✓ | Planned |

## 7. Settings, Tools, Menus & Themes

| ID | Feature | Scope | Logical Behavior | macOS | Windows |
|---|---|---|---|---|---|
| `settings-toml` | `settings.toml` configuration | `platform-adapted` | Single TOML file (`~/.config/blitter/settings.toml` on macOS, `%USERPROFILE%\.config\blitter\settings.toml` on Windows). Verified against `spec/fixtures/settings-sample.toml`. | ✓ | ✓ |
| `external-tools` | External tools | `platform-adapted` | Open in Windows Terminal / PowerShell, Open in VS Code, Open Settings File. | ✓ | ✓ |
| `compare-diff` | Compare Files & Compare Folders | `platform-adapted` | Auto-detects Beyond Compare / FileMerge (macOS) or Beyond Compare / WinMerge / VS Code (Windows). | ✓ | ✓ |
| `themes-base16` | Base16 / Base24 themes | `cross-platform` | Separate `[theme].light` and `[theme].dark` schemes (`system`, `nord`, `dracula`, `solarized-light`, `tomorrow-night-blue`), role mappings in `[theme.roles]`. | ✓ | ✓ |

## 8. Automation & CLI

| ID | Feature | Scope | Logical Behavior | macOS | Windows |
|---|---|---|---|---|---|
| `automation-rpc` | JSON-RPC 2.0 automation server | `platform-adapted` | Line-delimited JSON-RPC 2.0 (`hello`, `state`, `navigate`, `activate`). Unix domain socket on macOS; per-user Windows Named Pipe (`\\.\pipe\blitter-automation-<user>`) on Windows. | ✓ | ✓ |
| `cli-mcp` | `blitter` CLI & MCP server | `cross-platform` | `blitter state`, `blitter <path>`, `blitter <left> <right>`, `blitter navigate`, `blitter activate`, `blitter mcp`. | ✓ | ✓ |
| `python-client` | `python/blitter.py` | `cross-platform` | Shared Python automation client. | ✓ | ✓ |

## 9. Platform-Specific Features

| ID | Feature | Scope | Logical Behavior | macOS | Windows |
|---|---|---|---|---|---|
| `macos-quicklook` | Quick Look (`Space`) | `macos-only` | Native `QLPreviewPanel` in-place preview. | ✓ | — |
| `macos-icloud` | iCloud Drive & File Provider | `macos-only` | Detects `SF_DATALESS` placeholders without triggering downloads. | ✓ | — |
| `macos-packages` | App & Bundle packages | `macos-only` | Treats `.app`/bundles conforming to `com.apple.package` as files. | ✓ | — |
| `macos-notarize` | Signed & Notarized DMG | `macos-only` | Developer ID signing, notarization, and stapled DMG release. | ✓ | — |
| `win-onedrive` | OneDrive Files On-Demand | `windows-only` | Detects `FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS` / `FILE_ATTRIBUTE_OFFLINE` without hydrating cloud files. | — | ✓ |
| `win-packaging` | Windows Installer (MSI via MSIS) | `windows-only` | Self-contained unpackaged WinUI 3 + `blitter.exe` CLI packaged as a standalone x64 MSI via MSIS (`just package`, verified via `just check-msi`). | — | ✓ |

## 10. Integrated Editor (Scintilla / Lexilla)

| ID | Feature | Scope | Logical Behavior | macOS | Windows |
|---|---|---|---|---|---|
| `editor-tabs` | Multi-document editor tabs & lifecycle | `cross-platform` | Each Editor pane hosts multiple document tabs with dirty indicators (`•`), close confirmation, drag-and-drop opening, `F4` / context-menu opening, session tab persistence, Revert, Save a Copy, Copy Path, Open Selected Filename, Read-Only mode, external change detection/reload, and encoding/BOM preservation & conversion (UTF-8, UTF-8 BOM, UTF-16 LE/BE, Latin-1). | ✓ | ✓ |
| `editor-syntax-theme` | Lexilla syntax highlighting, folding & code editing | `cross-platform` | Auto-detects language by extension via Lexilla, styles Scintilla directly from Blitter's active Base16 theme and monospace font with zero-flicker live switching, enables Lexilla code folding (margin click, Toggle Current Fold, Toggle All Folds), language-aware Block/Stream Comments, Duplicate/Move/Case/Join/Split/Reverse line edits, Auto-Indent & Indentation Settings/Conversion, EOL conversion, and document-word Auto-Completion. | ✓ | ✓ |
| `editor-large-files` | Async loading & Large File Mode | `cross-platform` | Loads files asynchronously via Scintilla `ILoader`; files above threshold (20 MB) automatically enter Large File Mode (disabling lexing/wrap overhead for instant jump-to-end). | ✓ | ✓ |
| `editor-find-replace` | Modeless Find (`Ctrl+F`/`⌘F`), Replace (`Ctrl+H`/`⌥⌘F`), Incremental Search & Multi-Selection | `cross-platform` | Separate modeless always-on-top Find and Replace windows with SciTE options, direct Find Next/Prev, Use Selection for Find, inline Incremental Search strip, Go to Line (`line[:col]`), Bookmarks (margin click, toggle/next/prev/select-all/clear-all), live brace highlighting & Match/Select to Brace, and Scintilla multi-caret Selection Add Next / Add Each. | ✓ | ✓ |
| `editor-filter-lines` | Filter Lines | `cross-platform` | Hides non-matching lines in-place via Scintilla `HideLines` (keeping line 0 visible), displays `FILTERED (N / M lines)` badge, and restores via `Show All Lines`. | ✓ | ✓ |
| `editor-output-pane` | Dockable Output, Command Runner & Find-in-Files pane | `cross-platform` | Bottom or right dockable pane for background Find-in-Files and streaming shell/build command execution (`Run Command…`, `Stop Command`), with clickable `file(line):` / `file:line:` jump-to-editor navigation, `Next Message` / `Previous Message` stepping, `Switch Editor / Output Focus`, plus editor View toggles (EOL, Line Numbers, Indentation Guides, Fold Margin, Long Line Guide), manual Lexilla Language override, and editor-scoped Zoom. | ✓ | ✓ |
