/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * selftest - run every MSHELL command once to check that it starts and
 *            does its basic job
 *   selftest [-kv] [-l logfile] [name...]
 *
 * The tests run in a scratch folder (STEST.TMP in $TMPDIR, $TMP, $TEMP
 * or the current folder) with a few small files.  Each command's output
 * goes to a file and is checked for its exit code and an expected piece
 * of text.  With names, only the tests of those commands run.
 *
 * Every step is written to the log (SELFTEST.LOG in the current folder)
 * and the log is closed again straight away, so after a crash or a hang
 * its last "RUN" line names the command that did it.
 *
 *   -d  only log how this program sees its standard handles (diagnosis)
 *   -p  only time the library calls the commands rely on (profile)
 *   -k  keep the scratch folder
 *   -v  show the output of every test, not only of failures
 *   -l  log to this file instead ("-l -" for no log)
 *
 * Exit status: the number of failed tests (0 = all passed).
 */
#include "common.h"
#include <fcntl.h>
#include <sys/wait.h>
#include "tosproc.h"

#define ANY   (-1)          /* any exit code: it only has to start */

typedef struct {
	const char *cmd;        /* command line ("quotes" group words) */
	const char *in;         /* standard input file, 0 = empty */
	int         rc;         /* expected exit code, or ANY */
	const char *want;       /* text the output must contain, or 0 */
	const char *made;       /* file that must exist afterwards, or 0 */
	const char *gone;       /* file that must not exist afterwards, or 0 */
	const char *out;        /* standard output goes here instead, or 0 */
} test;

