/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * rbuf.c - reading files a block at a time.  libcmini's fgetc and fgets
 * read one byte per Fread, so a 7K history file took 7000 GEMDOS calls
 * (seconds, on a busy MiNT); files opened for reading get a buffer here
 * and fgets, fgetc, fread, ungetc, feof, ftell, fseek and rewind use it.
 */
#include "real.h"

#define RB_MAX  8
#define RB_SIZE 2048

typedef struct {
	FILE *f;
	short h;
	long n, pos;
	int eof, back;                /* back: an ungetc'd character, or -1 */
	char *buf;
} rbuf;

static rbuf rb[RB_MAX];

static short handle_of(FILE *f) { return (short)(long)f->__cookie; }

void cmini_rb_open(FILE *f)
{
	int i;
	if (!f) return;
	for (i = 0; i < RB_MAX && rb[i].f; i++) ;
	if (i == RB_MAX) return;                  /* none free: unbuffered, as before */
	rb[i].buf = malloc(RB_SIZE);
	if (!rb[i].buf) return;
	rb[i].f = f;
	rb[i].h = handle_of(f);
	rb[i].n = rb[i].pos = 0;
	rb[i].eof = 0;
	rb[i].back = -1;
}

static rbuf *find(FILE *f)
{
	int i;
	if (!f || f == stdin || f == stdout || f == stderr) return 0;
	for (i = 0; i < RB_MAX; i++) if (rb[i].f == f) return &rb[i];
	return 0;
}

void cmini_rb_close(FILE *f)
{
	rbuf *r = find(f);
	if (!r) return;
	free(r->buf);
	r->buf = 0;
	r->f = 0;
}

static int fill(rbuf *r)
{
	long n;
	if (r->eof) return 0;
	n = Fread(r->h, (long)RB_SIZE, r->buf);
	if (n <= 0) { r->eof = 1; r->n = r->pos = 0; if (n < 0) r->f->__error = 1; return 0; }
	r->n = n;
	r->pos = 0;
	return 1;
}

static int get(rbuf *r)
{
	if (r->back >= 0) { int c = r->back; r->back = -1; return c; }
	if (r->pos >= r->n && !fill(r)) return EOF;
	return (unsigned char)r->buf[r->pos++];
}

/* -1: not one of ours (the caller uses the library's own) */
int cmini_rb_getc(FILE *f, int *c)
{
	rbuf *r = find(f);
	if (!r) return -1;
	*c = get(r);
	return 0;
}

int cmini_rb_gets(FILE *f, char *b, int n, char **res)
{
	rbuf *r = find(f);
	int k = 0, c = 0;
	if (!r) return -1;
	while (k < n - 1) {
		c = get(r);
		if (c == EOF) break;
		b[k++] = (char)c;
		if (c == '\n') break;
	}
	b[k] = 0;
	*res = k ? b : 0;
	return 0;
}

int cmini_rb_read(FILE *f, void *p, size_t sz, size_t cnt, size_t *res)
{
	rbuf *r = find(f);
	char *d = p;
	long want = (long)(sz * cnt), got = 0;
	if (!r) return -1;
	if (want > 0 && r->back >= 0) { d[got++] = (char)r->back; r->back = -1; }
	while (got < want) {
		long k;
		if (r->pos >= r->n) {
			/* a big read: straight into the caller's memory */
			if (want - got >= RB_SIZE && !r->eof) {
				long n = Fread(r->h, want - got, d + got);
				if (n <= 0) { r->eof = 1; break; }
				got += n;
				continue;
			}
			if (!fill(r)) break;
		}
		k = r->n - r->pos;
		if (k > want - got) k = want - got;
		memcpy(d + got, r->buf + r->pos, (size_t)k);
		r->pos += k;
		got += k;
	}
	*res = sz ? (size_t)(got / (long)sz) : 0;
	return 0;
}

int cmini_rb_ungetc(FILE *f, int c, int *res)
{
	rbuf *r = find(f);
	if (!r) return -1;
	if (c == EOF) { *res = EOF; return 0; }
	if (r->pos > 0 && r->back < 0) r->buf[--r->pos] = (char)c;
	else r->back = (unsigned char)c;
	r->eof = 0;
	*res = (unsigned char)c;
	return 0;
}

int cmini_rb_eof(FILE *f, int *res)
{
	rbuf *r = find(f);
	if (!r) return -1;
	*res = r->eof && r->pos >= r->n && r->back < 0;
	return 0;
}

/* where the caller is: the handle's place less what is still buffered */
int cmini_rb_tell(FILE *f, long *res)
{
	rbuf *r = find(f);
	long at;
	if (!r) return -1;
	at = Fseek(0L, r->h, 1);
	*res = at < 0 ? at : at - (r->n - r->pos) - (r->back >= 0);
	return 0;
}

/* before a seek: the handle put back where the caller is, the buffer dropped */
void cmini_rb_drop(FILE *f)
{
	rbuf *r = find(f);
	long left;
	if (!r) return;
	left = (r->n - r->pos) + (r->back >= 0);
	if (left) Fseek(-left, r->h, 1);
	r->n = r->pos = 0;
	r->back = -1;
	r->eof = 0;
}
