# MSH tools — a GEM console, shell and Unix commands for MultiTOS / MiNT

| Program | What it is |
|---|---|
| `MSHELL.PRG` | MultiShell, the GEM terminal (MSTerm): multiple windows with tabs, VT52, scroll-back, mouse select / copy / paste, system, 6×8 or any GDOS font, inverse colours, Environment dialog |
| `MSH.TTP` | bash-like shell: line editing, persistent history with ^R search, Tab completion, pipes, redirection, `&&` `\|\|` `;`, job control (`&`, ^Z, `fg`, `bg`, `jobs`, `kill`); starts GEM programs through the AES |
| `ASH.TTP` | MeagREDOS shell: about 100 MeagREDOS commands built in (`List`, `Dir`, `Copy`, `Assign`, `Execute`, `If`, `Eval`, `RequestChoice`, `Format` ...), with templates (`List ?`), MeagRE paths (`SYS:`, `/`, `:`), patterns (`#?.c`), variables and scripts (`.KEY`); same line editing and job control as MSH; the Unix commands only as `UNIX:ls` (or `Path UNIX: ADD`), with `Tar`, `Zip`, `UnZip`, `GZip`, `GUnZip` taking MeagREDOS templates |
| `VSH.TTP` | DCL shell in the style of VMS: `DIRECTORY`, `TYPE`, `COPY`, `SET DEFAULT [.SUB]`, `SHOW SYSTEM` ... with abbreviations and `/QUALIFIERS`, file specs (`C:[APPS.MSHELL]X.TXT;1`), logical names, symbols (`DIR :== DIRECTORY/SIZE`), lexical functions (`F$SEARCH`, `F$EXTRACT` ...), command procedures (`@X.COM` with `IF/THEN/ELSE`, `GOTO`, `ON ERROR`), `HELP`; green on black in MSTerm |
| `CPM.TTP` | CP/M-style shell: an `A>` prompt, drives `A:` to `P:` as folders (`MOUNT C: C:\WORK`) with user areas 0-15, `DIR`, `ERA`, `REN`, `TYPE`, `USER`, and `STAT`, `PIP`, `SUBMIT` (`$1`..., `PROFILE.SUB` at start), `DUMP`, `SHOW`, `SETDEF`, `ED` built in; runs Atari programs (not CP/M-80 ones); amber on black in MSTerm |
| `DOS.TTP` | DOS-style shell: a `C:\>` prompt, `DIR` (`/W /B /S /P /A /O`), `CD`, `MD`, `RD`, `COPY` (`+`), `XCOPY`, `MOVE`, `DEL`, `REN`, `TYPE`, `MORE`, `FIND`, `SORT`, `TREE`, `ATTRIB`, `DELTREE`, `SET`, `PATH`, `PROMPT`, `CHOICE` ...; batch files with `%1`, `%VAR%`, `IF`, `GOTO`, `FOR`, `CALL`, `SHIFT` and `AUTOEXEC.BAT`; runs Atari programs (not PC ones); light grey on black in MSTerm |
| `RAMFS.PRG` / `RAMFS.XFS` | a RAM disk for MiNT that grows and shrinks like the Amiga's RAM:; ASH starts it (`U:\RAM`), or MiNT loads the .XFS at boot (drive R:) |
| `BIN\*.TTP` | stand-alone commands — files: `ls` `cp` `mv` `rm` `mkdir` `chmod` `find` `du` `df` `pwd` `cd`; text: `cat` `echo` `grep` `sort` `uniq` `cut` `tail` `xargs` `less` `vi`; archives: `tar` `gzip` `gunzip` `zcat` `zip` `unzip`; system: `ps` `top` `uptime` `w` `time` `date` `inverse`; help: `man`, `tutorial` (a safe guided tour of each shell, in a practice folder); testing: `selftest` (runs every command and logs to `SELFTEST.LOG`) |
| `DOC\*.TXT` | the manuals: one for each shell (`MSH.TXT`, `ASH.TXT`, `VSH.TXT`, `CPM.TXT`, `DOS.TXT`) with a getting-started chapter, the shell in detail, every built-in command with its template, qualifiers or switches, and a quick reference; `UNIX.TXT` for the Unix commands. Made by `tools/mkmanuals.py` |
| `STREX\*.REX` | STREX (the Atari's ARexx) scripts: MSTerm has a port, `MSHELL.1`, while STREX's REXXD runs, to open windows and tabs with any shell in any folder, type into them, run commands and wait for them, and read the screen; every shell has an `RX` command. See `DOC\STREX.TXT` |
| `MAN\MAN1\*.1` | man pages for all of the above, plus `msh`, `ash`, `vsh`, `cpm`, `dos` and `msterm` |

## Building

You need the m68k-atari-mint cross toolchain with MiNTLib and GEMlib
(e.g. Vincent Rivière's or Thorsten Otto's packages).

```
make                  # builds everything straight into MSHELL/ (8.3 names)
make OUT=/path/MSHELL # ...or anywhere else, e.g. a Hatari GEMDOS drive
make host             # builds the shell and commands natively for testing
```

MSTerm's menus and dialogs are GEM resource files, one per language
(English, German, French, Italian, Spanish). `make` builds them with
`python3 tools/mkrsc.py`, which lays them out from each language's texts
and refuses any that would break an AES limit on TOS 1.0 (menu buffer,
menu width, alert lines and buttons, dialog size). To change a text or
add one, edit the tables in `tools/mkrsc.py`.

## Installing

Copy the `MSHELL` folder to your hard disk as `C:\APPS\MSHELL`:

```
C:\APPS\MSHELL\MSHELL.PRG   (MultiShell: the GEM console; was MSTERM.PRG)
C:\APPS\MSHELL\MSTERM.INF   (settings)
C:\APPS\MSHELL\MSTERM*.RSC  (menus and dialogs: English; DE, FR, IT, ES)
C:\APPS\MSHELL\MCPU.PRG     (MagiC only: CPU times for ps/top; MultiShell starts it)
C:\APPS\MSHELL\MSH.TTP      (bash-like shell, next to MSHELL.PRG)
C:\APPS\MSHELL\ASH.TTP      (MeagREDOS shell, next to MSHELL.PRG)
C:\APPS\MSHELL\VSH.TTP      (DCL shell, next to MSHELL.PRG)
C:\APPS\MSHELL\SYLOGIN.COM  (start-up procedure of VSH)
C:\APPS\MSHELL\CPM.TTP      (CP/M-style shell, next to MSHELL.PRG)
C:\APPS\MSHELL\DOS.TTP      (DOS-style shell, next to MSHELL.PRG)
C:\APPS\MSHELL\AUTOEXEC.BAT (start-up batch file of DOS)
C:\APPS\MSHELL\RAMFS.PRG    (RAM disk; ASH runs it.  Or copy RAMFS.XFS to the MiNT boot folder)
C:\APPS\MSHELL\CPM\A\       (its drive A:, with PROFILE.SUB; CPM\B is B:)
C:\APPS\MSHELL\MSH.RC       (start-up file: aliases, prompt)
C:\APPS\MSHELL\BIN\*.TTP
C:\APPS\MSHELL\MAN\MAN1\*.1
C:\APPS\MSHELL\MAN\MANA\*.A   (MeagREDOS command pages: man a List)
C:\APPS\MSHELL\S\SHELL-ST      (Shell-Startup of ASH)
C:\APPS\MSHELL\ENV\            (its global variables, SETENV)
```

`MSH.RC` is used straight from there. For a personal one, put `MSH.RC`
in your `HOME` folder; that takes precedence.

Start `MSHELL.PRG`. The supplied `MSTERM.INF` (and MSTerm's built-in
defaults) set the shell's `PATH` to `C:\APPS\MSHELL\BIN` only and `MANPATH`
to `C:\APPS\MSHELL\MAN`; the desktop's own PATH is not used. If you install
elsewhere, change them in File ▸ Environment… and press Save.
`make` installs `MSTERM.INF` only when there is none, so your settings survive.

## The shells: MSH and ASH

MSHELL has two shells, each a program of its own next to MSHELL.PRG:
**MSH.TTP**, the bash-like MiNT shell, and **ASH.TTP**, the MeagREDOS
shell. **File ▸ Environment…** chooses which one MSTerm runs: MSH (the
default), ASH, or **Own shell**, any other program, given in the *Own
shell* field.

```
1.C:APPS/MSHELL> List #?.TTP SINCE yesterday
1.C:APPS/MSHELL> Assign WORK: C:\PROJECTS
1.C:APPS/MSHELL> Copy WORK:src TO A:backup ALL CLONE
1.C:APPS/MSHELL> Execute S:mybackup WORK:
```

All the MeagREDOS commands are built into ASH (`Help` lists them,
`man a <command>` documents each, `<command> ?` shows its template).
Single-letter names are drives (`C:` is drive C; `S:`, `L:` and `T:`
mean `SYS:S`, `SYS:L` and `RAM:` when there is no such drive), `SYS:`
is the MSHELL folder, `DF0:`/`DH0:` map to A:/C:, and Unix tools on the
PATH still run. See `man ash`. Both shells are built from
`src/shell/msh.c`; ASH adds the files in `src/shell/meagre/`.

In an MSTerm tab ASH behaves like the AmigaDOS console:

- typing anything while a command runs (the space bar is easiest) holds
  its output back, and the command stops when it next writes;
  Backspace (to an empty line), ^X or Return lets it go on, and with
  Return the typed line runs as the next command;
- ^C breaks the command and every script running it, ^D stops a script
  after its current command (outer scripts go on), ^E and ^F set the
  other two flags (as `Break E` and `Break F` do), and ^\ is end of file;
- programs that read keys one at a time (`vi`, `less`, `top`) get every
  key as usual;
- `NewShell` and `NewCLI` open a new ASH in a window of its own, in the
  same folder; `NewShell "CON:0/20/640/200/Work"` places and names it,
  and `NewShell TAB` opens a tab instead.

The MeagREDOS man pages are generated from the shell's command table:
`python3 tools/mkmeagreman.py`.

## Setting PATH and other variables

**File ▸ Environment…** (Alt-E) in MSTerm edits:

- `PATH`, `HOME`, `MANPATH`, `PAGER`
- **Shell** — MSH, ASH or Own shell
- **Own shell** — the program run when Own shell is chosen
- **Start in** — the shell's starting directory
- **Extra** — any extra `NAME=value NAME2=value`

**OK** applies them; **Save** also writes `MSTERM.INF` next to MSHELL.PRG.
Since a running program keeps the environment it started with, MSTerm offers
to restart the shell (**File ▸ Restart shell**, Alt-R). Inside the shell you
can also just `export PATH=...`.

## Notes

- MSTerm: Alt-N new window, Alt-T new tab, Alt-W close tab, Ctrl-Tab next tab,
  drag/double-click to select, Alt-C copy, Alt-V paste, Alt-I inverse colours,
  Alt-P MeagRE colours for the top window (Workbench 1.3 white on blue with an
  orange cursor, or your own via View ▸ MeagRE colour settings…; the palette
  follows the active window, or on high colour every window keeps its own;
  ASH tabs start in them, MSH tabs in the normal colours or the View ▸ Colour
  theme… (256+ colours: Paper, Solarized, Midnight, Amber, Phosphor, Ocean, Custom);
  needs 4+ colours).
  Copy and paste use the GEM clipboard (`SCRAP.TXT`), so text moves to and
  from other GEM programs.
- The shell keeps its history in `$HOME\MSH.HIS` (8.3 name).
- Job control: `prog &` runs in the background as job `[n]`; `jobs`, `fg`,
  `bg`, `kill %n`, `wait`; ^Z stops the foreground job. "Done" is reported
  as soon as a job ends, even while you sit at the prompt. GEM programs
  (`xload &`) are real jobs too, protected so that job control can never
  stop them (which would freeze GEM). `open prog` instead hands a program
  to the AES to run on its own, like a double click.
- The shell never uses `fork()` (costly on an ST without an MMU): programs
  start with `vfork()`+exec, and builtins in pipelines or lists run in
  the background (`a && b &`) run in a new `msh -c`.
- View ▸ GDOS font… (Alt-G) picks any font GDOS/NVDI offers; fixed-width
  fonts look best.
- View ▸ MeagRE font (Topaz)… (Alt-4) loads an MeagRE diskfont such as
  `topaz/8` (or a raw 8x8/8x16 font dump) and draws it pixel for pixel,
  rows doubled on square-pixel screens to keep the MeagRE's proportions.
  Topaz is MeagRE ROM data and isn't included; copy the font file from your
  MeagRE. With ASH chosen MSTerm starts in this font.
- `gzip`, `tar -z` and `zip` share a small built-in deflate library (no zlib
  needed): about 200 KB of RAM to compress, 40 KB to expand. Their files are
  standard and interchange with any other system. On TOS drives `gzip`
  renames `x.txt` to `x.txz` (the original name is stored inside), and
  `tar`/`unzip` shorten long names to 8.3 when extracting.
- MagiC (5.x or later; 6.x recommended) is supported as well as MiNT /
  MultiTOS. MagiC has no pseudo-terminals, so MSTerm always uses plain
  pipes there and the shell does its own line editing and echo; and as
  MiNTLib's `vfork()` isn't safe under MagiC, MSH, ASH and the commands
  (`find -exec`, `xargs`, `time`, `man`'s pager, `cd dir cmd`) start
  programs with `Pexec()` mode 0 there (`src/cmds/tosproc.h`). MagiC
  documents no parallel `Pexec()` mode, so the stages of a pipeline run
  one after another through temporary files (in `$TMPDIR`, `$TMP` or
  `$TEMP`, else the current folder), `&` runs the command in the
  foreground, and job control (^Z, `fg`, `bg`) needs MiNT.
  MagiC answers a seek on a pipe with EACCDN instead of ESPIPE, which
  made MiNTLib's stdio drop a program's output after the first byte;
  every MSHELL program marks pipe streams as unseekable at start-up
  (`tosproc.h`). `selftest -d` logs how a program sees its handles.
  MagiC keeps no CPU times: `MCPU.PRG` samples the running process 200
  times a second and publishes the counts in its `MCPU` cookie for `ps`,
  `top` and TaskMan (`src/cmds/mcpu.h`); MultiShell starts it under
  MagiC if it isn't installed yet.
  The MagiC kernel counts a pipe down on every close of a duplicated or
  inherited handle, freeing pipes that are still in use (crashes in
  `pipe_wakeup`). MSTerm works around this for its own pipes; the kernel
  fix is in `tools/magic-pipe-refcnt.patch` (for `kernel/dos/dev_pipe.s`
  of the MagicMac / MagicOnLinux sources).
- MSTerm talks to each shell over a MiNT pseudo-tty pipe (`U:\PIPE\MSTERM.n`),
  so ^C, window-size changes and raw-mode programs (`less`, `top`) work.
  If a pseudo-tty can't be created it falls back to plain pipes with local
  line editing. Hold Shift while starting MSTerm (or set `PTY=0` in
  `MSTERM.INF`) to force plain-pipe "safe mode".
- `ps`/`top` read `U:\PROC` (every MiNT, including the original MultiTOS)
  and, on FreeMiNT, `U:\KERN\<pid>\STAT` for parent, state and CPU time.
  On plain MultiTOS those columns show `-` and `top` shows memory only.
- `cd` is a shell builtin. The stand-alone `CD.TTP` can't change the
  shell's directory (no program can); it prints/validates a path or runs
  a command in another directory — see `man cd`.
- In `msh`, a backslash only escapes shell-special characters, so TOS paths
  like `C:\BIN\LS.TTP` can be typed as-is.
- The 6×8 font uses glyphs from the public-domain X.org misc 5×8 font.

## Licence

Copyright (c) 2026 Francis C Bullen. Released under the MIT License; see
`LICENSE` for the full text.

The 6x8 font's glyphs come from the public-domain X.org misc 5x8 font.