static const test tests[] = {
	/* cmd                               in          rc   want            made          gone    out */
	{ "echo hello world",                0,          0,   "hello world",  0,            0,      0 },
	{ "date",                            0,          0,   " 20",          0,            0,      0 },
	{ "date +[%Y-%m-%d]",                0,          0,   "[20",          0,            0,      0 },
	{ "date +%H:%M:%S%%",                0,          0,   "%",            0,            0,      0 },
	{ "date 1399",                       0,          2,   0,              0,            0,      0 },
	{ "pwd",                             0,          0,   "STEST",        0,            0,      0 },
	{ "ls",                              0,          0,   "fruit.txt",    0,            0,      0 },
	{ "ls -l",                           0,          0,   "fruit.txt",    0,            0,      0 },
	{ "ls -al d",                        0,          0,   "x.txt",        0,            0,      0 },
	{ "cat fruit.txt",                   0,          0,   "banana",       0,            0,      0 },
	{ "cat",                             "fruit.txt",0,   "cherry",       0,            0,      0 },
	{ "less fruit.txt",                  0,          0,   "banana",       0,            0,      0 },
	{ "grep apple fruit.txt",            0,          0,   "apple",        0,            0,      0 },
	{ "grep -c apple fruit.txt",         0,          0,   "2",            0,            0,      0 },
	{ "grep -q kiwi fruit.txt",          0,          1,   0,              0,            0,      0 },
	{ "sort fruit.txt",                  0,          0,   "apple\napple\nbanana\ncherry", 0, 0, 0 },
	{ "sort -r fruit.txt",               0,          0,   "cherry\nbanana", 0,          0,      0 },
	{ "uniq sorted.txt",                 0,          0,   "apple\nbanana\n", 0,         0,      0 },
	{ "uniq -c sorted.txt",              0,          0,   "2 apple",      0,            0,      0 },
	{ "wc -l fruit.txt",                 0,          0,   "4 fruit.txt",  0,            0,      0 },
	{ "tail -n 2 fruit.txt",             0,          0,   "cherry\napple\n", 0,         0,      0 },
	{ "tail -c 6 fruit.txt",             0,          0,   "pple",        0,            0,      0 },
	{ "inverse toggle",                  0,          ANY, 0,              0,            0,      0 },
	{ "tail +3 fruit.txt",               0,          0,   "cherry\napple\n", 0,         0,      0 },
	{ "cut -d , -f 2 nums.csv",          0,          0,   "one\ntwo",     0,            0,      0 },
	{ "mkdir newdir",                    0,          0,   0,              "newdir",     0,      0 },
	{ "cp fruit.txt copy.txt",           0,          0,   0,              "copy.txt",   0,      0 },
	{ "mv copy.txt moved.txt",           0,          0,   0,              "moved.txt",  "copy.txt", 0 },
	{ "chmod 644 moved.txt",             0,          0,   0,              0,            0,      0 },
	{ "rm moved.txt",                    0,          0,   0,              0,            "moved.txt", 0 },
	{ "find . -name x.txt",              0,          0,   "x.txt",        0,            0,      0 },
	{ "du -s .",                         0,          0,   0,              0,            0,      0 },
	{ "df",                              0,          ANY, 0,              0,            0,      0 },
	{ "xargs echo",                      "fruit.txt",0,   "banana apple", 0,            0,      0 },
	{ "cd d ls",                         0,          0,   "x.txt",        0,            0,      0 },
	{ "time echo timed",                 0,          0,   "timed",        0,            0,      0 },
	{ "sleep 0.2",                       0,          0,   0,              0,            0,      0 },
	{ "sleep x",                         0,          1,   "not a time",   0,            0,      0 },
	{ "head -n 2 fruit.txt", 0, 0, "banana\napple", 0, 0, 0 },
	{ "head -c 3 fruit.txt", 0, 0, "ban", 0, 0, 0 },
	{ "touch new.txt", 0, 0, 0, "new.txt", 0, 0 },
	{ "tee copy2.txt", "fruit.txt", 0, "cherry", "copy2.txt", 0, 0 },
	{ "cmp fruit.txt copy2.txt", 0, 0, 0, 0, 0, 0 },
	{ "cmp fruit.txt nums.csv", 0, 1, "differ", 0, 0, 0 },
	{ "diff fruit.txt copy2.txt", 0, 0, 0, 0, 0, 0 },
	{ "diff fruit.txt sorted.txt", 0, 1, "< banana", 0, 0, 0 },
	{ "rm new.txt copy2.txt", 0, 0, 0, 0, 0, 0 },
	{ "mkdir gone", 0, 0, 0, "gone", 0, 0 },
	{ "rmdir gone", 0, 0, 0, 0, "gone", 0 },
	{ "tr a-z A-Z", "fruit.txt", 0, "BANANA", 0, 0, 0 },
	{ "sed s/an/AN/g fruit.txt", 0, 0, "bANANa", 0, 0, 0 },
	{ "sed -n 2p fruit.txt", 0, 0, "apple", 0, 0, 0 },
	{ "hexdump -n 4 fruit.txt", 0, 0, "62 61 6e 61", 0, 0, 0 },
	{ "basename /a/b.txt .txt", 0, 0, "b\n", 0, 0, 0 },
	{ "dirname /a/b.txt", 0, 0, "/a", 0, 0, 0 },
	{ "seq 3", 0, 0, "1\n2\n3", 0, 0, 0 },
	{ "nice -n 5 echo kind", 0, 0, "kind", 0, 0, 0 },
	{ "free", 0, 0, "ST RAM", 0, 0, 0 },
	{ "uname -a", 0, 0, 0, 0, 0, 0 },
	{ "man ls",                          0,          0,   "ls",           0,            0,      0 },
	{ "vi",                              0,          1,   "terminal",     0,            0,      0 },
	{ "gzip -c fruit.txt",               0,          0,   0,              "fruit.gz",   0,      "fruit.gz" },
	{ "gzip -t fruit.gz",                0,          0,   0,              0,            0,      0 },
	{ "zcat fruit.gz",                   0,          0,   "banana",       0,            0,      0 },
	{ "gunzip -c fruit.gz",              0,          0,   "cherry",       0,            0,      0 },
	{ "tar -cf t.tar fruit.txt d",       0,          0,   0,              "t.tar",      0,      0 },
	{ "tar -tf t.tar",                   0,          0,   "fruit.txt",    0,            0,      0 },
	{ "tar -xf t.tar -C newdir",         0,          0,   0,              "newdir/d/x.txt", 0,  0 },
	{ "zip -q z.zip fruit.txt nums.csv", 0,          0,   0,              "z.zip",      0,      0 },
	{ "unzip -l z.zip",                  0,          0,   "nums.csv",     0,            0,      0 },
	{ "unzip -t z.zip",                  0,          0,   0,              0,            0,      0 },
	{ "ps",                              0,          0,   "PID",          0,            0,      0 },
#ifdef HOST_KERNEL
	{ "ps -m",                           0,          0,   "COMMAND",      0,            0,      0 },
#endif /* HOST_KERNEL */
	{ "ps -T",                           0,          0,   "TID",          0,            0,      0 },
	{ "pstree -p",                       0,          0,   "SELFTEST",     0,            0,      0 },
	{ "top -b -n 1",                     0,          0,   0,              0,            0,      0 },
	{ "uptime",                          0,          0,   0,              0,            0,      0 },
	{ "w",                               0,          0,   0,              0,            0,      0 },
	{ "lsof -c selftest",                0,          ANY, 0,              0,            0,      0 },   /* only SpriNT 1.1 tells */
	{ "killall -l",                      0,          0,   "SIGTERM",      0,            0,      0 },
	{ "renice 5 selftest",               0,          0,   "nice 5",       0,            0,      0 },
	{ "renice 0 selftest",               0,          0,   "nice 0",       0,            0,      0 },
	{ "snice low echo kind",             0,          0,   "kind",         0,            0,      0 },
	{ "srenice display selftest",        0,          0,   "Display",      0,            0,      0 },
	{ "srenice normal selftest",         0,          0,   "was Display",  0,            0,      0 },
	/* the shells themselves: builtins, an external command, a pipeline */
	{ "msh -c \"echo one\"",             0,          0,   "one",          0,            0,      0 },
	{ "msh -c \"ls d\"",                 0,          0,   "x.txt",        0,            0,      0 },
	{ "msh -c \"cat fruit.txt | sort | uniq\"", 0,   0,   "apple\nbanana", 0,           0,      0 },
	{ "msh -c \"false || echo two\"",    0,          0,   "two",          0,            0,      0 },
	{ "msh -c \"echo x > m.txt\"",       0,          0,   0,              "m.txt",      0,      0 },
	/* %W: this folder as MiNTLib programs name it (/c/... with a U: drive):
	 * a shell that changed folder there must leave its programs where
	 * they can find /c (they read it as U:\c) */
	{ "msh -c \"cd %W && ls %W/d\"",     0,          0,   "x.txt",        0,            0,      0 },
	{ "msh -c \"cd %W/d && cat %W/fruit.txt\"", 0,   0,   "banana",       0,            0,      0 },
	{ "msh -c \"cd %W && pwd\"",         0,          0,   "STEST",        0,            0,      0 },
	/* scripts: no #! line, a broken one, and #!/bin/msh, all run by msh */
	{ "msh -c \"./NOBANG.SH one\"",      0,          0,   "nobang one",   0,            0,      0 },
	{ "msh -c \"./BADBANG.SH two\"",     0,          0,   "badbang two",  0,            0,      0 },
	{ "msh -c \"./BANG.SH three\"",      0,          0,   "bang three",   0,            0,      0 },
	{ "ash -c \"Echo three\"",           0,          0,   "three",        0,            0,      0 },
	{ "ash -c \"List d\"",               0,          0,   "x.txt",        0,            0,      0 },
	{ "ash -c \"Version\"",              0,          ANY, 0,              0,            0,      0 },
	{ "ash -c \"UNIX:echo unixecho\"",   0,          0,   "unixecho",     0,            0,      0 },
	/* ASH: the Unix commands only through UNIX:, and the archive commands */
	{ "ash -c \"ls\"",                    0,          ANY, "Unknown command", 0,        0,      0 },
	{ "ash -c \"Assign DIRS\"",           0,          0,   "UNIX",         0,            0,      0 },
	{ "ash -c \"Zip z2.zip fruit.txt QUIET\"", 0,      0,   0,              "z2.zip",     0,      0 },
	{ "ash -c \"UnZip z2.zip LIST\"",     0,          0,   "fruit.txt",    0,            0,      0 },
	{ "ash -c \"UnZip z2.zip TEST\"",     0,          0,   "OK",           0,            0,      0 },
	{ "ash -c \"GZip fruit.txt TO af.gz KEEP\"", 0,    0,   0,              "af.gz",      0,      0 },
	{ "ash -c \"GUnZip af.gz TO af.txt\"", 0,         0,   0,              "af.txt",     0,      0 },
	{ "ash -c \"Type af.txt\"",           0,          0,   "cherry",       0,            0,      0 },
	{ "ash -c \"Tar t2.tar fruit.txt CREATE QUIET\"", 0, 0, 0,              "t2.tar",     0,      0 },
	{ "ash -c \"Tar t2.tar LIST\"",       0,          0,   "fruit.txt",    0,            0,      0 },
	{ "ash -c \"Tar t2.tar EXTRACT TO d QUIET\"", 0,   0,   0,              "d/fruit.txt", 0,     0 },
	{ "ash -c \"Help\"",                  0,          0,   "UNIX:",        0,            0,      0 },
	/* ASH: the commands in SYS:C (programs of their own) */
	{ "ash -c \"Which List\"",            0,          0,   "LIST.TTP",     0,            0,      0 },
	{ "ash -c \"List #?.txt\"",           0,          0,   "fruit.txt",    0,            0,      0 },
	{ "ash -c \"List NOHEAD QUICK\"",     0,          0,   "nums.csv",     0,            0,      0 },
	{ "ash -c \"Dir\"",                   0,          0,   "fruit.txt",    0,            0,      0 },
	{ "ash -c \"Copy fruit.txt TO ac.txt\"", 0,       0,   0,              "ac.txt",     0,      0 },
	{ "ash -c \"Type ac.txt NUMBER\"",    0,          0,   "banana",       0,            0,      0 },
	{ "ash -c \"Rename ac.txt TO ar.txt\"", 0,        0,   0,              "ar.txt",     "ac.txt", 0 },
	{ "ash -c \"Search ar.txt cherry\"",  0,          0,   "cherry",       0,            0,      0 },
	{ "ash -c \"Sort FROM fruit.txt TO as.txt\"", 0,  0,   0,              "as.txt",     0,      0 },
	{ "ash -c \"Type as.txt\"",           0,          0,   "apple\napple\nbanana", 0,     0,      0 },
	{ "ash -c \"CountLines fruit.txt\"",  0,          0,   "4",            0,            0,      0 },
	{ "ash -c \"FileSize fruit.txt\"",    0,          0,   "26",           0,            0,      0 },
	{ "ash -c \"Join fruit.txt sorted.txt AS aj.txt\"", 0, 0, 0,            "aj.txt",     0,      0 },
	{ "ash -c \"MD5Sum fruit.txt\"",      0,          0,   "fruit.txt",    0,            0,      0 },
	{ "ash -c \"FileNote ar.txt kept\"",  0,          0,   0,              0,            0,      0 },
	{ "ash -c \"Protect ar.txt +r\"",     0,          0,   0,              0,            0,      0 },
	{ "ash -c \"SetDate ar.txt\"",        0,          0,   0,              0,            0,      0 },
	{ "ash -c \"MakeDir am/sub ALL\"",    0,          0,   0,              "am/sub",     0,      0 },
	{ "ash -c \"Move ar.txt TO am\"",     0,          0,   0,              "am/ar.txt",  "ar.txt", 0 },
	{ "ash -c \"Delete am ALL QUIET\"",   0,          0,   0,              0,            "am",   0 },
	{ "ash -c \"Delete nosuch.txt\"",     0,          ANY, "not found",    0,            0,      0 },
	{ "ash -c \"Date\"",                  0,          0,   "-",            0,            0,      0 },
	{ "ash -c \"Avail\"",                 0,          0,   "total",        0,            0,      0 },
	{ "ash -c \"Info\"",                  0,          0,   "Mounted",      0,            0,      0 },
	{ "ash -c \"CPU\"",                   0,          0,   "System",       0,            0,      0 },
	{ "ash -c \"Echo hello | Tee at.txt\"", 0,        0,   "hello",        "at.txt",     0,      0 },
	{ "ash -c \"Resident\"",              0,          0,   "NAME",         0,            0,      0 },
	/* VSH, the DCL shell */
	{ "vsh -c \"SHOW DEFAULT\"",          0,          0,   "STEST",        0,            0,      0 },
	{ "vsh -c \"SHOW TIME\"",             0,          0,   "-",            0,            0,      0 },
	{ "vsh -c \"DIRECTORY\"",             0,          0,   "Total of",     0,            0,      0 },
	{ "vsh -c \"DIR/SIZE/DATE FRUIT.TXT\"", 0,        0,   "Total of 1 file, 1 block", 0, 0,    0 },
	{ "vsh -c \"DIRECTORY [.D]\"",        0,          0,   "X.TXT;1",      0,            0,      0 },
	{ "vsh -c \"DIRECTORY/FULL FRUIT.TXT\"", 0,       0,   "File protection", 0,         0,      0 },
	{ "vsh -c \"DIRECTORY NOSUCH.TXT\"",  0,          ANY, "NOFILES",      0,            0,      0 },
	{ "vsh -c \"TYPE FRUIT.TXT\"",        0,          0,   "banana",       0,            0,      0 },
	{ "vsh -c \"TYPE NOSUCH.TXT\"",       0,          ANY, "-RMS-E-FNF",   0,            0,      0 },
	{ "vsh -c \"FOO\"",                   0,          ANY, "IVVERB",       0,            0,      0 },
	{ "vsh -c \"DIR/NOSUCHQUAL\"",        0,          ANY, "IVQUAL",       0,            0,      0 },
	{ "vsh -c \"WRITE SYS$OUTPUT 6*7\"",  0,          0,   "42",           0,            0,      0 },
	{ "vsh -c \"WRITE SYS$OUTPUT F$LENGTH(F$TIME())\"", 0, 0, "23",         0,            0,      0 },
	{ "vsh -c \"COPY FRUIT.TXT VCOPY.TXT\"", 0,       0,   0,              "VCOPY.TXT",  0,      0 },
	{ "vsh -c \"COPY FRUIT.TXT,SORTED.TXT VJOIN.TXT\"", 0, 0, 0,            "VJOIN.TXT",  0,      0 },
	{ "vsh -c \"SEARCH VJOIN.TXT CHERRY\"", 0,        0,   "cherry",       0,            0,      0 },
	{ "vsh -c \"SEARCH FRUIT.TXT KIWI\"", 0,          ANY, "NOMATCHES",    0,            0,      0 },
	{ "vsh -c \"DIFFERENCES FRUIT.TXT SORTED.TXT\"", 0, ANY, "difference sections", 0,   0,      0 },
	{ "vsh -c \"DIFFERENCES FRUIT.TXT VCOPY.TXT\"", 0, 0,  "NODIFF",       0,            0,      0 },
	{ "vsh -c \"RENAME VCOPY.TXT VREN.TXT\"", 0,      0,   0,              "VREN.TXT",   "VCOPY.TXT", 0 },
	{ "vsh -c \"DELETE VREN.TXT\"",       0,          ANY, "DELVER",       "VREN.TXT",   0,      0 },
	{ "vsh -c \"DELETE/LOG VREN.TXT;*\"", 0,          0,   "FILDELETED",   0,            "VREN.TXT", 0 },
	{ "vsh -c \"CREATE/DIRECTORY [.VDIR]\"", 0,       0,   0,              "VDIR",       0,      0 },
	{ "vsh -c \"SET DEFAULT [.VDIR]\"",   0,          0,   0,              0,            0,      0 },
	{ "vsh -c \"DELETE VDIR.DIR;1\"",     0,          0,   0,              0,            "VDIR", 0 },
	{ "vsh -c \"SHOW LOGICAL UNIX\"",     0,          0,   "LNM$SYSTEM_TABLE", 0,        0,      0 },
	{ "vsh -c \"SHOW SYMBOL $STATUS\"",   0,          0,   "%X",           0,            0,      0 },
	{ "vsh -c \"SHOW SYSTEM\"",           0,          0,   "Pid",          0,            0,      0 },
	{ "vsh -c \"SHOW MEMORY\"",           0,          0,   "Physical Memory", 0,         0,      0 },
#ifdef HOST_KERNEL
	{ "vsh -c \"SHOW CPU\"",              0,          0,   "Active CPUs",  0,            0,      0 },
	{ "vsh -c \"SHOW PROCESS/ALL\"",      0,          0,   "Accounting",   0,            0,      0 },
	{ "vsh -c \"SHOW STATUS\"",           0,          0,   "Elapsed CPU",  0,            0,      0 },
#endif /* HOST_KERNEL */
	{ "vsh -c \"SHOW DEVICES\"",          0,          0,   "Device",       0,            0,      0 },
	{ "vsh -c \"HELP COPY\"",             0,          0,   "Format",       0,            0,      0 },
	{ "vsh -c \"MCR ECHO MCROK\"",        0,          0,   "MCROK",        0,            0,      0 },
	{ "vsh -c \"PIPE TYPE FRUIT.TXT | SEARCH SYS$INPUT CHERRY\"", 0, 0, "cherry", 0,      0,      0 },
	{ "vsh -c \"DIRECTORY/OUTPUT=VDIR.LIS\"", 0,      0,   0,              "VDIR.LIS",   0,      0 },
	{ "vsh -c \"ZIP VZ.ZIP FRUIT.TXT\"",  0,          0,   0,              "VZ.ZIP",     0,      0 },
	{ "vsh -c \"UNZIP/LIST VZ.ZIP\"",     0,          0,   "1 file",       0,            0,      0 },
	{ "vsh -c \"GZIP FRUIT.TXT/OUTPUT=VF.GZ\"", 0,    0,   0,              "VF.GZ",      0,      0 },
	{ "vsh -c \"GUNZIP VF.GZ/OUTPUT=VF.TXT\"", 0,     0,   0,              "VF.TXT",     0,      0 },
	{ "vsh -c \"TAR/CREATE/QUIET VT.TAR FRUIT.TXT\"", 0, 0, 0,              "VT.TAR",     0,      0 },
	{ "vsh -c \"TAR VT.TAR\"",            0,          0,   "fruit",        0,            0,      0 },
	{ "vsh VTEST.COM YES",                  0,          0,   "LOOP 3\nBLOCK YES\nGOSUB OK\nREAD first data line\nLEX 3B\nCONT JOINED", 0, 0, 0 },
	{ "vsh -c \"@VTEST\"",                0,          0,   "BLOCK NO",     0,            0,      0 },
	{ "vsh -c \"@VLNM\"",                 0,          0,   "X.TXT;1",      0,            0,      0 },
	{ "vsh -c \"@VLNM\"",                 0,          0,   "SEV 3",        0,            0,      0 },
	{ "vsh -c \"HELP\"",                  0,          0,   "DIRECTORY",    0,            0,      0 },
	{ "vsh -c \"HELP LOGICALS\"",         0,          0,   "SYS$LOGIN",    0,            0,      0 },
	{ "vsh VERR.COM",                       0,          ANY, "CAUGHT",       0,            0,      0 },

	/* CPM, the CP/M shell: A: is the scratch folder, B: its folder d */
	{ "cpm -c \"DIR\"",                   0,          0,   "FRUIT    TXT", 0,            0,      0 },
	{ "cpm -c \"DIR [FULL]\"",            0,          0,   "Files Found",  0,            0,      0 },
	{ "cpm -c \"DIR B:\"",                0,          0,   "X        TXT", 0,            0,      0 },
	{ "cpm -c \"TYPE FRUIT.TXT\"",        0,          0,   "banana",       0,            0,      0 },
	{ "cpm -c \"TYPE NOSUCH.TXT\"",       0,          ANY, "No File",      0,            0,      0 },
	{ "cpm -c \"PIP CPIP.TXT=FRUIT.TXT[V]\"", 0,      0,   0,              "CPIP.TXT",   0,      0 },
	{ "cpm -c \"PIP CJOIN.TXT=FRUIT.TXT,B:X.TXT\"", 0, 0,  0,              "CJOIN.TXT",  0,      0 },
	{ "cpm -c \"TYPE CJOIN.TXT\"",        0,          0,   "apple\nin d", 0,            0,      0 },
	{ "cpm -c \"REN CREN.TXT=CPIP.TXT\"", 0,          0,   0,              "CREN.TXT",   "CPIP.TXT", 0 },
	{ "cpm -c \"STAT CREN.TXT\"",         0,          0,   "Recs",         0,            0,      0 },
	{ "cpm -c \"ERA CREN.TXT\"",          0,          0,   0,              0,            "CREN.TXT", 0 },
	{ "cpm -c \"STAT\"",                  0,          0,   "Space:",       0,            0,      0 },
	{ "cpm -c \"USER 3!DIR\"",            0,          0,   "No File",      0,            0,      0 },
	{ "cpm -c \"DUMP SORTED.TXT\"",       0,          0,   "0000: 61 70",  0,            0,      0 },
	{ "cpm -c \"FOO\"",                   0,          ANY, "FOO?",         0,            0,      0 },
	{ "cpm -c \"SUBMIT CTEST FRUIT\"",    0,          0,   "banana",       0,            0,      0 },
	{ "cpm -c \"CTEST SORTED\"",          0,          0,   "A>TYPE SORTED.TXT", 0,       0,      0 },
	{ "cpm -c \"HELP PIP\"",              0,          0,   "Copies",       0,            0,      0 },
	{ "cpm -c \"HELP\"",                  0,          0,   "SUBMIT",       0,            0,      0 },
	{ "cpm -c \"SHOW\"",                  0,          0,   "A:",           0,            0,      0 },
	{ "cpm -c \"SHOW [USERS]\"",          0,          0,   "Active User",  0,            0,      0 },
	{ "cpm -c \"STAT DSK:\"",             0,          0,   "Drive Characteristics", 0,   0,      0 },
	{ "cpm -c \"STAT USR:\"",             0,          0,   "Active User",  0,            0,      0 },
	{ "cpm -c \"STAT B:=R/O!PIP B:RO.TXT=FRUIT.TXT\"", 0, ANY, "R/O",       0,            "d/RO.TXT", 0 },
	{ "cpm -c \"USER 2!PIP A:U2.TXT=A:FRUIT.TXT[G0]!DIR\"", 0, 0, "U2       TXT", 0,         0,      0 },

	/* DOS, the DOS shell */
	{ "dos -c \"DIR\"",                   0,          0,   "file(s)",      0,            0,      0 },
	{ "dos -c \"DIR /W /S\"",             0,          0,   "Total files",  0,            0,      0 },
	{ "dos -c \"TYPE FRUIT.TXT\"",        0,          0,   "banana",       0,            0,      0 },
	{ "dos -c \"TYPE NOSUCH.TXT\"",       0,          ANY, "File not found", 0,          0,      0 },
	{ "dos -c \"COPY FRUIT.TXT DCOPY.TXT\"", 0,       0,   "1 file(s) copied", "DCOPY.TXT", 0,   0 },
	{ "dos -c \"REN DCOPY.TXT DREN.TXT\"", 0,         0,   0,              "DREN.TXT",   "DCOPY.TXT", 0 },
	{ "dos -c \"DEL DREN.TXT\"",          0,          0,   0,              0,            "DREN.TXT", 0 },
	{ "dos -c \"FIND /C apple FRUIT.TXT\"", 0,      0,   "FRUIT.TXT: ",  0,            0,      0 },
	{ "dos -c \"TYPE FRUIT.TXT | SORT\"", 0,          0,   "apple",        0,            0,      0 },
	{ "dos -c \"ECHO redirected > DECHO.TXT\"", 0,    0,   0,              "DECHO.TXT",  0,      0 },
	{ "dos -c \"TYPE DECHO.TXT\"",        0,          0,   "redirected",   0,            0,      0 },
	{ "dos -c \"FOO\"",                   0,          ANY, "Bad command",  0,            0,      0 },
	{ "dos -c \"DTEST yes\"",             0,          0,   "item two",     0,            0,      0 },
	{ "dos -c \"DTEST no\"",              0,          0,   "said no",      0,            0,      0 },
	{ "dos -c \"TREE\"",                  0,          0,   "Directory PATH", 0,          0,      0 },
	{ "dos -c \"HELP COPY\"",             0,          0,   "Copies",       0,            0,      0 },
	{ "dos -c \"HELP\"",                  0,          0,   "XCOPY",        0,            0,      0 },
	{ "dos -c \"MD DX\"",                 0,          0,   0,              "DX",         0,      0 },
	{ "dos -c \"MD DSRC\"",               0,          0,   0,              "DSRC",       0,      0 },
	{ "dos -c \"ECHO in dsrc > DSRC\\X.TXT\"", 0,     0,   0,              "DSRC/X.TXT", 0,      0 },
	{ "dos -c \"XCOPY DSRC DX /S /Q\"",   0,          0,   0,              "DX/X.TXT",   0,      0 },
	{ "dos -c \"MOVE DX\\X.TXT DMOVED.TXT\"", 0,      0,   0,              "DMOVED.TXT", "DX/X.TXT", 0 },
	{ "dos -c \"ATTRIB +R DMOVED.TXT\"",  0,          0,   0,              0,            0,      0 },
	{ "dos -c \"ATTRIB DMOVED.TXT\"",     0,          0,   "R",            0,            0,      0 },
	{ "dos -c \"ATTRIB -R DMOVED.TXT\"",  0,          0,   0,              0,            0,      0 },
	{ "dos -c \"MEM\"",                   0,          0,   "free",         0,            0,      0 },
	{ "dos -c \"VOL\"",                   0,          ANY, "Volume",       0,            0,      0 },
	{ "dos -c \"MORE DECHO.TXT\"",        0,          0,   "redirected",   0,            0,      0 },
	{ "dos -c \"DELTREE /Y DX\"",         0,          0,   0,              0,            "DX",   0 },
	{ "dos -c \"DELTREE /Y DSRC\"",       0,          0,   0,              0,            "DSRC", 0 },
	{ "dos -c \"ERASE DMOVED.TXT\"",      0,          0,   0,              0,            "DMOVED.TXT", 0 },
	{ "dos -c \"DIR NOSUCH.TXT\"",        0,          ANY, "File not found", 0,          0,      0 },

	/* the tutorials: every step's command, in their own practice folder */
	{ "tutorial -t msh",                 0,          0,   "all",          0,            0,      0 },
	{ "tutorial -t ash",                 0,          0,   "all",          0,            0,      0 },
	{ "tutorial -t vsh",                 0,          0,   "all",          0,            0,      0 },
	{ "tutorial -t cpm",                 0,          0,   "all",          0,            0,      0 },
	{ "tutorial -t dos",                 0,          0,   "all",          0,            0,      0 },
};
#define NTESTS ((int)(sizeof tests / sizeof tests[0]))

