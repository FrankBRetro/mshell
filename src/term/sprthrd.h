/*
 * sprthrd.h - threads of a program under SpriNT, on the ST as on SpriNTtoMac
 *
 * SpriNT. Copyright (C) 2026 Francis C Bullen
 * SPDX-License-Identifier: MIT
 *
 * Under TOS and MultiTOS there are none: thr_there() first.
 *
 * The first thread is the process: windows, menus and events belong to it.  All of them may
 * call GEMDOS, the BIOS and the VDI; memory, files and folders belong to the program.
 * To our AES another thread is a program of its own, for as long as the call lasts: it may
 * send a message to the first one (thr_message() below) or show an alert.  But the usual
 * AES and VDI libraries keep their arrays in one place for all: use calls with arrays of
 * your own (the mt_...() of gemlib), or take a mutex around them.
 * When the first one ends, or any of them says Pterm() or crashes, the program ends.
 * A program with more than one thread cannot Pfork() (EACCDN); Pvfork() and Pexec() it can.
 */
#ifndef SPRTHRD_H
#define SPRTHRD_H

#define THREAD_DETACHED 1
/* The program is made for threads that run at the same time, on several processors
 * (SpriNTtoMac; elsewhere it means nothing).  The mutex, conditions and semaphores below are
 * right there; "x++" of two threads on one variable is not, also if it is one instruction:
 * take a mutex, or CAS.  What is written before thr_unlock() is seen after thr_lock(). */
#define THREAD_PARALLEL 2
#define THR_FOREVER     (-1L)
#define THR_EINVFN      (-32L)
#define THR_ERANGE      (-64L)
#define THR_EINTR       (-128L)
#define THR_ETIMEDOUT   (-320L)
#define THR_EAGAIN      (-326L)

/* entry(arg) on a stack of 'size' bytes; stack 0: the kernel gets one, and frees it.
 * Its number, or an error (negative).  What entry() returns is its value */
long spr_thread(long (*entry)(void *arg), void *arg, void *stack, long size, long flags);
void spr_thread_exit(long value);
/* waits for the end of one.  ms: THR_FOREVER; 0 only looks (THR_EAGAIN: it still runs) */
long spr_thread_join(short tid, long *value, long ms);
long spr_thread_self(void);
/* sleeps as long as *addr is 'expected'.  0: look again; THR_EAGAIN: it was something else */
long spr_wait(volatile long *addr, long expected, long ms);
long spr_wakeup(volatile long *addr, long n);

int thr_there(void);

/* ---- made of these: they only call the kernel if there is something to wait for ----
 * All of them begin as 0. */
typedef struct
{
    volatile long v;            /* 0 free, 1 taken, 2 taken and somebody waits */
} thr_mutex;

typedef struct
{
    volatile long v;
} thr_cond;

typedef struct
{
    thr_mutex m;
    thr_cond c;
    volatile long count;
} thr_sem;

void thr_lock(thr_mutex *m);
void thr_unlock(thr_mutex *m);
/* gives the mutex up while it waits.  ms or THR_FOREVER.  0, or THR_ETIMEDOUT */
long thr_wait(thr_cond *c, thr_mutex *m, long ms);
void thr_signal(thr_cond *c);           /* one of those that wait */
void thr_broadcast(thr_cond *c);        /* all of them */
void thr_post(thr_sem *s);              /* one more */
long thr_take(thr_sem *s, long ms);     /* one less, when there is one */


/* the AES message msg (8 words) to application 'to', what appl_init() has said: this is how
 * a thread tells the first one, in evnt_multi(), that it is ready.  0: no such program.
 * Waits while there is no room (8 messages) */
short thr_message(short to, const short *msg);

#endif
