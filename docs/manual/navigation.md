# Navigation

## Opening and going up

- **Return** or a double-click on a folder shows it in the same side. A symbolic link to a
  folder is followed.
- Files, and packages such as apps, open with their default app.
- **Open With** in a file's context menu lists the apps that can open the selected files, the
  default first, and **Other…** to choose any app. With several kinds of files selected, it lists
  the apps that open all of them.
- **Always Open .txt Files With** (named after the selected files' extension) makes the chosen app
  the default for that kind of file, as Finder's Get Info → Open with → Change All… does. It shows
  only when every selected file is of one kind that macOS knows; the current default is checked.
  Blitter says in the window when the default has changed.
- Both are actions, `open-with` and `always-open-with`. In a menu (the context menus, or the
  File and Edit menus if you add them there, see [Tools and menus](tools-and-menus.md)) they list
  the apps; as a toolbar button they ask for an app. A settings file that lists its own context
  menu has them only once you add them.
- **⌘↑** (Go → Enclosing Folder) or the **↑** button goes up one level and selects the folder
  you came from.

## Back and forward

Each side keeps its own history.

- **⌘[** or **‹** goes back, **⌘]** or **›** goes forward.
- The Go menu does the same for the active side.

## The path bar and breadcrumbs

The bar at the top of each side shows the folder as clickable ancestor breadcrumbs:

- Click any segment in the breadcrumb trail to jump directly to that parent folder.
- Click empty space in the path bar, or press **⇧⌘G** (Go → Go to Folder…), to switch to the
  editable path field.
- Press **Return** to go there. **Escape** (or leaving the field) drops what you typed and returns
  to breadcrumbs.
- `~` is your home folder. A path without a leading `/` is taken relative to the side's folder,
  and `..` goes up, e.g. `../other`.
- Typing the side's own folder again reads it again.
- The **★** button at the right of the path bar toggles whether the current folder is in your
  Favorites.

## Favorites and recent folders

The **⌄** button at the right of the path bar opens a unified **Favorites & Recent Folders** menu
(**⌘Y** or **↓** while editing the path):

- **Favorites** appear at the top with their custom display names (if set).
- **Recent Locations** follow below, pinned folders first (with a pin) and then by frecency,
  automatically omitting the current folder, its breadcrumb ancestors, and folders already shown
  under Favorites.
- Choose any folder to go there.
- **Pin This Folder** / **Unpin This Folder** pins or unpins the current folder; hold **⌥** while
  the menu is open to **Unpin** or **Remove from Recent Folders**.
- **Add / Remove Current Folder**, **Edit Path…**, and **Manage Favorites…** sit at the bottom of
  the menu.
- Each side keeps its own recent list across launches.

## The folder tree

The tree has three sections:

- **Favorites**: Home, Desktop, Documents, Downloads and Applications to start with.
- **Volumes**: the mounted disks, updated when one is mounted or ejected. To eject one, choose
  **Eject** in its context menu, or press **⌘E** (File → Eject) while a side shows a folder on
  it. The startup disk cannot be ejected. If something still uses the volume, Blitter shows why
  macOS refused. A settings file saved before Blitter had Eject keeps its old menus: use **Reset
  to Default** in [Tools & Menus](tools-and-menus.md#menus-in-the-settings-window) to get it.
- **Cloud**: iCloud Drive and the cloud drives in `~/Library/CloudStorage` (Dropbox, Google
  Drive, OneDrive and others).

Clicking a folder in the tree shows it in the side. The tree follows the side: going to a folder
selects it in the tree.

## Favorites

The Favorites are the folders at the top of each side's tree.

- **Go → Favorites** lists them; **⌃1** to **⌃9** go to the first nine in the active side.
- **Add to Favorites** is in the tree's context menu, and in the file list's: for the one
  selected folder, or (a right-click on empty space) the side's folder.
- On a favorite in the tree: **Move Up in Favorites**, **Move Down in Favorites**, **Remove from
  Favorites**.
- **Settings… → Favorites** shows the list to reorder, add (**Add Folder…**), edit paths, or give
  any favorite a custom display name (stored as `"Name|path"` in `[favorites] folders`).

They are kept in the [settings file](settings.md) as `[favorites] folders`, with `~` for your home
folder, so they travel with your settings. A change from the tree or the file list writes only
that line; your own comments in the file stay.

The tree's context menu also offers the folder's actions (New Folder, Copy Path, Compare
Folders, the Git actions, and the tools listed for folders in the settings file); they run on
the folder you clicked. **⌃↩** opens the context menu from the keyboard.

[Back to the contents](index.md)
