# MSH tools — a GEM console, shell and Unix commands for MultiTOS / MiNT

| Program | What it is |
|---|---|
| `MSTERM.PRG` | GEM terminal: multiple windows with tabs, VT52, scroll-back, mouse select / copy / paste, system, 6×8 or any GDOS font, inverse colours, Environment dialog |
| `MSH.TTP` | bash-like shell: line editing, persistent history with ^R search, Tab completion, pipes, redirection, `&&` `\|\|` `;`, job control (`&`, ^Z, `fg`, `bg`, `jobs`, `kill`); starts GEM programs through the AES |
| AmigaDOS personality | `MSH.TTP` can also be an AmigaShell: about 100 AmigaDOS commands built in (`List`, `Dir`, `Copy`, `Assign`, `Execute`, `If`, `Eval`, `RequestChoice`, `Format` ...), with templates (`List ?`), Amiga paths (`SYS:`, `/`, `:`), patterns (`#?.c`), variables and scripts (`.KEY`). Choose it in MSTerm's Environment dialog |
| `BIN\*.TTP` | stand-alone commands — files: `ls` `cp` `mv` `rm` `mkdir` `chmod` `find` `du` `df` `pwd` `cd`; text: `cat` `echo` `grep` `sort` `uniq` `cut` `xargs` `less` `vi`; archives: `tar` `gzip` `gunzip` `zcat` `zip` `unzip`; system: `ps` `top` `uptime` `w` `time`; help: `man` |
| `MAN\MAN1\*.1` | man pages for all of the above, plus `msh` and `msterm` |

## Building

You need the m68k-atari-mint cross toolchain with MiNTLib and GEMlib
(e.g. Vincent Rivière's or Thorsten Otto's packages).

```
make                  # builds everything straight into ATARI/ (8.3 names)
make OUT=/path/MSHELL # ...or anywhere else, e.g. a Hatari GEMDOS drive
make host             # builds the shell and commands natively for testing
```

## Installing

Copy the `ATARI` folder to your hard disk as `C:\MSHELL\ATARI`:

```
C:\MSHELL\ATARI\MSTERM.PRG
C:\MSHELL\ATARI\MSTERM.INF   (settings)
C:\MSHELL\ATARI\MSH.TTP      (must sit next to MSTERM.PRG, or set "Shell")
C:\MSHELL\ATARI\MSH.RC       (start-up file: aliases, prompt)
C:\MSHELL\ATARI\BIN\*.TTP
C:\MSHELL\ATARI\MAN\MAN1\*.1
C:\MSHELL\ATARI\MAN\MANA\*.A   (AmigaDOS command pages: man a List)
C:\MSHELL\ATARI\S\SHELL-ST      (Shell-Startup of the AmigaDOS personality)
C:\MSHELL\ATARI\ENV\            (its global variables, SETENV)
```

`MSH.RC` is used straight from there. For a personal one, put `MSH.RC`
in your `HOME` folder; that takes precedence.

Start `MSTERM.PRG`. The supplied `MSTERM.INF` (and MSTerm's built-in
defaults) set the shell's `PATH` to `C:\MSHELL\ATARI\BIN` only and `MANPATH`
to `C:\MSHELL\ATARI\MAN`; the desktop's own PATH is not used. If you install
elsewhere, change them in File ▸ Environment… and press Save.
`make` replaces `ATARI/MSTERM.INF` unless MSTerm has saved settings into it.

## Shell personality: MiNT or AmigaDOS

**File ▸ Environment…** has a *Personality* choice. **MiNT** (the default)
is the bash-like shell. **AmigaDOS** makes `MSH.TTP` an AmigaShell:

```
1.C:MSHELL/ATARI> List #?.TTP SINCE yesterday
1.C:MSHELL/ATARI> Assign WORK: C:\PROJECTS
1.C:MSHELL/ATARI> Copy WORK:src TO A:backup ALL CLONE
1.C:MSHELL/ATARI> Execute S:mybackup WORK:
```

All the AmigaDOS commands are built into the shell (`Help` lists them,
`man a <command>` documents each, `<command> ?` shows its template).
Single-letter names are drives (`C:` is drive C; `S:`, `L:` and `T:`
mean `SYS:S`, `SYS:L` and `RAM:` when there is no such drive), `SYS:`
is the MSHELL folder, `DF0:`/`DH0:` map to A:/C:, and Unix tools on the
PATH still run. See `man amsh`. It can also be chosen with `msh -A` or
`MSH_PERSONALITY=amiga`, or by copying `MSH.TTP` to `AMSH.TTP`.

The AmigaDOS man pages are generated from the shell's command table:
`python3 tools/mkamigaman.py`.

## Setting PATH and other variables

**File ▸ Environment…** (Alt-E) in MSTerm edits:

- `PATH`, `HOME`, `MANPATH`, `PAGER`
- **Personality** — MiNT (bash-like) or AmigaDOS
- **Shell** — program to run (empty = `MSH.TTP` next to MSTerm)
- **Start in** — the shell's starting directory
- **Other** — any extra `NAME=value NAME2=value`

**OK** applies them; **Save** also writes `MSTERM.INF` next to MSTERM.PRG.
Since a running program keeps the environment it started with, MSTerm offers
to restart the shell (**File ▸ Restart shell**, Alt-R). Inside the shell you
can also just `export PATH=...`.

## Notes

- MSTerm: Alt-N new window, Alt-T new tab, Alt-W close tab, Ctrl-Tab next tab,
  drag/double-click to select, Alt-C copy, Alt-V paste, Alt-I inverse colours,
  Alt-P Amiga colours for the top window (Workbench 1.3 white on blue with an
  orange cursor, or your own via View ▸ Amiga colour settings…; the palette
  follows the active window; needs 4+ colours).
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
- View ▸ Amiga font (Topaz)… (Alt-4) loads an Amiga diskfont such as
  `topaz/8` (or a raw 8x8/8x16 font dump) and draws it pixel for pixel,
  rows doubled on square-pixel screens to keep the Amiga's proportions.
  Topaz is Amiga ROM data and isn't included; copy the font file from your
  Amiga. With the AmigaDOS personality MSTerm starts in this font.
- `gzip`, `tar -z` and `zip` share a small built-in deflate library (no zlib
  needed): about 200 KB of RAM to compress, 40 KB to expand. Their files are
  standard and interchange with any other system. On TOS drives `gzip`
  renames `x.txt` to `x.txz` (the original name is stored inside), and
  `tar`/`unzip` shorten long names to 8.3 when extracting.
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
