/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * vms/verbs.h - VSH's verbs, in alphabetical order:
 *   VERBI(name, fn, qualifiers, min, max, prompts, raw, format, help)
 *          built into the shell
 *   VERBX  a program of its own in MSHELL\SYSEXE (<name>.TTP, cut to 8
 *          letters), from vms/ext.c; the shell keeps what it needs to
 *          recognise the verb
 * The format and help texts are only in the programs (HELP is one).
 */
#define FILEQ "LOG,CONFIRM"
VERBI("@", c_at, "OUTPUT=", 1, 9, "_File", 0,
      "@filespec [p1 [p2 [... p8]]]",
      "Runs a command procedure (default type .COM). Its parameters are P1 to P8. Lines that start with $ are commands; others are data read by CREATE or READ SYS$INPUT.")
VERBX("APPEND", c_append, FILEQ ",NEW_VERSION", 2, 2, "_From|_To", 0,
      "APPEND input-file[,...] output-file",
      "Adds the contents of files to the end of another file.")
VERBI("ASSIGN", c_assign, "PROCESS,JOB,SYSTEM,GROUP,USER_MODE,SUPERVISOR_MODE,EXECUTIVE_MODE,TABLE=,LOG", 2, 2, "_Equivalence name|_Logical name", 0,
      "ASSIGN equivalence-name[,...] logical-name[:]",
      "Gives a logical name, as DEFINE does with its parameters the other way round.")
VERBI("CLEAR", c_clear, "KEEP", 0, 0, 0, 0,
      "CLEAR",
      "Not VMS: clears the screen and MShell's scroll-back (/KEEP keeps the scroll-back).")
VERBI("CLOSE", c_close, "ERROR=,DISPOSITION=", 1, 1, "_Logical name", 0,
      "CLOSE logical-name[:]",
      "Closes a file opened with OPEN.")
VERBI("CONTINUE", c_continue, "", 0, 0, 0, 0,
      "CONTINUE",
      "Does nothing: a place to go on from, after ON or IF.")
VERBX("COPY", c_copy, FILEQ ",CONCATENATE,REPLACE,SINCE=,BEFORE=", 2, 2, "_From|_To", 0,
      "COPY input-file[,...] output-file",
      "Copies files. With several input files and one output file they are joined; an output directory receives each file; wildcards in the output (*.BAK) name each copy after its input.")
VERBI("CREATE", c_create, "DIRECTORY,LOG,OWNER_UIC=,PROTECTION=", 1, 1, "_File", 0,
      "CREATE filespec    CREATE/DIRECTORY [dir]",
      "Creates a file from the lines that follow (typed in up to CTRL/Z, or the data lines of a command procedure), or with /DIRECTORY creates directories, all levels at once.")
VERBI("DEASSIGN", c_deassign, "ALL,PROCESS,JOB,SYSTEM,GROUP,TABLE=", 0, 1, "_Logical name", 0,
      "DEASSIGN logical-name[:]",
      "Removes a logical name.")
VERBI("DEFINE", c_define, "PROCESS,JOB,SYSTEM,GROUP,USER_MODE,SUPERVISOR_MODE,EXECUTIVE_MODE,TABLE=,LOG,TRANSLATION_ATTRIBUTES=", 2, 2, "_Log_name|_Eqv_name", 0,
      "DEFINE logical-name equivalence-name[,...]",
      "Gives a logical name: DEFINE WORK C:[PROJECTS] lets WORK: be used as a device. See HELP LOGICALS.")
VERBI("DELETE", c_delete, FILEQ ",SYMBOL,GLOBAL,LOCAL,ALL,SINCE=,BEFORE=,ERASE", 0, 1, "_File", 0,
      "DELETE filespec;version[,...]",
      "Deletes files; a version (;1, ;* or ;) must be given. NAME.DIR;1 deletes an empty directory. DELETE/SYMBOL deletes symbols.")
VERBX("DIFFERENCES", c_differences, "OUTPUT=,IGNORE=,MERGED=,PARALLEL", 1, 2, "_File 1|_File 2", 0,
      "DIFFERENCES input1-file [input2-file]",
      "Compares two text files line by line and lists the sections that differ.")
