# MShell 2.1

- ASH tabs behave like the AmigaDOS console: typing anything while a
  command runs holds its output back (the space bar is easiest), and the
  command stops when it next writes. Backspace back to an empty line,
  Ctrl-X or Return lets it go on; with Return the typed line runs as the
  next command. Programs that read keys one at a time (vi, less) get
  every key as before, and the other shells are unchanged.
- ASH break keys: Ctrl-C breaks the command and every script running it
  (before, a script carried on after a command it broke); Ctrl-D stops a
  script after its current command, leaving outer scripts running;
  Ctrl-E and Ctrl-F set the other two flags, as `Break E` and `Break F`
  do; Ctrl-\ is end of file.
- NewShell and NewCLI open the new shell in a window of its own, as on
  the Amiga, in the same folder. `WINDOW "CON:x/y/width/height/title"`
  places and names it; the new TAB switch opens a tab instead.
- ps and top on MultiTOS: CPU time (TIME, %CPU), parent, process group,
  priority and state now come from the kernel's process record, as in
  TaskMan; before they showed only names and memory there. FreeMiNT
  (U:\KERN) and MagiC (MCPU.PRG) are unchanged.
- STREX/TERMTEST.REX: tests for the pause, the break keys and NewShell.
