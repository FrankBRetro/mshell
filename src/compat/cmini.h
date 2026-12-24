/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * cmini.h - the POSIX calls the shells use, for builds with libcmini.
 *
 * libcmini is a small C library for TOS (about a third of MiNTLib's
 * size in a program); it has stdio, strings, malloc and the time
 * functions, but not processes, signals, terminals or most of the
 * file calls.  This header and posix.c give the shells those, made
 * straight from the GEMDOS and MiNT calls (Pvfork, Pwaitpid, Psignal,
 * Fpipe, Fcntl, Fxattr ...), so that msh.c and the personalities build
 * unchanged.  The headers next to this one (signal.h, termios.h,
 * sys/wait.h ...) stand in for MiNTLib's: the Makefile puts this folder
 * first on the include path for the libcmini builds of the shells.
 *
 * Paths: the shells use MiNTLib's forms ("c:/dir", "/c/dir", "u:/x",
 * "/dev/c/x"); everything that takes a path converts it for GEMDOS first.
 *
 * Output: libcmini's stdio writes every character with a call of its
 * own; here standard output is kept in a buffer, written out a line at
 * a time and before anything is read or started (much quicker, above
 * all through MShell's terminals).
 */
#ifndef MSH_CMINI_H
#define MSH_CMINI_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <limits.h>
#include <setjmp.h>
#include <stdarg.h>
#include <time.h>
#include <sys/types.h>
#include <sys/time.h>
#include <unistd.h>
#include <errno.h>
#include <dirent.h>
#include <mint/osbind.h>
#include <mint/mintbind.h>
#include <mint/basepage.h>

/* mintbind.h's struct xattr field names: not wanted here */
#undef st_mtime
#undef st_atime
#undef st_ctime

#define CMINI_PATHMAX 400

/* ---------------------------------------------------------------- */
/* errno values libcmini leaves out (MiNT's numbers)                  */
/* ---------------------------------------------------------------- */
#ifndef EPERM
#define EPERM    38
#endif
#ifndef EINTR
#define EINTR    128
#endif
#ifndef ECHILD
#define ECHILD   21
#endif
#ifndef EAGAIN
#define EAGAIN   326
#endif
#ifndef ESRCH
#define ESRCH    20
#endif
#ifndef EIO
#define EIO      90
#endif
#ifndef ENOEXEC
#define ENOEXEC  66
#endif
#ifndef ENOTEMPTY
#define ENOTEMPTY 83
#endif
#ifndef EXDEV
#define EXDEV    48
#endif
#ifndef ENOSPC
#define ENOSPC   91
#endif
#ifndef EROFS
#define EROFS    13
#endif
#ifndef EBUSY
#define EBUSY    2
#endif
#ifndef ENAMETOOLONG
#define ENAMETOOLONG 86
#endif
#ifndef ESPIPE
#define ESPIPE   6
#endif
#ifndef EPIPE
#define EPIPE    81
#endif
#ifndef ENOTTY
#define ENOTTY   87
#endif
#ifndef E2BIG
#define E2BIG    125
#endif
#ifndef EMFILE
#define EMFILE   35
#endif

/* ---------------------------------------------------------------- */
/* files                                                              */
/* ---------------------------------------------------------------- */
#ifndef S_IFMT
#define S_IFMT    0170000
#endif
#define S_IFSOCK  0010000
#define S_IFLNK   0160000
#define S_IFIFO   0120000
#define S_IFMEM   0140000
#ifndef S_IFCHR
#define S_IFCHR   0020000
#endif
#ifndef S_IFDIR
#define S_IFDIR   0040000
#endif
#ifndef S_IFBLK
#define S_IFBLK   0060000
#endif
#ifndef S_IFREG
#define S_IFREG   0100000
#endif
#define S_ISDIR(m)  (((m) & S_IFMT) == S_IFDIR)
#define S_ISREG(m)  (((m) & S_IFMT) == S_IFREG)
#define S_ISLNK(m)  (((m) & S_IFMT) == S_IFLNK)
#define S_ISCHR(m)  (((m) & S_IFMT) == S_IFCHR)
#define S_ISBLK(m)  (((m) & S_IFMT) == S_IFBLK)
#define S_ISFIFO(m) (((m) & S_IFMT) == S_IFIFO)
#define S_ISSOCK(m) (((m) & S_IFMT) == S_IFSOCK)
#define S_ISUID 04000
#define S_ISGID 02000
#define S_ISVTX 01000
#define S_IRWXU 0700
#define S_IRUSR 0400
#define S_IWUSR 0200
#define S_IXUSR 0100
#define S_IRWXG 0070
#define S_IRGRP 0040
#define S_IWGRP 0020
#define S_IXGRP 0010
#define S_IRWXO 0007
#define S_IROTH 0004
#define S_IWOTH 0002
#define S_IXOTH 0001

struct stat {
	long st_dev;
	long st_ino;
	mode_t st_mode;
	long st_nlink;
	long st_uid, st_gid;
	long st_rdev;
	off_t st_size;
	long st_blksize, st_blocks;
	time_t st_atime, st_mtime, st_ctime;
};

struct utimbuf { time_t actime, modtime; };

#define F_OK 0
#define X_OK 1
#define W_OK 2
#define R_OK 4

/* a host path in GEMDOS form; returns out */
const char *cmini_path(const char *p, char *out, int max);
int cmini_err(long r);                 /* errno from a GEMDOS error, returns -1 */

int x_stat(const char *p, struct stat *st);
int x_lstat(const char *p, struct stat *st);
int x_fstat(int fd, struct stat *st);
int x_open(const char *p, int flags, ...);
int x_access(const char *p, int mode);
int x_unlink(const char *p);
int x_rmdir(const char *p);
int x_mkdir(const char *p, mode_t mode);
int x_chdir(const char *p);
char *x_getcwd(char *buf, size_t n);
int x_chmod(const char *p, mode_t mode);
int x_utime(const char *p, const struct utimbuf *u);
int x_rename(const char *a, const char *b);
int x_remove(const char *p);
int x_symlink(const char *to, const char *p);
int x_link(const char *a, const char *p);
long x_readlink(const char *p, char *buf, size_t n);
FILE *x_fopen(const char *p, const char *m);
FILE *x_freopen(const char *p, const char *m, FILE *f);
mode_t umask(mode_t m);
int _unx2dos(const char *u, char *d, size_t n);
int _dos2unx(const char *d, char *u, size_t n);

#define stat(p, s)   x_stat((p), (s))
#define lstat(p, s)  x_lstat((p), (s))
#define fstat(f, s)  x_fstat((f), (s))
#define open         x_open
#define access       x_access
#define unlink       x_unlink
#define rmdir        x_rmdir
#define mkdir        x_mkdir
#define chdir        x_chdir
#define getcwd       x_getcwd
#define chmod        x_chmod
#define utime        x_utime
#define rename       x_rename
#define remove       x_remove
#define symlink      x_symlink
#define link         x_link
#define readlink     x_readlink
#define fopen        x_fopen
#define freopen      x_freopen

/* GEMDOS calls the shells' code makes with host paths ("c:/dir") */
long x_Fattrib(const char *p, int w, int a);
long x_Fsfirst(const char *p, int a);
long x_Fdelete(const char *p);
long x_Fcreate(const char *p, int a);
long x_Fopen(const char *p, int m);
long x_Dcreate(const char *p);
long x_Dsetpath(const char *p);
long x_Dpathconf(const char *p, int n);
#undef Fattrib
#undef Fsfirst
#undef Fdelete
#undef Fcreate
#undef Fopen
#undef Dcreate
#undef Dsetpath
#undef Dpathconf
#define Fattrib(p, w, a)  x_Fattrib((const char *)(p), (w), (a))
#define Fsfirst(p, a)     x_Fsfirst((const char *)(p), (a))
#define Fdelete(p)        x_Fdelete((const char *)(p))
#define Fcreate(p, a)     x_Fcreate((const char *)(p), (a))
#define Fopen(p, m)       x_Fopen((const char *)(p), (m))
#define Dcreate(p)        x_Dcreate((const char *)(p))
#define Dsetpath(p)       x_Dsetpath((const char *)(p))
#define Dpathconf(p, n)   x_Dpathconf((const char *)(p), (n))

/* folders: Dopendir/Dreaddir (long names), else Fsfirst/Fsnext */
typedef struct x_dir X_DIR;
struct x_dirent {
	long d_ino;
	char d_name[256];
};
X_DIR *x_opendir(const char *p);
struct x_dirent *x_readdir(X_DIR *d);
int x_closedir(X_DIR *d);
void x_rewinddir(X_DIR *d);
#define DIR       X_DIR
#define dirent    x_dirent
#define opendir   x_opendir
#define readdir   x_readdir
#define closedir  x_closedir
#define rewinddir x_rewinddir

/* descriptors */
int dup(int fd);
int dup2(int a, int b);
int pipe(int fd[2]);
int fcntl(int fd, int cmd, ...);
int ioctl(int fd, int cmd, ...);
int ftruncate(int fd, off_t n);
void sync(void);
#define FD_CLOEXEC 1

/* ---------------------------------------------------------------- */
/* standard output, buffered                                          */
/* ---------------------------------------------------------------- */
void x_flush_out(void);                /* write out what stdout holds */
int x_printf(const char *f, ...);
int x_fprintf(FILE *s, const char *f, ...);
int x_vprintf(const char *f, va_list ap);
int x_vfprintf(FILE *s, const char *f, va_list ap);
int x_putc(int c, FILE *s);
int x_putchar(int c);
int x_fputs(const char *t, FILE *s);
int x_puts(const char *t);
size_t x_fwrite(const void *p, size_t sz, size_t n, FILE *s);
int x_fflush(FILE *s);
int x_fclose(FILE *s);
char *x_fgets(char *b, int n, FILE *s);
int x_fgetc(FILE *s);
size_t x_fread(void *p, size_t sz, size_t n, FILE *s);
int x_ungetc(int c, FILE *s);
int x_feof(FILE *s);
long x_ftell(FILE *s);
int x_fseek(FILE *s, long off, int whence);
void x_rewind(FILE *s);
/* rbuf.c: files opened for reading are read a block at a time */
void cmini_rb_open(FILE *f);
void cmini_rb_close(FILE *f);
int cmini_rb_getc(FILE *f, int *c);
int cmini_rb_gets(FILE *f, char *b, int n, char **res);
int cmini_rb_read(FILE *f, void *p, size_t sz, size_t cnt, size_t *res);
int cmini_rb_ungetc(FILE *f, int c, int *res);
int cmini_rb_eof(FILE *f, int *res);
int cmini_rb_tell(FILE *f, long *res);
void cmini_rb_drop(FILE *f);
ssize_t x_read(int fd, void *b, size_t n);
ssize_t x_write(int fd, const void *b, size_t n);
#undef putc
#undef putchar
#undef getc
#undef getchar
#define printf   x_printf
#define fprintf  x_fprintf
#define vprintf  x_vprintf
#define vfprintf x_vfprintf
#define putc     x_putc
#define fputc    x_putc
#define putchar  x_putchar
#define fputs    x_fputs
#define puts     x_puts
#define fwrite   x_fwrite
#define fflush   x_fflush
#define fclose   x_fclose
#define fgets    x_fgets
#define fgetc    x_fgetc
#define getc     x_fgetc
#define getchar() x_fgetc(stdin)
#define fread    x_fread
#define ungetc   x_ungetc
#define feof     x_feof
#define ftell    x_ftell
#define fseek    x_fseek
#define rewind   x_rewind
#define read     x_read
#define write    x_write

/* ---------------------------------------------------------------- */
/* processes                                                          */
/* ---------------------------------------------------------------- */
extern char **environ;
pid_t x_vfork(void);                   /* Pvfork (posix.c, in assembler) */
#define vfork() (x_flush_out(), x_vfork())
#define fork()  vfork()
int execv(const char *path, char *const argv[]);
int execve(const char *path, char *const argv[], char *const envp[]);
int execvp(const char *file, char *const argv[]);
pid_t getpid(void);
pid_t getppid(void);
pid_t getpgrp(void);
int setpgid(pid_t pid, pid_t pgid);
pid_t setsid(void);
uid_t getuid(void);
uid_t geteuid(void);
gid_t getgid(void);
gid_t getegid(void);
int nice(int inc);
unsigned int alarm(unsigned int s);
int pause(void);
int usleep(unsigned long us);
unsigned int x_sleep(unsigned int s);  /* (libcmini's sleep() keeps the CPU busy) */
#define sleep x_sleep
long x_Pexec(short mode, const char *prog, const char *tail, const char *env);
#undef Pexec
#define Pexec(m, p, t, e) x_Pexec((short)(m), (const char *)(p), (const char *)(t), (const char *)(e))
int system(const char *cmd);
char *ttyname(int fd);
int gethostname(char *name, size_t len);
char *getlogin(void);

/* wait */
#define WNOHANG    1
#define WUNTRACED  2
#define WIFEXITED(s)   (((s) & 0xff) == 0)
#define WEXITSTATUS(s) (((s) >> 8) & 0xff)
#define WIFSIGNALED(s) (((s) & 0xff) != 0 && ((s) & 0xff) != 0x7f)
#define WTERMSIG(s)    ((s) & 0x7f)
#define WIFSTOPPED(s)  (((s) & 0xff) == 0x7f)
#define WSTOPSIG(s)    (((s) >> 8) & 0xff)
#define WCOREDUMP(s)   ((s) & 0x80)
struct rusage {
	struct timeval ru_utime, ru_stime;
	long ru_maxrss, ru_ixrss, ru_idrss, ru_isrss, ru_minflt, ru_majflt, ru_nswap;
	long ru_inblock, ru_oublock, ru_msgsnd, ru_msgrcv, ru_nsignals, ru_nvcsw, ru_nivcsw;
};
pid_t waitpid(pid_t pid, int *st, int opts);
pid_t wait(int *st);
pid_t wait3(int *st, int opts, struct rusage *ru);
pid_t wait4(pid_t pid, int *st, int opts, struct rusage *ru);
#define RUSAGE_SELF      0
#define RUSAGE_CHILDREN -1
int getrusage(int who, struct rusage *ru);
#define PRIO_PROCESS 0
#define PRIO_PGRP    1
#define PRIO_USER    2
int getpriority(int which, int who);
int setpriority(int which, int who, int prio);

/* signals (MiNT's numbers) */
#define SIGNULL    0
#define SIGHUP     1
#define SIGINT     2
#define SIGQUIT    3
#define SIGILL     4
#define SIGTRAP    5
#define SIGABRT    6
#define SIGPRIV    7
#define SIGFPE     8
#define SIGKILL    9
#define SIGBUS    10
#define SIGSEGV   11
#define SIGSYS    12
#define SIGPIPE   13
#define SIGALRM   14
#define SIGTERM   15
#define SIGURG    16
#define SIGSTOP   17
#define SIGTSTP   18
#define SIGCONT   19
#define SIGCHLD   20
#define SIGTTIN   21
#define SIGTTOU   22
#define SIGIO     23
#define SIGXCPU   24
#define SIGXFSZ   25
#define SIGVTALRM 26
#define SIGPROF   27
#define SIGWINCH  28
#define SIGUSR1   29
#define SIGUSR2   30
#define SIGPWR    31
#define NSIG      32
typedef void (*sighandler_t)(int);
typedef sighandler_t __sighandler_t;
#define SIG_ERR ((sighandler_t)-1L)
#define SIG_DFL ((sighandler_t)0L)
#define SIG_IGN ((sighandler_t)1L)
typedef long sigset_t;
typedef int sig_atomic_t;
struct sigaction {
	sighandler_t sa_handler;
	sigset_t sa_mask;
	int sa_flags;
};
#define SA_NOCLDSTOP 1
#define SA_RESTART   0
#define SIG_BLOCK    0
#define SIG_UNBLOCK  1
#define SIG_SETMASK  2
sighandler_t signal(int sig, sighandler_t fn);
int sigaction(int sig, const struct sigaction *sa, struct sigaction *old);
int kill(pid_t pid, int sig);
int killpg(pid_t pg, int sig);
int raise(int sig);
int sigprocmask(int how, const sigset_t *set, sigset_t *old);
#define sigemptyset(s)    (*(s) = 0L, 0)
#define sigfillset(s)     (*(s) = ~0L, 0)
#define sigaddset(s, n)   (*(s) |= 1L << (n), 0)
#define sigdelset(s, n)   (*(s) &= ~(1L << (n)), 0)
#define sigismember(s, n) ((*(s) >> (n)) & 1)
const char *strsignal(int sig);

/* ---------------------------------------------------------------- */
/* terminals (MiNT's ioctls)                                          */
/* ---------------------------------------------------------------- */
#ifndef TIOCGETP
#define TIOCGETP   (('T' << 8) | 0)
#endif
#ifndef TIOCSETN
#define TIOCSETN   (('T' << 8) | 1)
#endif
#ifndef TIOCGETC
#define TIOCGETC   (('T' << 8) | 2)
#endif
#ifndef TIOCSETC
#define TIOCSETC   (('T' << 8) | 3)
#endif
#ifndef TIOCGLTC
#define TIOCGLTC   (('T' << 8) | 4)
#endif
#ifndef TIOCSLTC
#define TIOCSLTC   (('T' << 8) | 5)
#endif
#ifndef TIOCGPGRP
#define TIOCGPGRP  (('T' << 8) | 6)
#endif
#ifndef TIOCSPGRP
#define TIOCSPGRP  (('T' << 8) | 7)
#endif
#ifndef TIOCFLUSH
#define TIOCFLUSH  (('T' << 8) | 8)
#endif
#ifndef TIOCGWINSZ
#define TIOCGWINSZ (('T' << 8) | 11)
#endif
#ifndef TIOCSWINSZ
#define TIOCSWINSZ (('T' << 8) | 12)
#endif
#ifndef TIOCSETP
#define TIOCSETP   (('T' << 8) | 25)
#endif
#ifndef FSTAT
#define FSTAT      (('F' << 8) | 0)
#endif
#ifndef FIONREAD
#define FIONREAD   (('F' << 8) | 1)
#endif
struct sgttyb { char sg_ispeed, sg_ospeed, sg_erase, sg_kill; short sg_flags; };
struct winsize { short ws_row, ws_col, ws_xpixel, ws_ypixel; };
struct tchars { char t_intrc, t_quitc, t_startc, t_stopc, t_eofc, t_brkc; };
struct ltchars { char t_suspc, t_dsuspc, t_rprntc, t_flushc, t_werasc, t_lnextc; };
pid_t tcgetpgrp(int fd);
int tcsetpgrp(int fd, pid_t pg);

/* select: MiNT's Fselect with bit masks */
typedef struct { long fds_bits[1]; } fd_set;
#define FD_SETSIZE 32
#define FD_ZERO(s)     ((s)->fds_bits[0] = 0L)
#define FD_SET(n, s)   ((s)->fds_bits[0] |= 1L << (n))
#define FD_CLR(n, s)   ((s)->fds_bits[0] &= ~(1L << (n)))
#define FD_ISSET(n, s) (((s)->fds_bits[0] >> (n)) & 1)
int select(int n, fd_set *r, fd_set *w, fd_set *e, struct timeval *tv);

/* ---------------------------------------------------------------- */
/* support                                                            */
/* ---------------------------------------------------------------- */
int strverscmp(const char *a, const char *b);
#ifndef MAXPATHLEN
#define MAXPATHLEN CMINI_PATHMAX
#endif

#endif