static int f_keep, f_verbose, f_nolog, f_diag, f_prof, f_perf;
static char logpath[512], self_dir[512], prog_buf[600];

/* one line in the log, closed again at once so it survives a crash */
static void logf_(const char *fmt, const char *a, const char *b)
{
	FILE *f;
	if (!logpath[0]) return;
	if (!(f = fopen(logpath, "a"))) return;
	fprintf(f, fmt, a ? a : "", b ? b : "");
	fclose(f);
}

static void write_file(const char *name, const char *text)
{
	/* exactly these bytes: in text mode MiNTLib (with no 'b' in UNIXMODE)
	 * wrote CR LF, and FileSize found 30 bytes, not 26 */
	FILE *f = fopen(name, "wb");
	if (f) { fputs(text, f); fclose(f); }
}

static int exists(const char *p)
{
	struct stat st;
	return stat(p, &st) == 0;
}

/* does text contain want, ignoring case (TOS file names vary)? */
static int contains(const char *text, const char *want)
{
	size_t n = strlen(want);
	for (; *text; text++) if (!strncasecmp(text, want, n)) return 1;
	return 0;
}

/* split a command line into words; "..." groups (no other quoting) */
static char wdir[600];                  /* the work folder as getcwd names it (%W) */

static int split(const char *line, char *buf, char **av, int max)
{
	int n = 0;
	strcpy(buf, line);
	while (*buf && n < max - 1) {
		while (*buf == ' ') buf++;
		if (!*buf) break;
		if (*buf == '"') {
			av[n++] = ++buf;
			while (*buf && *buf != '"') buf++;
		} else {
			av[n++] = buf;
			while (*buf && *buf != ' ') buf++;
		}
		if (*buf) *buf++ = 0;
	}
	av[n] = 0;
	return n;
}

