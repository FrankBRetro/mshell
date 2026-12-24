/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * tutorial - a safe, step-by-step introduction to an MSHELL shell
 *   tutorial [-k] [msh|ash|vsh|cpm|dos] [step]
 *   tutorial -t [msh|ash|vsh|cpm|dos]      (run every step's command: a check)
 *
 * The lessons run in a practice folder of their own (TUTOR.TMP in $TMPDIR,
 * $TMP or $TEMP, else the current folder), made with a few small files
 * and removed again at the end.  Each step explains something and asks
 * for one command; only that command is run (by the real shell, with
 * "-c", in the practice folder).  Anything else typed is not run, so
 * nothing outside the practice folder can be changed.
 *
 * Without a shell name the tutorial is for the shell it was started from
 * ($MSH_PERSONALITY); ASH, VSH, CPM and DOS start it with their TUTORIAL
 * command.
 */
#include "common.h"
#include <fcntl.h>
#include <ctype.h>
#include <dirent.h>
#include <signal.h>
#include <sys/wait.h>
#include "tosproc.h"

typedef struct {
	const char *title;
	const char *text;       /* the explanation (lines up to 76 characters) */
	const char *cmd;        /* the command to type, or 0 */
	const char *enter;      /* afterwards the shell would be in this folder: ".." or a name */
} step;

typedef struct {
	const char *name, *prog, *title, *prompt;
	int case_blind;
	const step *steps;
} shell;

/* ---------------------------------------------------------------- */
/* MSH                                                                */
/* ---------------------------------------------------------------- */
static const step msh_steps[] = {
	{ "Welcome",
	  "MSH is a bash-like shell: you type a command and press Return, and it\n"
	  "runs.  This tutorial lets you try real commands, one at a time.\n\n"
	  "It all happens in a practice folder made for the tutorial and removed\n"
	  "at the end.  Only the command a step asks for is run - anything else\n"
	  "you type is ignored - so nothing of yours can be changed or lost.\n\n"
	  "At each step type the command shown and press Return.  \"skip\" goes on\n"
	  "without it, \"quit\" ends the tutorial.", 0, 0 },
	{ "Where am I?",
	  "The shell is always \"in\" a folder, the current directory.  pwd (print\n"
	  "working directory) shows which.  MSH writes folders the Unix way, with /\n"
	  "between names (C:\\APPS is /dev/c/apps or c:/apps).", "pwd", 0 },
	{ "What's here?",
	  "ls lists the files in the current folder.", "ls", 0 },
	{ "More detail",
	  "Options change what a command does; they start with a -.  ls -l shows\n"
	  "each file's permissions, size and date.  Folders start with a \"d\".", "ls -l", 0 },
	{ "Reading a file",
	  "cat shows what is in a file (it \"concatenates\" files to the screen).\n"
	  "For a long file use less instead, which shows a page at a time.", "cat notes.txt", 0 },
	{ "Finding text",
	  "grep shows the lines of a file that contain some text.", "grep apple fruit.txt", 0 },
	{ "Counting",
	  "-c makes grep count the lines instead of showing them.", "grep -c apple fruit.txt", 0 },
	{ "Sorting",
	  "sort puts the lines of a file in order (the file itself isn't changed).", "sort fruit.txt", 0 },
	{ "Pipes",
	  "A | (pipe) sends one command's output into the next.  uniq drops\n"
	  "repeated lines, so this sorts the fruit and keeps one of each.", "sort fruit.txt | uniq", 0 },
	{ "Saving output",
	  "> sends output to a file instead of the screen (replacing the file if\n"
	  "there is one; >> adds to the end).  Nothing is shown this time.", "sort fruit.txt > sorted.txt", 0 },
	{ "Saving output",
	  "And here is the new file.", "cat sorted.txt", 0 },
	{ "Wildcards",
	  "* stands for any characters in a file name, ? for any one.  The shell\n"
	  "replaces *.txt with every name ending in .txt.", "ls *.txt", 0 },
	{ "Making a folder",
	  "mkdir makes a folder.", "mkdir work", 0 },
	{ "Copying",
	  "cp copies a file: here into the new folder.", "cp notes.txt work", 0 },
	{ "Copying",
	  "ls with a folder's name lists that folder.", "ls work", 0 },
	{ "Renaming",
	  "mv moves or renames a file.", "mv old.txt rubbish.txt", 0 },
	{ "Deleting",
	  "rm removes a file.  There is no wastebasket: on your own files, take\n"
	  "care (rm -i asks first).", "rm rubbish.txt", 0 },
	{ "Changing folder",
	  "cd changes the current folder.", "cd letters", "letters" },
	{ "Changing folder",
	  "Now ls lists the letters folder.", "ls", 0 },
	{ "Changing folder",
	  ".. is the folder above; cd .. goes back up (cd alone goes home).", "cd ..", ".." },
	{ "Builtins",
	  "Some commands are part of the shell itself; help lists them.", "help", 0 },
	{ "Typing less",
	  "Some keys save typing:\n\n"
	  "  Up / Down     earlier commands (the history, kept between sessions)\n"
	  "  Tab           completes a command or file name\n"
	  "  ^R            searches the history\n"
	  "  !!  !ls       the last command, the last one starting with ls\n"
	  "  ^C            stops the running command", 0, 0 },
	{ "Jobs",
	  "A command ending in & runs in the background while you go on typing.\n"
	  "^Z stops the one in front; fg brings it back, bg lets it run behind,\n"
	  "jobs lists them.  ps and top show every process.", 0, 0 },
	{ "Where next",
	  "man shows the manual of a command: man ls, man msh (press q to leave\n"
	  "it).  The commands are in MSHELL's BIN folder; man -k word finds them.\n\n"
	  "That's the end of the tutorial.  Have fun!", 0, 0 },
	{ 0, 0, 0, 0 }
};

/* ---------------------------------------------------------------- */
/* ASH                                                                */
/* ---------------------------------------------------------------- */
static const step ash_steps[] = {
	{ "Welcome",
	  "ASH is a shell in the style of MeagREDOS (AmigaDOS): commands such as\n"
	  "List, Copy and Delete, and paths such as SYS:C.  Upper or lower case\n"
	  "doesn't matter.  This tutorial lets you try real commands.\n\n"
	  "It all happens in a practice folder made for the tutorial and removed\n"
	  "at the end.  Only the command a step asks for is run - anything else\n"
	  "you type is ignored - so nothing of yours can be changed or lost.\n\n"
	  "At each step type the command shown and press Return.  \"skip\" goes on\n"
	  "without it, \"quit\" ends the tutorial.", 0, 0 },
	{ "Where am I?",
	  "CD alone shows the current directory.  A name ending in : is a volume\n"
	  "or an assign (SYS:, RAM:, C:); / separates folders.", "CD", 0 },
	{ "What's here?",
	  "List shows the files with their sizes, protection bits and dates.", "List", 0 },
	{ "Just the names",
	  "Dir shows only the names, in columns, folders first.", "Dir", 0 },
	{ "Patterns",
	  "#? means \"anything\" in a pattern (? is one character), so #?.txt is\n"
	  "every name ending in .txt.", "List #?.txt", 0 },
	{ "Reading a file",
	  "Type shows a file.", "Type notes.txt", 0 },
	{ "Templates",
	  "Each command has a template of keywords.  NUMBER is a switch of Type:\n"
	  "it numbers the lines.  Typing a command followed by ? shows its\n"
	  "template (try Type ? later).", "Type notes.txt NUMBER", 0 },
	{ "Searching",
	  "Search shows the lines of files that contain some text.", "Search fruit.txt apple", 0 },
	{ "Sorting",
	  "Sort sorts a file into another: FROM and TO are its template's\n"
	  "keywords (\"Sort FROM fruit.txt TO sorted.txt\" means the same).", "Sort fruit.txt TO sorted.txt", 0 },
	{ "Sorting",
	  "And here is the new file.", "Type sorted.txt", 0 },
	{ "Making a drawer",
	  "Folders are drawers in MeagREDOS; MakeDir makes one.", "MakeDir work", 0 },
	{ "Copying",
	  "Copy copies files.", "Copy notes.txt TO work", 0 },
	{ "Copying",
	  "List with a drawer's name lists that drawer.", "List work", 0 },
	{ "Renaming",
	  "Rename renames (AS is the same as TO).", "Rename old.txt AS rubbish.txt", 0 },
	{ "Deleting",
	  "Delete removes files.  There is no wastebasket: on your own files,\n"
	  "take care.", "Delete rubbish.txt", 0 },
	{ "Changing drawer",
	  "CD with a name goes into that drawer.", "CD letters", "letters" },
	{ "Changing drawer",
	  "Now List lists the letters drawer.", "List", 0 },
	{ "Changing drawer",
	  "/ alone is the drawer above (// two above).", "CD /", ".." },
	{ "Assigns",
	  "Assign lists the volumes and assigns: names for folders, such as SYS:\n"
	  "(where ASH lives) and UNIX: (the Unix commands).", "Assign", 0 },
	{ "Unix commands",
	  "The Unix commands (ls, grep, top ...) are kept out of the way; UNIX:ls\n"
	  "runs one.  (MShell's Environment dialog can put them on the path.)", "UNIX:ls", 0 },
	{ "Typing less",
	  "Up and Down bring back earlier commands, Tab completes names and ^C\n"
	  "stops a command.  Run starts one in the background, Status lists them.\n"
	  "Scripts are run with Execute, with .KEY for their arguments.", 0, 0 },
	{ "Where next",
	  "Help lists every command; man a List (or any command) shows its\n"
	  "manual page, and man ash the whole shell.\n\n"
	  "That's the end of the tutorial.  Have fun!", 0, 0 },
	{ 0, 0, 0, 0 }
};

/* ---------------------------------------------------------------- */
/* VSH                                                                */
/* ---------------------------------------------------------------- */
static const step vsh_steps[] = {
	{ "Welcome",
	  "VSH is a shell in the style of DCL, the command language of VMS: verbs\n"
	  "such as DIRECTORY and COPY, /QUALIFIERS, and file names such as\n"
	  "C:[APPS.MSHELL]NOTES.TXT;1.  Case doesn't matter, and verbs can be\n"
	  "shortened (DIR for DIRECTORY).\n\n"
	  "It all happens in a practice folder made for the tutorial and removed\n"
	  "at the end.  Only the command a step asks for is run - anything else\n"
	  "you type is ignored - so nothing of yours can be changed or lost.\n\n"
	  "At each step type the command shown and press Return.  \"skip\" goes on\n"
	  "without it, \"quit\" ends the tutorial.", 0, 0 },
	{ "Where am I?",
	  "SHOW DEFAULT shows the current device and directory: a disk, then the\n"
	  "folders in [ ] separated by dots.", "SHOW DEFAULT", 0 },
	{ "What's here?",
	  "DIRECTORY lists the files.  Each has a version number after a ;\n"
	  "(here always 1).  Folders are shown as NAME.DIR.", "DIRECTORY", 0 },
	{ "Qualifiers",
	  "Qualifiers change what a verb does; they start with a /.  /SIZE adds\n"
	  "each file's size in blocks of 512 bytes.", "DIRECTORY/SIZE", 0 },
	{ "Wildcards and short verbs",
	  "* stands for any characters, % for one.  Verbs need only enough\n"
	  "letters to be told apart: DIR is DIRECTORY.", "DIR *.TXT", 0 },
	{ "Reading a file",
	  "TYPE shows a file (TYPE/PAGE a screen at a time).", "TYPE NOTES.TXT", 0 },
	{ "Searching",
	  "SEARCH shows the lines of files that contain some text.", "SEARCH FRUIT.TXT APPLE", 0 },
	{ "Copying",
	  "COPY copies a file.", "COPY NOTES.TXT COPY.TXT", 0 },
	{ "Renaming",
	  "RENAME renames one.", "RENAME OLD.TXT RUBBISH.TXT", 0 },
	{ "Deleting",
	  "DELETE needs a version number, so you can't delete by accident: ;*\n"
	  "means every version.  There is no wastebasket on your own files.", "DELETE RUBBISH.TXT;*", 0 },
	{ "Making a directory",
	  "CREATE/DIRECTORY makes one; [.WORK] is WORK inside the current one.", "CREATE/DIRECTORY [.WORK]", 0 },
	{ "Changing directory",
	  "SET DEFAULT changes the current directory.", "SET DEFAULT [.LETTERS]", "letters" },
	{ "Changing directory",
	  "Now DIRECTORY lists LETTERS.", "DIRECTORY", 0 },
	{ "Changing directory",
	  "[-] is the directory above.", "SET DEFAULT [-]", ".." },
	{ "Output",
	  "WRITE SYS$OUTPUT shows text (SYS$OUTPUT is the logical name of your\n"
	  "terminal).", "WRITE SYS$OUTPUT \"Hello from DCL\"", 0 },
	{ "Expressions",
	  "DCL works out expressions.  Symbols keep values between commands:\n"
	  "X = 6*7 sets one, and 'X' uses it.", "WRITE SYS$OUTPUT 6*7", 0 },
	{ "Lexical functions",
	  "Functions starting F$ give information: F$TIME() the time,\n"
	  "F$LENGTH(\"abc\") a length, F$SEARCH a file ...", "WRITE SYS$OUTPUT F$TIME()", 0 },
	{ "Typing less",
	  "Up and Down bring back earlier commands (RECALL/ALL lists them), Tab\n"
	  "completes, ^C stops a command.  Command procedures are .COM files run\n"
	  "with @NAME, with IF/THEN/ELSE, GOTO and ON ERROR; SYS$LOGIN:LOGIN.COM\n"
	  "runs when VSH starts.", 0, 0 },
	{ "Help",
	  "HELP lists the commands; HELP and a verb shows its qualifiers.", "HELP DIRECTORY", 0 },
	{ "Where next",
	  "man vsh is the manual of the whole shell; LOGOUT (or ^D) leaves it.\n\n"
	  "That's the end of the tutorial.  Have fun!", 0, 0 },
	{ 0, 0, 0, 0 }
};

/* ---------------------------------------------------------------- */
/* CPM                                                                */
/* ---------------------------------------------------------------- */
static const step cpm_steps[] = {
	{ "Welcome",
	  "CPM is a shell in the style of CP/M: an A> prompt, drives A: to P: and\n"
	  "commands such as DIR, PIP and STAT.  Case doesn't matter.\n\n"
	  "Here drive A: is a practice folder made for the tutorial (and removed at\n"
	  "the end), and B: a folder inside it.  Only the command a step asks for\n"
	  "is run - anything else you type is ignored - so nothing of yours can be\n"
	  "changed or lost.\n\n"
	  "At each step type the command shown and press Return.  \"skip\" goes on\n"
	  "without it, \"quit\" ends the tutorial.", 0, 0 },
	{ "What's here?",
	  "DIR lists the files of the current drive, four to a line, name and type\n"
	  "(the part after the dot) apart.", "DIR", 0 },
	{ "Options",
	  "Options go in [ ].  [FULL] adds sizes, records (of 128 bytes) and\n"
	  "attributes, as CP/M 3 shows them.", "DIR [FULL]", 0 },
	{ "Wildcards",
	  "* fills the rest of the name or type, ? any one character; *.TXT is\n"
	  "every file of type TXT.", "DIR *.TXT", 0 },
	{ "Reading a file",
	  "TYPE shows a text file.", "TYPE NOTES.TXT", 0 },
	{ "Statistics",
	  "STAT shows file sizes, read-only files and the space left.", "STAT *.*", 0 },
	{ "Copying",
	  "PIP (the Peripheral Interchange Program) copies: the destination comes\n"
	  "first, then =, then the source.", "PIP COPY.TXT=NOTES.TXT", 0 },
	{ "Copying to another drive",
	  "With only a drive as the destination, each file keeps its name.", "PIP B:=*.TXT", 0 },
	{ "Other drives",
	  "A drive letter in front of a name means that drive.  (B: alone would\n"
	  "make B: the current drive.)", "DIR B:", 0 },
	{ "Renaming",
	  "REN works the same way round as PIP: new name = old name.", "REN RUBBISH.TXT=OLD.TXT", 0 },
	{ "Erasing",
	  "ERA erases files (ERA *.* asks first).  There is no way back.", "ERA RUBBISH.TXT", 0 },
	{ "User areas",
	  "Each drive has user areas 0 to 15, kept apart: USER 3 changes to area 3\n"
	  "(the prompt becomes 3A>).  ! puts two commands on one line, so this\n"
	  "shows that area 3 is empty.", "USER 3!DIR", 0 },
	{ "SUBMIT files",
	  "A .SUB file holds commands; SUBMIT runs them, with $1 for the first\n"
	  "word after the name.  HELLO.SUB here says DIR $1 and TYPE NOTES.TXT.", "SUBMIT HELLO B:", 0 },
	{ "SUBMIT files",
	  "As in CP/M 3, a .SUB file also runs by its name alone.", "HELLO A:", 0 },
	{ "Typing less",
	  "Up and Down bring back earlier commands, Tab completes and ^C stops a\n"
	  "command.  Atari programs run by their name (no .PRG needed); SETDEF\n"
	  "sets the drives searched.  MOUNT C: C:\\WORK gives a drive any Atari\n"
	  "folder, and A:PROFILE.SUB runs when CPM starts.", 0, 0 },
	{ "Help",
	  "HELP lists the commands; HELP and a command tells more.", "HELP PIP", 0 },
	{ "Where next",
	  "man cpm is the manual of the whole shell; EXIT (or ^D) leaves it.\n\n"
	  "That's the end of the tutorial.  Have fun!", 0, 0 },
	{ 0, 0, 0, 0 }
};

/* ---------------------------------------------------------------- */
/* DOS                                                                */
/* ---------------------------------------------------------------- */
static const step dos_steps[] = {
	{ "Welcome",
	  "DOS is a shell in the style of MS-DOS's COMMAND.COM: a C:\\> prompt,\n"
	  "commands such as DIR, COPY and DEL, /switches and batch files (.BAT).\n"
	  "Case doesn't matter.\n\n"
	  "It all happens in a practice folder made for the tutorial and removed\n"
	  "at the end.  Only the command a step asks for is run - anything else\n"
	  "you type is ignored - so nothing of yours can be changed or lost.\n\n"
	  "At each step type the command shown and press Return.  \"skip\" goes on\n"
	  "without it, \"quit\" ends the tutorial.", 0, 0 },
	{ "Where am I?",
	  "CD on its own shows the current drive and directory.  (The prompt shows\n"
	  "it too: $P$G in PROMPT means the path, then a >.)", "CD", 0 },
	{ "What's here?",
	  "DIR lists the files: name, extension, size and date, then the totals\n"
	  "and the space left.  Directories show as <DIR>.", "DIR", 0 },
	{ "Switches",
	  "Switches change what a command does; they start with a /.  /W lists\n"
	  "the names across the screen; /P would stop after each screenful.", "DIR /W", 0 },
	{ "Wildcards",
	  "* stands for any characters, ? for one: *.TXT is every file with the\n"
	  "extension TXT.  /B shows the bare names.", "DIR /B *.TXT", 0 },
	{ "Reading a file",
	  "TYPE shows a text file (MORE a screen at a time).", "TYPE NOTES.TXT", 0 },
	{ "Searching",
	  "FIND shows the lines that contain some text, in quotes.  /I ignores\n"
	  "case, /C counts them instead.", "FIND /I \"APPLE\" FRUIT.TXT", 0 },
	{ "Pipes",
	  "| sends one command's output into another: here TYPE's into SORT.", "TYPE FRUIT.TXT | SORT", 0 },
	{ "Copying",
	  "COPY copies files: the source first, then the destination.", "COPY NOTES.TXT COPY.TXT", 0 },
	{ "Renaming",
	  "REN renames files (with wildcards too: REN *.TXT *.BAK).", "REN OLD.TXT RUBBISH.TXT", 0 },
	{ "Deleting",
	  "DEL deletes files.  There is no way back (DEL *.* asks first).", "DEL RUBBISH.TXT", 0 },
	{ "Making a directory",
	  "MD (or MKDIR) makes a directory.", "MD WORK", 0 },
	{ "Changing directory",
	  "CD changes the current directory.", "CD LETTERS", "letters" },
	{ "Changing directory",
	  "Now DIR lists LETTERS.", "DIR", 0 },
	{ "Changing directory",
	  ".. is the directory above (CD\\ would go to the top of the drive).", "CD ..", ".." },
	{ "The tree",
	  "TREE draws the directories below; /F adds their files.", "TREE /F", 0 },
	{ "Variables",
	  "SET shows or sets environment variables; %NAME% uses one.  ECHO shows\n"
	  "text.", "ECHO The path is %PATH%", 0 },
	{ "Batch files",
	  "A .BAT file holds commands and runs by its name: %1 is the first word\n"
	  "after it, and it can use IF, GOTO, FOR, CALL and CHOICE.  HELLO.BAT\n"
	  "here greets whoever you name.", "HELLO World", 0 },
	{ "Typing less",
	  "Up and Down bring back earlier commands, Tab completes and ^C stops a\n"
	  "command.  > and >> send output to a file.  Atari programs run by their\n"
	  "name (no .PRG needed); PATH says where else to look.  AUTOEXEC.BAT,\n"
	  "next to DOS.TTP, runs when DOS starts.", 0, 0 },
	{ "Help",
	  "HELP lists the commands; HELP and a command tells more.", "HELP COPY", 0 },
	{ "Where next",
	  "man dos is the manual of the whole shell; EXIT (or ^D) leaves it.\n\n"
	  "That's the end of the tutorial.  Have fun!", 0, 0 },
	{ 0, 0, 0, 0 }
};

static const shell shells[] = {
	{ "msh", "msh", "MSH, the bash-like shell", "$ ", 0, msh_steps },
	{ "ash", "ash", "ASH, the MeagREDOS shell", "1> ", 1, ash_steps },
	{ "vsh", "vsh", "VSH, the DCL shell", "$ ", 1, vsh_steps },
	{ "cpm", "cpm", "CPM, the CP/M shell", "A>", 1, cpm_steps },
	{ "dos", "dos", "DOS, the DOS shell", "C:\\>", 1, dos_steps },
	{ 0, 0, 0, 0, 0, 0 }
};

/* ---------------------------------------------------------------- */
static char root[600], here[700], self_dir[512], prog_buf[600];
static int keep, running;
static const char *shell_path;

static int exists(const char *p)
{
	struct stat st;
	return stat(p, &st) == 0;
}

static void write_file(const char *dir, const char *name, const char *text)
{
	char p[700];
	FILE *f;
	path_join(p, sizeof p, dir, name);
	if ((f = fopen(p, "w")) != 0) { fputs(text, f); fclose(f); }
}

/* remove our practice folder (only ever TUTOR.TMP) */
static void rm_tree(const char *p)
{
	DIR *d;
	struct dirent *e;
	if (!(d = opendir(p))) { unlink(p); return; }
	while ((e = readdir(d)) != 0) {
		char q[700];
		struct stat st;
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
		path_join(q, sizeof q, p, e->d_name);
		if (stat(q, &st) == 0 && S_ISDIR(st.st_mode)) rm_tree(q);
		else { chmod(q, 0666); unlink(q); }
	}
	closedir(d);
	rmdir(p);
}

static void cleanup(void)
{
	if (!root[0] || keep) return;
	if (chdir(root) == 0 && chdir("..") < 0) { }
	if (strstr(root, "TUTOR.TMP")) rm_tree(root);
}

static void on_int(int sig)
{
	(void)sig;
	if (running) return;          /* the command in front has it */
	printf("\n");
	cleanup();
	_exit(1);
}

/* the shell program: next to BIN (where we are), else on the PATH */
static const char *locate(const char *name)
{
	static const char *ext[] = { ".ttp", ".tos", ".prg", "", 0 };
	char dir[512];
	int pass, i;
	strcpy(dir, self_dir);
	for (pass = 0; pass < 2 && dir[0]; pass++) {
		for (i = 0; ext[i]; i++) {
			char nm[64];
			snprintf(nm, sizeof nm, "%s%s", name, ext[i]);
			path_join(prog_buf, sizeof prog_buf, dir, nm);
			if (exists(prog_buf)) {
				struct stat st;
				stat(prog_buf, &st);
				if (S_ISREG(st.st_mode)) return prog_buf;
			}
		}
		{
			char *b = (char *)base_name(dir);
			if (b <= dir + 1) break;
			b[-1] = 0;
		}
	}
	{
		const char *p = find_exe(name);
		if (p) { snprintf(prog_buf, sizeof prog_buf, "%s", p); return prog_buf; }
	}
	return 0;
}

/* the practice folder, with a few files */
static int make_practice(const shell *sh)
{
	const char *d = getenv("TMPDIR");
	char base[512], p[700];
	if (!d || !*d) d = getenv("TMP");
	if (!d || !*d) d = getenv("TEMP");
	if (d && *d) snprintf(base, sizeof base, "%s", d);
	else if (!getcwd(base, sizeof base)) strcpy(base, ".");
	path_join(root, sizeof root, base, "TUTOR.TMP");
	if (exists(root)) rm_tree(root);
	if (mkdir(root, 0777) < 0) {
		fprintf(stderr, "tutorial: can't make the practice folder %s: %s\n", root, strerror(errno));
		return -1;
	}
	write_file(root, "notes.txt",
	           "These are some notes for the tutorial.\n"
	           "Nothing here matters: the folder is removed at the end.\n"
	           "Try things out!\n");
	write_file(root, "fruit.txt", "banana\napple\ncherry\napple\ndate\nbanana\n");
	write_file(root, "old.txt", "An old file, to rename and delete.\n");
	path_join(p, sizeof p, root, "letters");
	mkdir(p, 0777);
	write_file(p, "dear.txt", "Dear reader,\n  thank you for trying MSHELL.\n");
	write_file(p, "reply.txt", "Thank you!\n");
	if (!strcmp(sh->name, "cpm")) {
		path_join(p, sizeof p, root, "B");
		mkdir(p, 0777);
		write_file(p, "readme.txt", "This file is on drive B:.\n");
		write_file(root, "HELLO.SUB", "; HELLO.SUB - a SUBMIT file of the tutorial\nDIR $1\nTYPE NOTES.TXT\n");
		setenv("CPM_A", root, 1);
		setenv("CPM_B", p, 1);
	}
	if (!strcmp(sh->name, "dos"))
		write_file(root, "HELLO.BAT", "@ECHO OFF\r\nREM HELLO.BAT - a batch file of the tutorial\r\n"
		           "IF \"%1\"==\"\" GOTO NOBODY\r\nECHO Hello, %1!\r\nGOTO END\r\n:NOBODY\r\n"
		           "ECHO Hello, whoever you are.\r\n:END\r\n");
	snprintf(here, sizeof here, "%s", root);
	return 0;
}

/* "  a   b " -> "a b", for comparing */
static void norm(const char *in, char *out, int max, int blind)
{
	int n = 0, sp = 0;
	while (*in == ' ' || *in == '\t') in++;
	for (; *in && *in != '\n' && *in != '\r' && n < max - 1; in++) {
		if (*in == ' ' || *in == '\t') { sp = 1; continue; }
		if (sp && n) out[n++] = ' ';
		sp = 0;
		if (n < max - 1) out[n++] = blind ? (char)toupper((unsigned char)*in) : *in;
	}
	out[n] = 0;
}

static int run_cmd(const shell *sh, const char *cmd)
{
	char *av[4];
	int st;
	av[0] = (char *)shell_path;
	av[1] = "-c";
	av[2] = (char *)cmd;
	av[3] = 0;
	fflush(stdout);
	if (chdir(here) < 0) { }
	running = 1;
	st = tp_run_wait(shell_path, av);
	running = 0;
	fflush(stdout);
	(void)sh;
	return st < 0 ? -1 : WIFEXITED(st) ? WEXITSTATUS(st) : 128;
}

static void enter(const char *where)
{
	if (!where) return;
	if (!strcmp(where, "..")) snprintf(here, sizeof here, "%s", root);
	else path_join(here, sizeof here, root, where);
}

/* a line from the user; 0 at the end of the input */
static int get_line(char *buf, int max)
{
	fflush(stdout);
	if (!fgets(buf, max, stdin)) return 0;
	return 1;
}

static void rule(int i, int n, const char *title)
{
	printf("\n---- %d/%d: %s ", i, n, title);
	{
		int k = (int)strlen(title) + 12;
		for (; k < 76; k++) putchar('-');
	}
	printf("\n\n");
}

static int is_word(const char *in, const char *a, const char *b)
{
	char t[40];
	norm(in, t, sizeof t, 1);
	return !strcmp(t, a) || !strcmp(t, b);
}

static int lesson(const shell *sh, int from)
{
	const step *s = sh->steps;
	int n = 0, i;
	char line[300], want[300], got[300];
	while (s[n].title) n++;
	if (from < 1 || from > n) from = 1;
	printf("\n  Tutorial: %s  (%d steps)\n", sh->title, n);
	for (i = from - 1; i < n; i++) {
		rule(i + 1, n, s[i].title);
		printf("%s\n", s[i].text);
		if (!s[i].cmd) {
			printf("\n(Return to go on, \"quit\" to stop) ");
			if (!get_line(line, sizeof line) || is_word(line, "QUIT", "Q")) return 1;
			if (is_word(line, "BACK", "B") && i > 0) i -= 2;
			continue;
		}
		norm(s[i].cmd, want, sizeof want, sh->case_blind);
		printf("\nType this:   %s\n", s[i].cmd);
		for (;;) {
			printf("\n%s", sh->prompt);
			if (!get_line(line, sizeof line)) return 1;
			norm(line, got, sizeof got, sh->case_blind);
			if (!strcmp(got, want)) break;
			if (is_word(line, "QUIT", "Q")) return 1;
			if (is_word(line, "SKIP", "S")) break;
			if (is_word(line, "BACK", "B")) break;
			if (!got[0]) printf("Type the command shown (\"skip\" to leave it out, \"quit\" to stop).\n");
			else printf("That isn't quite it, so it wasn't run.  Type:   %s\n"
			            "(or \"skip\" to leave it out, \"quit\" to stop)\n", s[i].cmd);
		}
		if (is_word(line, "BACK", "B")) { if (i > 0) i -= 2; else i--; continue; }
		if (is_word(line, "SKIP", "S")) { enter(s[i].enter); continue; }
		run_cmd(sh, s[i].cmd);
		enter(s[i].enter);
		if (i + 1 < n) {
			printf("\n(Return for the next step) ");
			if (!get_line(line, sizeof line) || is_word(line, "QUIT", "Q")) return 1;
		}
	}
	return 0;
}

/* -t: every step's command, one after another, for checking */
static int check(const shell *sh)
{
	const step *s = sh->steps;
	int i, bad = 0, n = 0;
	for (i = 0; s[i].title; i++) {
		int rc;
		if (!s[i].cmd) continue;
		n++;
		printf("== %s\n", s[i].cmd);
		rc = run_cmd(sh, s[i].cmd);
		enter(s[i].enter);
		if (rc != 0) { printf("tutorial: \"%s\" exited with %d\n", s[i].cmd, rc); bad++; }
	}
	if (bad) printf("tutorial: %s: %d of %d steps failed\n", sh->name, bad, n);
	else printf("tutorial: %s: all %d steps ran\n", sh->name, n);
	return bad;
}

static void usage(void)
{
	fprintf(stderr, "usage: tutorial [-k] [msh|ash|vsh|cpm|dos] [step]\n"
	                "       tutorial -t [msh|ash|vsh|cpm|dos]   (check every step's command)\n");
	exit(2);
}

int main(int argc, char **argv)
{
	const shell *sh = 0;
	const char *me, *pers = getenv("MSH_PERSONALITY");
	int i, test = 0, from = 1, rc;

	for (i = 1; i < argc; i++) {
		const shell *k;
		if (!strcmp(argv[i], "-t")) { test = 1; continue; }
		if (!strcmp(argv[i], "-k")) { keep = 1; continue; }
		if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) usage();
		if (isdigit((unsigned char)argv[i][0])) { from = atoi(argv[i]); continue; }
		for (k = shells; k->name; k++) if (!strcasecmp(argv[i], k->name)) sh = k;
		if (!sh) usage();
	}
	if (!sh) {
		const char *nm = !pers ? "msh" : !strcasecmp(pers, "meagre") ? "ash" : !strcasecmp(pers, "vms") ? "vsh" :
		                 !strcasecmp(pers, "cpm") ? "cpm" : !strcasecmp(pers, "dos") ? "dos" : "msh";
		for (sh = shells; strcmp(sh->name, nm); sh++) ;
	}
	me = strchr(argv[0], '/') || strchr(argv[0], '\\') || strchr(argv[0], ':') ? argv[0] : find_exe(argv[0]);
	if (me) {
		size_t n;
		snprintf(self_dir, sizeof self_dir, "%s", me);
		*(char *)base_name(self_dir) = 0;
		if ((n = strlen(self_dir)) > 1) self_dir[n - 1] = 0;
	}
	if (!(shell_path = locate(sh->prog))) {
		fprintf(stderr, "tutorial: can't find %s (it lives next to MSHELL's BIN folder)\n", sh->prog);
		return 1;
	}
	{
		static char sp[600];
		snprintf(sp, sizeof sp, "%s", shell_path);
		shell_path = sp;
	}
	setenv("PAGER", "", 1);            /* help pages straight to the screen */
	if (make_practice(sh) < 0) return 1;
	signal(SIGINT, on_int);
	rc = test ? check(sh) : lesson(sh, from);
	cleanup();
	if (!test) {
		if (keep) printf("\nThe practice folder is kept: %s\n", root);
		else printf("\nThe practice folder has been removed; nothing else was touched.\n");
	}
	return test ? rc : 0;
}
