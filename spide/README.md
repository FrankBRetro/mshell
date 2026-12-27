# MShell for SpriNTtoMac

MultiShell, the GEM terminal, with windows made with [SpIDE](https://github.com/FrankBRetro/spasm), for [SpriNTtoMac](https://github.com/FrankBRetro/SpriNTtoMac). The MShell in the folder above is as it was.

**It is experimental**: see the [manual](MANUAL.md).

![Tabs](docs/tabs.png)

The terminal is the same: `ENGINE.C` takes in `../src/term/mshell.c` with its VT52 emulation, tabs, shells, clipboard, drag and drop, sessions, job menu and script commands, and hands it the inside of a SpIDE window to
draw in. `MAIN.C` and the forms are this version's own. The shells are the same programs, too, one folder up.

## Building

```
make                    # MSHELL.PRG, for a 68030
make test               # on the simulated Atari
make SPIDE_CPU=68000 SPIDE=/some/where/MSHELL.PRG
```

The one for the 68000 is made for an ST: no themes, looks, see-through windows and hints, and a 32 KB stack. It takes about 340 KB when it starts and 65 KB more for each tab, and gives that back when the tab is
closed. (The MShell of the folder above: 200 KB, and about the same for a tab.)

What programs write is drawn only as long as nobody presses a key, clicks or sends a command: on a busy 8 MHz ST a tab then changes in about 3.5 seconds instead of 6 (`STREX\STRESALL.REX`, four busy tabs, SpriNT).

It needs the spasm project beside this repository, and a C compiler of this computer for its tools. The tests also need `MSHELL*.RSC` in `../MSHELL`, from the `make` of the folder above. In SpIDE on the Atari: open `MSHELL.PRJ`
and choose *Build*. The sources of `../src/term` have to be there.

MIT licence, Copyright (c) 2026 Francis C Bullen: see `../LICENSE`.
