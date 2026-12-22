/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * ramfs - a RAM disk for MiNT that grows and shrinks with what is in it,
 *         like the Amiga's RAM:
 *
 * One program, two ways to start:
 *
 *   RAMFS.XFS  in MiNT's boot folder (MULTITOS, MINT or the root of the
 *              boot drive): MiNT loads it at boot and it becomes drive R:
 *              (or the next free letter below it), also seen as U:\R.
 *
 *   RAMFS.PRG  run at any time (ASH runs it when it starts): it adds
 *              itself to the running kernel with Dcntl(FS_INSTALL) and
 *              Dcntl(FS_MOUNT) as U:\RAM, and stays resident.  On a
 *              kernel without those calls it says so and ends.
 *
 * Both are this file built once: the first instruction is entry(), which
 * is either called by the kernel with a "struct kerinfo" (loaded .XFS) or
 * started by GEMDOS with a basepage (program).
 *
 * The file system follows the MiNT loadable file system interface of
 * MiNT 0.97 to 1.12 (doc/programmer/appendix.E of FreeMiNT): every
 * function is called in supervisor mode with arguments on the stack,
 * 16-bit ints (so this is built with -mshort), d2-d7/a2-a7 preserved and
 * the result in d0.  No C library: memory comes from the kernel's
 * kmalloc()/kfree(), the time from its GEMDOS table.
 *
 * Files are kept in one block each, grown as they are written and
 * trimmed to their size when the last handle is closed.  Nodes (files and
 * folders) are freed only when the kernel no longer holds a cookie for
 * them and no file is open on them, so deleting a file that is open, or
 * a folder that is someone's current folder, is safe.
 */

typedef unsigned short ushort;
typedef unsigned long ulong;

/* ---------------------------------------------------------------- */
/* kernel structures (MiNT 1.0x layouts)                              */
/* ---------------------------------------------------------------- */
struct filesys;
struct devdrv;

typedef struct {
	struct filesys *fs;
	ushort dev;
	ushort aux;
	long index;
} fcookie;

typedef struct {
	ushort mode;
	long index;
	ushort dev, rdev, nlink, uid, gid;
	long size, blksize, nblocks;
	ushort mtime, mdate, atime, adate, ctime, cdate;
	short attr, reserved2;
	long reserved3[2];
} XATTR;

typedef struct dirstruct {
	fcookie fc;
	ushort index;
	ushort flags;
	char fsstuff[60];
	struct dirstruct *next;
} DIR;

typedef struct fileptr {
	short links;
	ushort flags;
	long pos;
	long devinfo;
	fcookie fc;
	struct devdrv *dev;
	struct fileptr *next;
} FILEPTR;

typedef struct devdrv {
	long (*open)(FILEPTR *f);
	long (*write)(FILEPTR *f, const char *buf, long bytes);
	long (*read)(FILEPTR *f, char *buf, long bytes);
	long (*lseek)(FILEPTR *f, long where, int whence);
	long (*ioctl)(FILEPTR *f, int mode, void *buf);
	long (*datime)(FILEPTR *f, ushort *timeptr, int rwflag);
	long (*close)(FILEPTR *f, int pid);
	long (*select)(FILEPTR *f, long proc, int mode);
	void (*unselect)(FILEPTR *f, long proc, int mode);
	long reserved[3];
} DEVDRV;

typedef struct filesys {
	struct filesys *next;
	long fsflags;
	long (*root)(int drv, fcookie *fc);
	long (*lookup)(fcookie *dir, const char *name, fcookie *fc);
	long (*creat)(fcookie *dir, const char *name, ushort mode, int attrib, fcookie *fc);
	DEVDRV *(*getdev)(fcookie *fc, long *devsp);
	long (*getxattr)(fcookie *fc, XATTR *xattr);
	long (*chattr)(fcookie *fc, int attr);
	long (*chown)(fcookie *fc, int uid, int gid);
	long (*chmode)(fcookie *fc, ushort mode);
	long (*mkdir)(fcookie *dir, const char *name, ushort mode);
	long (*rmdir)(fcookie *dir, const char *name);
	long (*remove)(fcookie *dir, const char *name);
	long (*getname)(fcookie *relto, fcookie *dir, char *path, int size);
	long (*rename)(fcookie *olddir, char *oldname, fcookie *newdir, const char *newname);
	long (*opendir)(DIR *dirh, int tosflag);
	long (*readdir)(DIR *dirh, char *name, int namelen, fcookie *fc);
	long (*rewinddir)(DIR *dirh);
	long (*closedir)(DIR *dirh);
	long (*pathconf)(fcookie *dir, int which);
	long (*dfree)(fcookie *dir, long *buf);
	long (*writelabel)(fcookie *dir, const char *name);
	long (*readlabel)(fcookie *dir, char *name, int namelen);
	long (*symlink)(fcookie *dir, const char *name, const char *to);
	long (*readlink)(fcookie *fc, char *buf, int len);
	long (*hardlink)(fcookie *fromdir, const char *fromname, fcookie *todir, const char *toname);
	long (*fscntl)(fcookie *dir, const char *name, int cmd, long arg);
	long (*dskchng)(int drv);
	long (*release)(fcookie *fc);
	long (*dupcookie)(fcookie *dst, fcookie *src);
	/* later kernels: only called when fsflags says so (not here) */
	long (*sync)(void);
	long (*mknod)(fcookie *dir, const char *name, ulong mode);
	long (*unmount)(int drv);
	long (*stat64)(fcookie *fc, void *st);
	long res1, res2, res3;
	ulong lock, sleepers;
	void (*block)(struct filesys *fs, ushort dev, const char *);
	void (*deblock)(struct filesys *fs, ushort dev, const char *);
} FILESYS;

