#!/usr/bin/env python3
# MSH tools - Copyright (c) 2026 Francis C Bullen
# Released under the MIT License; see the file LICENSE.
# SPDX-License-Identifier: MIT
"""
mkmeagreman.py - write man/mana/<command>.a, one manual page per
MeagREDOS command of ash, the MeagREDOS shell.

The templates come from the command table in src/shell/meagre/cmdtab.h,
so the pages always show the templates the shell really uses.
Run from the top directory:  python3 tools/mkmeagreman.py
"""
import os, re

SRC = 'src/shell/meagre/cmdtab.h'
# MShell's version, from src/version.h
VERSION = re.search(r'MSHELL_VERSION\s+"([^"]+)"', open('src/version.h').read()).group(1)
OUT = 'man/mana'

# name: (description paragraphs, examples, notes on MiNT)
D = {
'AddBuffers': ("Reports the buffers of a drive. On the MeagRE it added file system cache buffers; TOS and MiNT manage their own caches, so it always reports 0 and changes nothing.", ["AddBuffers DH0:"], ""),
'AddDataTypes': ("Accepted so that MeagRE start-up scripts run; there are no datatypes on MiNT and it does nothing.", [], ""),
'Alias': ("Defines NAME as a short form of STRING. Typing NAME runs STRING; [] in STRING marks where the rest of the line goes, otherwise it is appended. With NAME only, shows that alias; with no arguments, lists all aliases. Aliases belong to the shell they are defined in; put them in SYS:S/Shell-Startup to have them in every shell.",
          ['Alias ll "List []"', 'Alias xcopy "Copy CLONE []"', 'Alias'], ""),
'Ask': ("Prints PROMPT and waits for an answer. Y or YES sets the return code to 5 (WARN), anything else to 0, so a script can test it with IF WARN.",
        ['Ask "Delete the old files?"', 'If WARN', '  Delete #?.bak', 'EndIf'], ""),
'Assign': ("Gives a directory a logical device name, so NAME: can be used in any path. Without arguments (or with LIST) shows volumes, assigned directories and devices. ASSIGN NAME: on its own removes an assign. ADD adds another directory to a multi-directory assign, REMOVE takes one away, EXISTS tests whether NAME is assigned (return code 5 if not). DEFER and PATH skip the check that the directory exists.",
           ['Assign WORK: C:\\PROJECTS', 'Assign SRC: WORK:src ADD', 'Assign WORK:', 'Assign EXISTS WORK:'],
           "Assigns are kept in ASSIGN.LST in the MSHELL folder, so every shell sees them, and they survive a reboot (on the MeagRE they did not). Single-letter names are drives (C: is drive C) and can't be assigned; when there is no drive S:, L: or T:, those names mean SYS:S (scripts), SYS:L and RAM: as on the MeagRE. Built in are SYS: (the MSHELL folder), ENV: and ENVARC: (SYS:ENV), UNIX: (SYS:BIN, the Unix commands), RAM: (the RAM disk, or the temporary folder when there is none), DF0: DF1: (drives A: B:) and DH0: DH1: ... (drives C: D: ...). A volume name (disk label) followed by a colon also works."),
'Avail': ("Shows free memory. chip is ST RAM, fast is TT or other alternate RAM. CHIP, FAST or TOTAL print just that number of free bytes.", ['Avail', 'Avail TOTAL'], ""),
'BG': ("Continues a stopped job in the background (job control, as in msh, the bash-like shell). JOB is %n or a job number; without it, the current job.", ['BG %1'], "Not an MeagREDOS command; added because programs started with RUN can be stopped with ^Z."),
'BindDrivers': ("Accepted so that MeagRE start-up scripts run; does nothing on MiNT.", [], ""),
'Break': ("Sends a break to process PROCESS (a number from STATUS). C (the default) sends ^C (SIGINT), D sends SIGQUIT, E and F send SIGUSR1 and SIGUSR2.", ['Run Wait 100', 'Break 23'], ""),
'CD': ("Without arguments, shows the current directory. Otherwise changes to DIR. / is the parent directory (// its parent), : the root of the current drive. A pattern must match exactly one directory. Typing a directory name alone (an \"implied CD\") also works, as do / and : on their own.",
       ['CD WORK:src', 'CD /', 'CD :', 'CD C:APPS/MSHELL', 'src'], ""),
'ChangeTaskPri': ("Changes the priority of a process (the shell itself, or PROCESS from STATUS). MeagREDOS priorities go from -128 to 127 with 0 normal; they are turned into MiNT nice values from 20 to -20.", ['ChangeTaskPri -5 PROCESS 23'], ""),
'Clip': ("Reads or writes the GEM clipboard (SCRAP.TXT in the clipboard folder). With TEXT or PUT, stores TEXT (or the standard input); GET (the default) prints the clipboard; COUNT prints 1 if there is something in it. Only unit 0 exists.", ['Clip "some text"', 'Clip GET', 'List | Clip PUT'], "MShell's Copy and Paste use the same clipboard."),
'ConClip': ("Accepted so that MeagRE start-up scripts run; MShell already copies and pastes through the GEM clipboard.", [], ""),
'Copy': ("Copies FROM (files, directories or patterns) to TO. With several sources, or a directory, TO is a directory (created if needed). ALL copies directories with everything in them. CLONE keeps dates and file notes, DATES keeps dates, NOPRO doesn't copy the protection bits, COM copies file notes, QUIET lists nothing, BUF sets the buffer size in 512-byte blocks.",
         ['Copy readme.txt TO RAM:', 'Copy #?.c TO WORK:backup', 'Copy WORK:src TO A:src ALL CLONE'], ""),
'CountLines': ("Prints the number of lines in each file.", ['CountLines main.c'], ""),
'CPU': ("Shows the processor and FPU (from the _CPU and _FPU cookies). The cache switches are accepted but MiNT manages the caches, so they change nothing.", ['CPU'], ""),
'Cut': ("Prints part of STRING: CHAR n-m characters, or WORD n-m words separated by SEPARATOR (default space). n- means to the end, -m from the start.", ['Cut "one two three" WORD 2', 'Cut abcdef CHAR 2-4', 'Cut "a:b:c" WORD 3 SEPARATOR :'], ""),
'Date': ("Shows the date and time, or sets them: give a date (30-Oct-26, Today, Yesterday, a weekday) and/or a time (HH:MM or HH:MM:SS). TO writes the date to a file.",
         ['Date', 'Date 30-Oct-26 10:58:00', 'Date 11:00'], "Setting the clock needs the right privileges under MiNT. SETCLOCK SAVE also stores it in the hardware clock."),
'Delete': ("Deletes files and (empty) directories; patterns are allowed. ALL also deletes directories with everything in them - use it with care. QUIET lists nothing, FORCE deletes even write-protected files.",
           ['Delete old.txt', 'Delete #?.bak QUIET', 'Delete WORK:tmp ALL'], ""),
'Dir': ("Lists a directory in two columns, sub-directories first. ALL also lists sub-directories, DIRS only directories, FILES only files. INTER steps through the entries: Return goes on, E enters a directory, B goes back, DEL deletes, T types a file, C runs a command, Q quits. OPT A, D, F, I are short forms.",
        ['Dir', 'Dir WORK: ALL', 'Dir INTER'], ""),
'DiskChange': ("Tells the system that the disk in DEVICE was changed.", ['DiskChange DF0:'], "Uses Dlock(); older MiNT kernels can't force a media change."),
'Dismount': ("Not available: MiNT drives can't be dismounted from the shell.", [], ""),
'Echo': ("Prints its arguments, separated by spaces. NOLINE leaves out the newline. FIRST n starts at the n-th character, LEN n prints n characters (LEN alone: the last n). TO writes to a file. In quoted strings *N is a newline, *E is ESC and *\" a quote.",
         ['Echo "Hello"', 'Echo "Two*Nlines"', 'Echo abcdef FIRST 2 LEN 3', 'Echo "*EE" NOLINE'], ""),
'Ed': ("Edits a file with the editor in $EDITOR, or UNIX:vi.", ['Ed S:Shell-Startup'], "The MeagRE's own Ed screen editor is not provided."),
'Edit': ("The same as ED.", [], ""),
'Else': ("Starts the part of an IF block that runs when the condition was false. See IF.", [], ""),
'EndCLI': ("Closes this shell (and its MShell tab).", [], ""),
'EndIf': ("Ends an IF block. See IF.", [], ""),
'EndShell': ("Closes this shell (and its MShell tab).", [], ""),
'Exit': ("Closes this shell, as EndCLI does: not an AmigaDOS command, but there for anyone who types exit out of habit.", [], ""),
'EndSkip': ("SKIP without a label continues after the next ENDSKIP.", [], ""),
'Eval': ("Integer arithmetic. Operators: + - * / mod & | xor eqv << >> lsh rsh and the prefixes - ~ not; parentheses group. Numbers may be decimal, hex (0x1F or #x1F), octal (#17) or a character ('a). LFORMAT formats the result: %N decimal, %X hex, %O octal, %C character, *N newline. TO writes to a file.",
         ['Eval 3 + 4 * 2', 'Eval 0x1F LFORMAT="%N*N"', 'Set n `Eval $n + 1`'], ""),
'Execute': ("Runs a script. The first lines may be dot commands: .KEY template (arguments, as for any command), .DEF name value (default), .BRA and .KET (the brackets, default < >), .DOLLAR (default separator, $), .DOT. In the script, <name> is replaced by an argument and <name$default> uses a default; <$$> is the CLI number. A script that is a plain text file can also be run just by its name.",
           ['Execute S:backup WORK:', '; the script S:backup (SYS:S/backup):', '.KEY dir/A,quiet/S', 'Copy <dir> TO A:backup ALL <quiet>'], ""),
'FailAt': ("Sets the return code at which a script stops (default 10). Without a number, shows it. The limit goes back to its old value when the script ends.", ['FailAt 21'], ""),
'Fault': ("Explains MeagREDOS error numbers.", ['Fault 205 216'], ""),
'FG': ("Brings a background or stopped job to the foreground (job control). JOB is %n or a job number.", ['FG', 'FG %2'], "Not an MeagREDOS command; added for programs started with RUN."),
'FileNote': ("Attaches COMMENT to a file (LIST shows it on the next line); without COMMENT, removes it. ALL works through directories.", ['FileNote readme.txt "Read this first"'], "TOS and MiNT file systems have no comments; they are kept in a hidden FILENOTE.DAT in the file's directory, which COPY CLONE, RENAME and MOVE look after."),
'FileSize': ("Prints the size of files in bytes.", ['FileSize big.dat'], ""),
'FixFonts': ("Accepted so that MeagRE start-up scripts run; does nothing on MiNT.", [], ""),
'Format': ("Formats a floppy disk in DF0: (A:) or DF1: (B:) as a TOS/MS-DOS disk: 80 cylinders, 2 sides, 9 sectors (720K), or 18 sectors (1.44M) with HD. NAME becomes the volume label. QUICK only writes a new boot sector, FATs and an empty root directory (no low-level format). It asks before it starts.",
           ['Format DRIVE DF0: NAME Backup', 'Format DRIVE A: NAME Work QUICK'], "Hard disk partitions can't be formatted with it. OFS, FFS, INTL and NOICONS are accepted and ignored."),
'Get': ("Prints the value of a local variable (SET). Return code 5 if there is none.", ['Get count'], ""),
'GetEnv': ("Prints the value of a global variable (SETENV, or any environment variable).", ['GetEnv PATH'], ""),
'Help': ("Lists the commands: the ones in the shell and the ones kept as programs in SYS:C. Any command followed by ? shows its template and asks for the arguments.", ['Help', 'List ?'], ""),
'History': ("Lists the command history (NUM: the last NUM lines). CLEAR empties it. The history is kept in AMSH.HIS in your HOME folder. Up and down arrows and ^R search it while typing.", ['History 20'], ""),
'IconX': ("Runs a script, as IconX did for Workbench icons.", ['IconX S:Start-Work'], ""),
'If': ("Runs the following lines only if the condition holds, up to ELSE or ENDIF. Conditions: WARN, ERROR, FAIL (the last return code was at least 5, 10, 20), a EQ b, a GT b, a GE b (text, or numbers with VAL), EXISTS name. NOT turns the condition round. IF blocks can be nested and also work typed in at the prompt.",
       ['If EXISTS RAM:temp', '  Delete RAM:temp ALL', 'EndIf', 'If $count GT 10 VAL', '  Echo "many"', 'Else', '  Echo "few"', 'EndIf'], ""),
'Info': ("Shows the drives with size, used and free space and the volume name. Floppies are shown when asked for (INFO DF0:).", ['Info', 'Info A:'], ""),
'Install': ("CHECK reports whether a disk's boot sector is executable (boot code - or a boot sector virus). Without CHECK, switches executable boot code on a floppy off, which removes such a virus.", ['Install DF0: CHECK', 'Install DF0:'], "Atari disks need no boot code, so unlike the MeagRE's INSTALL it never writes any."),
'IPrefs': ("Accepted so that MeagRE start-up scripts run; does nothing on MiNT.", [], ""),
'Jobs': ("Lists the background jobs (started with RUN, or stopped with ^Z). -l adds process numbers.", ['Jobs'], "Not an MeagREDOS command."),
'Join': ("Joins files into one file AS. Patterns are allowed.", ['Join part1 part2 part3 AS whole'], ""),
'Lab': ("Marks a place in a script for SKIP.", [], ""),
'List': ("Lists files with their size, protection bits, date and time, and file notes. DIR may be directories, files or patterns. P/PAT shows only names matching a pattern, SUB names containing a text, SINCE and UPTO limit the dates, FILES and DIRS the kind. ALL lists sub-directories too. QUICK lists names only, NOHEAD leaves out the header and footer, DATES shows dates as dd-mmm-yy instead of Today/Yesterday/weekday, NODATES leaves them out, BLOCK shows sizes in blocks, KEYS the file numbers. TO writes to a file. LFORMAT gives the format of each line: %N name, %L length, %D date, %T time, %A protection, %C comment, %B blocks, %K key, %P directory, %F full name, %E extension, %M name without extension.",
         ['List', 'List #?.c SINCE yesterday', 'List WORK: ALL FILES', 'List LFORMAT="Copy %N TO RAM:"  >RAM:script'], ""),
'LoadWB': ("Accepted so that MeagRE start-up scripts run: the GEM desktop is always there.", [], ""),
'Lock': ("Not available: MiNT has no software write protection for drives.", [], ""),
'MakeDir': ("Makes directories. ALL also makes the missing parents.", ['MakeDir WORK:new', 'MakeDir a/b/c ALL'], ""),
'MakeLink': ("Makes FROM a link to TO: a symbolic (soft) link, or a hard link with HARD. FORCE allows hard links to directories.", ['MakeLink current TO version2'], "Only MiNT file systems such as ext2 or minixfs have links; TOS (FAT) drives don't."),
'MD5Sum': ("Prints the MD5 checksum of each file.", ['MD5Sum archive.tgz'], ""),
'Mount': ("Without arguments, lists the drives. Mounting devices is done by MiNT itself, so MOUNT can't add any.", ['Mount'], ""),
'Move': ("Moves files or directories into TO - also to another drive (copying and deleting).", ['Move #?.txt TO WORK:docs'], ""),
'NewCLI': ("Opens a new shell in a new MShell window, as on the Amiga. WINDOW places it: \"CON:x/y/width/height/title\" gives its position and size in pixels (any of them may be left out) and its title. With TAB the new shell opens in a new tab of this window instead.", ['NewCLI', 'NewCLI TAB', 'NewCLI \"CON:0/20/640/200/Work\"'], ""),
'NewShell': ("Opens a new shell in a new MShell window, as on the Amiga. WINDOW places it: \"CON:x/y/width/height/title\" gives its position and size in pixels (any of them may be left out) and its title. With TAB the new shell opens in a new tab of this window instead.", ['NewShell', 'NewShell TAB', 'NewShell \"CON:0/20/640/200/Work\"'], ""),
'Path': ("Shows or changes the command search path ($PATH). Directories given are added (ADD is optional; HEAD puts them first); REMOVE takes them away; RESET starts again with the given ones, or with the path the shell started with. SHOW lists the path.", ['Path', 'Path WORK:bin ADD', 'Path UNIX: ADD', 'Path WORK:bin REMOVE'], "The Unix commands (ls, grep, top ...) are not on ASH's path: run them as UNIX:ls, or add them all with PATH UNIX: ADD. ASHUNIX=1 in MSHELL.INF (Unix commands in ASH, in MShell's Environment dialog) keeps them on the path from the start."),
'PathPart': ("DIR prints the directory part of PATH, FILE the last part; ADD joins the PATH parts into one path.", ['PathPart DIR WORK:src/main.c', 'PathPart FILE WORK:src/main.c', 'PathPart ADD WORK:src main.c'], ""),
'PopCD': ("Goes back to the directory saved by PUSHCD.", [], ""),
'Prompt': ("Sets the prompt. %N is the CLI number, %S the current directory, %R the last return code. Without an argument, the default \"%N.%S> \".", ['Prompt "%N.%S> "', 'Prompt "%R %S> "'], ""),
'Protect': ("Sets protection bits: h (hidden), s (script), p (pure), a (archived), r (readable), w (writable), e (executable), d (deletable). FLAGS on its own sets exactly those bits; ADD or a leading + adds them, SUB or - removes them. ALL works through directories.",
            ['Protect secret.txt rwd', 'Protect tool +e', 'Protect #?.bak -wd'], "r, w and e map to the file's permissions, h and a to the TOS hidden and archive attributes; d follows w (a writable file can be deleted). s and p are not stored."),
'PushCD': ("Saves the current directory on a stack and changes to DIR. POPCD comes back, SWAPCD swaps.", ['PushCD RAM:', 'PopCD'], ""),
'Quit': ("Ends a script with return code RC.", ['Quit 20'], ""),
'Reboot': ("Restarts the computer, after asking. COLD clears memory (a cold start); FORCE doesn't ask.", ['Reboot'], ""),
'Relabel': ("Changes the volume name of a disk.", ['Relabel DF0: Backup'], ""),
'Rename': ("Renames a file or directory, or moves files into a directory on the same drive.", ['Rename old.txt AS new.txt', 'Rename #?.c TO src'], "MOVE also moves to other drives."),
'RequestChoice': ("Shows a GEM alert with BODY and up to three buttons (GADGETS, also given as \"Yes|No\") and prints the choice: 1 for the leftmost button, 2 for the next, and 0 for the rightmost.",
                  ['RequestChoice "Backup" "Copy everything now?" Yes No', 'Set r `RequestChoice "Q" "Go on?" "Yes|No"`'], "GEM alerts hold five lines of about 30 characters and buttons of 10."),
'RequestFile': ("Shows the GEM file selector and prints the chosen file (in quotes). DRAWER is the starting directory, FILE the starting name, PATTERN the files shown, TITLE the title. DRAWERSONLY prints only the directory. Return code 5 if cancelled.", ['RequestFile DRAWER WORK: PATTERN #?.txt TITLE "Pick a file"'], "MULTISELECT is not possible with the GEM file selector."),
'RequestString': ("Asks for a line of text in a GEM dialog and prints it. TITLE is the title, TEXT the starting text. Return code 5 if cancelled.", ['Set name `RequestString "Your name?"`'], ""),
'Resident': ("Without arguments, lists the resident commands: the ones copied to RAM:RESIDENT, and the programs named for this shell. NAME alone, for a command kept in SYS:C (List, Copy, Delete ...), copies its program to the RAM disk (RAM:RESIDENT), where every ASH finds it first, so it loads from memory; the copy is made only once, so a line in S:Shell-Startup is enough (REPLACE copies it again). For any other program, NAME FILE makes NAME run FILE without a path search. REMOVE takes a resident command away again.", ['Resident', 'Resident List', 'Resident Copy REMOVE', 'Resident gcc C:GNU/BIN/GCC.TTP'], "TOS can't share one loaded copy of a program between shells as the Amiga does with PURE commands (a program is fixed up for where it is loaded and writes to its own data), so RESIDENT keeps a copy of the file in memory on the RAM disk instead. Without a RAM disk (MagiC), it only remembers where the command is."),
'Run': ("Runs a command in the background and prints [CLI n] with its process number. Built-in commands run in a new msh.", ['Run Copy WORK: TO A: ALL', 'Run xload.prg'], "GEM programs started with RUN are protected from job control so they can't freeze GEM."),
'Search': ("Searches files (default: the current directory) for a text and prints the matching lines with their numbers. ALL searches sub-directories, NONUM leaves out the line numbers, QUIET prints only the names of matching files, FILE searches the file names instead, PATTERN treats SEARCH as a pattern. Return code 5 if nothing was found.",
           ['Search #?.c printf', 'Search WORK: "TODO" ALL', 'Search WORK: #?.txt FILE PATTERN ALL'], ""),
'Set': ("Sets a local variable, used as $NAME. With NAME only, sets it to an empty text; without arguments, lists the local variables. Built-in variables: $RC (last return code), $Result2 (last error number), $Process (CLI number), $Kickstart (system version).", ['Set count 1', 'Echo "count is $count"', 'Set'], ""),
'SetClock': ("LOAD sets the system time from the hardware clock; SAVE (or RESET) writes the system time to it.", ['SetClock SAVE'], ""),
'SetDate': ("Sets the date of files (default: now). ALL works through directories.", ['SetDate #?.c', 'SetDate notes.txt 01-Jan-26 12:00'], ""),
'SetEnv': ("Sets a global variable: it goes into the environment of programs started from now on and into ENV:, so other shells see it. Without arguments, lists the environment. SAVE is accepted (ENV: is already kept on disk).", ['SetEnv EDITOR vi', 'SetEnv'], ""),
'SetFont': ("Not available: choose the font in MShell's View menu.", [], ""),
'SetKeyboard': ("Not available: the keyboard layout comes from TOS or the desktop.", [], ""),
'SetPatch': ("Accepted so that MeagRE start-up scripts run; does nothing on MiNT.", [], ""),
'Skip': ("In a script, continues after LAB LABEL further down (or from the start with BACK). Without a label, continues after the next ENDSKIP. Open IF blocks are left.", ['Skip done', 'Echo "not shown"', 'Lab done'], ""),
'Sort': ("Sorts the lines of FROM into TO, without regard to case unless CASE is given. COLSTART n sorts on the text from column n; NUMERIC sorts numbers by value.", ['Sort names TO names.sorted', 'Sort scores TO top NUMERIC'], "The Unix sort program is still there under its full name when you need a filter."),
'Stack': ("Shows or sets the stack size. MiNT programs have their stack size built in, so the value is only remembered, for scripts that set it.", ['Stack 20000'], ""),
'Status': ("Lists the processes with their numbers and names. PROCESS shows one; COM=name prints the numbers of processes with that name (return code 5 if none); FULL adds priority and memory.", ['Status', 'Status FULL', 'Status COM=xload'], "For a continuously updated view, UNIX:top."),
'SwapCD': ("Swaps the current directory with the one saved by PUSHCD.", [], ""),
'Tee': ("Copies the standard input to the standard output and to the files given (APPEND adds to them).", ['List | Tee RAM:list.txt'], ""),
'Type': ("Shows the contents of files. HEX (OPT H) shows a hex dump, NUMBER (OPT N) numbers the lines. TO writes to a file.", ['Type readme.txt', 'Type prog.ttp HEX'], ""),
'UnAlias': ("Removes an alias.", ['UnAlias ll'], ""),
'UnSet': ("Removes a local variable.", ['UnSet count'], ""),
'UnSetEnv': ("Removes a global variable.", ['UnSetEnv EDITOR'], ""),
'Uptime': ("Shows how long the system has been running.", ['Uptime'], ""),
'Version': ("Without arguments, shows the MiNT and TOS versions. With NAME, shows the version of a command or program (from its $VER: string). VERSION and REVISION make it a test: return code 5 if the program is older.", ['Version', 'Version List', 'Version C:APPS/MSHELL/BIN/LESS.TTP'], ""),
'Wait': ("Waits TIME seconds (or minutes with MIN), or UNTIL a time of day (HH:MM). ^C stops it.", ['Wait 5', 'Wait 2 MIN', 'Wait UNTIL 18:00'], ""),
'WBRun': ("Hands a program to the AES to start on its own, as a double click on the desktop would.", ['WBRun C:GAMES/TETRIS.PRG'], "The same as msh's open."),
'Which': ("Shows where a command comes from: INTERNAL (part of the shell), RES (a built-in resident command), the program in SYS:C or RAM:RESIDENT for the commands kept as programs, or the program file. ALL shows every match; RES and NORES look only at resident commands or only at files.", ['Which List', 'Which grep'], ""),
'Why': ("Explains why the last command failed.", ['Why'], ""),
'MD5Sum': ("Prints the MD5 checksum of each file.", ['MD5Sum archive.tgz'], ""),
'GUnZip': ("Unpacks .gz files (the same as GZIP DECOMPRESS). KEEP keeps the packed file, FORCE overwrites, TEST checks the files, LIST shows their sizes. TO writes the unpacked data to that file instead.", ['GUnZip notes.txt.gz', 'GUnZip data.gz TO RAM:data KEEP'], "Runs UNIX:gzip, the Unix gzip command."),
'GZip': ("Packs files with gzip; each file becomes file.gz. DECOMPRESS (D) unpacks instead, KEEP keeps the original, FORCE overwrites, TEST checks packed files, LIST shows their sizes, BEST and FAST or LEVEL 1-9 choose the packing. TO writes the packed data to that file instead (all files one after another). Patterns are allowed.",
         ['GZip #?.txt', 'GZip big.log BEST KEEP', 'GZip report.txt TO RAM:report.gz'], "Runs UNIX:gzip, the Unix gzip command."),
'Tar': ("Works with tar archives. CREATE packs FILES (files, directories with everything in them, or patterns) into ARCHIVE; LIST (the default) shows what is in it; EXTRACT unpacks it, into the directory TO if given, or only the members named in FILES. GZIP (Z) packs or unpacks with gzip as well, which is automatic for names ending .gz or .tgz. VERBOSE lists more, QUIET less; KEEP doesn't overwrite files when unpacking; EXCLUDE leaves out names matching a pattern when packing.",
        ['Tar WORK:backup.tar #?.c src CREATE', 'Tar backup.tgz LIST', 'Tar backup.tgz EXTRACT TO RAM:'], "Runs UNIX:tar, the Unix tar command."),
'RX': ("Runs a STREX script: STREX is the Atari's ARexx, and RX its command for running scripts, as on the Amiga. NAME is the script (.REX is added if needed), ARGS the rest of the line, passed to it. The return code is the script's. RX must be on the path, or in the folder named by the variable STREX. Scripts can drive MShell through its port, MSHELL.1: open tabs and windows, type into them, run commands and read the screen.",
       ['RX hello', 'RX WORK:build.rex all', 'SetEnv STREX C:\\STREX'], "Runs STREX's RX.TTP; MShell's STREX commands are listed in DOC/STREX.TXT."),
'SelfTest': ("Checks that ASH works: runs MSHELL's selftest with ASH's own tests, in a scratch folder of its own, and shows ok or FAIL for each; the results also go to SELFTEST.LOG in the current directory. ALL runs the tests of every shell and command, PERF times how fast things start instead.",
             ['SelfTest', 'SelfTest ALL', 'SelfTest PERF'], "Runs UNIX:selftest; VSH, CPM and DOS have a SELFTEST command too."),
'Tutorial': ("A step-by-step tour of ASH that is safe to try. Each step explains something and asks for one command, which is run in a practice folder of its own (made for the tutorial, with a few small files, and removed at the end); anything else typed is not run, so nothing of yours can be changed. Type skip to leave a step out, back to go back, quit to stop. STEP starts at that step.",
             ['Tutorial', 'Tutorial 10'], "Runs UNIX:tutorial, which has tours of MSH, VSH and CPM too."),
'UnZip': ("Lists, tests or unpacks a zip archive (default: unpack into the current directory, or TO). LIST and VERBOSE show the contents, TEST checks it, PRINT writes members to the screen. FILES picks members. OVERWRITE replaces files without asking, NEVER never replaces them, NOPATHS unpacks without the directories, QUIET says less, EXCLUDE leaves out members matching a pattern.",
          ['UnZip WORK:docs.zip LIST', 'UnZip docs.zip TO RAM:docs', 'UnZip docs.zip readme.txt PRINT'], "Runs UNIX:unzip, the Unix unzip command."),
'Zip': ("Adds FILES (or patterns) to a zip archive, making it if needed; .zip is added to the name if it has none. ALL includes directories with everything in them, NOPATHS stores names without their directories, LEVEL 0-9 chooses the packing (0 stores only), DELETE takes the named members out of the archive instead, QUIET says nothing, EXCLUDE leaves out names matching a pattern.",
        ['Zip WORK:docs.zip #?.txt', 'Zip backup.zip WORK:src ALL', 'Zip backup.zip old.txt DELETE'], "Runs UNIX:zip, the Unix zip command."),
}

