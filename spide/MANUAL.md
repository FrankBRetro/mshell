# MShell for SpriNTtoMac: the manual

**This version is experimental.** It has been tested on the simulator of the spasm project, but not yet on SpriNTtoMac. The MShell you know is still there, one folder up.

## Starting

`C:\APPS\MSHELL\SPIDE` has `MSH030.PRG` for SpriNTtoMac and other machines with a 68030 or better, and `MSHELL.PRG` for a 68000. They use the shells (`MSH.TTP`, `ASH.TTP` ...), the texts (`MSHELL.RSC` and the other languages')
and the sessions of the folder above, so they have to stay below it.

The first time they begin with the settings of the other MShell. *Save* in *File > Environment* writes their own, into `SETTINGS.INF` in the folder `SPIDE`; `MSHELL.INF` is only read. `DEFAULT.MSS`, the session to start with, is
the same for both.

## What is new

- **Dialogs that do not block.** While *Environment*, *Custom colours* or *GDOS font* is open, the shells go on and all windows can be used. *Custom colours* shows them in the tab at once, also in high colour; *Cancel* takes them back.
- **The looks of other systems**: *Window > Theme*. The tabs and the dialogs follow it, and so does the see-through setting of SpriNTtoMac. The text keeps the colours of its tab.
- **See-through text**, on SpriNTtoMac: *View > See-through...* says how solid the background of the tab in front is, from 10 to 100 %, and whether what is below is blurred. One sees it at once, and *Cancel*
  takes it back. Each tab has its own; letters are always solid. *OK* is for this tab and all new ones, *All tabs* also for those that are open. As long as nothing is chosen it is 80 %; *As Window > Theme... says* goes with
  *Solid* there. Sessions do not remember it: their tabs begin as new ones do.
- **Icons**: with AES 4.1 or newer a window can be made an icon. Its shells go on.
- **Hints**: *Window > Show hints*, and the Help key.

![Environment](docs/environment.png)

Everything else works as described in the [README](../README.md) of the folder above: tabs that can be dragged within a window, into another or out onto the desktop, the menu with all shells at the empty end of the tabs, the job
menu of the right button, dropping files, inverse colours, 6x8 and MeagRE fonts, sessions, all keys with Alternate, and the script commands of the STREX port `MSHELL.1` (`MSHELL.2` if both programs run).

Function keys, and Alternate with a letter that MShell does not use, open the menus. All other keys go to the shell.

MIT licence, Copyright (c) 2026 Francis C Bullen: see `../LICENSE`.