/* the program for a command: next to us, in our parent folder (the
 * shells), then on $PATH */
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
			if (exists(prog_buf)) return prog_buf;
		}
		/* the parent folder */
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

/* run argv with stdin from in and stdout+stderr to out; the status in
 * wait() form, or -1 if it couldn't be started */
static int run(const char *prog, char **av, const char *in, const char *out)
{
	int s0, s1, s2, fi, fo, st;
	fflush(stdout); fflush(stderr);
	fi = open(in, O_RDONLY);
	fo = open(out, O_WRONLY | O_CREAT | O_TRUNC, 0666);
	if (fi < 0 || fo < 0) {
		if (fi >= 0) close(fi);
		if (fo >= 0) close(fo);
		return -1;
	}
	s0 = dup(0); s1 = dup(1); s2 = dup(2);
	dup2(fi, 0); dup2(fo, 1); dup2(fo, 2);
	close(fi); close(fo);
	st = tp_run_wait(prog, av);
	dup2(s0, 0); dup2(s1, 1); dup2(s2, 2);
	close(s0); close(s1); close(s2);
	return st;
}

static char *slurp(const char *name)
{
	FILE *f = fopen(name, "rb");
	long n = 0, cap = 1024;
	char *b = malloc(cap + 1);
	int c;
	if (!b) return 0;
	if (f) {
		while ((c = getc(f)) != EOF) {
			if (c == '\r') continue;           /* TOS line ends */
			if (n == cap) { char *nb = realloc(b, cap * 2 + 1); if (!nb) break; b = nb; cap *= 2; }
			b[n++] = (char)c;
		}
		fclose(f);
	}
	b[n] = 0;
	return b;
}

