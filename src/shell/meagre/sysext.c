/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * sysext.c - the MeagREDOS system commands kept as programs in SYS:C:
 * Avail, Info, CPU, Format, Install, DiskChange, Relabel, SetClock,
 * Reboot, RequestChoice, RequestFile, RequestString, Clip.
 */
#ifdef __MINT__
#include <gem.h>
#endif
#include "sysbase.c"
#ifdef HOST_KERNEL
#include "../../cmds/meminfo.h"
#endif /* HOST_KERNEL */

/* ---------------------------------------------------------------- */
/* AVAIL / INFO                                                      */
/* ---------------------------------------------------------------- */
#ifdef __MINT__
#ifndef HOST_KERNEL
static long a_free_mem(short type, long *largest)
#else /* HOST_KERNEL */
static unsigned long a_free_mem(short type, unsigned long *largest)
#endif /* HOST_KERNEL */
{
	void *blk[48];
#ifndef HOST_KERNEL
	long tot = 0;
#else /* HOST_KERNEL */
	unsigned long tot = 0;
#endif /* HOST_KERNEL */
	int n = 0;
	*largest = Mxalloc(-1L, type);
#ifndef HOST_KERNEL
	if (*largest < 0) *largest = 0;
#else /* HOST_KERNEL */
	if (*largest > (unsigned long)-1000L) *largest = 0;
#endif /* HOST_KERNEL */
	while (n < 48) {
#ifndef HOST_KERNEL
		long sz = Mxalloc(-1L, type), p;
		if (sz < 16) break;
#else /* HOST_KERNEL */
		unsigned long sz = Mxalloc(-1L, type);
		long p;
		if (sz < 16 || sz > (unsigned long)-1000L) break;
#endif /* HOST_KERNEL */
		p = Mxalloc(sz, type);
#ifndef HOST_KERNEL
		if (p <= 0) break;
#else /* HOST_KERNEL */
		if (p <= 0 && p > -1000) break;
#endif /* HOST_KERNEL */
		blk[n++] = (void *)p;
		tot += sz;
	}
	while (n--) Mfree(blk[n]);
	return tot;
}
#endif