def esc(t):
    t = t.replace('\\', '\\e').replace('-', '\\-')
    # a line starting with . or ' would be taken as a troff request
    return '\\&' + t if t[:1] in ".'" else t

def page(name, tmpl, internal, short):
    desc, ex, notes = D.get(name, (short, [], ""))
    o = []
    o.append('.TH %s A "December 2026" "ash %s" "MeagREDOS commands"' % (name.upper(), VERSION))
    o.append('.SH NAME')
    o.append('%s \\- %s' % (name, esc(short)))
    o.append('.SH TEMPLATE')
    o.append('.B %s' % name)
    o.append('%s' % (esc(tmpl) if tmpl else '(no arguments)'))
    o.append('.SH DESCRIPTION')
    o.append(esc(desc))
    o.append('.PP')
    if internal == '2':
        o.append('%s is a command of ash, the MeagREDOS shell (see \\fBash\\fR(1)), kept as a program of its own '
                 'in SYS:C (C/%s.TTP), as on the Amiga; RESIDENT %s keeps it on the RAM disk. '
                 'Like any MeagREDOS command, \\fB%s ?\\fR shows the template and asks for the arguments.'
                 % (name, name.upper()[:8], name, name))
    else:
        o.append('%s is %s of ash, the MeagREDOS shell (see \\fBash\\fR(1)). '
                 'Like any MeagREDOS command, \\fB%s ?\\fR shows the template and asks for the arguments.'
                 % (name, 'part of the shell itself' if internal == '1' else 'a built-in (resident) command', name))
    if notes:
        o.append('.SH ON MiNT')
        o.append(esc(notes))
    if ex:
        o.append('.SH EXAMPLE')
        o.append('.nf')
        for e in ex: o.append(esc(e))
        o.append('.fi')
    o.append('.SH SEE ALSO')
    o.append('\\fBash\\fR(1), \\fBmsh\\fR(1), \\fBmshell\\fR(1)')
    return '\n'.join(o) + '\n'

def main():
    src = open(SRC).read()
    kinds = {'CMDI': '1', 'CMDB': '0', 'CMDX': '2'}
    tab = [(n, t, f, kinds[k], h) for k, n, t, f, h in
           re.findall(r'^(CMD[IBX])\("([A-Za-z0-9]+)",\s*"([^"]*)",\s*(\w+),\s*"([^"]*)"\)', src, re.M)]
    os.makedirs(OUT, exist_ok=True)
    keep = set(t[0].lower() + '.a' for t in tab)
    for f in os.listdir(OUT):
        if f.endswith('.a') and f not in keep: os.remove(os.path.join(OUT, f))
    for name, tmpl, fn, internal, short in tab:
        with open(os.path.join(OUT, name.lower() + '.a'), 'w') as f:
            f.write(page(name, tmpl, internal, short))
    missing = [t[0] for t in tab if t[0] not in D]
    print('%d pages written to %s%s' % (len(tab), OUT, ('; no text for: ' + ' '.join(missing)) if missing else ''))

if __name__ == '__main__':
    main()
