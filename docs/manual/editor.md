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
- Unsaved tabs show a dot (`•`). **⌘S** saves, **⇧⌘S** saves as, **Editor → Save a Copy…** writes
  a copy without altering the current tab, and closing a tab, window, or quitting Blitter prompts to
  save or discard unsaved edits.
- Open editor tabs and their last line positions are saved with the window layout and restored when
  Blitter relaunches.
- **Editor → Open Selected Filename** (**⌥⌘O**) resolves the selected text (or token under the
  caret, including `:line` or `(line)` suffixes) relative to the current document or side folder and
  opens it in the editor.
- **Editor → Copy Path** copies the active file's full path, **Editor → Read-Only** locks the
  buffer against edits (`[RO]`), **Editor → Revert** reloads from disk, and **Editor → Close All
  Tabs** closes every tab in the active editor pane.
- When Blitter regains focus, open files are checked off the main thread for external disk changes:
  unmodified tabs reload automatically, while modified tabs ask whether to reload or keep your
  edits.

## Encodings and line endings

- Blitter automatically detects and preserves **UTF-8**, **UTF-8 with BOM**, **UTF-16 LE**,
  **UTF-16 BE**, and **Western (Latin-1)** encodings, showing the active encoding in the editor
  status bar.
- Choose **Editor → Encoding** (or the editor context menu) to convert the current document to
  another encoding on next save.
- Choose **Editor → Line Endings** to switch and convert line endings between **LF (Unix)**,
  **CRLF (Windows)**, and **CR (Classic Mac)**, or run **Convert Line Endings**.

## Code editing, folding and completion

- **Comments**: **⌘/** (**Editor → Block Comment**) toggles language-appropriate line comments
  (`//`, `#`, `--`, etc.); **⌥⌘/** (**Stream Comment**) wraps or unwraps the selection (or word
  at caret) with block/stream comment delimiters (`/* … */`, `<!-- … -->`, etc.).
- **Lines & Case** (**Editor → Lines & Case**): Duplicate selection or line (**⌃⌘D**), Move Line
  Up / Down (**⌥↑** / **⌥↓**), Make Uppercase (**⌃⌘U**), Make Lowercase (**⌃⇧⌘U**), Join Lines,
  Split Lines, and Reverse Selected Lines.
- **Auto-indent & indentation**: pressing **Return** preserves indentation (and indents after `{`
  or `:`). **Editor → Change Indentation Settings…** adjusts Tab size, Indent size, and Tabs vs.
  Spaces, with a **Convert** button to re-indent existing lines.
- **Code folding**: click the fold margin next to line numbers, or use **⌥⌘[** (**Toggle Current
  Fold**) and **⌥⌘]** (**Toggle All Folds**).
- **Word completion**: press **⌃Space** (**Editor → Complete Word**) to pop up completions matching
  words already in the current document.

## Syntax highlighting, themes and large files

- Language syntax highlighting is detected automatically from the filename or extension via Lexilla
  (Swift, C/C++, Rust, Python, JSON, YAML, TOML, Markdown, Shell, SQL, Diff, Makefile, and more),
  and can be overridden per tab via **Editor → Language**.
- Editor colors and font stay synchronized live with Blitter's active Base16/Base24 theme and
  fixed-width font. While an editor pane is active, **⌘+** / **⌘−** / **⌘0** zoom the editor
  text independently of the file list font size.
- **Editor → View** toggles Word Wrap (**⌥Z**), **Use Monospaced Font** (enabled by default, using
  your fixed-width font or Menlo), Whitespace, End-of-Line markers, Line Numbers, Indentation
  Guides, Fold Margin, and a 120-column Long Line Guide.
- Files load asynchronously off the main thread. Files of 20 MB or larger open in **Large File
  Mode** (indicated by the `LARGE FILE` badge), disabling syntax lexing and word-wrap overhead so
  jumping to the end remains instant.

## Find, Replace and Filter Lines

- **⌘F** opens the modeless floating **Find** panel when the active side is in Editor mode;
  **⌥⌘F** opens **Replace**. Both support Match case, Whole word, Regular expression, Transform
  backslash expressions, Wrap around, Search in selection, Reverse direction, and Mark All / Clear.
- **⌘G** / **F3** (**Editor → Find Next**) and **⌥⌘G** / **⇧F3** (**Editor → Find Previous**)
  step directly through matches without reopening the Find panel; **⌃⌘E** (**Use Selection for
  Find**) loads the selected text or word under the caret as the search term.
- **⌥⌘I** (**Editor → Incremental Search**) opens an inline search bar above the editor that jumps
  to matches as you type (**Return** / **⇧Return** step forward/backward; **Escape** closes).
- **⇧⌘L** opens **Filter Lines**, hiding non-matching lines in place while keeping line 1 visible.
  A `FILTERED (N / M lines)` badge appears in the status bar; click it or **Show All Lines** to
  restore the full document.
- **⌥Z** toggles Word Wrap; the toolbar also toggles visible whitespace.

## Navigation, bookmarks and multi-selection

- **⌘L** (**Editor → Go to Line…**) jumps to a line number or `line:column` position.
- **Bookmarks**: click the bookmark margin next to line numbers or press **⌃F2** to toggle a
  bookmark on the current line; **⌥F2** / **F2** (in Editor mode) and **⌥⇧F2** / **⇧F2** jump to
  the next or previous bookmark; **Editor → Bookmarks → Select All Bookmarks** multi-selects every
  bookmarked line; **Clear All Bookmarks** clears them.
- **Brace matching**: matching `()[]{}` pairs highlight automatically as the caret moves; press
  **⌃]** (**Match Brace**) to jump to the opposite brace or **⇧⌃]** (**Select to Brace**) to select
  between them.
- **Multi-selection**: **⌘D** (**Selection Add Next**) selects the word under the caret and adds
  successive occurrences; **⇧⌘D** (**Selection Add Each**) selects every occurrence in the document
  for simultaneous multi-caret editing.

## Output, command runner and Find in Files

- **⇧⌘O** (**View → Toggle Output / Find in Files**) opens a dockable pane at the bottom or right
  edge of the window (**Dock Right** / **Bottom**).
- Searching scans text files below the chosen folder in the background (skipping binary files and
  build directories). Double-clicking any `file(line):` or `file:line:` result opens that file in
  the editor and jumps straight to the matching line.
- **⌃⌘R** (**Editor → Output → Run Command…**) runs a shell or build command in the working folder
  and streams stdout/stderr live into the Output pane; **Stop Command** cancels a running command.
- **⌃F4** (**Next Message**) and **⌃⇧F4** (**Previous Message**) step through `file:line:` and
  `file(line):` diagnostics or search hits in the Output pane, resolving relative paths against the
  command's working folder; **⌃F6** switches focus between the editor and the Output pane.

[Back to the contents](index.md)
