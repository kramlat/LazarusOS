# Moving the Finder to ring 3

Goal: one Finder, running as a ring-3 process (`tests/user/userhello.c`, mode 14, `finder_app`), so the kernel's
Finder (`src/Finder/*`, the Finder-facing half of `src/MenuCommands.c`, `EventDispatcher.c`, `WindowResizing.c`) can be
deleted. The kernel keeps only services the Finder asks for through the Toolbox bridge
(`src/Platform/x86_64/toolbox_bridge.c`, `include/Platform/UserToolbox.h`).

## Where things are today

| Piece | Kernel (to retire) | Ring 3 now |
|---|---|---|
| Folder windows | `folder_window.c` (3.9k lines): icon + list view, selection, drag, rename, type-ahead, Clean Up | `finder_app`: one icon-view window per folder, catalog positions, drag to reposition, scroll bar, zoom/shade, open files |
| Menus | `finder_menus.c` builds the bar from `fmn2`; `MenuCommands.c` holds the kernel-window commands | **the commands**: the kernel keeps the bar and forwards each command to the front ring-3 window (`UserToolbox_ForwardFinderCommand`, an app4 event); `fn_command` carries out New Folder, Open, Close, Duplicate, Make Alias, Put Away, Trash, Get Info, Copy/Paste/Clear, Select All, Clean Up, the View and Sort commands, Label, Undo (stage 1, below) |
| Desktop | `desktop_manager.c` (2.6k): volume icons, Trash icon, desktop items, drag to Trash, eject | **the icons**: model, drawing, selection, drag, drop, open (stage 4a, below). The kernel paints only the backdrop. |
| Trash | `trash_folder.c`, `finder_confirm.c` | nothing |
| Aliases, labels, Get Info, Find, About This Computer | `alias_manager.c`, `finder_labels.c`, `GetInfo.c`, `Find.c`, `AboutThisMac.c` | nothing |
| Control Panels folder (virtual IDs -100..-107) | `folder_window.c` | nothing |

The Finder deliberately has no menu bar of its own: the bar stays the system's (one bar for every process, owned by the front application), so
the `fmn2` table is read by the kernel and only commands cross the bridge. What stage 1 still lacks: Cut (`cut `) and the commands the
forwarding table `kTaken` does not list (`info`, `wall`, `favs`).

Bridge limits (raise when a stage needs it): `UT_MAX_WINDOWS` 8, `UT_MAX_MENUS` 12, `UT_MAX_CONTROLS` 16.

## Stages (each ends with a boot test and a commit)

1. **Finder commands as a service (done, in a different shape).** Ring 3 installs its own menu bar (File, Edit, View, Special, Label) from the
   `fmn2` command table and acts on its own windows: New Folder, Open, Close Window, Select All, Clean Up, View as
   Icons/List, Label. Needs: resource access from ring 3 (`GetResource` for `fmn2`), selection + keyboard in
   `finder_app`, raising the window/menu limits.
2. **List view in ring 3 (done).** The table has Name, Date Modified, Size, Kind and Label, disclosure triangles with in-place
   expansion, and sorting by any column's header or the Arrange menu. View > Show Permissions adds the BSD Owner, Group and Access
   columns (HFS+ catalog `bsdInfo` -> `HPEntry` -> `CatEntry` -> the `LZItemPerms` bridge call; labels by name through `LZLabelName`).
   Not yet: Date Created and Comments columns, column resizing and dragging, per-folder column choices (Show Permissions is
   Finder-wide), chmod/chown from Get Info.
3. **File operations (done; audited 2026-12-12)**: Duplicate, Make Alias, Put Away, Move to Trash, Get Info (window), rename, Undo, Cut/Copy/Paste via
   the Scrap Manager, drag between windows, type-ahead, Tab.
4. **Desktop and Trash**: a backdrop "desktop window" owned by the Finder (volume icons, Trash, desktop folder items),
   drag to Trash, Empty Trash, Eject, Restart, Shut Down (Special menu), About This Computer, Find.
5. **Virtual folders and the rest**: Control Panels / Apple Menu Items folders as real catalog folders opened by their
   owners; Finder Wallpaper; alert dialogs.
6. **Retire**: delete `folder_window.c`, `desktop_manager.c` and friends, drop the `IsFolderWindow` branches in
   `MenuCommands.c`/`EventDispatcher.c`/`WindowResizing.c`, remove the kernel startup path. The kernel keeps the Toolbox
   bridge and the system services.

Nothing in the kernel Finder is removed before its ring-3 replacement boots and works.

## Stage 4a: the desktop's icons (done)

The system paints the wallpaper and the pattern; the Finder owns the icons. When the Finder starts it calls `LZDeskOwn`;
from then on:

- **Painting.** The desk hook repaints the backdrop and records the rectangle (`Desk_AddDirty`), then posts the Finder a
  `dupd` event. The Finder calls `LZDeskBegin`, which returns the pieces of that rectangle no window covers (rectangle
  subtraction against every visible window), clips to each piece with `LZDeskClip` and draws its icons with
  `LZPlotDesk` (a disk or the Trash) or `PlotFileIcon` with the desktop-label flag (Desktop Folder items), then `LZDeskEnd`.
  `LZDeskBegin(rect, n, 1)` gives the pieces of one rectangle without repainting the backdrop (a selection change);
  `LZDeskInval` repaints the backdrop under a rectangle and so asks for a redraw (an icon that moved or went).
- **Clicks.** The dispatcher posts desk clicks as `dclk` (where, modifiers). The Finder hit-tests, selects, opens on a
  double-click, and tracks the drag itself (an XOR outline through `LZDeskGhost`, pointer from `LZDeskVol(-4)`).
  Drops: onto the Trash (items are trashed, a disk is ejected through FILEOP 15), into a Finder window (a move), onto bare
  desktop (the icon keeps its place: `fn_saveloc`, or `LZDeskVol(-3)` for a disk).
- **Model.** The Trash, the mounted disks (`LZDeskVol(index)`), and the Desktop Folder's items (FILEOP 14 names the
  folder). Kernel changes that matter (mount, unmount, Trash fill state, a drop made by a window) post `dmod`.
- **For the kernel's menus** the Finder publishes what is selected (`LZDeskSel`), so Put Away, Eject and Make Alias enable.
- Ownership is sticky: a killed Finder leaves a bare desktop and a respawned one takes it again.

Open, Select All and Tab on a selected desktop icon are the Finder's too (the kernel posts `dopn`, `dsal`, `dtab`; Get Info reads
the published selection). A disk dropped onto a window, a folder or another disk becomes a new folder of its contents there
(FILEOP 16); a disk onto itself is refused.

Multi-select on the desktop is the Finder's: Shift-click toggles, a drag on bare desktop is a rubber band, Select All takes every icon but the Trash, a drag carries the whole selection (to the Trash, a window, a folder or bare desktop), and Open opens each. The menus (Get Info, Eject, Put Away) still act on the last-chosen icon (`LZDeskSel` publishes one).

Disk windows are the Finder's on any volume: a folder window carries its volume (`FnWin.vref`, `FnItem.vref`), so a second disk opens in its own window beside the boot disk's (both roots are folder 2). Alias badges on desktop icons follow the same test as windows (`alis` type or the alias flag). Between volumes there is no copy or move yet (a drag across volumes does nothing), and the kernel's `LZWindowFolder` still records only a directory.

Still the kernel's: nothing of the desktop's icons. Then stage 6 deletes the icon model in
`desktop_manager.c`.