static int c_avail(rargs *r, const char *al)
{
#ifndef HOST_KERNEL
	long chip_free = 0, chip_max = 0, chip_big = 0, fast_free = 0, fast_max = 0, fast_big = 0;
#else /* HOST_KERNEL */
	unsigned long chip_free = 0, chip_max = 0, chip_big = 0, fast_free = 0, fast_max = 0, fast_big = 0;
	memkb m;
#endif /* HOST_KERNEL */
	(void)al;
#ifdef __MINT__
	{
#ifndef HOST_KERNEL
		long top = Supexec(a_ramtop_super);
#else /* HOST_KERNEL */
		unsigned long top = Supexec(a_ramtop_super);
#endif /* HOST_KERNEL */
		chip_free = a_free_mem(0, &chip_big);
		chip_max = Supexec(a_phystop_super);
		fast_free = a_free_mem(1, &fast_big);
#ifndef HOST_KERNEL
		fast_max = top > 0x1000000L ? top - 0x1000000L : 0;
#else /* HOST_KERNEL */
		fast_max = top > 0x1000000UL ? top - 0x1000000UL : 0;
		if (mem_kb(&m) && m.all > 2097152L)      /* (ramtop says less than there is then) */
			fast_max = (unsigned long)m.all * 1024 - chip_max;
#endif /* HOST_KERNEL */
		if (fast_max < fast_free) fast_max = fast_free;
	}
#else
	{
		/* a host test build: the machine's memory */
		long pages = sysconf(_SC_PHYS_PAGES), avail = sysconf(_SC_AVPHYS_PAGES), ps = sysconf(_SC_PAGESIZE);
		chip_max = pages > 0 ? pages * (ps / 1024) * 1024 : 0;
		chip_free = avail > 0 ? avail * (ps / 1024) * 1024 : 0;
		chip_big = chip_free;
	}
#endif
#ifndef HOST_KERNEL
	if (ra_sw(r, "CHIP")) { printf("%ld\n", chip_free); return 0; }
	if (ra_sw(r, "FAST")) { printf("%ld\n", fast_free); return 0; }
	if (ra_sw(r, "TOTAL")) { printf("%ld\n", chip_free + fast_free); return 0; }
	printf("Type   Available    In-Use   Maximum   Largest\n");
	printf("chip  %10ld%10ld%10ld%10ld\n", chip_free, chip_max - chip_free, chip_max, chip_big);
	printf("fast  %10ld%10ld%10ld%10ld\n", fast_free, fast_max - fast_free, fast_max, fast_big);
	printf("total %10ld%10ld%10ld%10ld\n", chip_free + fast_free, chip_max + fast_max - chip_free - fast_free,
#else /* HOST_KERNEL */
	if (ra_sw(r, "CHIP")) { printf("%lu\n", chip_free); return 0; }
	if (ra_sw(r, "FAST")) { printf("%lu\n", fast_free); return 0; }
	if (ra_sw(r, "TOTAL")) { printf("%lu\n", chip_free + fast_free); return 0; }
	printf("Type    Available     In-Use    Maximum    Largest\n");
	printf("chip   %10lu %10lu %10lu %10lu\n", chip_free, chip_max - chip_free, chip_max, chip_big);
	printf("fast   %10lu %10lu %10lu %10lu\n", fast_free, fast_max - fast_free, fast_max, fast_big);
	printf("total  %10lu %10lu %10lu %10lu\n", chip_free + fast_free, chip_max + fast_max - chip_free - fast_free,
#endif /* HOST_KERNEL */
	       chip_max + fast_max, chip_big > fast_big ? chip_big : fast_big);
#ifdef HOST_KERNEL
	if (mem_kb(&m) && m.all64 > 0)  /* in KB, as it may be more than 4 GB */
		printf("64-bit %9ldK %9ldK %9ldK\n", m.left64, m.all64 - m.left64, m.all64);
#endif /* HOST_KERNEL */
	printf("(chip = ST RAM, fast = TT/alternate RAM)\n");
	return 0;
}

static void a_kmg(double bytes, char *out)
{
	if (bytes < 10000.0 * 1024) sprintf(out, "%.0fK", bytes / 1024);
	else if (bytes < 10000.0 * 1024 * 1024) sprintf(out, "%.0fM", bytes / (1024.0 * 1024));
	else sprintf(out, "%.0fG", bytes / (1024.0 * 1024 * 1024));
}

static int a_info_drive(int letter)
{
	double total, freeb;
	char s1[16], s2[16], s3[16], lab[64];
#ifdef __MINT__
	_DISKINFO di;
	if (Dfree(&di, letter - 'A' + 1) < 0) {
		printf("%c:      No disk present\n", letter);
		return 0;
	}
	total = (double)di.b_total * di.b_secsiz * di.b_clsiz;
	freeb = (double)di.b_free * di.b_secsiz * di.b_clsiz;
#else
	struct statvfs sv;
	if (statvfs("/", &sv) < 0) return -1;
	total = (double)sv.f_blocks * sv.f_frsize;
	freeb = (double)sv.f_bavail * sv.f_frsize;
#endif
	a_kmg(total, s1); a_kmg(total - freeb, s2); a_kmg(freeb, s3);
	if (!a_drive_label(letter, lab, sizeof lab)) strcpy(lab, "");
	printf("%c:     %7s %7s %7s %3d%%    0  Read/Write %s\n", letter, s1, s2, s3,
	       total > 0 ? (int)((total - freeb) * 100 / total) : 0, lab);
	return 0;
}

static int c_info(rargs *r, const char *al)
{
	const char *dev = ra_str(r, "DEVICE");
	long map = a_drvmap();
	int i;
	(void)al;
	printf("\nMounted disks:\nUnit      Size    Used    Free Full Errs   Status   Name\n");
	if (dev) {
		char *h = a_path_or_fault(dev, "INFO");
		int letter;
		if (!h) return A_ERROR;
		letter = (h[1] == ':') ? toupper((unsigned char)h[0]) : 'C';
		free(h);
		a_info_drive(letter);
	} else {
		for (i = 2; i < 26; i++) if ((map & (1L << i)) && i != 'U' - 'A') a_info_drive('A' + i);
		printf("(floppies A: B: are shown with INFO DF0: / INFO A:)\n");
	}
	printf("\n");
	return 0;
}

static int c_cpu(rargs *r, const char *al)
{
	int i, any = 0;
	(void)al;
	for (i = 0; i < r->n; i++) if (r->set[i]) any = 1;
#ifdef __MINT__
	{
		long cpu = 0, fpu = 0;
		const char *f = "";
		a_cookie("_CPU", &cpu);
		if (a_cookie("_FPU", &fpu)) {
			switch ((fpu >> 16) & 0xffff) {
			case 0: break;
			case 1: f = " SFP004"; break;
			case 2: case 3: case 4: case 5: f = " 68881"; break;
			case 6: case 7: f = " 68882"; break;
			case 8: case 9: f = " 68040 FPU"; break;
			default: f = " FPU"; break;
			}
		}
		printf("System: 680%02ld%s\n", cpu, f);
	}
#else
	printf("System: host build\n");
#endif
	if (any) { fprintf(stderr, "CPU: MiNT manages the caches; they can't be changed from here\n"); return A_WARN; }
	return 0;
}

/* ---------------------------------------------------------------- */
/* disks: FORMAT / INSTALL / DISKCHANGE / RELABEL                    */
/* ---------------------------------------------------------------- */
static int a_drive_of(const char *arg)
{
	char *h = a_path(arg);
	int d = -1;
	if (h && isalpha((unsigned char)h[0]) && h[1] == ':') d = toupper((unsigned char)h[0]);
	free(h);
	return d;
}

static __attribute__((unused)) int a_confirm(const char *msg)
{
	char ans[16];
	printf("%s", msg);
	fflush(stdout);
	if (a_read_answer(ans, sizeof ans) < 0 || got_int) { got_int = 0; return 0; }
	return 1;
}

static int c_format(rargs *r, const char *al)
{
	int d = a_drive_of(ra_str(r, "DRIVE"));
	(void)al;
	if (d != 'A' && d != 'B') { fprintf(stderr, "FORMAT: only floppy drives DF0: (A:) and DF1: (B:) can be formatted\n"); return A_ERROR; }
#ifdef __MINT__
	{
		const char *name = ra_str(r, "NAME");
		int dev = d - 'A', hd = ra_sw(r, "HD"), spt = hd ? 18 : 9, sides = 2, tracks = 80, t, s, rc = 0;
		char msg[120];
		unsigned char *buf;
		int bps, res, nfats, ndirs, spf, rootsecs, ls, last;
		unsigned char media;
		snprintf(msg, sizeof msg, "Insert disk to be initialized in drive %c: (DF%d:) and press RETURN, or ^C to stop ", d, dev);
		if (!a_confirm(msg)) { printf("\n"); return A_WARN; }
		buf = (unsigned char *)Mxalloc(spt * 1024L + 1024, 0);
		if ((long)buf <= 0) { a_fault("FORMAT", 103); return A_FAIL; }
		Dlock(1, dev);
		if (!ra_sw(r, "QUICK")) {
			for (t = 0; t < tracks && !rc; t++) {
				printf("\rFormatting cylinder %d, %d to go ", t, tracks - t - 1);
				fflush(stdout);
				for (s = 0; s < sides; s++) {
					long e = Flopfmt(buf, 0L, dev, spt, t, s, 1, 0x87654321L, 0xE5E5);
					if (e < 0) { printf("\nFORMAT: error %ld on cylinder %d side %d\n", e, t, s); rc = A_FAIL; break; }
				}
				if (got_int) { got_int = 0; printf("\n***Break\n"); rc = A_WARN; }
			}
			printf("\n");
		}
		if (!rc) {
			printf("Initializing disk...\n");
			memset(buf, 0, 512);
			Protobt(buf, (long)time(0) & 0xffffffL, hd ? 4 : 3, 0);
			bps = buf[11] | (buf[12] << 8);
			res = buf[14] | (buf[15] << 8);
			nfats = buf[16];
			ndirs = buf[17] | (buf[18] << 8);
			media = buf[21];
			spf = buf[22] | (buf[23] << 8);
			if (bps != 512 || !nfats || !spf) { fprintf(stderr, "FORMAT: unexpected boot sector layout\n"); rc = A_FAIL; }
			if (!rc && Flopwr(buf, 0L, dev, 1, 0, 0, 1) < 0) { fprintf(stderr, "FORMAT: can't write the boot sector\n"); rc = A_FAIL; }
			rootsecs = (ndirs * 32 + 511) / 512;
			last = res + nfats * spf + rootsecs;
			for (ls = res; ls < last && !rc; ls++) {
				memset(buf, 0, 512);
				if ((ls - res) % spf == 0 && ls < res + nfats * spf) { buf[0] = media; buf[1] = 0xff; buf[2] = 0xff; }
				if (ls == res + nfats * spf && name && *name) {    /* volume label in the root directory */
					int k;
					memset(buf, ' ', 11);
					for (k = 0; k < 11 && name[k]; k++) buf[k] = toupper((unsigned char)name[k]);
					buf[11] = 0x08;
				}
				if (Flopwr(buf, 0L, dev, ls % spt + 1, ls / (spt * sides), (ls / spt) % sides, 1) < 0) {
					fprintf(stderr, "FORMAT: write error on sector %d\n", ls);
					rc = A_FAIL;
				}
			}
		}
		Dlock(0, dev);
		Mfree(buf);
		return rc;
	}
#else
	(void)r;
	fprintf(stderr, "FORMAT: only on the Atari\n");
	return A_ERROR;
#endif
}

static int c_install(rargs *r, const char *al)
{
	int d = a_drive_of(ra_str(r, "DRIVE"));
	(void)al;
	if (d < 0) { a_fault("INSTALL", 218); return A_ERROR; }
	if ((d != 'A' && d != 'B') && !ra_sw(r, "CHECK")) {
		fprintf(stderr, "INSTALL: only floppy boot sectors are changed; CHECK works on any drive\n");
		return A_ERROR;
	}
#ifdef __MINT__
	{
		unsigned short *w = (unsigned short *)Mxalloc(1024, 0);
		unsigned short sum = 0;
		int i, dev = d - 'A';
		long e;
		if ((long)w <= 0) { a_fault("INSTALL", 103); return A_FAIL; }
		e = (d == 'A' || d == 'B') ? Floprd(w, 0L, dev, 1, 0, 0, 1) : Rwabs(0, w, 1, 0, dev);
		if (e < 0) { fprintf(stderr, "INSTALL: can't read the boot sector of %c: (error %ld)\n", d, e); Mfree(w); return A_FAIL; }
		for (i = 0; i < 256; i++) sum += w[i];
		if (ra_sw(r, "CHECK")) {
			Mfree(w);
			if (sum == 0x1234) { printf("Executable boot sector (boot code or a boot sector virus)\n"); return A_WARN; }
			printf("No boot code - a normal disk\n");
			return 0;
		}
		if (sum != 0x1234) { printf("No boot code on %c: - nothing to change\n", d); Mfree(w); return 0; }
		w[255]++;                                  /* checksum no longer 0x1234: not executable */
		e = Flopwr(w, 0L, dev, 1, 0, 0, 1);
		Mfree(w);
		if (e < 0) { fprintf(stderr, "INSTALL: can't write the boot sector (write protected?)\n"); return A_FAIL; }
		printf("Boot code on %c: switched off\n", d);
		return 0;
	}
#else
	(void)r;
	fprintf(stderr, "INSTALL: only on the Atari\n");
	return A_ERROR;
#endif
}

static int c_diskchange(rargs *r, const char *al)
{
	int d = a_drive_of(ra_str(r, "DEVICE"));
	(void)al;
	if (d < 0) { a_fault("DISKCHANGE", 218); return A_ERROR; }
#ifdef __MINT__
	if (Dlock(1, d - 'A') < 0) { fprintf(stderr, "DISKCHANGE: this MiNT can't force a disk change\n"); return A_WARN; }
	Dlock(0, d - 'A');
#endif
	return 0;
}

static int c_relabel(rargs *r, const char *al)
{
	int d = a_drive_of(ra_str(r, "DRIVE"));
	const char *nm = ra_str(r, "NAME");
	(void)al;
	if (d < 0) { a_fault("RELABEL", 218); return A_ERROR; }
#ifdef __MINT__
	{
		char root[8], old[64], path[80];
		long e;
		sprintf(root, "%c:\\", d);
		e = Dwritelabel(root, nm);
		if (e == 0) return 0;
		/* older kernels: a file with the volume label attribute */
		if (a_drive_label(d, old, sizeof old)) {
			snprintf(path, sizeof path, "%c:\\%s", d, old);
			Fdelete(path);
		}
		snprintf(path, sizeof path, "%c:\\%.11s", d, nm);
		e = Fcreate(path, 0x08);
		if (e < 0) { fprintf(stderr, "RELABEL: can't set the label (error %ld)\n", e); return A_ERROR; }
		Fclose((short)e);
	}
#else
	(void)nm;
	fprintf(stderr, "RELABEL: only on the Atari\n");
	return A_ERROR;
#endif
	return 0;
}

static int c_setclock(rargs *r, const char *al)
{
	(void)al;
#ifdef __MINT__
	if (ra_sw(r, "LOAD")) {
		unsigned long t = Gettime();
		Tsetdate((unsigned short)(t >> 16));
		Tsettime((unsigned short)(t & 0xffff));
		return 0;
	}
	if (ra_sw(r, "SAVE") || ra_sw(r, "RESET")) {
		Settime(((unsigned long)Tgetdate() << 16) | (unsigned short)Tgettime());
		return 0;
	}
	fprintf(stderr, "SETCLOCK: LOAD, SAVE or RESET?\n");
	return A_ERROR;
#else
	(void)r;
	fprintf(stderr, "SETCLOCK: only on the Atari\n");
	return A_ERROR;
#endif
}

#ifdef __MINT__
static int a_cold;
static long a_reset_super(void)
{
	void (*reset)(void) = *(void (* volatile *)(void))0x4L;
	if (a_cold) {
		*(volatile long *)0x420L = 0;          /* memvalid */
		*(volatile long *)0x43aL = 0;          /* memval2 */
		*(volatile long *)0x51aL = 0;          /* memval3 */
	}
	reset();
	return 0;
}
#endif

static int c_reboot(rargs *r, const char *al)
{
	(void)al;
	if (!ra_sw(r, "FORCE")) {
		char ans[8];
		printf("Reboot the computer now? Unsaved work in every program is lost. (y/n) ");
		fflush(stdout);
		a_read_answer(ans, sizeof ans);
		if (ans[0] != 'y' && ans[0] != 'Y') return A_WARN;
	}
#ifdef __MINT__
	sync();
	a_cold = ra_sw(r, "COLD");
	Supexec(a_reset_super);
#else
	printf("(host build: not rebooting)\n");
#endif
	return 0;
}

/* ---------------------------------------------------------------- */
/* GEM: REQUESTCHOICE / REQUESTFILE / REQUESTSTRING / CLIP / WBRUN    */
/* ---------------------------------------------------------------- */
static __attribute__((unused)) void a_alert_text(str *o, const char *s, int maxw, int maxl)
{
	int lines = 0, col = 0;
	const char *p = s;
	while (*p && lines < maxl) {
		const char *w = p;
		int l;
		while (*p && *p != ' ' && *p != '\n') p++;
		l = p - w;
		if (col && col + 1 + l > maxw) { sadd(o, '|'); lines++; col = 0; if (lines >= maxl) break; }
		if (col) { sadd(o, ' '); col++; }
		while (w < p && col < maxw) {
			char c = *w++;
			sadd(o, c == '[' ? '(' : c == ']' ? ')' : c == '|' ? '!' : c);
			col++;
		}
		if (*p == '\n') { sadd(o, '|'); lines++; col = 0; }
		if (*p) p++;
	}
}

static int a_gem_open(void)
{
#ifdef __MINT__
	return appl_init() >= 0;
#else
	return 0;
#endif
}

static int c_requestchoice(rargs *r, const char *al)
{
	strlist *g = ra_multi(r, "GADGETS"), gad;
	int i, choice = 0;
	(void)al;
	linit(&gad);
	for (i = 0; g && i < g->n; i++) {
		const char *p = g->v[i];
		while (*p) {
			const char *e = strchr(p, '|');
			int l = e ? (int)(e - p) : (int)strlen(p);
			char *x = xmalloc(l + 1);
			memcpy(x, p, l); x[l] = 0;
			ladd(&gad, x);
			p = e ? e + 1 : p + l;
		}
	}
	if (!gad.n) ladd(&gad, xstrdup("OK"));
	if (gad.n > 3) { fprintf(stderr, "REQUESTCHOICE: GEM alerts have at most 3 buttons\n"); lfree(&gad); return A_ERROR; }
	if (a_gem_open()) {
#ifdef __MINT__
		str a;
		sinit(&a);
		sadds(&a, "[2][");
		a_alert_text(&a, ra_str(r, "BODY"), 30, 5);
		sadds(&a, "][");
		for (i = 0; i < gad.n; i++) { if (i) sadd(&a, '|'); { char b[12]; snprintf(b, sizeof b, "%.10s", gad.v[i]); sadds(&a, b); } }
		sadd(&a, ']');
		choice = form_alert(gad.n == 1 ? 1 : 0, a.s);
		appl_exit();
		free(a.s);
#endif
	} else {
		char ans[16];
		printf("%s\n%s\n", ra_str(r, "TITLE"), ra_str(r, "BODY"));
		for (i = 0; i < gad.n; i++) printf("  %d) %s\n", i + 1, gad.v[i]);
		printf("Choice? ");
		fflush(stdout);
		a_read_answer(ans, sizeof ans);
		choice = atoi(ans);
		if (choice < 1 || choice > gad.n) choice = gad.n;
	}
	/* MeagREDOS numbering: the rightmost gadget is 0, the others 1, 2, ... */
	printf("%d\n", choice == gad.n ? 0 : choice);
	lfree(&gad);
	return 0;
}

static int c_requestfile(rargs *r, const char *al)
{
	const char *drawer = ra_str(r, "DRAWER"), *file = ra_str(r, "FILE"), *pat = ra_str(r, "PATTERN");
	const char *title = ra_str(r, "TITLE");
	char result[600];
	int ok = 0;
	(void)al;
	result[0] = 0;
	if (a_gem_open()) {
#ifdef __MINT__
		char path[300], name[64], host[400];
		short btn = 0;
		char *h = a_path(drawer ? drawer : "");
		int i;
		if (h && (h[0] == '.' && !h[1])) { free(h); h = 0; }
		if (!h || _unx2dos(h, host, sizeof host) < 0) {
			host[0] = 'A' + Dgetdrv(); host[1] = ':';
			Dgetpath(host + 2, 0);
		}
		free(h);
		{
			char tpat[32] = "*.*";
			if (pat) {
				int k = 0;
				const char *p;
				for (p = pat; *p && k < 30; p++) {
					if (*p == '#' && p[1] == '?') { tpat[k++] = '*'; p++; }
					else if (*p != '(' && *p != ')' && *p != '~' && *p != '#') tpat[k++] = *p;
				}
				tpat[k] = 0;
			}
			snprintf(path, sizeof path, "%s%s%s", host, host[strlen(host) - 1] == '\\' ? "" : "\\", tpat);
		}
		snprintf(name, sizeof name, "%.12s", file ? file : "");
		for (i = 0; name[i]; i++) name[i] = toupper((unsigned char)name[i]);
		wind_update(BEG_UPDATE);
		if (fsel_exinput(path, name, &btn, (char *)(title ? title : "Select a file")) && btn == 1) {
			char *bs = strrchr(path, '\\'), full[600];
			if (bs) bs[1] = 0;
			snprintf(full, sizeof full, "%s%s", path, ra_sw(r, "DRAWERSONLY") ? "" : name);
			a_display(full, result, sizeof result);
			ok = 1;
		}
		wind_update(END_UPDATE);
		appl_exit();
#endif
	} else {
		printf("%s: ", title ? title : "File");
		fflush(stdout);
		ok = a_read_answer(result, sizeof result) > 0;
	}
	(void)file; (void)pat; (void)drawer;
	if (!ok) return A_WARN;
	printf("\"%s\"\n", result);
	return 0;
}

#ifdef __MINT__
enum { RS_BOX, RS_TITLE, RS_BODY, RS_EDIT, RS_OK, RS_CANCEL, RS_N };
static OBJECT rs_tree[RS_N];
static TEDINFO rs_ted;
static char rs_text[61], rs_tmpl[61], rs_valid[61];

static void rs_obj(int i, int type, int flags, long spec, int x, int y, int w, int h)
{
	rs_tree[i].ob_next = i == RS_N - 1 ? RS_BOX : i + 1;
	rs_tree[i].ob_head = rs_tree[i].ob_tail = -1;
	rs_tree[i].ob_type = type;
	rs_tree[i].ob_flags = flags;
	rs_tree[i].ob_state = 0;
	rs_tree[i].ob_spec.index = spec;
	rs_tree[i].ob_x = x; rs_tree[i].ob_y = y; rs_tree[i].ob_width = w; rs_tree[i].ob_height = h;
}
#endif

static int c_requeststring(rargs *r, const char *al)
{
	const char *body = ra_str(r, "BODY"), *title = ra_str(r, "TITLE"), *init = ra_str(r, "TEXT");
	char result[64];
	int ok = 0;
	(void)al;
	result[0] = 0;
	if (a_gem_open()) {
#ifdef __MINT__
		short x, y, w, h, btn;
		int i;
		static char tbuf[50], bbuf[50];
		snprintf(tbuf, sizeof tbuf, "%.44s", title ? title : "Enter text");
		snprintf(bbuf, sizeof bbuf, "%.44s", body);
		snprintf(rs_text, sizeof rs_text, "%.40s", init ? init : "");
		memset(rs_tmpl, '_', 40); rs_tmpl[40] = 0;
		memset(rs_valid, 'X', 40); rs_valid[40] = 0;
		memset(&rs_ted, 0, sizeof rs_ted);
		rs_ted.te_ptext = rs_text; rs_ted.te_ptmplt = rs_tmpl; rs_ted.te_pvalid = rs_valid;
		rs_ted.te_font = 3; rs_ted.te_color = 0x1180; rs_ted.te_txtlen = 41; rs_ted.te_tmplen = 41;
		rs_obj(RS_BOX, G_BOX, 0, 0x00021100L, 0, 0, 48, 9);
		rs_tree[RS_BOX].ob_next = -1; rs_tree[RS_BOX].ob_head = RS_TITLE; rs_tree[RS_BOX].ob_tail = RS_CANCEL;
		rs_tree[RS_BOX].ob_state = OUTLINED;
		rs_obj(RS_TITLE, G_STRING, 0, (long)tbuf, 2, 1, 44, 1);
		rs_obj(RS_BODY, G_STRING, 0, (long)bbuf, 2, 3, 44, 1);
		rs_obj(RS_EDIT, G_FTEXT, EDITABLE, (long)&rs_ted, 4, 5, 40, 1);
		rs_obj(RS_OK, G_BUTTON, SELECTABLE | DEFAULT | EXIT, (long)"OK", 26, 7, 8, 1);
		rs_obj(RS_CANCEL, G_BUTTON, SELECTABLE | EXIT | LASTOB, (long)"Cancel", 36, 7, 10, 1);
		for (i = 0; i < RS_N; i++) rsrc_obfix(rs_tree, i);
		wind_update(BEG_UPDATE);
		wind_update(BEG_MCTRL);
		form_center(rs_tree, &x, &y, &w, &h);
		form_dial(FMD_START, 0, 0, 0, 0, x, y, w, h);
		objc_draw(rs_tree, RS_BOX, 8, x, y, w, h);
		btn = form_do(rs_tree, RS_EDIT) & 0x7fff;
		form_dial(FMD_FINISH, 0, 0, 0, 0, x, y, w, h);
		wind_update(END_MCTRL);
		wind_update(END_UPDATE);
		appl_exit();
		if (btn == RS_OK) { snprintf(result, sizeof result, "%s", rs_text); ok = 1; }
#endif
	} else {
		printf("%s ", body);
		fflush(stdout);
		a_read_answer(result, sizeof result);
		ok = 1;
	}
	(void)title; (void)init;
	if (!ok) return A_WARN;
	printf("%s\n", result);
	return 0;
}

/* the GEM clipboard: SCRAP.TXT in the clipboard folder */
static int a_clip_file(char *out, int max)
{
#ifdef __MINT__
	char dir[260];
	dir[0] = 0;
	if (appl_init() >= 0) {
		scrp_read(dir);
		if (!dir[0]) {
			strcpy(dir, "C:\\CLIPBRD");
			Dcreate(dir);
			scrp_write(dir);
		}
		appl_exit();
	}
	if (!dir[0]) strcpy(dir, "C:\\CLIPBRD");
	snprintf(out, max, "%s%sSCRAP.TXT", dir, dir[strlen(dir) - 1] == '\\' ? "" : "\\");
#else
	snprintf(out, max, "%s/SCRAP.TXT", a_tmpdir());
#endif
	return 0;
}

static int c_clip(rargs *r, const char *al)
{
	char fn[300];
	long unit = ra_num(r, "UNIT", 0);
	(void)al;
	if (unit != 0) { fprintf(stderr, "CLIP: GEM has one clipboard (unit 0)\n"); return A_ERROR; }
	a_clip_file(fn, sizeof fn);
	if (ra_sw(r, "COUNT")) { printf("%d\n", a_exists(fn) ? 1 : 0); return 0; }
	if (ra_sw(r, "PUT") || ra_str(r, "TEXT")) {
		FILE *f = fopen(fn, "w");
		const char *t = ra_str(r, "TEXT");
		if (!f) { a_fault_errno("CLIP"); return A_ERROR; }
		if (t) fputs(t, f);
		else {
			char buf[512];
			size_t n;
			while ((n = fread(buf, 1, sizeof buf, stdin)) > 0) fwrite(buf, 1, n, f);
		}
		fclose(f);
		return 0;
	}
	{
		FILE *f = fopen(fn, "r");
		int c;
		if (!f) return A_WARN;
		while ((c = getc(f)) != EOF) putchar(c);
		fclose(f);
	}
	return 0;
}

