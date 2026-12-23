/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * MCPU.PRG - CPU time accounting for MagiC
 *
 * MagiC keeps no CPU times (Prusage is not implemented, Pwaitpid's rusage
 * is always zero), so ps, top and TaskMan have nothing to show.  MCPU
 * stays resident and, 200 times a second from the system timer (Timer C),
 * notes which process is running:
 *
 *   - the kernel's "act_appl" (from Dcntl(KER_GETINFO), documented for
 *     file systems) is the head of the AES ready list; the dispatcher
 *     clears it while it waits with nothing to run, so then the tick is
 *     idle time;
 *   - otherwise the tick belongs to "act_pd", the running process.
 *
 * The counts are published in the cookie 'MCPU' (struct mcpu, below, and
 * src/cmds/mcpu.h for readers).  Run it from the AUTO folder or start it
 * at any time; a second start says it is already there.  Under MiNT it is
 * not needed (the kernel counts CPU time) and does nothing.
 */
#include <stdio.h>
#include <string.h>
#include <osbind.h>
#include <mintbind.h>
#include "../cmds/mcpu.h"

long _stksize = 4096;                 /* keep the resident part small */
extern unsigned long _PgmSize;        /* MiNTLib: basepage to the top of the stack */

static struct mcpu mcpu;

/* the Timer C handler: XBRA header, our C function, then the old one */
extern void mcpu_int(void) __asm__("mcpu_int_");
extern long mcpu_old __asm__("mcpu_old_");
void mcpu_tick(void) __asm__("mcpu_tick_");

__asm__(
	"	.text\n"
	"	.even\n"
	"	.ascii	\"XBRAMCPU\"\n"
	"mcpu_old_:\n"
	"	.long	0\n"
	"mcpu_int_:\n"
	"	movem.l	%d0-%d2/%a0-%a2,-(%sp)\n"
	"	jsr	mcpu_tick_\n"
	"	movem.l	(%sp)+,%d0-%d2/%a0-%a2\n"
	"	move.l	mcpu_old_,-(%sp)\n"
	"	rts\n"
);

/* runs in the interrupt: nothing but plain memory accesses */
void mcpu_tick(void)
{
	long pd;
	short pid;
	int i, freei = -1, oldi = 0;
	unsigned long oldest = 0xffffffffUL;
	struct mcpu_slot *s;

	mcpu.total++;
	if (*mcpu.act_appl == 0) {            /* the dispatcher has nothing to run */
		mcpu.idle++;
		return;
	}
	pd = *mcpu.act_pd;
	if (pd == 0 || (pd & 1)) { mcpu.idle++; return; }
	pid = *(short *)(pd + 0x28);           /* basepage p_procid */
	for (i = 0, s = mcpu.slot; i < MCPU_SLOTS; i++, s++) {
		if (s->pd == pd && s->pid == pid) {
			s->ticks++;
			s->last = mcpu.total;
			return;
		}
		if (!s->pd) { if (freei < 0) freei = i; }
		else if (s->last < oldest) { oldest = s->last; oldi = i; }
	}
	/* a process we haven't seen: a free slot, or the one idle longest */
	s = &mcpu.slot[freei >= 0 ? freei : oldi];
	s->pd = pd;
	s->pid = pid;
	s->ticks = 1;
	s->last = mcpu.total;
}

static long cookie_val;

static long find_cookie(void)        /* supervisor; id in cookie_val */
{
	long *jar = *(long **)0x5a0L, id = cookie_val;
	if (!jar) return 0;
	for (; jar[0]; jar += 2) if (jar[0] == id) { cookie_val = jar[1]; return 1; }
	return 0;
}

static long install(void)            /* supervisor */
{
	long *jar = *(long **)0x5a0L;
	int n = 0;
	if (!jar) return -1;
	while (jar[2 * n]) n++;
	if (n + 1 >= jar[2 * n + 1]) return -2;          /* the jar is full */
	mcpu_old = *(long *)0x114L;
	*(long *)0x114L = (long)mcpu_int;
	jar[2 * n + 2] = 0;                              /* the end marker moves on */
	jar[2 * n + 3] = jar[2 * n + 1];
	jar[2 * n] = MCPU_COOKIE;
	jar[2 * n + 1] = (long)&mcpu;
	return 0;
}

/* -q (as MultiShell starts it): no messages, the GEM screen is in use */
static int quiet;
#define say(...) (quiet ? 0 : printf(__VA_ARGS__))

int main(int argc, char **argv)
{
	long kernel, r;
	quiet = argc > 1 && !strcmp(argv[1], "-q");

	cookie_val = 0x4D616758L;                        /* 'MagX' */
	if (!Supexec(find_cookie)) {
		say("MCPU: only needed under MagiC (MiNT counts CPU time itself).\n");
		return 0;
	}
	cookie_val = MCPU_COOKIE;
	if (Supexec(find_cookie)) {
		say("MCPU: already installed.\n");
		return 0;
	}
	kernel = Dcntl(0x0100, 0L, 0L);                  /* KER_GETINFO */
	if (kernel <= 0) kernel = Dcntl(0x6d00, 0L, 0L); /* MX_KER_GETINFO */
	if (kernel <= 0 || (kernel & 1)) {
		say("MCPU: this MagiC has no kernel information (KER_GETINFO).\n");
		return 1;
	}
	memset(&mcpu, 0, sizeof mcpu);
	mcpu.magic = MCPU_COOKIE;
	mcpu.version = MCPU_VERSION;
	mcpu.nslots = MCPU_SLOTS;
	mcpu.hz = 200;
	mcpu.act_pd = *(long **)(kernel + 14);           /* MX_KERNEL.act_pd */
	mcpu.act_appl = *(long **)(kernel + 18);         /* MX_KERNEL.act_appl */
	r = Supexec(install);
	if (r < 0) {
		say(r == -2 ? "MCPU: the cookie jar is full.\n" : "MCPU: no cookie jar.\n");
		return 1;
	}
	say("MCPU %d.%d installed: CPU times for ps, top and TaskMan.\n",
	       MCPU_VERSION >> 8, MCPU_VERSION & 0xff);
	fflush(stdout);
	Ptermres(_PgmSize, 0);
	return 0;
}
