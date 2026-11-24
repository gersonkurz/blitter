# Blitter — Cross-Platform Logical Specification & Parity Matrix

This document is the **shared logical source of truth** for Blitter on both **macOS** (Swift / AppKit) and **Windows** (C++20 / WinUI 3).

Rather than sharing a lowest-common-denominator UI toolkit (such as Qt or Electron), Blitter uses **AI-maintained dual native implementations** anchored by:
1. This feature matrix and logical specification (`spec/features.md`).
2. Shared conformance test fixtures in `spec/fixtures/` executed by both `Tests/` (Swift) and `windows/Tests/` (C++).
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
- `Planned` Scheduled for parity
- `—` Not applicable on this platform

---

## 1. Layout & Windows

| ID | Feature | Scope | Logical Behavior | macOS | Windows |
|---|---|---|---|---|---|
| `two-sides` | Two-sided workspace | `cross-platform` | Two side-by-side listers (`left`, `right`), each with a folder tree + detailed file list, path bar, and status bar. Active side is source; opposite side is destination. `Tab` switches active side. | ✓ | WIP |
| `multi-window` | Multiple windows | `cross-platform` | Each window owns an independent `Workspace`; all windows share one `AppModel` (settings, job queue, undo journal, notices). Window layouts restore on launch. | ✓ | Planned |
| `window-title-version` | Version in window title | `cross-platform` | Title displays `Blitter <VERSION>` from the shared `VERSION` file. | ✓ | WIP |
| `splitter-holding` | Independent side splitters | `cross-platform` | Moving a side's tree/list splitter resizes only that side's tree vs. list; it does not push the center divider between left and right sides. | ✓ | WIP |

## 2. Navigation & Locations

