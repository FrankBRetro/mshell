/*
 * sprthrd.c - locks, conditions and semaphores for threads: see sprthrd.h
 *
 * SpriNT. Copyright (C) 2026 Francis C Bullen
 * SPDX-License-Identifier: MIT
 */
#include "sprthrd.h"

long thr_swap(volatile long *p, long n);        /* sprthrd.S */
void thr_aes(void *pb);

int thr_there(void)
{
    return spr_thread_self() > 0;
}

void thr_lock(thr_mutex *m)
{
    if (thr_swap(&m->v, 1) == 0)
        return;
    /* perhaps others wait, too: whoever unlocks it has to call the kernel */
    while (thr_swap(&m->v, 2) != 0)
        spr_wait(&m->v, 2, THR_FOREVER);
}

void thr_unlock(thr_mutex *m)
{
    if (thr_swap(&m->v, 0) == 2)
        spr_wakeup(&m->v, 1);
}

long thr_wait(thr_cond *c, thr_mutex *m, long ms)
{
    long seen = c->v, r;

    thr_unlock(m);
    r = spr_wait(&c->v, seen, ms);
    thr_lock(m);

    return (r == THR_ETIMEDOUT) ? r : 0;
}

/* with the mutex held, both */
void thr_signal(thr_cond *c)
{
    c->v = (c->v + 1) & 0x3fffffffL;
    spr_wakeup(&c->v, 1);
}

void thr_broadcast(thr_cond *c)
{
    c->v = (c->v + 1) & 0x3fffffffL;
    spr_wakeup(&c->v, 0x7fffffffL);
}

void thr_post(thr_sem *s)
{
    thr_lock(&s->m);
    s->count++;
    thr_signal(&s->c);
    thr_unlock(&s->m);
}

long thr_take(thr_sem *s, long ms)
{
    long r = 0;

    thr_lock(&s->m);
    while (s->count == 0 && r == 0)
        r = thr_wait(&s->c, &s->m, ms);
    if (s->count > 0)
    {
        s->count--;
        r = 0;
    }
    thr_unlock(&s->m);

    return r;
}

short thr_message(short to, const short *msg)
{
    short control[5], global[16], in[8], out[8];
    const void *addr[4];
    void *ao[2], *pb[6];
    int i;

    for (i = 0; i < 16; i++)
        global[i] = 0;
    control[0] = 12;                    /* appl_write() */
    control[1] = 2;
    control[2] = 1;
    control[3] = 1;
    control[4] = 0;
    in[0] = to;
    in[1] = 16;
    out[0] = 0;
    addr[0] = msg;
    pb[0] = control;
    pb[1] = global;
    pb[2] = in;
    pb[3] = out;
    pb[4] = addr;
    pb[5] = ao;
    thr_aes(pb);

    return out[0];
}