VERBX("DIRECTORY", c_directory, "SIZE=,DATE=,FULL,BRIEF,COLUMNS=,OWNER,PROTECTION,TOTAL,SINCE=,BEFORE=,OUTPUT=,GRAND_TOTAL,HEADING,TRAILING", 0, 8, 0, 0,
      "DIRECTORY [filespec[,...]]",
      "Lists files (default *.*;*). /SIZE adds the size in blocks, /DATE the date, /FULL everything, /COLUMNS=n sets the number of columns. [...] lists all directories below.")
VERBI("EDIT", c_edit, "TPU,EDT,READ_ONLY,CREATE,OUTPUT=", 1, 1, "_File", 0,
      "EDIT filespec",
      "Edits a file with the editor in the EDITOR logical name or environment variable, or UNIX:VI.")
VERBI("ELSE", c_else, "", 0, 0, 0, 1,
      "ELSE",
      "In a command procedure: the commands run when the IF condition was false, up to ENDIF.")
VERBI("ENDIF", c_endif, "", 0, 0, 0, 1,
      "ENDIF",
      "Ends an IF block in a command procedure.")
VERBI("EOJ", c_logout, "FULL,BRIEF", 0, 0, 0, 0,
      "EOJ",
      "Ends the session, as LOGOUT.")
VERBI("EXIT", c_exit, "", 0, 0, 0, 1,
      "EXIT [status]",
      "Ends the command procedure, with $STATUS set to status if one is given.")
VERBI("GOSUB", c_gosub, "", 1, 1, "_Label", 0,
      "GOSUB label",
      "Runs the lines from label on, up to RETURN, in a command procedure.")
VERBI("GOTO", c_goto, "", 1, 1, "_Label", 0,
      "GOTO label",
      "Continues a command procedure at the line $ label:")
VERBI("GUNZIP", c_gunzip, "KEEP,FORCE,TEST,LIST,QUIET,VERBOSE,OUTPUT=", 1, 1, "_File", 0,
      "GUNZIP filespec[,...]",
      "Unpacks .gz files with UNIX:GZIP. /OUTPUT= writes the unpacked data to that file.")
VERBI("GZIP", c_gzip, "DECOMPRESS,KEEP,FORCE,TEST,LIST,QUIET,VERBOSE,BEST,FAST,LEVEL=,OUTPUT=", 1, 1, "_File", 0,
      "GZIP filespec[,...]",
      "Packs files as .gz with UNIX:GZIP. /BEST, /FAST or /LEVEL=1-9 choose the packing, /KEEP keeps the originals.")
VERBX("HELP", c_help, "OUTPUT=,PAGE,PROMPT", 0, 8, 0, 0,
      "HELP [topic]",
      "Shows help on a command, or the list of topics. See also HELP LEXICALS, SYMBOLS, LOGICALS, SPECIFY and FOREIGN.")
VERBI("IF", c_if, "", 0, 0, 0, 1,
      "IF expression THEN command    IF expression THEN ... ELSE ... ENDIF",
      "Runs a command when the expression is true (an odd number, or a string starting with T or Y). In command procedures, THEN at the end of the line starts a block up to ELSE or ENDIF. Operators: .EQ. .NE. .LT. .LE. .GT. .GE. for numbers, .EQS. .NES. .LTS. .GTS. for strings, .AND. .OR. .NOT., + - * /.")
VERBI("INQUIRE", c_inquire, "GLOBAL,LOCAL,PUNCTUATION", 1, 2, "_Symbol", 0,
      "INQUIRE symbol-name [prompt-string]",
      "Asks a question and puts the answer (in upper case) into a symbol.")
VERBI("LOGOUT", c_logout, "FULL,BRIEF,HANGUP", 0, 0, 0, 0,
      "LOGOUT",
      "Ends the session (closes the shell and its MShell tab).")
VERBI("MCR", c_mcr, "", 0, 0, 0, 1,
      "MCR program [arguments]",
      "Runs a program with the rest of the line as its arguments, as a foreign command does.")
#ifdef HOST_KERNEL
VERBI("MONITOR", c_monitor, "INTERVAL=,TOPCPU", 0, 1, 0, 0,
      "MONITOR [class]",
      "A live view of the system, until Control-C: SYSTEM (if none is given), PROCESSES (/TOPCPU: who has the processors), MODES, IO or STATES. /INTERVAL=seconds, 3 without it.")