/* show the first lines of a test's output, indented */
static void show(const char *text, int lines)
{
	const char *p = text;
	while (*p && lines-- > 0) {
		const char *e = strchr(p, '\n');
		int l = e ? (int)(e - p) : (int)strlen(p);
		printf("        | %.*s\n", l > 70 ? 70 : l, p);
		if (!e) break;
		p = e + 1;
	}
}

static int wanted(const test *t, int argc, char **argv, int first)
{
	char w[32];
	int i, l;
	if (first >= argc) return 1;
	for (l = 0; t->cmd[l] && t->cmd[l] != ' ' && l < 31; l++) w[l] = t->cmd[l];
	w[l] = 0;
	for (i = first; i < argc; i++) {
		if (!strcasecmp(argv[i], "all") || !strcasecmp(argv[i], w)) return 1;
		/* a shell's name picks its tutorial check too ("tutorial -t dos") */
		if (!strncmp(t->cmd, "tutorial -t ", 12) && !strcasecmp(argv[i], t->cmd + 12)) return 1;
	}
	return 0;
}

/* ------------------------------------------------------------------ */
/* -d: how this program sees its standard handles (for chasing lost    */
/* output under MagiC); everything goes to the log                     */
/* ------------------------------------------------------------------ */
#ifdef __MINT__
#include <mint/basepage.h>
static long dg_hdl, dg_out[12];
static long dg_super(void)
{
	/* MagiC's structures: basepage p_procdata (0x60), PROCDATA magic
	 * 'Proc' and pr_handle at 662 (6 bytes each), FD fd_refcnt (4),
	 * fd_mode (6), fd_dev (8), fd_ddev (0x0c), fd_multi1 (0x30),
	 * fd_xdata (0x48); UPIPE owner (0), refcnt (4), pipe_len (8),
	 * pipe_waiting (10) */
	long bp = (long)_base, pd, fd, up;
	memset(dg_out, 0, sizeof dg_out);
	pd = *(long *)(bp + 0x60);
	dg_out[0] = pd;
	if (!pd || (pd & 1) || *(long *)pd != 0x50726F63L) return 0;
	fd = *(long *)(pd + 662 + dg_hdl * 6);
	dg_out[1] = fd;
	dg_out[2] = *(unsigned short *)(pd + 662 + dg_hdl * 6 + 4);   /* fh_flag */
	if (!fd || (fd & 1)) return 1;
	dg_out[3] = *(short *)(fd + 4);
	dg_out[4] = *(unsigned short *)(fd + 6);
	dg_out[5] = *(long *)(fd + 8);
	dg_out[6] = *(long *)(fd + 0x0c);
	dg_out[7] = *(long *)(fd + 0x30);
	up = *(long *)(fd + 0x48);
	dg_out[8] = up;
	if (up && !(up & 1) && up < 0x10000000L) {
		dg_out[9] = *(long *)up;
		dg_out[10] = *(short *)(up + 4);
		dg_out[11] = *(unsigned short *)(up + 8);
	}
	return 2;
}
#endif

static void diag(void)
{
	char line[300];
	int fd;
	sprintf(line, "diag: %s, pid %d, parent %d, basepage %lx\n", is_magic() ? "MagiC" : "MiNT",
	        (int)getpid(), (int)getppid(),
#ifdef __MINT__
	        (long)_base
#else
	        0L
#endif
	        );
	logf_("%s%s", line, 0);
	for (fd = 0; fd < 3; fd++) {
		struct stat st;
		int r = fstat(fd, &st);
		sprintf(line, "diag: fd %d: fstat %d mode %o ino %ld dev %ld, isatty %d\n", fd, r,
		        r == 0 ? (unsigned)st.st_mode : 0, r == 0 ? (long)st.st_ino : 0L,
		        r == 0 ? (long)st.st_dev : 0L, isatty(fd));
		logf_("%s%s", line, 0);
#ifdef __MINT__
		if (is_magic()) {
			long k;
			dg_hdl = fd;
			k = Supexec(dg_super);
			sprintf(line, "diag: fd %d: procdata %lx FD %lx fh_flag %lx | refcnt %ld mode %lx dev %lx ddev %lx multi1 %lx xdata %lx | upipe owner %lx refcnt %ld len %ld (%ld)\n",
			        fd, dg_out[0], dg_out[1], dg_out[2], dg_out[3], dg_out[4], dg_out[5], dg_out[6],
			        dg_out[7], dg_out[8], dg_out[9], dg_out[10], dg_out[11], k);
			logf_("%s%s", line, 0);
		}
#endif
	}
#ifdef __MINT__
	{
		long before = Foutstat(1), w, after, w2;
		static const char msg[] = "selftest -d: this line went to standard output by Fwrite\r\n";
		w = Fwrite(1, sizeof msg - 1, msg);
		after = Foutstat(1);
		w2 = Fwrite(2, 47, "selftest -d: and this one to the error output\r\n");
		sprintf(line, "diag: Foutstat(1) %ld, Fwrite(1) %ld, Foutstat(1) %ld, Fwrite(2) %ld\n",
		        before, w, after, w2);
		logf_("%s%s", line, 0);
		if (is_magic()) {
			dg_hdl = 1;
			Supexec(dg_super);
			sprintf(line, "diag: fd 1 after: upipe refcnt %ld len %ld\n", dg_out[10], dg_out[11]);
			logf_("%s%s", line, 0);
		}
	}
#endif
	{
		struct stat st;
		long w;
		int r, e;
		if (fstat(1, &st) == 0) {
			sprintf(line, "diag: fstat(1): st_blksize %ld st_blocks %ld st_size %ld\n",
			        (long)st.st_blksize, (long)st.st_blocks, (long)st.st_size);
			logf_("%s%s", line, 0);
		}
		errno = 0;
		w = write(1, "selftest -d: write() of 30 b\r\n", 30);
		sprintf(line, "diag: write(1, 30) = %ld errno %d\n", w, errno);
		logf_("%s%s", line, 0);
		errno = 0;
		r = printf("selftest -d: and this one by printf\n");
		e = errno;
		w = fflush(stdout);
		sprintf(line, "diag: printf = %d (errno %d), fflush = %ld, ferror %d, errno %d\n",
		        r, e, w, ferror(stdout), errno);
		logf_("%s%s", line, 0);
		clearerr(stdout);
		r = fputs("selftest -d: fputs + fflush\n", stdout);
		w = fflush(stdout);
		sprintf(line, "diag: fputs = %d, fflush = %ld, ferror %d, errno %d\n", r, w, ferror(stdout), errno);
		logf_("%s%s", line, 0);
	}
	logf_("diag: done\n%s%s", 0, 0);
}

