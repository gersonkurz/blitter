# The integrated editor

Each side of Blitter can switch between **Files** and **Editor** mode, powered by an integrated
Scintilla and Lexilla code editor. This lets you browse folders on one side while editing files on
the other (`Files | Editor`), compare and edit two documents side by side (`Editor | Editor`), or
maximize an editor pane to full width (`⌘\`).

## Opening and saving files

- Press **F4** (**File → Edit in Other Pane**) to open the selected file in the opposite side's
  editor, or **⇧F4** (**File → Edit in This Pane**) to edit it on the active side.
- When one side is already in Editor mode, opening a plain-text file from the opposite Files pane
  opens it directly in the editor; binary files and packages still open with their default macOS
  app.
- **⌘O** (**File → Open in Editor…**) opens files from an Open dialog, and dragging files onto the
  editor opens them as new tabs.
- **⌘T** creates a new untitled document, **⌘W** closes the active document tab, **⌃Tab** /
  **⇧⌃Tab** cycle tabs, and **⌘1**–**⌘9** jump directly to a tab.
- Unsaved tabs show a dot (`•`). **⌘S** saves, **⇧⌘S** saves as, and closing a tab, window, or
  quitting Blitter prompts to save or discard unsaved edits.

## Syntax highlighting, themes and large files

- Language syntax highlighting is detected automatically from the filename or extension via Lexilla
  (Swift, C/C++, Rust, Python, JSON, YAML, TOML, Markdown, Shell, SQL, Diff, Makefile, and more).
- Editor colors and font stay synchronized live with Blitter's active Base16/Base24 theme and
  fixed-width font.
- Files load asynchronously off the main thread. Files of 20 MB or larger open in **Large File
  Mode** (indicated by the `LARGE FILE` badge), disabling syntax lexing and word-wrap overhead so
  jumping to the end remains instant.

## Find, Replace and Filter Lines

- **⌘F** opens the modeless floating **Find** panel when the active side is in Editor mode;
  **⌥⌘F** opens **Replace**. Both support Match case, Whole word, Regular expression, Transform
  backslash expressions, Wrap around, Search in selection, Reverse direction, and Mark All / Clear.
- **⇧⌘L** opens **Filter Lines**, hiding non-matching lines in place while keeping line 1 visible.
  A `FILTERED (N / M lines)` badge appears in the status bar; click it or **Show All Lines** to
  restore the full document.
- **⌥Z** toggles Word Wrap; the toolbar also toggles visible whitespace.

## Output and Find in Files

- **⇧⌘O** (**View → Toggle Output / Find in Files**) opens a dockable pane at the bottom or right
  edge of the window (**Dock Right** / **Bottom**).
- Searching scans text files below the chosen folder in the background (skipping binary files and
  build directories). Double-clicking any `file(line):` or `file:line:` result opens that file in
  the editor and jumps straight to the matching line.

[Back to the contents](index.md)