typedef long (*Func)();

struct kerinfo {
	short maj_version;
	short min_version;
	ushort default_perm;
	ushort version;
	Func *bios_tab;
	Func *dos_tab;
	void (*drvchng)(ushort);
	void (*trace)(const char *, ...);
	void (*debug)(const char *, ...);
	void (*alert)(const char *, ...);
	void (*fatal)(const char *, ...);
	void *(*kmalloc)(ulong);
	void (*kfree)(void *);
	/* (more follows; not used here) */
};

struct fs_descr {
	FILESYS *file_system;
	short dev_no;
	long flags;
	long reserved[4];
};

/* error codes */
#define E_OK      0L
#define EINVFN  (-32L)
#define EFILNF  (-33L)
#define EPTHNF  (-34L)
#define EACCDN  (-36L)
#define ENSMEM  (-39L)
#define EDRIVE  (-46L)
#define ENMFIL  (-49L)
#define ERANGE  (-64L)
#define ENAMETOOLONG (-86L)
#define EMOUNT  (-200L)

#define S_IFMT   0170000
#define S_IFDIR  0040000
#define S_IFREG  0100000

#define FA_RDONLY 0x01
#define FA_HIDDEN 0x02
#define FA_SYSTEM 0x04
#define FA_DIR    0x10
#define FA_CHANGED 0x20

#define O_TRUNC  0x400
#define TOS_SEARCH 0x01

#define FS_NOXBIT   0x04
#define FS_LONGPATH 0x08

#define FS_INSTALL 0xf001
#define FS_MOUNT   0xf002
#define FS_UNINSTALL 0xf004

#define NAMEMAX 31

typedef struct basepage BASEPAGE;
static FILESYS *as_xfs(struct kerinfo *k);
static void as_prg(BASEPAGE *bp);

/*
 * The first instruction: either the kernel calls it with a kerinfo
 * (loaded .XFS), or GEMDOS starts it with a basepage (program).  A
 * basepage starts with its own address (p_lowtpa).
 */
FILESYS *entry(void *arg) __attribute__((used));
FILESYS *entry(void *arg)
{
	if (*(long *)arg == (long)arg) {
		as_prg((BASEPAGE *)arg);
		return 0;
	}
	return as_xfs((struct kerinfo *)arg);
}

/* ---------------------------------------------------------------- */
/* the files                                                          */
/* ---------------------------------------------------------------- */
typedef struct node {
	struct node *parent, *child, *next;   /* the tree; children in creation order */
	char name[NAMEMAX + 1];
	ushort mode;
	ushort time, date;
	short attr;
	short uid, gid;
	long serial;                          /* unique: the file's index, and readdir's place */
	char *data;                           /* a file's contents */
	long size, cap;
	short refs;                           /* cookies the kernel holds */
	short opens;                          /* open FILEPTRs */
	short gone;                           /* taken out of the tree */
} node;

static struct kerinfo *ker;
static node *root_node;
static int my_drv = -1;                   /* BIOS drive (boot) or U: device number (program) */
static long next_serial = 1;
static long used;                         /* bytes taken from the kernel */

/* no C library: these are all we need (and what gcc may call itself) */
void *memcpy(void *d, const void *s, __SIZE_TYPE__ n)
{
	char *dp = d;
	const char *sp = s;
	while (n--) *dp++ = *sp++;
	return d;
}

