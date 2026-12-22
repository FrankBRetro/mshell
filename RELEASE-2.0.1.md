# MShell 2.0.1

- MultiShell: *View > Custom colours...* no longer vanishes when the first
  colour is chosen in a tab that still had the desktop's colours. The tab
  was redrawn over the dialog, which went on running unseen; clicking
  where a slider had been drew just that slider. The dialog is now drawn
  again over the window.
- STREX port: new commands FONT, FONTS, COLOURS (COLORS), PRESET and
  PRESETS, to set a tab's font (system sizes or a GDOS font and size) and
  its own colours (four $RGB values, or one of the Colours dialog's sets)
  from a script. DOC/STREX.TXT has the details.
- STREX/TERMTEST.REX: unit tests for MultiShell itself through its port:
  tabs and windows, every shell, running commands, typing and line
  editing, waiting, fonts, colour presets and custom colours, and the
  errors. `RX STREX\TERMTEST`, or `RX STREX\TERMTEST SLOW` to watch it.
- STREX/RUNALL.REX: every test at once. It starts MultiShell if it isn't
  running, runs TERMTEST, then `selftest all` in a tab of its own, and
  says how both went (RC 0 when everything passed). RUNALL and TERMTEST
  also write what they show to RUNALL.LOG and TERMTEST.LOG next to
  MSHELL.PRG. On MultiTOS: TERMTEST 149/149, selftest 150/150.
- STREX port: `COLOURS tab ON` brings back the tab's own colours after
  `COLOURS OFF`, as View > Shell colours does (it gave the shell's
  standard ones).
- The example scripts' folder is now STREX (was REXX), as in the other
  programs with STREX ports.
- Line editing in all five shells on a line longer than the window: the
  cursor now moves between the screen rows the line wraps onto, so ^A,
  the arrows, inserting and deleting, ^K, ^U, history, ^L, ^C, Tab's list
  and ^R work on the second row too. Checked by tests/lineedit.py
  (`make lineedit-test`) on a VT52 screen like MSTerm's and the TOS
  console's.
- New command `date` in BIN: shows the date and time, with `+format`
  (%Y %m %d %H %M %S and the rest) and `-u`, and sets the clock with
  `date MMDDhhmm[[CC]YY][.ss]` (handy on an ST with TOS's year-2000
  problem). MSH had no way to show the date before.
