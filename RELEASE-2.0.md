# MShell 2.0

New since 1.2:

## MultiShell

MSTerm is now MultiShell (`MSHELL.PRG`):

- **Tabs and windows**: split a tab into a new window (Alt-D, or drag the
  tab out); *File > New shell...* (Alt-M, or click the empty tab bar) opens
  a tab or window of any shell; sessions of windows and tabs are saved and
  opened (Alt-S, Alt-O, and `DEFAULT.MSS` at start-up).
- **Each tab has its own look**: font, colours, shell colours and inverse.
  New tabs start in their shell's standard look. *View > Custom colours...*
  has sliders and presets (Standard, WB 1.3, WB 2.0, VMS, Amber, Paper,
  Solarized, Midnight, Phosphor, Ocean).
- The tab bar uses the AES font size, with light and dark tabs.
- **STREX port, `MSHELL.1`** (while REXXD runs): `NEWWINDOW`, `NEWTAB`,
  `SELECT`, `CLOSE`, `TABS`, `SEND`, `SENDKEY`, `RUN` (waits, and returns
  the exit status as RC), `WAITFOR`, `GETTEXT`, `GETCWD`, `STATUS`,
  `CLEAR`, `INVERSE`, `OPEN`/`SAVESESSION` and `QUIT`. Example scripts are
  in `REXX\`.
- The version is in the About box; the Environment dialog has six shells.

## Shells

- **`DOS.TTP`**: a DOS-style shell (`DIR`, `COPY`, `XCOPY`, `DEL`, `REN`,
  `FIND`, `SORT`, `TREE`...), batch files with `IF`, `GOTO`, `FOR`,
  `CALL`, `SHIFT` and `CHOICE`, `AUTOEXEC.BAT`, redirection and pipes.
- **`CPM.TTP`**: a CP/M-style shell with drives as folders, user areas,
  `PIP`, `STAT`, `SUBMIT` and `DUMP`.
- Every shell: a tutorial, `SELFTEST` and `RX` commands, its status shown
  in MultiShell at each prompt, and incremental line editing. `RAM:` in ASH
  through RAMFS (a MiNT XFS or PRG).
- Faster on MiNT 1.08: quicker `stat`/`fstat`, `ls -l` from `Fsfirst`,
  buffered output.

## Also

Manuals for each shell in `DOC\`, `selftest` per shell (`selftest dos`,
`selftest all`), and new `inverse`, `tail` and `tutorial` commands.