void *memset(void *d, int c, __SIZE_TYPE__ n)
{
	char *dp = d;
	while (n--) *dp++ = (char)c;
	return d;
}

static int rf_strlen(const char *s) { int n = 0; while (s[n]) n++; return n; }

static int rf_lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int rf_same(const char *a, const char *b)
{
	while (*a && rf_lower((unsigned char)*a) == rf_lower((unsigned char)*b)) { a++; b++; }
	return !*a && !*b;
}

static void rf_copy(char *d, const char *s, int max)
{
	int i = 0;
	while (s[i] && i < max - 1) { d[i] = s[i]; i++; }
	d[i] = 0;
}

static void *rf_alloc(long n)
{
	void *p = ker->kmalloc((ulong)n);
	if (p) used += n;
	return p;
}

static void rf_free(void *p, long n)
{
	if (!p) return;
	ker->kfree(p);
	used -= n;
}

static void now(ushort *t, ushort *d)
{
	*t = (ushort)ker->dos_tab[0x2c]();      /* Tgettime */
	*d = (ushort)ker->dos_tab[0x2a]();      /* Tgetdate */
}

static node *of(fcookie *fc) { return (node *)fc->index; }

static void cookie(fcookie *fc, node *n)
{
	extern FILESYS ftab;
	fc->fs = &ftab;
	fc->dev = (ushort)my_drv;
	fc->aux = 0;
	fc->index = (long)n;
	n->refs++;
}

/* a node out of the tree goes when nothing refers to it any more */
static void maybe_free(node *n)
{
	if (!n->gone || n->refs > 0 || n->opens > 0 || n == root_node) return;
	rf_free(n->data, n->cap);
	rf_free(n, sizeof *n);
}

static int bad_name(const char *s)
{
	int n = rf_strlen(s);
	if (n == 0) return 1;
	if ((s[0] == '.' && n == 1) || (s[0] == '.' && s[1] == '.' && n == 2)) return 1;
	for (; *s; s++) if (*s == '\\' || *s == '/' || *s == ':' || (unsigned char)*s < 32) return 1;
	return 0;
}

static node *find(node *dir, const char *name)
{
	node *c;
	for (c = dir->child; c; c = c->next) if (rf_same(c->name, name)) return c;
	return 0;
}

static void link_in(node *dir, node *n)
{
	node **pp = &dir->child;
	while (*pp) pp = &(*pp)->next;
	n->next = 0;
	*pp = n;
	n->parent = dir;
	n->serial = next_serial++;           /* a new place: after everything there */
}

static void unlink_out(node *n)
{
	node **pp = &n->parent->child;
	while (*pp && *pp != n) pp = &(*pp)->next;
	if (*pp) *pp = n->next;
	n->next = 0;
}

static node *new_node(node *dir, const char *name, ushort mode)
{
	node *n;
	if (bad_name(name)) return 0;
	n = rf_alloc(sizeof *n);
	if (!n) return 0;
	memset(n, 0, sizeof *n);
	rf_copy(n->name, name, sizeof n->name);
	n->mode = mode;
	now(&n->time, &n->date);
	link_in(dir, n);
	return n;
}

/* make room for size bytes (zeros past the old end) */
static long grow(node *n, long size)
{
	if (size > n->cap) {
		long c = size + (size >> 2) + 1024;
		char *d = rf_alloc(c);
		if (!d) return ENSMEM;
		if (n->size) memcpy(d, n->data, n->size);
		rf_free(n->data, n->cap);
		n->data = d;
		n->cap = c;
	}
	if (size > n->size) memset(n->data + n->size, 0, size - n->size);
	return E_OK;
}

/* give back what a file doesn't use */
static void trim(node *n)
{
	char *d;
	if (n->cap - n->size < 2048) return;
	if (n->size == 0) {
		rf_free(n->data, n->cap);
		n->data = 0;
		n->cap = 0;
		return;
	}
	d = rf_alloc(n->size);
	if (!d) return;
	memcpy(d, n->data, n->size);
	rf_free(n->data, n->cap);
	n->data = d;
	n->cap = n->size;
}

/* ---------------------------------------------------------------- */
/* the file system                                                    */
/* ---------------------------------------------------------------- */
static long rf_root(int drv, fcookie *fc)
{
	if (drv != my_drv) return EDRIVE;
	cookie(fc, root_node);
	return E_OK;
}

