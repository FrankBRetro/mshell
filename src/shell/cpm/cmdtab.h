/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * cpm/cmdtab.h - CPM's commands: name, function, usage and help
 *   CCMDI  built into the shell
 *   CCMDX  a program of its own in MSHELL\CPM\CMD (<name>.TTP), from
 *          cpm/ext.c; the shell keeps only the name
 * The usage and help texts are only in the programs (HELP is one).
 */
CCMDI("CLS", cm_cls,
      "CLS [KEEP]",
      "Not CP/M: clears the screen and MShell's scroll-back ([KEEP] keeps the scroll-back).")
CCMDI("CLEAR", cm_cls,
      "CLEAR [KEEP]",
      "The same as CLS.")
CCMDI("DIR", cm_dir,
      "DIR [d:][afn] [FULL|SIZE|SYS|USER=n]",
      "Lists files: CP/M 2.2 style, four to a line; [SIZE] with their sizes, [FULL] with sizes, records and attributes, [SYS] only system files.")
CCMDI("DIRSYS", cm_dirsys,
      "DIRSYS [d:][afn]",
      "Lists the system ($SYS) files.")
CCMDI("ERA", cm_era,
      "ERA [d:]afn [CONFIRM]",
      "Erases files; ERA *.* asks first, [CONFIRM] asks for each file.")
CCMDI("ERASE", cm_era,
      "ERASE [d:]afn [CONFIRM]",
      "The same as ERA.")
CCMDI("REN", cm_ren,
      "REN [d:]new=old",
      "Renames a file: REN NEW.TXT=OLD.TXT, or with wildcards REN *.BAK=*.TXT.")
CCMDI("RENAME", cm_ren,
      "RENAME [d:]new=old",
      "The same as REN.")
CCMDI("TYPE", cm_type,
      "TYPE [d:]afn [PAGE|NOPAGE]",
      "Shows text files, up to a ^Z; [PAGE] stops after each screen.")
CCMDI("USER", cm_user,
      "USER [n]",
      "Changes the user area (0 to 15): a sub-folder 1 to 15 of the drive's folder.")
CCMDX("STAT", cm_stat,
      "STAT [d:|afn|d:=R/O|afn $R/O|$R/W|$SYS|$DIR|DSK:|USR:|DEV:|VAL:]",
      "Free space, file sizes and attributes, read-only drives, drive and user statistics.")
CCMDX("SHOW", cm_show,
      "SHOW [d:] [USERS|DRIVE|LABEL]",
      "Free space of the drives (CP/M 3), the user areas in use, a drive's details, its folder.")
CCMDX("PIP", cm_pip,
      "PIP dest=src[,src...] [opts]",
      "Copies and joins files: PIP B:=A:*.TXT, PIP ALL.TXT=A.TXT,B.TXT, PIP CON:=F.TXT, PIP LST:=F.TXT, PIP F.TXT=CON: (end with ^Z). Options: V verify, E echo, N numbers, U/L case, Gn from user n, R system files, W over R/O files. PIP alone gives a * prompt.")
CCMDI("SUBMIT", cm_submit,
      "SUBMIT [d:]file [params]",
      "Runs the commands in file.SUB, with $1 to $9 for its parameters, $$ for a $ and ^x for a control character. Lines starting ; are comments. A .SUB file also runs by its name alone.")
CCMDX("DUMP", cm_dump,
      "DUMP [d:]afn",
      "Shows a file in hex and ASCII.")
CCMDI("SETDEF", cm_setdef,
      "SETDEF [d:,d:...] [PAGE|NO PAGE|DISPLAY|NO DISPLAY|TEMPORARY=d:]",
      "Where programs are looked for (up to four drives, * for the current one), paging for TYPE, showing where programs come from.")
CCMDI("DATE", cm_date,
      "DATE",
      "Shows the date and time.")
CCMDI("ED", cm_ed,
      "ED [d:]file",
      "Edits a file (with MSHELL's vi).")
CCMDI("MOUNT", cm_mount,
      "MOUNT [d: [folder|OFF]]",
      "Not CP/M: which Atari folder is a drive. MOUNT C: C:\\WORK makes C: that folder; MOUNT C: OFF removes it; MOUNT alone lists them.")
CCMDX("HELP", cm_help,
      "HELP [command]",
      "This list, or more about one command.")
CCMDI("TUTORIAL", cm_tutorial,
      "TUTORIAL [step]",
      "A step-by-step tour of CPM that is safe to try: it works in a practice folder of its own, removed at the end, and runs only the commands it asks for.")
CCMDI("RX", cm_rx,
      "RX script [arguments]",
      "Not CP/M: runs a STREX (ARexx-style) script with STREX's RX (on the PATH, or in the folder STREX names).")
CCMDI("SELFTEST", cm_selftest,
      "SELFTEST [ALL] [PERF]",
      "Not CP/M: checks that CPM works (MSHELL's selftest, CPM's tests; ALL every shell and command, PERF the speed checks). The results go to SELFTEST.LOG here too.")
CCMDI("EXIT", cm_exit,
      "EXIT",
      "Not CP/M: leaves the shell (^D does too).")
CCMDI("BYE", cm_exit,
      "BYE",
      "The same as EXIT.")
