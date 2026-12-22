# The two sides

Blitter always shows two sides next to each other. One of them is the **active side**: the
**source**. The other one is the **destination**.

- Copy, move and compare work from the source to the destination: **F5** copies the active
  side's selection into the other side's folder, **F6** moves it there.
- Menu commands and shortcuts act on the active side.
- The active side's path field is drawn in the accent color.

## Changing the active side

- **Tab** switches to the other side (View → Switch Active Side).
- Clicking anywhere in a side makes it active: its list, its tree, its path field or its
  buttons.

## Several windows

**File → New Window** (**⌘N**) opens another window, both its sides at the active side's folder,
the size of the window in front. Each window has two sides of its own, with their own history,
recent folders and active side.

- **F5** and **F6** copy and move between the two sides of one window. To copy or move between
  windows, drag the items from one window to the other.
- Menu commands and shortcuts act on the window in front. A Git window belongs to the window it
  was opened from.
- The windows share the rest: the settings, Favorites, Undo, and the running file operations,
  which every window's jobs strip shows.
- Blitter keeps each window's sides and place, and opens them all again at the next launch.
  Closing the last window quits Blitter.

## Tabs, pane modes and split layout

Each side has a header bar with per-side tabs and a **Files | Editor** mode switcher:

- **⌘T** opens a new tab on the active side, **⌘W** closes the current tab, **⌃Tab** / **⇧⌃Tab**
  cycle tabs, and **⌘1**–**⌘9** select tabs directly. Each file tab keeps its own folder, history,
  sort order, selection and fast filter.
- **⇧⌘E** (or the **Files | Editor** control) switches a side between file browsing and the
  [integrated editor](editor.md).
- **⌘\\** toggles between dual-pane and single-pane (maximized active side) layout.
- Blitter remembers the center split ratio separately for each pane-mode pair (`Files | Files`,
  `Files | Editor`, `Editor | Files`, `Editor | Editor`). Double-click the center divider or press
  **⇧⌘0** (**View → Layout → Reset Split Ratio**) to reset, or pick **30 / 70**, **50 / 50**, or
  **70 / 30** from **View → Layout**.

## Sizes

- The splitter between the two sides, and the one between each side's tree and list, can be
  dragged. Blitter keeps their positions.
- Widening the window gives the extra room to the file lists. A tree keeps its width.

[Back to the contents](index.md)
