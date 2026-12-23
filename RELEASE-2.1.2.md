# MShell 2.1.2

- README: ASH in an MSTerm tab now described as the AmigaDOS console it
  behaves like: typing holds a command's output back (Backspace, ^X or
  Return lets it go on, Return keeping the line as the next command);
  ^C breaks the command and every script running it, ^D stops a script
  after its current command, ^E and ^F set the other flags, ^\ is end of
  file; vi, less and top still get every key; NewShell and NewCLI open a
  window of their own (`NewShell "CON:0/20/640/200/Work"`), and
  `NewShell TAB` a tab.
- No changes to the programs since 2.1.1 apart from the version number.

Changes since 2.1 (see RELEASE-2.1.md and RELEASE-2.1.1.md): MultiShell
starts MCPU.PRG under MagiC so ps and top show CPU times; the AmigaDOS
console pause and break keys in ASH; NewShell windows; CPU times in ps
and top on MultiTOS.
