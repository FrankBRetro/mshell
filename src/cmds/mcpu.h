/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * mcpu.h - the 'MCPU' cookie of MCPU.PRG: CPU time accounting for MagiC
 *
 * MCPU samples the running process 200 times a second (hz).  All counts
 * only ever grow (32 bits: they wrap after about eight months), so a
 * reader takes two samples and works with the differences:
 *
 *   CPU share of a process = d(its ticks) / d(total)
 *   system load            = 1 - d(idle) / d(total)
 *
 * A process is identified by its basepage (pd) and process id (pid).
 * When all slots are taken, the slot of the process that has run least
 * recently is given to a new one.  The structure lives in MCPU's resident
 * memory and may be read at any time (no locking: a count read during a
 * tick is at most one tick old).
 */
#ifndef MCPU_H
#define MCPU_H

#define MCPU_COOKIE  0x4D435055L   /* 'MCPU' */
#define MCPU_VERSION 0x0100
#define MCPU_SLOTS   64

struct mcpu_slot {
	long pd;                       /* basepage, 0 = free slot           */
	short pid;                     /* process id                        */
	short res;
	unsigned long ticks;           /* ticks this process was running    */
	unsigned long last;            /* value of total when it last ran   */
};

struct mcpu {
	long magic;                    /* MCPU_COOKIE                       */
	short version;                 /* MCPU_VERSION                      */
	short nslots;                  /* MCPU_SLOTS                        */
	short hz;                      /* samples per second (200)          */
	short res;
	unsigned long total;           /* all samples taken                 */
	unsigned long idle;            /* samples with nothing running      */
	long *act_pd;                  /* the kernel's variables it reads   */
	long *act_appl;
	struct mcpu_slot slot[MCPU_SLOTS];
};

#endif