static long rf_lookup(fcookie *dir, const char *name, fcookie *fc)
{
	node *d = of(dir), *n;
	if (!name || !*name || (name[0] == '.' && !name[1])) { cookie(fc, d); return E_OK; }
	if (name[0] == '.' && name[1] == '.' && !name[2]) {
		if (d == root_node) { cookie(fc, d); return EMOUNT; }
		cookie(fc, d->parent);
		return E_OK;
	}
	if ((d->mode & S_IFMT) != S_IFDIR) return EPTHNF;
	n = find(d, name);
	if (!n) return EFILNF;
	cookie(fc, n);
	return E_OK;
}

static long rf_creat(fcookie *dir, const char *name, ushort mode, int attrib, fcookie *fc)
{
	node *d = of(dir), *n;
	if (rf_strlen(name) > NAMEMAX) return ENAMETOOLONG;
	if (find(d, name)) return EACCDN;
	n = new_node(d, name, (ushort)(S_IFREG | (mode & 07777)));
	if (!n) return bad_name(name) ? EACCDN : ENSMEM;
	n->attr = (short)(attrib & (FA_RDONLY | FA_HIDDEN | FA_SYSTEM | FA_CHANGED));
	if (attrib & FA_RDONLY) n->mode &= ~0222;
	cookie(fc, n);
	return E_OK;
}

extern DEVDRV devtab;

static DEVDRV *rf_getdev(fcookie *fc, long *devsp)
{
	(void)fc;
	*devsp = 0;
	return &devtab;
}

static long rf_getxattr(fcookie *fc, XATTR *x)
{
	node *n = of(fc);
	memset(x, 0, sizeof *x);
	x->mode = n->mode;
	x->index = n->serial;
	x->dev = (ushort)my_drv;
	x->nlink = 1;
	x->uid = (ushort)n->uid;
	x->gid = (ushort)n->gid;
	x->size = (n->mode & S_IFMT) == S_IFDIR ? 0 : n->size;
	x->blksize = 1024;
	x->nblocks = (x->size + 1023) >> 10;
	x->mtime = x->atime = x->ctime = n->time;
	x->mdate = x->adate = x->cdate = n->date;
	x->attr = (short)(((n->mode & S_IFMT) == S_IFDIR ? FA_DIR : 0) | n->attr |
	                  ((n->mode & 0222) ? 0 : FA_RDONLY));
	return E_OK;
}

static long rf_chattr(fcookie *fc, int attr)
{
	node *n = of(fc);
	n->attr = (short)(attr & (FA_HIDDEN | FA_SYSTEM | FA_CHANGED));
	if (attr & FA_RDONLY) n->mode &= ~0222;
	else if (!(n->mode & 0222)) n->mode |= 0200;
	return E_OK;
}

static long rf_chown(fcookie *fc, int uid, int gid)
{
	node *n = of(fc);
	n->uid = (short)uid;
	n->gid = (short)gid;
	return E_OK;
}

static long rf_chmode(fcookie *fc, ushort mode)
{
	node *n = of(fc);
	n->mode = (ushort)((n->mode & S_IFMT) | (mode & 07777));
	return E_OK;
}

static long rf_mkdir(fcookie *dir, const char *name, ushort mode)
{
	node *d = of(dir), *n;
	if (rf_strlen(name) > NAMEMAX) return ENAMETOOLONG;
	if (find(d, name)) return EACCDN;
	n = new_node(d, name, (ushort)(S_IFDIR | (mode & 07777)));
	if (!n) return bad_name(name) ? EACCDN : ENSMEM;
	return E_OK;
}

static long take_out(node *n)
{
	unlink_out(n);
	n->gone = 1;
	maybe_free(n);
	return E_OK;
}

static long rf_rmdir(fcookie *dir, const char *name)
{
	node *n = find(of(dir), name);
	if (!n) return EPTHNF;
	if ((n->mode & S_IFMT) != S_IFDIR) return EACCDN;
	if (n->child) return EACCDN;              /* not empty */
	return take_out(n);
}

static long rf_remove(fcookie *dir, const char *name)
{
	node *n = find(of(dir), name);
	if (!n) return EFILNF;
	if ((n->mode & S_IFMT) == S_IFDIR) return EACCDN;
	return take_out(n);
}

static long rf_getname(fcookie *relto, fcookie *dir, char *path, int size)
{
	node *top = of(relto), *n;
	int len = 0, pos;
	/* the length first: "\name" for each folder from dir up to relto */
	for (n = of(dir); n && n != top && n != root_node; n = n->parent) len += 1 + rf_strlen(n->name);
	if (len + 1 > size) return ERANGE;
	path[len] = 0;
	pos = len;
	for (n = of(dir); n && n != top && n != root_node; n = n->parent) {
		int l = rf_strlen(n->name);
		pos -= l;
		memcpy(path + pos, n->name, l);
		path[--pos] = '\\';
	}
	return E_OK;
}

