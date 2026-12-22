<!-- Generated from Blitter's code by `just manual`; do not edit. -->
# Actions

Everything Blitter can do to files and folders is an action. Menus — the context menus and
the menu bar's File and Edit menus — list actions by their name in the settings file, and
a menu shows an action only where it fits what is selected. Tools you define in the
settings file are actions too, named by their `[tools.<name>]`.

| Name | Title | Works on |
|---|---|---|
| `open` | Open | one selected item |
| `quick-look` | Quick Look | the selected items |
| `copy` | Copy | the selected items |
| `copy-path` | Copy Path | the selected items |
| `copy-name` | Copy Name | the selected items |
| `rename` | Rename | one selected item |
| `batch-rename` | Batch Rename… | the selected items |
| `copy-to-other-side` | Copy to Other Side | the selected items |
| `move-to-other-side` | Move to Other Side | the selected items |
| `reveal-in-finder` | Reveal in Finder | the selected items |
| `move-to-trash` | Move to Trash | the selected items |
| `delete-immediately` | Delete Immediately | the selected items |
| `delete-immediately-without-asking` | Delete Immediately Without Asking | the selected items |
| `folder-sizes` | Calculate Folder Sizes | the selected folders, or every folder when nothing is selected |
| `new-folder` | New Folder | the side's folder |
| `copy-folder-path` | Copy Path | the side's folder |
| `compare-files` | Compare Files | two files: two selected on one side, or one on each side |
| `git-clone` | Git Clone… | the side's folder |
| `git-log` | Git Log… | the folder or its one selected item, inside a git working copy |
| `git-diff` | Git Diff… | the folder or its one selected item, inside a git working copy |
| `git-blame` | Git Blame… | the folder or its one selected item, inside a git working copy |
| `git-sync` | Git Sync… | the folder or its one selected item, inside a git working copy |
| `git-clean` | Git Clean… | the folder or its one selected item, inside a git working copy |
| `git-commit` | Git Commit… | the folder or its one selected item, inside a git working copy |
| `git-stash` | Git Stash… | the folder or its one selected item, inside a git working copy |
| `add-to-favorites` | Add to Favorites | the one selected folder, or the side's folder when nothing is selected |
| `eject` | Eject | the volume the side's folder is on, if it is not the startup disk |
| `undo` | Undo | the last file operation, while one can be undone |
| `new-window` | New Window | nothing in particular: it always fits |
| `open-with` | Open With | the selected files (no folders) |
| `always-open-with` | Always Open With | the selected files, all of one kind (the same extension) |
| `toggle-hidden-files` | Show Hidden Files | nothing in particular: it always fits |
| `toggle-drag-copies` | Drag and Drop Copies | nothing in particular: it always fits |
| `refresh` | Refresh | nothing in particular: it always fits |
| `new-tab` | New Tab | nothing in particular: it always fits |
| `close-tab` | Close Tab | nothing in particular: it always fits |
| `next-tab` | Next Tab | nothing in particular: it always fits |
| `prev-tab` | Previous Tab | nothing in particular: it always fits |
| `toggle-single-pane` | Toggle Single Pane | nothing in particular: it always fits |
| `reset-split-ratio` | Reset Split Ratio | nothing in particular: it always fits |
| `toggle-pane-mode` | Toggle Pane Mode | nothing in particular: it always fits |
| `edit-in-other-pane` | Edit in Other Pane | the selected files (no folders) |
| `edit-in-this-pane` | Edit in This Pane | the selected files (no folders) |
| `select-differences` | Select Differences | both sides' folders |
| `compare-folders` | Compare Folders | both sides' folders |

[Back to the contents](../index.md)