| ID | Feature | Scope | Logical Behavior | macOS | Windows |
|---|---|---|---|---|---|
| `nav-history` | Per-side back/forward history | `cross-platform` | Each side maintains independent `backStack` and `forwardStack`. Navigating to a new folder pushes current location to `backStack` and clears `forwardStack`. | ✓ | WIP |
| `nav-parent` | Go to parent folder | `cross-platform` | Moves up one directory level and sets `pendingSelection` to the child folder we came from. Stops at root (`/` on macOS; drive root / This PC on Windows). | ✓ | WIP |
| `nav-recent` | Recent folders menu | `cross-platform` | Per-side MRU list of visited folders, accessible from the path bar and shortcut (`⌘Y` / `Ctrl+Y`). | ✓ | Planned |
| `nav-favorites` | Favorites in tree & Go menu | `platform-adapted` | Ordered list of favorite folders in `[favorites].folders` (`Ctrl+1`–`Ctrl+9`). Default favorites adapt to OS (`~/Desktop`, `~/Documents`, `~/Downloads`, plus `/Applications` on macOS or drives on Windows). | ✓ | WIP |
| `nav-drives-roots` | Drive roots, UNC & WSL | `windows-only` | Folder tree root shows drives (`C:\`, `D:\`, etc.), network shares (`\\server\share`), and WSL roots (`\\wsl$\`). | — | WIP |
| `nav-volumes-eject` | Volumes & Eject (`eject`) | `platform-adapted` | Lists mounted volumes in tree; `eject` unmounts non-system volumes (DiskArbitration on macOS; Safely Remove / `IOCTL_STORAGE_EJECT_MEDIA` on Windows). | ✓ | Planned |

## 3. File List, Sorting & Filtering

| ID | Feature | Scope | Logical Behavior | macOS | Windows |
|---|---|---|---|---|---|
| `fast-listing` | Non-blocking kernel-speed listing | `platform-adapted` | Never blocks UI thread; cancellable per side; slow cloud/network folders never stall the opposite side. Uses `getattrlistbulk` on macOS, `FindFirstFileExW` (`FindExInfoBasic` + `FIND_FIRST_EX_LARGE_FETCH`) on Windows. | ✓ | WIP |
| `live-updates` | Live folder watching | `platform-adapted` | Watches displayed folders for external changes and refreshes without losing selection. Uses `FSEvents` on macOS, `ReadDirectoryChangesW` on Windows. | ✓ | Planned |
| `sorting` | Stable folder-first sorting | `cross-platform` | Folders always sort before files in both ascending and descending directions. Sort columns: `name`, `size`, `modified`, `kind`, `permissions`. Ties break by natural case-insensitive name order. | ✓ | WIP |
| `hidden-files` | Toggle hidden files (`toggle-hidden-files`) | `platform-adapted` | Shared across sides. macOS: leading `.` or `UF_HIDDEN`. Windows: `FILE_ATTRIBUTE_HIDDEN` or leading `.`. | ✓ | WIP |
| `columns` | Configurable columns | `cross-platform` | `name` (always shown), `size`, `modified`, `kind`, `permissions`, `git`. Configurable in `[files].columns` and per-side header menu. | ✓ | WIP |
| `quick-filter` | Fast filter (highlight / filter) | `cross-platform` | Typing in the file list activates the fast filter: matches case-insensitive substrings / wildcard patterns; supports highlight mode and filter mode; `Escape` clears it. | ✓ | WIP |
| `pattern-selection` | Select by Pattern | `cross-platform` | Select or deselect items matching glob patterns (e.g., `*.cpp`, `IMG_*.jpg`). | ✓ | Planned |
| `select-differences` | Select Differences (`select-differences`) | `cross-platform` | Compares left and right folders and selects items missing or newer on the opposite side. | ✓ | Planned |
| `folder-sizes` | Calculate Folder Sizes (`folder-sizes`) | `cross-platform` | Background recursive size calculation for selected folders (or all folders when none selected), feeding into `size` sort and status bar totals. | ✓ | Planned |
| `status-bar` | Side status bar | `cross-platform` | Shows item count / selected count, byte totals (including measured folder sizes), and free disk space on the side's volume. | ✓ | WIP |

## 4. File Operations, Jobs & Undo

| ID | Feature | Scope | Logical Behavior | macOS | Windows |
|---|---|---|---|---|---|
| `job-queue` | Queued background jobs | `cross-platform` | File operations run off the UI thread, take turns rather than thrashing the disk simultaneously, report progress, and support Cancel. | ✓ | Planned |
| `jobs-window` | Jobs strip & Jobs window | `cross-platform` | Bottom strip appears only while jobs are active; Jobs window shows running and waiting jobs. | ✓ | Planned |
| `copy-move-other` | Copy (`F5`) & Move (`F6`) to other side | `cross-platform` | `copy-to-other-side` and `move-to-other-side` act from active side to opposite side via the job queue. | ✓ | Planned |
| `rename-inline` | Inline Rename (`F2`) | `cross-platform` | Renames one selected item in place, selecting stem without extension by default. | ✓ | Planned |
| `batch-rename` | Batch Rename (`Shift+F2`) | `cross-platform` | Multi-item rename with find/replace, regex, numbering, case transforms, and live preview before execution. | ✓ | Planned |
| `new-folder` | New Folder (`new-folder`) | `cross-platform` | Creates a new folder in the active side (`Shift+⌘N` / `Ctrl+Shift+N`) and selects it. | ✓ | Planned |
| `safe-delete` | Safe Delete (`move-to-trash`) | `platform-adapted` | Default delete action. macOS: Trash (`⌘⌫`). Windows: Recycle Bin (`Del`, `IFileOperation` with `FOF_ALLOWUNDO`). | ✓ | Planned |
| `delete-immediate` | Delete Immediately | `platform-adapted` | Permanent delete with optional confirmation (`[files].confirm_delete`), plus bypass-confirmation variant (`Shift+Del` on Windows, `⌥⌘⌫` / `⇧⌥⌘⌫` on macOS). | ✓ | Planned |
| `undo` | Undo journal (`undo`) | `cross-platform` | Reverses the last file operation (move, rename, batch rename, copy, trash/recycle bin) regardless of whether triggered from UI or automation. | ✓ | Planned |
| `drag-drop` | Native Drag & Drop | `platform-adapted` | Configurable default (`[files].drag_drop = "move" | "copy"`), toggleable via `toggle-drag-copies`, with OS modifier overrides (`⌥`/`⌘` on macOS, `Ctrl`/`Shift` on Windows). | ✓ | Planned |
| `clipboard` | Native Clipboard (`copy`, `copy-path`, `copy-name`) | `platform-adapted` | Copies files (`NSPasteboard` / `CF_HDROP`) or text paths/names to the OS clipboard. | ✓ | WIP |

## 5. Find

| ID | Feature | Scope | Logical Behavior | macOS | Windows |
|---|---|---|---|---|---|
| `find-panel` | Find panel (name & content search) | `cross-platform` | Searches names and file contents below a folder in the background; displays results in the active side with relative paths; cancellable. | ✓ | Planned |

## 6. Git Integration

| ID | Feature | Scope | Logical Behavior | macOS | Windows |
|---|---|---|---|---|---|
| `git-status-colors` | Working copy colors & Git column | `cross-platform` | Colors tracked clean (green), modified (red), ahead/behind (orange) items and parent folders; Git column shows status and `↑N ↓M`. Disabled completely when `[files].git_colors = false`. | ✓ | Planned |
| `git-log` | Git Log (`git-log`) | `cross-platform` | Commit history for repo/folder/file, filterable by message/author/hash, changed files list, double-click file or commit to open in compare tool. | ✓ | Planned |
| `git-commit` | Git Commit (`git-commit`) | `cross-platform` | Changed + untracked files with checkboxes (`Space` toggles), double-click to diff, recent commit messages, Commit and Commit & Push. | ✓ | Planned |
| `git-sync` | Git Sync (`git-sync`) | `cross-platform` | Branch, upstream, ahead/behind, Fetch, Pull (rebase), Fetch & Rebase, Push (never `--force`), Abort Rebase, Open in Terminal. | ✓ | Planned |
| `git-clone` | Git Clone (`git-clone`) | `cross-platform` | Clones repository URL/path as a job with live output, auto-derives folder name, selects cloned folder on completion. | ✓ | Planned |
| `git-clean` | Git Clean (`git-clean`) | `cross-platform` | Previews `git clean -n` (`-d`, `-x` toggles), moves exact previewed list to Trash/Recycle Bin (undoable) or permanent delete, leaves nested repos untouched. | ✓ | Planned |

## 7. Settings, Tools, Menus & Themes

| ID | Feature | Scope | Logical Behavior | macOS | Windows |
|---|---|---|---|---|---|
| `settings-toml` | `settings.toml` live reload | `platform-adapted` | Single TOML file reloaded automatically on change; invalid keys fall back to defaults with a notice. Path: `~/.config/blitter/settings.toml` (macOS) and `%USERPROFILE%\.config\blitter\settings.toml` (Windows, with `%APPDATA%\Blitter\settings.toml` fallback). | ✓ | WIP |
| `settings-window` | Settings window | `cross-platform` | GUI editor for common settings, colors (live preview), fonts, tools, menus, and toolbar, plus "Open Settings File". | ✓ | Planned |
| `external-tools` | External tools (`[tools.<id>]`) | `platform-adapted` | App launchers or direct command-line jobs (`{folder}`, `{paths}`, `extensions` filter, never via shell). | ✓ | Planned |
| `custom-menus-toolbar` | Configurable menus & toolbar | `cross-platform` | `[context_menu]`, `[menu_bar]`, `[toolbar]` driven by action IDs. | ✓ | Planned |
| `compare-diff` | Compare Files & Compare Folders | `platform-adapted` | Launches configured diff tool (`[diff].tool = "auto"` or command template with `{left}`/`{right}`). Auto-detects Beyond Compare / FileMerge (macOS) or Beyond Compare / WinMerge / VS Code (Windows). | ✓ | Planned |
| `themes-base16` | Base16 / Base24 themes | `cross-platform` | Separate `[theme].light` and `[theme].dark` schemes (`"system"`, built-in, tinted-theming, local YAML, or inline `[theme.schemes.<name>]`), role mappings in `[theme.roles]`, row `"lines"` or `"stripes"`. | ✓ | WIP |
| `fonts-zoom` | Fonts & Font Zoom | `cross-platform` | Configurable `[font]` (`face`, `mono`, `size`, `folder_style`, `file_style`) and `Ctrl/⌘ + / - / 0` zoom. | ✓ | WIP |

## 8. Automation & CLI

| ID | Feature | Scope | Logical Behavior | macOS | Windows |
|---|---|---|---|---|---|
| `automation-rpc` | JSON-RPC 2.0 automation server | `platform-adapted` | Line-delimited JSON-RPC 2.0 (`hello`, `state`, `listing`, `actions`, `navigate`, `select`, `activate`, `preview`, `run`, `showMenu`). Mutating/opening actions require explicit **Allow** confirmation in Blitter. | ✓ | Planned |
| `cli-mcp` | `blitter` CLI & MCP server | `cross-platform` | Opens paths in Blitter, queries JSON state, exposes MCP tools for AI assistants. | ✓ | Planned |
| `python-client` | `python/blitter.py` | `cross-platform` | Shared Python automation client targeting the local socket on both macOS and Windows. | ✓ | Planned |

## 9. Platform-Specific Features

| ID | Feature | Scope | Logical Behavior | macOS | Windows |
|---|---|---|---|---|---|
| `macos-quicklook` | Quick Look (`Space`) | `macos-only` | Native `QLPreviewPanel` in-place preview. | ✓ | — |
| `macos-icloud` | iCloud Drive & File Provider | `macos-only` | Detects `SF_DATALESS` placeholders without triggering downloads. | ✓ | — |
| `macos-packages` | App & Bundle packages | `macos-only` | Treats `.app`/bundles conforming to `com.apple.package` as files, not navigable folders. | ✓ | — |
| `macos-notarize` | Signed & Notarized DMG | `macos-only` | Developer ID signing, notarization, and stapled DMG release. | ✓ | — |
| `win-onedrive` | OneDrive Files On-Demand | `windows-only` | Detects `FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS` / `FILE_ATTRIBUTE_OFFLINE` without hydrating cloud files. | — | WIP |
| `win-shell-context` | Windows Shell Open With & Icons | `windows-only` | Native Shell file icons (`SHGetFileInfoW`) and Open With / file associations. | — | Planned |
| `win-packaging` | Windows Installer / MSIX / Portable ZIP | `windows-only` | Signed Windows release package alongside macOS DMG on joint tagged releases. | — | Planned |
