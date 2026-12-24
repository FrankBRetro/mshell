# MShell 2.2

## Smaller shells

- The five shells (MSH, ASH, VSH, CPM, DOS) and their command programs
  are built with libcmini, with a small layer of GEMDOS and MiNT calls
  (src/compat) standing in for the parts of MiNTLib it lacks: processes,
  signals, terminals, folders.  Each shell takes about half the memory it
  did, which counts for every open tab.  `make SHELL_MINTLIB=1` still
  builds them with MiNTLib.
- Files the shells read (history, scripts, settings) are read a block at
  a time; libcmini read them a byte per GEMDOS call, and a full history
  file made a new tab take seconds to open.
- With a U: drive (MiNT, MagiC), `/c/...` paths mean U:\c\..., as in
  MiNTLib, so MiNTLib programs started from MSH find `/c` too; `cd` to
  another drive works.
- MSH runs a file that isn't a program as a script: `#!/bin/msh` (or sh,
  bash, or no `#!` line at all) in MSH, any other `#!` line in the program
  it names.
- ASH: `Exit` closes the shell, as `EndCLI` does.

## MultiShell

- Clicks are never lost: single clicks from the AES (double clicks are
  counted by MultiShell), clicks made while a tab is drawing are kept and
  handled in order, a click on a window behind brings it forward and acts
  on the tab under the pointer.
- Tabs: holding the button on a tab for a moment picks it up (the flat
  hand); dropped on its own tab bar it moves there, on another MultiShell
  window it joins it, on the desktop it gets a window of its own.  The
  number of tabs per window is limited to what fits across the screen.
- Right-click on a tab: its jobs (MSH), with fg, bg and kill (MiNT).
- Drag and drop files and folders into a tab: their paths are typed in
  the shell's own form (AV and AP_DRAGDROP).
- Priority boost (View > Boost, BOOST= in MSHELL.INF, STREX BOOST):
  MultiShell runs a little above its shells, so typing and switching
  stay quick while they work.
- Typing: every key typed ahead goes to the shell at once; switching
  between tabs with different fonts draws once, not twice.
- ST low resolution (320 pixels): 40-column dialogs and the 6x8 font.
- MSTerm is now called MShell everywhere: MSHELL.RSC (and DE, FR, IT,
  ES), MSHELL.INF (an old MSTERM.INF is read and copied over), the man
  page mshell(1).  The MSTERM, MSTERM_PIPE and MSTERM_ID environment
  variables keep their names.

## Commands

- ps, top, uptime, w: start in a fraction of the time on MultiTOS (each
  process's memory straight from the kernel, no U:\KERN probing where
  there is none).
- man: looks only in the section folders a MAN directory has.
- selftest: `-s` times how long every command takes to start (each given
  nothing it could change); new tests for `/c` paths and scripts; its
  test files are written byte for byte (FileSize no longer saw CR LF).

## STREX scripts

- JOBTEST.REX (job control and the tab job menu), STRESS.REX and
  STRESALL.REX (responsiveness under load, with MultiShell's own STATS
  and STREX's RXTIMING), IDLESTAT.REX; new port commands JOBS, TABAT,
  LASTMENU, BOOST, STATS.  TERMTEST and JOBTEST start MultiShell
  themselves.

## Known issues

- MagiC: TERMTEST's ASH pause tests fail (the tab under test ends), while
  the pause itself works when typed.  The test is to be looked at.
- Background jobs that read the terminal are not stopped (SIGTTIN) under
  MultiTOS.