/* -p: how long the library calls take that every command relies on */
#include <time.h>
#include <dirent.h>
#include <pwd.h>
#include <grp.h>
static long prof_ticks(void)                     /* 200 Hz */
{
	return (long)clock() * 200 / CLOCKS_PER_SEC;
}

#define PROF(label, n, expr) do { \
	long t0 = prof_ticks(), k_; \
	for (k_ = 0; k_ < (n); k_++) { expr; } \
	t0 = prof_ticks() - t0; \
	printf("%-28s %4ld calls %7ld ms  %6ld ms each\n", label, (long)(n), t0 * 5, t0 * 5 / (n)); \
	fflush(stdout); \
} while (0)

/* wall-clock milliseconds (the 200 Hz system timer on the Atari) */
#ifdef __MINT__
static long hz200_super(void) { return *(volatile long *)0x4ba; }
static long wall_ms(void) { return Supexec(hz200_super) * 5; }
#else
#include <sys/time.h>
static long wall_ms(void)
{
	struct timeval tv;
	gettimeofday(&tv, 0);
	return tv.tv_sec * 1000L + tv.tv_usec / 1000;
}
#endif

/* how long a program takes to start, run and end: n times, input from
 * NUL: (nothing to wait for at the keyboard), output thrown away;
 * gives the average in ms, or -1 when the program isn't there */
static long time_launch_v(const char *label, const char *name, char **args, int n)
{
	const char *p = locate(name);
	char prog[600], *av[8];
	long t0, best = -1, total = 0;
	int k, saved0, saved, saved2, nul, nin;
	if (!p) { printf("%-28s (not found)\n", label); return -1; }
	snprintf(prog, sizeof prog, "%s", p);
	av[0] = prog;
	for (k = 0; k < 6 && args && args[k]; k++) av[k + 1] = args[k];
	av[k + 1] = 0;
	fflush(stdout);
#ifdef __MINT__
	nul = open("u:/dev/null", O_WRONLY);
	nin = open("u:/dev/null", O_RDONLY);
#else
	nul = open("/dev/null", O_WRONLY);
	nin = open("/dev/null", O_RDONLY);
#endif
	saved0 = dup(0);
	saved = dup(1);
	saved2 = dup(2);
	for (k = 0; k < n; k++) {
		long t;
		if (nin >= 0) dup2(nin, 0);
		if (nul >= 0) { dup2(nul, 1); dup2(nul, 2); }
		t0 = wall_ms();
		tp_run_wait(prog, av);
		t = wall_ms() - t0;
		dup2(saved0, 0);
		dup2(saved, 1);
		dup2(saved2, 2);
		total += t;
		if (best < 0 || t < best) best = t;
	}
	close(saved0);
	close(saved);
	close(saved2);
	if (nul >= 0) close(nul);
	if (nin >= 0) close(nin);
	printf("%-28s %4d runs  %6ld ms each, best %ld ms\n", label, n, total / n, best);
	fflush(stdout);
	return total / n;
}

static void time_launch(const char *label, const char *name, char *a1, char *a2, int n)
{
	char *args[3];
	args[0] = a1; args[1] = a1 ? a2 : 0; args[2] = 0;
	time_launch_v(label, name, args, n);
}

/* -s: how long every command takes to start, each given something
 * harmless to do - a file that isn't there, an option that only prints
 * its usage, nothing to read - so that nothing is changed or deleted
 * and nothing waits for a key.  For finding the slow starters. */
static const char *const perf_cmds[] = {
	/* label (the command line run)       */
	"echo x",
	"pwd",
	"date",
	"cd .",
	"ls -d .",
	"cat",                          /* reads NUL: */
	"sort",
	"uniq",
	"wc",
	"cut -f 1",
	"tail",
	"grep x",
	"xargs -r",                     /* nothing read: runs nothing */
	"mkdir -p .",
	"cp NOSUCH.XYZ NOSUCH2.XYZ",
	"mv NOSUCH.XYZ NOSUCH2.XYZ",
	"rm NOSUCH.XYZ",
	"chmod 644 NOSUCH.XYZ",
	"find NOSUCH.XYZ",
	"du -s NOSUCH.XYZ",
	"df",
	"less NOSUCH.XYZ",
	"man NOSUCHPAGE",
	"vi",                           /* not a terminal: says so and stops */
	"inverse x",                    /* only its usage */
	"tutorial --help",
	"time echo x",                  /* two programs */
	"gzip -c",
	"gunzip -c",
	"zcat NOSUCH.XYZ",
	"tar tf NOSUCH.XYZ",
	"zip",                          /* only its usage */
	"unzip -l NOSUCH.XYZ",
	"ps",
	"top -b -n 1",
	"uptime",
	"w",
	"msh -c cd",
	"ash -c Version",
	"vsh -c \"SHOW TIME\"",
	"cpm -c DATE",
	"dos -c VER",
	0
};

static int perf_all(void)
{
	int i, n = 0;
	long sum = 0, worst = 0, base = -1;
	const char *slow = "";
	printf("selftest -s: how long each command takes to start (%s)\n", is_magic() ? "MagiC" : "MiNT");
	printf("(each given nothing to change: a missing file, its usage, empty input)\n\n");
	for (i = 0; perf_cmds[i]; i++) {
		char line[128], *av[8];
		int ac;
		long t;
		ac = split(perf_cmds[i], line, av, 8);
		if (ac < 1) continue;
		t = time_launch_v(perf_cmds[i], av[0], av + 1, 3);
		{
			char ms[24];
			sprintf(ms, "%ld", t);
			logf_("PERF %s: %s ms\n", perf_cmds[i], ms);
		}
		if (t < 0) continue;
		if (!strcmp(perf_cmds[i], "echo x")) base = t;
		sum += t; n++;
		if (t > worst) { worst = t; slow = perf_cmds[i]; }
	}
	printf("\n%d commands, %ld ms on average", n, n ? sum / n : 0L);
	if (base > 0) printf(" (echo %ld ms)", base);
	if (worst > 0) printf("; slowest: %s, %ld ms", slow, worst);
	printf("\n");
	return 0;
}

