# Settings

Blitter keeps its settings in one text file, `~/.config/blitter/settings.toml`.

- **Settings…** (**⌘,**) opens a window for the common settings.
- **Open Settings File** in the window opens the file itself in the text editor tool.

Blitter reads the file at launch and again whenever it changes, so an edit takes effect as soon
as you save it. A setting that is missing or wrong falls back to its default. The problems are
listed at the bottom of the main window, each with **Dismiss**.

The [settings file reference](reference/settings.md) lists every setting with its default.

## The Settings window

Six tabs: Files, Favorites, Fonts, Colors, Compare, and Tools & Menus. Change what you like, then **Save**
(**⌘S**), or **Revert** to drop your changes. Save closes the window once the settings are written;
if they cannot be, the window stays open and says why.

- Saving writes the whole file anew, with Blitter's own comments. **Comments of your own in the
  file are not kept.**
- If the file changed on disk while the window was open, Save applies only what you changed in
  the window to the file as it is now.
- If the file cannot be read as a whole (it is not valid TOML), the window says so and does not
  save; fix the file in a text editor first.

### Files

![The Files tab](images/settings-files-light.png)

- **Date format**: how the Date Modified column shows dates, as a Unicode date pattern such as
  `yyyy-MM-dd HH:mm`. **Now:** shows what it looks like.
- **Columns of a new file list**: the columns a side shows until you change its columns in the
  list's header, and what **Default Columns** goes back to.
- **Dragging items onto a list**: whether a drop moves or copies them; **⌥** always copies,
  **⌘** always moves. **⇧⌘M** switches it until Blitter quits (see
  [Drag and drop](file-operations.md#drag-and-drop)).
- **Vertical row spacing**: `Low (Compact)`, `Medium (Default)`, or `High (Comfortable)` for both
  file lists and folder trees (`row_spacing` in `[files]`).
- **Ask before Delete Immediately**: whether **⌥⌘⌫** asks first.
- **Color git working copies by their state**: see [Git](git.md).

### Favorites

![The Favorites tab](images/settings-favorites-light.png)

The folders at the top of each side's tree, in order: **Add Folder…** adds one, and a selected
favorite can be given an optional custom **Name** as well as an edited **Folder** path (`~` is your
home folder), moved with ↑ ↓ or removed with −. See [Navigation](navigation.md#favorites).

### Fonts and zoom

![The Fonts tab](images/settings-fonts-light.png)

The fonts of the file lists and folder trees; dialogs keep the system font.

- **Font**: any font family, or System.
- **Fixed-width font**: for the dates and permissions, so they line up.
- **Size**: 8 to 32 points.
- **Folders** and **Files**: the style of the names, each Regular, Bold, Italic or Bold
  Italic. The folder style is for folders in the file list and the folder tree; apps and other
  packages count as files. In the settings file they are `folder_style` and `file_style`.
  With a bold style, fast-filter matches stand out by not being bold.

**⌘+**, **⌘−** and **⌘0**, or Ctrl and the mouse wheel over a list, change the size too. Blitter
saves the new size in the file by changing only the `size` line, so your comments stay.

### Colors

![The Colors tab with schemes chosen](images/settings-colors-chosen-light.png)

**Rows** at the top sets how the rows of a list are told apart:

- **Lines** (the default): a thin line under each row of the file lists and of the Git windows'
  lists. The folder tree has none.
- **Stripes**: every other row colored, in the folder tree too.

The line is the background with a little of the text color mixed in, so it shows in dark
schemes too; the stripes take the scheme's `stripe` color. The Git windows take the setting when
they open.

Blitter takes its colors from [Base16 or Base24](https://github.com/tinted-theming/home)
schemes: one for light mode, one for dark mode. Use **Filter themes…** to search built-in schemes
by name or author; each scheme shows its color swatches, and live **Light Preview** / **Dark
Preview** cards below show sample folder, file, and git colors. **System** keeps macOS's own
colors.

What you choose here, and Lines or Stripes, shows in the whole window at once, so you can try it
on your own folders. **Save** keeps it; **Revert**, or closing the Settings window without saving,
goes back to the colors in the settings file. A scheme typed under **Other** that Blitter has not
downloaded yet shows once it is saved.

- **Built in:** 22 schemes, among them Tomorrow Night Blue, Nord, Dracula, Gruvbox, Catppuccin,
  Rosé Pine, One Dark and Solarized. Each list shows its own kind first (the light mode's the
  light schemes, the dark mode's the dark ones), then the other kind: a light scheme for dark
  mode, or a dark one for light mode, is one click away.
- **Other:** type the name of any scheme of the
  [tinted-theming collection](https://tinted-theming.github.io/tinted-gallery/) (e.g.
  `gruvbox-material-dark-hard`; it is downloaded once and kept in the `schemes` folder next to the
  settings file), a scheme file (`~/themes/mine.yaml`) or an address (`https://…/mine.yaml`),
  and press Return.
- Your own scheme can be in the settings file: `[theme.schemes.<name>]` with `base00 = "#181818"`
  and so on.

Which of a scheme's colors each part of the window takes (the background, the stripes or lines,
the selection, folders, hidden items, the git states) is set in the settings file, under
`[theme.roles]`. Rows are `rows = "lines"` or `"stripes"` under `[theme]`.

### Compare

![The Compare tab](images/settings-compare-light.png)

The tool for Compare Files and Compare Folders: Beyond Compare if it is installed, else
FileMerge; or a command line of your own, one argument per line, with `{left}` and `{right}` for
the two items. For example, for Beyond Compare's command-line tool:

```
bcomp
{left}
{right}
```

### Tools & Menus

![The Tools & Menus tab](images/settings-tools-light.png)

The tools, the context menus, and the File and Edit menus' items with their shortcuts. See
[Tools and menus](tools-and-menus.md).

[Back to the contents](index.md)