#else
VERBI("MONITOR", c_monitor, "INTERVAL=,DISPLAY=", 0, 2, 0, 0,
      "MONITOR [class]",
      "A live view of the processes and the processor (UNIX:TOP).")
#endif
VERBI("ON", c_on, "", 0, 0, 0, 1,
      "ON condition THEN command",
      "In a command procedure: what to do when a command ends with WARNING, ERROR or SEVERE_ERROR. The default is ON ERROR THEN EXIT. SET NOON turns the checks off.")
VERBI("OPEN", c_open, "READ,WRITE,APPEND,SHARE=,ERROR=", 2, 2, "_Logical name|_Filespec", 0,
      "OPEN logical-name[:] filespec",
      "Opens a file for READ and WRITE (default /READ).")
VERBI("PIPE", c_pipe, "", 0, 0, 0, 1,
      "PIPE command | command [> file]",
      "Runs commands with the output of each going to the next, and the last one's output into a file if > file is given.")
VERBI("PURGE", c_purge, "LOG,KEEP=,CONFIRM", 0, 1, 0, 0,
      "PURGE [filespec]",
      "Deletes old versions of files. TOS keeps only one version, so there is never anything to purge.")
VERBI("READ", c_read, "END_OF_FILE=,ERROR=,PROMPT=,TIME_OUT=,GLOBAL,DELETE,KEY=,INDEX=,MATCH=,NOLOCK", 2, 2, "_Logical name|_Symbol", 0,
      "READ logical-name[:] symbol-name",
      "Reads a line from a file opened with OPEN, or from SYS$COMMAND (the terminal), into a symbol.")
VERBI("RECALL", c_recall, "ALL,ERASE,INPUT=,OUTPUT=", 0, 1, 0, 0,
      "RECALL [/ALL] [n | text]",
      "Shows earlier commands. The up and down arrows bring them back.")
VERBX("RENAME", c_rename, FILEQ ",NEW_VERSION", 2, 2, "_From|_To", 0,
      "RENAME input-file[,...] output-file",
      "Renames files, or moves them to another directory on the same drive.")
VERBI("RETURN", c_return, "", 0, 1, 0, 0,
      "RETURN [status]",
      "Ends a GOSUB.")
VERBI("RUN", c_run, "NOWAIT,DETACHED,DEBUG,NODEBUG,PROCESS_NAME=,UIC=,INPUT=,OUTPUT=", 1, 8, "_File", 0,
      "RUN filespec",
      "Runs a program (.TTP, .TOS, .PRG ...); names without a device or directory are looked for in UNIX: and on the PATH. /NOWAIT runs it in the background.")
VERBI("RX", c_rx, "", 0, 0, 0, 1,
      "RX script [arguments]",
      "Not VMS: runs a STREX (ARexx-style) script with RX, STREX's command; $STATUS is its return code. RX must be on the PATH, or in the folder STREX names.")
VERBX("SEARCH", c_search, "EXACT,NUMBERS,MATCH=,OUTPUT=,WINDOW=,HIGHLIGHT=,STATISTICS,HEADING,LOG", 2, 2, "_Files|_Search strings", 0,
      "SEARCH filespec[,...] search-string[,...]",
      "Lists the lines of files that hold the strings (not case-sensitive unless /EXACT). /MATCH=AND|OR|NOR|NAND says how several strings combine; /NUMBERS adds line numbers.")
VERBI("SELFTEST", c_selftest, "ALL,PERFORMANCE", 0, 0, 0, 0,
      "SELFTEST[/ALL][/PERFORMANCE]",
      "Checks that VSH works: MSHELL's selftest with VSH's tests. /ALL tests every shell and command, /PERFORMANCE times them. The results also go to SELFTEST.LOG in the current directory.")
VERBI("SET", c_set, "", 0, 0, 0, 1,
      "SET DEFAULT dir | PROMPT[=string] | [NO]VERIFY | [NO]ON | PROCESS/NAME=name | TERMINAL",
      "Changes settings: SET DEFAULT [.SUB] changes the current directory, SET PROMPT=\"x\" the prompt, SET VERIFY shows the lines of command procedures as they run.")
