/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * dos/cmdtab.h - DOS's commands: name, function, usage and help
 *   DCMDI  built into the shell
 *   DCMDX  a program of its own in MSHELL\DOS (<name>.TTP), from
 *          dos/ext.c; the shell keeps only the name
 * The usage and help texts are only in the programs (HELP is one).
 */
DCMDX("ATTRIB", cm_attrib,
      "ATTRIB [+R|-R] [+H|-H] [+S|-S] [+A|-A] [files]",
      "Shows or changes file attributes.")
DCMDI("CALL", cm_call,
      "CALL batchfile [parameters]",
      "Runs a batch file from another and comes back.")
DCMDI("CD", cm_cd,
      "CD [drive:][path]",
      "Shows or changes the current directory (CHDIR too; CD.. and CD\\ work).")
DCMDI("CHDIR", cm_cd,
      "CHDIR [drive:][path]",
      "The same as CD.")
DCMDI("CHOICE", cm_choice,
      "CHOICE [/C:keys] [/N] [text]",
      "Waits for one of the keys; ERRORLEVEL is its place (1, 2 ...).")
DCMDI("CLS", cm_cls,
      "CLS",
      "Clears the screen (and MShell's scroll-back).")
DCMDX("COPY", cm_copy,
      "COPY source [+ source ...] [destination] [/Y]",
      "Copies files; with + (or a wildcard and one file) joins them. /Y: no overwrite question.")
DCMDI("DATE", cm_date,
      "DATE [mm-dd-yy]",
      "Shows or sets the date.")
DCMDX("DEL", cm_del,
      "DEL files [/P] [/Q]",
      "Deletes files (ERASE too). /P asks for each, /Q never asks.")
DCMDX("DELTREE", cm_deltree,
      "DELTREE [/Y] path",
      "Deletes a directory with everything in it.")
DCMDX("DIR", cm_dir,
      "DIR [path][files] [/W] [/B] [/S] [/P] [/L] [/A[:attrs]] [/O[:order]]",
      "Lists files. /W wide, /B names only, /S subdirectories too, /P a screen at a time, /L lower case, /A:D H S R A (- for not) which files, /O:N E S D G (- reverses) sorted. DIRCMD holds default switches.")
DCMDI("ECHO", cm_echo,
      "ECHO [ON|OFF|message]",
      "Shows a message, or turns the echoing of batch file commands on or off. ECHO. shows an empty line.")
DCMDI("EDIT", cm_edit,
      "EDIT [file]",
      "Edits a file (with MSHELL's vi).")
DCMDX("ERASE", cm_del,
      "ERASE files [/P] [/Q]",
      "The same as DEL.")
DCMDI("EXIT", cm_exit,
      "EXIT",
      "Leaves the shell.")
DCMDX("FIND", cm_find,
      "FIND [/V] [/C] [/N] [/I] \"string\" [files]",
      "Shows the lines with the string (/V without it, /C counts, /N numbers, /I any case).")
DCMDI("FOR", cm_for,
      "FOR %v IN (set) DO command",
      "Runs the command for each item; wildcards in the set are files. In a batch file the variable is %%v.")
DCMDI("GOTO", cm_goto,
      "GOTO label",
      "In a batch file: goes on after the line :label (GOTO :EOF ends it).")
DCMDX("HELP", cm_help,
      "HELP [command]",
      "This list, or more about one command.")
DCMDI("IF", cm_if,
      "IF [NOT] ERRORLEVEL n | EXIST file | a==b  command",
      "Runs the command if the condition holds.")
DCMDI("MD", cm_md,
      "MD [drive:]path",
      "Makes a directory (MKDIR too).")
DCMDX("MEM", cm_mem,
      "MEM",
      "Shows the memory and the largest free block.")
DCMDI("MKDIR", cm_md,
      "MKDIR [drive:]path",
      "The same as MD.")
DCMDX("MORE", cm_more,
      "MORE [file]  or  command | MORE",
      "Shows text a screen at a time (Q stops).")
DCMDX("MOVE", cm_move,
      "MOVE [/Y] files destination",
      "Moves files or renames a directory.")
DCMDI("PATH", cm_path,
      "PATH [path;path...|;]",
      "Shows or sets where programs are looked for (; clears it).")
DCMDI("PAUSE", cm_pause,
      "PAUSE",
      "Waits for a key.")
DCMDI("PROMPT", cm_prompt,
      "PROMPT [text]",
      "Sets the prompt: $P path, $G >, $L <, $N drive, $D date, $T time, $V version, $_ new line, $$ $.")
DCMDI("RD", cm_rd,
      "RD [/S [/Q]] path",
      "Removes an empty directory (RMDIR too); /S with everything in it.")
DCMDI("REM", cm_rem,
      "REM [comment]",
      "A comment in a batch file.")
DCMDX("REN", cm_ren,
      "REN files newname",
      "Renames files (RENAME too), with wildcards: REN *.TXT *.BAK.")
DCMDX("RENAME", cm_ren,
      "RENAME files newname",
      "The same as REN.")
DCMDI("RMDIR", cm_rd,
      "RMDIR [/S [/Q]] path",
      "The same as RD.")
DCMDI("RX", cm_rx,
      "RX script [arguments]",
      "Runs a STREX (ARexx-style) script with STREX's RX (on the PATH, or in the folder STREX names); ERRORLEVEL is its return code.")
DCMDI("SELFTEST", cm_selftest,
      "SELFTEST [/ALL] [/P]",
      "Checks that DOS works: MSHELL's selftest with DOS's tests (/ALL every shell and command, /P the speed checks). The results go to SELFTEST.LOG here too.")
DCMDI("SET", cm_set,
      "SET [variable=[value]]",
      "Shows, sets or (with nothing after =) removes environment variables.")
DCMDI("SHIFT", cm_shift,
      "SHIFT",
      "In a batch file: %2 becomes %1 and so on.")
DCMDX("SORT", cm_sort,
      "SORT [/R] [file]  or  command | SORT",
      "Sorts lines (/R the other way).")
DCMDI("TIME", cm_time,
      "TIME [hh:mm[:ss]]",
      "Shows or sets the time.")
DCMDX("TREE", cm_tree,
      "TREE [path] [/F]",
      "Shows the directories below (/F their files too).")
DCMDI("TUTORIAL", cm_tutorial,
      "TUTORIAL [step]",
      "A step-by-step tour of DOS that is safe to try: it works in a practice folder of its own.")
DCMDX("TYPE", cm_type,
      "TYPE files",
      "Shows text files.")
DCMDI("VER", cm_ver,
      "VER",
      "Shows the version.")
DCMDX("VOL", cm_vol,
      "VOL [drive:]",
      "Shows a drive's label.")
DCMDX("XCOPY", cm_xcopy,
      "XCOPY source [destination] [/S] [/E] [/Y] [/Q]",
      "Copies files and (with /S, /E for empty ones too) directories.")