static void profile(void)
{
	struct stat st;
	struct tm tm, *tp;
	time_t t = 0;
	volatile long v = 0;
	DIR *d;
	struct dirent *e;
	int n = 0;

	printf("selftest -p: %s\n", is_magic() ? "MagiC" : "MiNT");
#ifdef __MINT__
	printf("Sversion %lx\n", (long)Sversion());
	{
		long r = Fstat64(0, ".", &st);
		printf("Fstat64(\".\") = %ld  (ENOSYS is %d, EINVAL %d)\n", r, -ENOSYS, -EINVAL);
	}
	{
		fs_xattr x;
		long r = Fxattr(0, ".", &x);
		printf("Fxattr(\".\") = %ld, mode %o, date %04x time %04x\n", r, x.mode, x.mdate, x.mtime);
	}
	printf("Tgetdate %04lx Tgettime %04lx\n", (long)(unsigned short)Tgetdate(), (long)(unsigned short)Tgettime());
#endif
	t = time(0);
	printf("time() = %ld: %s", (long)t, ctime(&t));
	printf("TZ=%s\n", getenv("TZ") ? getenv("TZ") : "(not set)");
	fflush(stdout);

	PROF("time()", 20, v += time(0));
	PROF("localtime()", 20, tp = localtime(&t); v += tp->tm_mday);
	PROF("mktime()", 5, tm = *localtime(&t); v += mktime(&tm));
#ifdef __MINT__
	{ fs_xattr x; PROF("Fxattr (kernel)", 20, v += Fxattr(0, ".", &x)); }
	PROF("Fstat64 (kernel)", 20, v += Fstat64(0, ".", &st));
	PROF("fs_stat (ours)", 20, v += fs_stat(".", &st, 0));
#endif
	PROF("fstat(1) (ours)", 20, v += fstat(1, &st));
#ifdef __MINT__
	{
		extern int __do_fstat(int, struct stat *, int);
		PROF("fstat(1) (MiNTLib)", 3, v += __do_fstat(1, &st, 1));
	}
#endif
	PROF("stat (MiNTLib)", 5, v += (stat)(".", &st));
	PROF("lstat (MiNTLib)", 5, v += (lstat)(".", &st));
	PROF("getpwuid(0)", 5, v += getpwuid(0) != 0);
	PROF("getgrgid(0)", 5, v += getgrgid(0) != 0);
	{
		char tb[40];
		struct tm *lt = localtime(&t);
		PROF("strftime(\"%b %e %H:%M\")", 20, v += strftime(tb, sizeof tb, "%b %e %H:%M", lt));
	}
	{
		/* formatted output, the way ls prints each name */
#ifdef __MINT__
		FILE *nf = fopen("u:/dev/null", "w");
#else
		FILE *nf = fopen("/dev/null", "w");
#endif
		if (nf) {
			PROF("fprintf(\"%s\\n\") to null", 20, v += fprintf(nf, "%s\n", "somefile.txt"));
			PROF("fputs+putc to null", 20, v += fputs("somefile.txt", nf) + putc('\n', nf));
			PROF("fflush to null", 20, v += fflush(nf));
			fclose(nf);
		}
	}
	PROF("stat missing (ours)", 20, v += stat("NOSUCH.XYZ", &st));
	PROF("stat missing (MiNTLib)", 5, v += (stat)("NOSUCH.XYZ", &st));
#ifdef __MINT__
	PROF("Fattrib", 20, v += Fattrib(".", 0, 0));
#endif
	{
		long t0 = prof_ticks();
		d = opendir(".");
		while (d && (e = readdir(d)) != 0) n++;
		if (d) closedir(d);
		printf("%-28s %4d names %6ld ms\n", "opendir/readdir \".\"", n, (prof_ticks() - t0) * 5);
	}
	(void)v;

	/* starting programs: the time from asking to having it back */
	printf("\nprogram start-up (wall clock):\n");
	time_launch("echo x", "echo", "x", 0, 5);
	time_launch("mkdir -p .", "mkdir", "-p", ".", 3);
	time_launch("ls -d . (no listing)", "ls", "-d", ".", 3);
	time_launch("ls -U (no sorting)", "ls", "-U", 0, 3);
	time_launch("ls (this folder)", "ls", 0, 0, 3);
	time_launch("ls -l (this folder)", "ls", "-l", 0, 3);
	{
		/* 64K of output: the cost of writing itself */
		FILE *f = fopen("PERF64K.TMP", "w");
		int k;
		if (f) {
			for (k = 0; k < 1024; k++) fputs("0123456789012345678901234567890123456789012345678901234567890123\n" + 1, f);
			fclose(f);
			time_launch("cat 64K file", "cat", "PERF64K.TMP", 0, 2);
			unlink("PERF64K.TMP");
		}
	}
	time_launch("msh -c cd", "msh", "-c", "cd", 3);
	time_launch("ash -c Version", "ash", "-c", "Version", 3);
	time_launch("vsh -c SHOW TIME", "vsh", "-c", "SHOW TIME", 3);
	time_launch("cpm -c DATE", "cpm", "-c", "DATE", 3);
	time_launch("dos -c VER", "dos", "-c", "VER", 3);
}

static void usage(void)
{
	fprintf(stderr, "usage: selftest [-dkpsv] [-l logfile] [command|shell...]\n");
	exit(2);
}