static int is_below(node *a, node *b)            /* is a inside b (or b itself)? */
{
	for (; a; a = a->parent) if (a == b) return 1;
	return 0;
}

static long rf_rename(fcookie *olddir, char *oldname, fcookie *newdir, const char *newname)
{
	node *od = of(olddir), *nd = of(newdir), *n = find(od, oldname), *ex;
	if (!n) return EFILNF;
	if (rf_strlen(newname) > NAMEMAX) return ENAMETOOLONG;
	if (bad_name(newname)) return EACCDN;
	ex = find(nd, newname);
	if (ex && ex != n) return EACCDN;
	if ((n->mode & S_IFMT) == S_IFDIR && is_below(nd, n)) return EACCDN;
	rf_copy(n->name, newname, sizeof n->name);
	if (nd != od) {
		unlink_out(n);
		link_in(nd, n);
	}
	return E_OK;
}

/* readdir's place: fsstuff[0..3] the serial of the last entry returned,
 * fsstuff[4] the step (0 ".", 1 "..", 2 the entries) */
static long rf_opendir(DIR *dh, int tosflag)
{
	(void)tosflag;
	dh->index = 0;
	*(long *)dh->fsstuff = 0;
	dh->fsstuff[4] = of(&dh->fc) == root_node ? 2 : 0;   /* no . and .. in the root, as TOS */
	return E_OK;
}

/* can a TOS program take this name (8+3, no odd characters)? */
static int tos_name(const char *s)
{
	int n = 0, e = -1, i;
	for (i = 0; s[i]; i++) {
		char c = s[i];
		if (c == '.') { if (e >= 0 || i == 0) return 0; e = 0; continue; }
		if (c == ' ' || c == '*' || c == '?' || c == '"' || c == '+' || c == ',' || c == ';' ||
		    c == '<' || c == '>' || c == '=' || c == '[' || c == ']' || c == '|') return 0;
		if (e >= 0) { if (++e > 3) return 0; }
		else if (++n > 8) return 0;
	}
	return 1;
}

static long put_name(DIR *dh, char *buf, int buflen, const char *name, long index)
{
	int tos = dh->flags & TOS_SEARCH, l = rf_strlen(name), i;
	char *d = buf;
	if (!tos) {
		if (buflen < 4) return ENAMETOOLONG;
		*(long *)buf = index;
		d += 4;
		buflen -= 4;
	}
	for (i = 0; i < l && i < buflen - 1; i++) {
		char c = name[i];
		if (tos && c >= 'a' && c <= 'z') c -= 32;   /* TOS names are upper case */
		d[i] = c;
	}
	if (buflen > 0) d[i] = 0;
	return l + 1 > buflen ? ENAMETOOLONG : E_OK;
}

static long rf_readdir(DIR *dh, char *buf, int buflen, fcookie *fc)
{
	node *d = of(&dh->fc), *c;
	long last = *(long *)dh->fsstuff;
	if (dh->fsstuff[4] == 0) {
		dh->fsstuff[4] = 1;
		cookie(fc, d);
		dh->index++;
		return put_name(dh, buf, buflen, ".", d->serial);
	}
	if (dh->fsstuff[4] == 1) {
		dh->fsstuff[4] = 2;
		cookie(fc, d->parent ? d->parent : d);
		dh->index++;
		return put_name(dh, buf, buflen, "..", (d->parent ? d->parent : d)->serial);
	}
	/* the first entry after the last one returned (entries are kept in
	 * the order of their serial numbers, so deleting entries while
	 * reading doesn't make it skip any) */
	for (c = d->child; c; c = c->next) {
		if (c->serial <= last) continue;
		if ((dh->flags & TOS_SEARCH) && !tos_name(c->name)) { last = c->serial; continue; }
		break;
	}
	*(long *)dh->fsstuff = c ? c->serial : last;
	if (!c) return ENMFIL;
	cookie(fc, c);
	dh->index++;
	return put_name(dh, buf, buflen, c->name, c->serial);
}

static long rf_rewinddir(DIR *dh) { return rf_opendir(dh, dh->flags); }

static long rf_closedir(DIR *dh) { (void)dh; return E_OK; }

static long rf_pathconf(fcookie *dir, int which)
{
	(void)dir;
	switch (which) {
	case -1: return 6;
	case 0: return 0x7fffffffL;            /* open files: unlimited */
	case 1: return 1;                      /* links */
	case 2: return 128;                    /* path length */
	case 3: return NAMEMAX;                /* name length */
	case 4: return 0x7fffffffL;            /* atomic writes */
	case 5: return 0;                      /* long names are an error */
	case 6: return 2;                      /* case insensitive, kept */
	}
	return EINVFN;
}