#ifdef HOST_KERNEL
VERBI("SHOW", c_show, "OUTPUT=", 0, 0, 0, 1,
      "SHOW DEFAULT | TIME | SYSTEM | PROCESS | USERS | LOGICAL [name] | SYMBOL [name] | MEMORY | CPU | DEVICES[/FILES] | STATUS | TERMINAL",
      "Shows information: the current directory, the time, logical names, symbols, drives. SHOW SYSTEM has all processes (/FULL: what they wait for, /MULTITHREAD: their threads), SHOW PROCESS [name] one of them (/ACCOUNTING, /MEMORY, /ALL, /IDENTIFICATION=pid), SHOW CPU the processors (/FULL), SHOW MEMORY the memory of 32-bit and of 64-bit programs, SHOW DEVICES/FILES which files are open.")
#else
VERBI("SHOW", c_show, "OUTPUT=", 0, 0, 0, 1,
      "SHOW DEFAULT | TIME | SYSTEM | PROCESS | USERS | LOGICAL [name] | SYMBOL [name] | MEMORY | DEVICES | TERMINAL",
      "Shows information: the current directory, the time, the processes, logical names, symbols, memory, drives.")
#endif
VERBI("SPAWN", c_spawn, "NOWAIT,WAIT,LOG,PROCESS=,INPUT=,OUTPUT=,SYMBOLS,LOGICAL_NAMES", 0, 0, 0, 1,
      "SPAWN [command]",
      "Runs a command in a new VSH, or without one starts a new VSH session; LOGOUT returns from it. /NOWAIT runs the command in the background, /OUTPUT=file (NLA0: for none) sends what it says elsewhere.")
VERBI("STOP", c_stop, "IDENTIFICATION=", 0, 1, 0, 0,
      "STOP [process-name]    STOP/IDENTIFICATION=pid",
      "Stops a process (its number from SHOW SYSTEM), or in a command procedure ends all command procedures.")
VERBI("TAR", c_tar, "CREATE,LIST,EXTRACT,DIRECTORY=,GZIP,VERBOSE,QUIET,KEEP,EXCLUDE=", 1, 2, "_Archive", 0,
      "TAR archive [filespec[,...]]",
      "Works with tar archives through UNIX:TAR: /CREATE packs the files, /LIST (the default) shows the contents, /EXTRACT unpacks (into /DIRECTORY= if given). Names ending .GZ or .TGZ are gzipped too.")
VERBI("THEN", c_then, "", 0, 0, 0, 1,
      "THEN",
      "Starts the block of an IF in a command procedure, when IF expression is on its own line.")
VERBI("TUTORIAL", c_tutorial, "", 0, 1, 0, 0,
      "TUTORIAL [step]",
      "A step-by-step tour of VSH that is safe to try: it works in a practice folder of its own, removed at the end, and runs only the commands it asks for.")
VERBX("TYPE", c_type, "PAGE,OUTPUT=,CONFIRM,SINCE=,BEFORE=,TAIL=", 1, 1, "_File", 0,
      "TYPE filespec[,...]",
      "Shows the contents of files. /PAGE shows them a screen at a time.")
VERBI("UNZIP", c_unzip, "DIRECTORY=,LIST,FULL,TEST,SCREEN,OVERWRITE,JUNK,QUIET,EXCLUDE=", 1, 2, "_Archive", 0,
      "UNZIP archive [member[,...]]",
      "Unpacks a zip archive through UNIX:UNZIP, into /DIRECTORY= if given. /LIST and /FULL show the contents, /TEST checks it, /SCREEN shows members, /OVERWRITE replaces files without asking, /NOOVERWRITE never.")
VERBI("WAIT", c_wait, "", 1, 1, "_Time", 0,
      "WAIT delta-time",
      "Waits: WAIT 00:00:10 waits ten seconds. CTRL/C ends it.")
VERBI("WRITE", c_write, "SYMBOL,UPDATE,ERROR=", 0, 0, 0, 1,
      "WRITE logical-name expression[,...]",
      "Writes the values of the expressions, one after another, as a line: to SYS$OUTPUT (the terminal) or a file opened with OPEN/WRITE.")
VERBI("ZIP", c_zip, "RECURSE,QUIET,DELETE,JUNK,LEVEL=,EXCLUDE=", 2, 2, "_Archive|_Files", 0,
      "ZIP archive filespec[,...]",
      "Adds files to a zip archive through UNIX:ZIP. /RECURSE includes directories with everything in them, /JUNK stores names without directories, /LEVEL=0-9 chooses the packing, /DELETE takes the named members out.")
