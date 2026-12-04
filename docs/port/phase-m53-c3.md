# M53 step C3: SYSTEM > FILES (CLEAN UP and EXT FOLDERS in one page; Linux desktop and Windows, macOS unchanged)

Approach: built the same way as LOOK (C2). `lua/core/menu/files.lua` is a thin page over the two existing pages `core/menu/extra.lua` (EXT FOLDERS) and `core/menu/cleanup.lua` (CLEAN UP). Their rows, lists, questions, detail views, messages, the folder window, the drop of a folder and the files they work on (the ext folder list, the links, the disabled/ folder and its manifest) are not re-implemented and not changed.

- **draws** the rows of both under a heading each ("- EXT FOLDERS -", then "- CLEAN UP -"), with the value texts of the old pages (MISSING / BLOCKED / NO LINK, IMPORT / IMPORT GONE, the sizes and counts), the folder path of the selected folder as a moving line under the rows, the page's last message and the key hint.
- **sends the keys** to the page the selected row belongs to. E3 changes REMOVE >N DAYS only on that row; K3 does what it did (ADD FOLDER opens the folder window; a folder asks before it is removed; a CLEAN UP line opens its list or asks); K2 goes out of a list or a question first, else to SYSTEM. E2 moves over all the rows, from the last folder on to the first CLEAN UP line and back.
- **hands over the whole screen** while a question (EXT FOLDERS) or a list or the detail view (CLEAN UP) is open.
- **ownership** (the lesson of C2): a page is owned by FILES only when FILES starts it (`next_owner`, consumed by its `init`). Started by its own id (`EXTRA`, `CLEANUP`) it has no owner and behaves as before. The owner decides which page redraws when news arrives (a folder chosen in the window, a folder dropped): `extra.shown_on()`.
- **the right-click item "Ext folders"** (`_norns.open_extra_folders`) opens FILES where it exists, else EXTRA.

SYSTEM's list on Linux and Windows is `DEVICES, AUDIO, MODS, LOOK, MIDI MAP, FILES, RESET, RESTART`. The pages EXTRA and CLEANUP stay registered, so anything that opens them by id still works. The Mac and the devices are unchanged (CLEAN UP; EXT FOLDERS only where the ext functions exist).

**No setting lost, every saved value compatible:** the ext folder list, the old import links and the CLEAN UP files are read and written by the old pages' code, untouched. FILES writes no file of its own.

Tests (fail on the old code, `phase-m53-c3-without.txt`): `linux/tests/files_page_test.lua` (linux, windows and macos), covering the SYSTEM list per platform, every row reachable with E2 down and up, both sections with the real `tidy.sh`, the questions and lists on the whole screen, the folder picker answer redrawing FILES, **and each way the old pages open**: by their own ids (no owner leaked either way) and from FILES (owned), plus `_norns.open_extra_folders`. `page_width_test.lua` has a FILES block; the Linux probe `probe_ext_folders.lua` checks that the item opens FILES and that EXTRA still opens by id; the Windows maiden probe 7d does not press K3 on FILES (it changes files).