static long rf_dfree(fcookie *dir, long *buf)
{
	/* The disk is as big as the machine's RAM (phystop), less what it
	 * holds.  (Asking the kernel's Malloc(-1) for the free memory from
	 * here crashed MiNT 1.08, so no GEMDOS call is made.) */
	long ram = *(volatile long *)0x42e, fr;
	(void)dir;
	fr = ram - used;
	if (fr < 0) fr = 0;
	buf[0] = fr >> 10;                         /* free clusters of 1K */
	buf[1] = ram >> 10;                        /* total */
	buf[2] = 512;                              /* bytes per sector */
	buf[3] = 2;                                /* sectors per cluster */
	return E_OK;
}

static long rf_writelabel(fcookie *dir, const char *name) { (void)dir; (void)name; return EACCDN; }

static long rf_readlabel(fcookie *dir, char *name, int namelen)
{
	if (of(dir) != root_node) return EFILNF;
	if (namelen < 4) return ENAMETOOLONG;
	rf_copy(name, "RAM", namelen);
	return E_OK;
}

static long rf_symlink(fcookie *dir, const char *name, const char *to) { (void)dir; (void)name; (void)to; return EINVFN; }
static long rf_readlink(fcookie *fc, char *buf, int len) { (void)fc; (void)buf; (void)len; return EINVFN; }
static long rf_hardlink(fcookie *a, const char *b, fcookie *c, const char *d) { (void)a; (void)b; (void)c; (void)d; return EINVFN; }
static long rf_fscntl(fcookie *dir, const char *name, int cmd, long arg) { (void)dir; (void)name; (void)cmd; (void)arg; return EINVFN; }
static long rf_dskchng(int drv) { (void)drv; return 0; }

static long rf_release(fcookie *fc)
{
	node *n = of(fc);
	if (n && n->refs > 0) n->refs--;
	if (n) maybe_free(n);
	return E_OK;
}

static long rf_dupcookie(fcookie *dst, fcookie *src)
{
	*dst = *src;
	of(src)->refs++;
	return E_OK;
}

static long rf_none(void) { return EINVFN; }

FILESYS ftab = {
	0, FS_NOXBIT | FS_LONGPATH,
	rf_root, rf_lookup, rf_creat, rf_getdev, rf_getxattr, rf_chattr, rf_chown, rf_chmode,
	rf_mkdir, rf_rmdir, rf_remove, rf_getname, rf_rename, rf_opendir, rf_readdir,
	rf_rewinddir, rf_closedir, rf_pathconf, rf_dfree, rf_writelabel, rf_readlabel,
	rf_symlink, rf_readlink, rf_hardlink, rf_fscntl, rf_dskchng, rf_release, rf_dupcookie,
	rf_none, (long (*)(fcookie *, const char *, ulong))rf_none, (long (*)(int))rf_none,
	(long (*)(fcookie *, void *))rf_none,
	0, 0, 0, 0, 0, 0, 0
};

/* ---------------------------------------------------------------- */
/* open files                                                         */
/* ---------------------------------------------------------------- */
static long rf_open(FILEPTR *f)
{
	node *n = of(&f->fc);
	if ((n->mode & S_IFMT) == S_IFDIR) return EACCDN;
	n->opens++;
	if (f->flags & O_TRUNC) {
		n->size = 0;
		now(&n->time, &n->date);
	}
	f->pos = 0;
	return E_OK;
}

static long rf_write(FILEPTR *f, const char *buf, long bytes)
{
	node *n = of(&f->fc);
	long r;
	if (bytes <= 0) return 0;
	r = grow(n, f->pos + bytes);
	if (r < 0) return r;
	memcpy(n->data + f->pos, buf, bytes);
	f->pos += bytes;
	if (f->pos > n->size) n->size = f->pos;
	now(&n->time, &n->date);
	n->attr |= FA_CHANGED;
	return bytes;
}

static long rf_read(FILEPTR *f, char *buf, long bytes)
{
	node *n = of(&f->fc);
	long left = n->size - f->pos;
	if (left <= 0 || bytes <= 0) return 0;
	if (bytes > left) bytes = left;
	memcpy(buf, n->data + f->pos, bytes);
	f->pos += bytes;
	return bytes;
}