int main(int argc, char **argv)
{
	char base[512], work[600], start[512], buf[512], *av[16], num[16];
	const char *d, *me;
	int i, first, nrun = 0, npass = 0, nfail = 0, nmiss = 0;
	char failed[1024] = "";

	for (first = 1; first < argc && argv[first][0] == '-' && argv[first][1]; first++) {
		const char *o = argv[first] + 1;
		if (!strcmp(argv[first], "--")) { first++; break; }
		for (; *o; o++) {
			if (*o == 'k') f_keep = 1;
			else if (*o == 'd') f_diag = 1;
			else if (*o == 'p') f_prof = 1;
			else if (*o == 's') f_perf = 1;
			else if (*o == 'v') f_verbose = 1;
			else if (*o == 'l') {
				if (o[1] || first + 1 >= argc) usage();
				first++;
				if (strcmp(argv[first], "-")) snprintf(logpath, sizeof logpath, "%s", argv[first]);
				else f_nolog = 1;
				goto next;
			} else usage();
		}
		next: ;
	}

	if (!getcwd(start, sizeof start)) strcpy(start, ".");
	if (!logpath[0] && !f_nolog)
		path_join(logpath, sizeof logpath, start, "SELFTEST.LOG");
	if (f_nolog) logpath[0] = 0;
	else if (logpath[0] != '/' && logpath[0] != '\\' && !strchr(logpath, ':')) {
		path_join(buf, sizeof buf, start, logpath);
		strcpy(logpath, buf);
	}
	if (logpath[0]) { FILE *f = fopen(logpath, "w"); if (f) fclose(f); }
	if (f_diag) { diag(); return 0; }

	/* where are we?  the commands are next to us */
	me = strchr(argv[0], '/') || strchr(argv[0], '\\') || strchr(argv[0], ':') ? argv[0] : find_exe(argv[0]);
	if (me) {
		snprintf(self_dir, sizeof self_dir, "%s", me);
		*(char *)base_name(self_dir) = 0;
		if ((i = strlen(self_dir)) > 1) self_dir[i - 1] = 0;
	}
	if (f_prof) { profile(); return 0; }
	if (f_perf) return perf_all();

	/* scratch folder with a few files */
	d = getenv("TMPDIR");
	if (!d || !*d) d = getenv("TMP");
	if (!d || !*d) d = getenv("TEMP");
	snprintf(base, sizeof base, "%s", d && *d ? d : start);
	path_join(work, sizeof work, base, "STEST.TMP");
	if (exists(work)) {
		char *rav[4] = { "rm", "-r", work, 0 };
		const char *rm = locate("rm");
		if (rm) tp_run_wait(rm, rav);
	}
	if (mkdir(work, 0777) < 0 && !exists(work)) {
		fprintf(stderr, "selftest: cannot make %s: %s\n", work, strerror(errno));
		return 255;
	}
	if (chdir(work) < 0) {
		fprintf(stderr, "selftest: cannot enter %s: %s\n", work, strerror(errno));
		return 255;
	}
	write_file("fruit.txt", "banana\napple\ncherry\napple\n");
	write_file("sorted.txt", "apple\napple\nbanana\n");
	write_file("nums.csv", "1,one\n2,two\n");
	write_file("empty", "");
	mkdir("d", 0777);
	write_file("d/x.txt", "in d\n");
	write_file("NOBANG.SH", "echo nobang $1\n");
	write_file("BADBANG.SH", "#/bin/sh\necho badbang $1\n");
	write_file("BANG.SH", "#!/bin/msh\necho bang $1\n");
	chmod("NOBANG.SH", 0755); chmod("BADBANG.SH", 0755); chmod("BANG.SH", 0755);
	if (!getcwd(wdir, sizeof wdir)) snprintf(wdir, sizeof wdir, "%s", work);
	/* command procedures for vsh */
	write_file("VTEST.COM",
	           "$! selftest: a DCL command procedure\n"
	           "$ N = 0\n"
	           "$ LOOP:\n"
	           "$ N = N + 1\n"
	           "$ IF N .LT. 3 THEN GOTO LOOP\n"
	           "$ WRITE SYS$OUTPUT \"LOOP \", N\n"
	           "$ IF P1 .EQS. \"YES\"\n"
	           "$ THEN\n"
	           "$   WRITE SYS$OUTPUT \"BLOCK YES\"\n"
	           "$ ELSE\n"
	           "$   WRITE SYS$OUTPUT \"BLOCK NO\"\n"
	           "$ ENDIF\n"
	           "$ GOSUB SUB\n"
	           "$ CREATE VDATA.TXT\n"
	           "first data line\n"
	           "$ OPEN/READ IN VDATA.TXT\n"
	           "$ READ IN L\n"
	           "$ CLOSE IN\n"
	           "$ WRITE SYS$OUTPUT \"READ \", L\n"
	           "$ S := abc\n"
	           "$ WRITE SYS$OUTPUT \"LEX \", F$LENGTH(S), F$EXTRACT(1,1,S)\n"
	           "$ WRITE SYS$OUTPUT \"CONT \" + -\n"
	           "  \"JOINED\"\n"
	           "$ EXIT\n"
	           "$ SUB:\n"
	           "$ WRITE SYS$OUTPUT \"GOSUB OK\"\n"
	           "$ RETURN\n");
	/* the verbs in SYSEXE: logical names and $SEVERITY across the program */
	write_file("VLNM.COM",
	           "$ DEFINE VW [.D]\n"
	           "$ DIRECTORY VW:\n"
	           "$ SEARCH FRUIT.TXT KIWI\n"
	           "$ WRITE SYS$OUTPUT \"SEV \", $SEVERITY\n"
	           "$ APPEND SORTED.TXT VAPP.TXT\n"
	           "$ TYPE VAPP.TXT\n");
	write_file("VERR.COM",
	           "$ ON ERROR THEN GOTO CAUGHT\n"
	           "$ OPEN/READ X NOSUCH.TXT\n"
	           "$ WRITE SYS$OUTPUT \"NOT REACHED\"\n"
	           "$ EXIT\n"
	           "$ CAUGHT:\n"
	           "$ WRITE SYS$OUTPUT \"CAUGHT\"\n");
	/* a batch file for dos: IF, GOTO, FOR */
	write_file("DTEST.BAT", "@ECHO OFF\r\nIF \"%1\"==\"yes\" GOTO YES\r\nECHO said no\r\nGOTO :EOF\r\n"
	           ":YES\r\nFOR %%F IN (one two) DO ECHO item %%F\r\n");
	/* a SUBMIT file for cpm, whose drives are A: here and B: d */
	write_file("CTEST.SUB", "; selftest\nTYPE $1.TXT\n");
	setenv("CPM_A", work, 1);
	{
		char bd[600];
		path_join(bd, sizeof bd, work, "d");
		setenv("CPM_B", bd, 1);
	}
	setenv("PAGER", "", 1);           /* man: no pager */
	unsetenv("ASH_UNIX");             /* ASH and VSH as installed: Unix commands only as UNIX:ls */
	if (!getenv("MANPATH") && self_dir[0]) {
		/* not started from MShell: the MAN folder next to BIN */
		char m[600], *b2;
		snprintf(m, sizeof m, "%s", self_dir);
		b2 = (char *)base_name(m);
		if (b2 > m + 1) {
			b2[-1] = 0;
			path_join(buf, sizeof buf, m, "MAN");
			if (exists(buf)) setenv("MANPATH", buf, 1);
		}
	}

	printf("selftest: %s, commands from %s\n", is_magic() ? "MagiC" : "MiNT", self_dir[0] ? self_dir : "$PATH");
	printf("          working in %s", work);
	if (logpath[0]) printf(", log %s", logpath);
	printf("\n");
	logf_("selftest in %s%s\n", work, is_magic() ? " (MagiC)" : "");

	for (i = 0; i < NTESTS; i++) {
		const test *t = &tests[i];
		char line[256], *outtext, why[160];
		const char *prog;
		int st, ok = 1;

		if (!wanted(t, argc, argv, first)) continue;
		nrun++;
		{
			/* %W: the folder we work in, as getcwd gives it */
			char cmd[256], *o = cmd;
			const char *q;
			for (q = t->cmd; *q && o < cmd + sizeof cmd - 1; q++) {
				if (q[0] == '%' && q[1] == 'W') {
					size_t l = strlen(wdir);
					if (o + l >= cmd + sizeof cmd - 1) break;
					memcpy(o, wdir, l); o += l; q++;
				} else *o++ = *q;
			}
			*o = 0;
			split(cmd, line, av, 16);
		}
		sprintf(num, "%2d/%d", i + 1, NTESTS);
		printf("[%s] %-38s ", num, t->cmd);
		fflush(stdout);

		prog = locate(av[0]);
		if (!prog) {
			printf("MISSING\n");
			logf_("MISSING %s\n", t->cmd, 0);
			nmiss++;
			nfail++;
			continue;
		}
		logf_("RUN  %s  (%s)\n", t->cmd, prog);
		st = run(prog, av, t->in ? t->in : "empty", t->out ? t->out : "OUTPUT");
		outtext = slurp(t->out ? "empty" : "OUTPUT");
		why[0] = 0;
		if (st == -1) { ok = 0; strcpy(why, "could not start"); }
		else if (WIFSIGNALED(st)) { ok = 0; sprintf(why, "killed by signal %d", WTERMSIG(st)); }
		else if (t->rc != ANY && WEXITSTATUS(st) != t->rc) {
			ok = 0; sprintf(why, "exit %d, expected %d", WEXITSTATUS(st), t->rc);
		} else if (t->want && outtext && !contains(outtext, t->want)) {
			ok = 0; strcpy(why, "output is missing \"");
			strncat(why, t->want, 40);
			strcat(why, "\"");
		} else if (t->made && !exists(t->made)) {
			ok = 0; sprintf(why, "%.60s was not made", t->made);
		} else if (t->gone && exists(t->gone)) {
			ok = 0; sprintf(why, "%.60s is still there", t->gone);
		}
		for (st = 0; why[st]; st++) if (why[st] == '\n') why[st] = '/';
		if (ok) {
			npass++;
			printf("ok\n");
			logf_("ok   %s\n", t->cmd, 0);
		} else {
			nfail++;
			printf("FAIL: %s\n", why);
			logf_("FAIL %s: %s\n", t->cmd, why);
			if (strlen(failed) + strlen(t->cmd) < sizeof failed - 4) {
				char w[32];
				int l;
				for (l = 0; t->cmd[l] && t->cmd[l] != ' ' && l < 31; l++) w[l] = t->cmd[l];
				w[l] = 0;
				if (!strstr(failed, w)) { strcat(failed, " "); strcat(failed, w); }
			}
		}
		if (outtext && (f_verbose || !ok)) show(outtext, f_verbose ? 20 : 4);
		free(outtext);
	}

	if (chdir(base) < 0 && chdir(start) < 0) ;
	if (!f_keep) {
		char *rav[4] = { "rm", "-r", work, 0 };
		const char *rm = locate("rm");
		if (rm) tp_run_wait(rm, rav);
	}

	if (!nrun) {
		printf("\nselftest: no tests for");
		for (i = first; i < argc; i++) printf(" %s", argv[i]);
		printf(" (a command, a shell - msh ash vsh cpm dos - or all)\n");
		return 2;
	}
	printf("\n%d tests: %d passed, %d failed", nrun, npass, nfail);
	if (nmiss) printf(" (%d commands missing)", nmiss);
	printf("\n");
	if (nfail) printf("failed:%s\n", failed);
	sprintf(buf, "%d", nfail);
	{
		char pb[16];
		sprintf(pb, "%d", npass);
		logf_("done: %s passed, %s failed\n", pb, buf);
	}
	return nfail > 255 ? 255 : nfail;
}