static long rf_lseek(FILEPTR *f, long where, int whence)
{
	node *n = of(&f->fc);
	long p = where;
	if (whence == 1) p += f->pos;
	else if (whence == 2) p += n->size;
	else if (whence != 0) return EINVFN;
	if (p < 0) return ERANGE;
	f->pos = p;
	return p;
}

static long rf_ioctl(FILEPTR *f, int mode, void *buf)
{
	node *n = of(&f->fc);
	switch ((ushort)mode) {
	case 0x4601:                                   /* FIONREAD */
		*(long *)buf = n->size > f->pos ? n->size - f->pos : 0;
		return E_OK;
	case 0x4602:                                   /* FIONWRITE */
		*(long *)buf = 0x7fffffffL;
		return E_OK;
	case 0x4604: {                                 /* FTRUNCATE */
		long sz = *(long *)buf;
		if (sz < 0) return ERANGE;
		if (sz > n->size) { long r = grow(n, sz); if (r < 0) return r; }
		n->size = sz;
		now(&n->time, &n->date);
		return E_OK;
	}
	}
	return EINVFN;
}

static long rf_datime(FILEPTR *f, ushort *tp, int rwflag)
{
	node *n = of(&f->fc);
	if (rwflag) { n->time = tp[0]; n->date = tp[1]; }
	else { tp[0] = n->time; tp[1] = n->date; }
	return E_OK;
}

static long rf_close(FILEPTR *f, int pid)
{
	node *n = of(&f->fc);
	(void)pid;
	if (f->links <= 0) {
		if (n->opens > 0) n->opens--;
		if (!n->opens) trim(n);
		maybe_free(n);
	}
	return E_OK;
}

static long rf_select(FILEPTR *f, long proc, int mode) { (void)f; (void)proc; (void)mode; return 1; }
static void rf_unselect(FILEPTR *f, long proc, int mode) { (void)f; (void)proc; (void)mode; }

DEVDRV devtab = {
	rf_open, rf_write, rf_read, rf_lseek, rf_ioctl, rf_datime, rf_close, rf_select, rf_unselect,
	{ 0, 0, 0 }
};

/* ---------------------------------------------------------------- */
/* starting                                                           */
/* ---------------------------------------------------------------- */
static long init_root(void)
{
	root_node = rf_alloc(sizeof *root_node);
	if (!root_node) return -1;
	memset(root_node, 0, sizeof *root_node);
	root_node->mode = S_IFDIR | 0777;
	root_node->serial = next_serial++;
	now(&root_node->time, &root_node->date);
	return 0;
}

/* a boot message, through the kernel's own GEMDOS table (an .XFS must
 * not call GEMDOS itself) */
static void boot_msg(const char *s)
{
	ker->dos_tab[0x09](s);                     /* Cconws */
}

/* loaded .XFS: claim a free drive, R: or the next free one below it */
static FILESYS *as_xfs(struct kerinfo *k)
{
	volatile ulong *drvbits = (ulong *)0x4c2;
	static char msg[] = "RAMFS: RAM disk on X: (U:\\X)\r\n";
	int d;
	ker = k;
	if (k->maj_version < 1 && k->min_version < 97) {
		boot_msg("RAMFS: this MiNT is too old (0.97 or later needed)\r\n");
		return 0;
	}
	for (d = 'R' - 'A'; d >= 'D' - 'A'; d--) if (!(*drvbits & (1UL << d))) break;
	if (d < 'D' - 'A') {
		boot_msg("RAMFS: no free drive letter from D: to R:\r\n");
		return 0;
	}
	if (init_root() < 0) {
		boot_msg("RAMFS: not enough memory\r\n");
		return 0;
	}
	my_drv = d;
	*drvbits |= 1UL << d;
	{
		char *c;
		for (c = msg; *c; c++) if (*c == 'X') *c = (char)('A' + d);
	}
	boot_msg(msg);
	return &ftab;
}

/* GEMDOS calls for the program (no C library) */
static long gd_dcntl(short cmd, const char *name, long arg)
{
	register long r __asm__("d0");
	__asm__ volatile(
		"move.l %3,-(%%sp)\n\t"
		"move.l %2,-(%%sp)\n\t"
		"move.w %1,-(%%sp)\n\t"
		"move.w #0x130,-(%%sp)\n\t"
		"trap #1\n\t"
		"lea 12(%%sp),%%sp"
		: "=r"(r) : "g"(cmd), "g"(name), "g"(arg) : "d1", "d2", "a0", "a1", "a2", "memory", "cc");
	return r;
}

static long gd_fxattr(short flag, const char *name, XATTR *x)
{
	register long r __asm__("d0");
	__asm__ volatile(
		"move.l %3,-(%%sp)\n\t"
		"move.l %2,-(%%sp)\n\t"
		"move.w %1,-(%%sp)\n\t"
		"move.w #0x12c,-(%%sp)\n\t"
		"trap #1\n\t"
		"lea 12(%%sp),%%sp"
		: "=r"(r) : "g"(flag), "g"(name), "g"(x) : "d1", "d2", "a0", "a1", "a2", "memory", "cc");
	return r;
}

static void gd_cconws(const char *s)
{
	__asm__ volatile(
		"move.l %0,-(%%sp)\n\t"
		"move.w #9,-(%%sp)\n\t"
		"trap #1\n\t"
		"addq.l #6,%%sp"
		: : "g"(s) : "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc");
}

static void gd_pterm(short code)
{
	__asm__ volatile(
		"move.w %0,-(%%sp)\n\t"
		"move.w #0x4c,-(%%sp)\n\t"
		"trap #1"
		: : "g"(code) : "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc");
	for (;;) ;
}

static void gd_ptermres(long keep, short code)
{
	__asm__ volatile(
		"move.w %1,-(%%sp)\n\t"
		"move.l %0,-(%%sp)\n\t"
		"move.w #0x31,-(%%sp)\n\t"
		"trap #1"
		: : "g"(keep), "g"(code) : "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc");
	for (;;) ;
}

struct basepage {
	long p_lowtpa, p_hitpa, p_tbase, p_tlen, p_dbase, p_dlen, p_bbase, p_blen;
	char *p_dta;
	void *p_parent;
	long p_resrvd0;
	char *p_env;
	char p_resrvd1[80];
	char p_cmdlin[128];
};

/* a number as text, for messages */
static char *dec(long v, char *buf)
{
	/* (no division: a 68000 needs a library routine for that) */
	static const ulong p10[10] = { 1000000000UL, 100000000UL, 10000000UL, 1000000UL, 100000UL,
	                               10000UL, 1000UL, 100UL, 10UL, 1UL };
	ulong u = v < 0 ? (ulong)-v : (ulong)v;
	int i = 0, k, started = 0;
	if (v < 0) buf[i++] = '-';
	for (k = 0; k < 10; k++) {
		char d = '0';
		while (u >= p10[k]) { u -= p10[k]; d++; }
		if (d != '0' || started || k == 9) { buf[i++] = d; started = 1; }
	}
	buf[i] = 0;
	return buf;
}

/* run as a program: add the file system to the running kernel as U:\RAM */
static void as_prg(BASEPAGE *bp)
{
	static struct fs_descr descr;
	XATTR x;
	long r;
	int verbose = bp->p_cmdlin[0] > 0 && bp->p_cmdlin[1] == '-' && bp->p_cmdlin[2] == 'v';
	if (gd_fxattr(0, "u:\\ram", &x) == 0) {
		if (verbose) gd_cconws("RAMFS: U:\\RAM is already there\r\n");
		gd_pterm(0);
	}
	descr.file_system = &ftab;
	r = gd_dcntl((short)FS_INSTALL, "u:\\", (long)&descr);
	if (r <= 0 || ((struct kerinfo *)r)->maj_version != 1) {
		/* 0 may mean "installed" on a kernel that doesn't hand out its
		 * kerinfo: take ourselves out again before going */
		if (r == 0) gd_dcntl((short)FS_UNINSTALL, "u:\\", (long)&descr);
		if (verbose) {
			char num[16];
			gd_cconws("RAMFS: this MiNT can't add a file system while running (Dcntl FS_INSTALL: ");
			gd_cconws(dec(r, num));
			gd_cconws(");\r\n       copy RAMFS.XFS to \\MULTITOS (MultiTOS) or \\MINT and reboot: it becomes R:\r\n");
		}
		gd_pterm(1);
	}
	ker = (struct kerinfo *)r;
	if (init_root() < 0) {
		gd_dcntl((short)FS_UNINSTALL, "u:\\", (long)&descr);
		gd_pterm(1);
	}
	r = gd_dcntl((short)FS_MOUNT, "u:\\ram", (long)&descr);
	if (r < 0) {
		gd_dcntl((short)FS_UNINSTALL, "u:\\", (long)&descr);
		if (verbose) gd_cconws("RAMFS: can't make U:\\RAM\r\n");
		gd_pterm(1);
	}
	my_drv = descr.dev_no;
	if (verbose) gd_cconws("RAMFS: RAM disk on U:\\RAM\r\n");
	/* stay: the code, the data and the basepage */
	gd_ptermres(256 + bp->p_tlen + bp->p_dlen + bp->p_blen, 0);
}

