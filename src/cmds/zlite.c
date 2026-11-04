/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * zlite.c - deflate (RFC 1951) and gzip (RFC 1952) for the MSH tools
 *
 * Compression: LZ77 with hash chains and lazy matching, as in zlib's
 * "deflate_slow", 32 KB window; each block is sent stored, with the
 * fixed codes or with its own Huffman codes, whichever is smallest.
 * Decompression: table-driven Huffman decoding with a 32 KB history.
 */
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "zlite.h"

/* ================================================================== */
/* CRC-32                                                             */
/* ================================================================== */
static unsigned long crc_table[256];
static int crc_ready;

unsigned long zl_crc32(unsigned long crc, const void *buf, long len)
{
	const unsigned char *p = buf;
	if (!crc_ready) {
		unsigned long c;
		int n, k;
		for (n = 0; n < 256; n++) {
			c = (unsigned long)n;
			for (k = 0; k < 8; k++) c = (c & 1) ? 0xedb88320UL ^ (c >> 1) : c >> 1;
			crc_table[n] = c;
		}
		crc_ready = 1;
	}
	crc ^= 0xffffffffUL;
	while (len-- > 0) crc = crc_table[(crc ^ *p++) & 0xff] ^ (crc >> 8);
	return (crc ^ 0xffffffffUL) & 0xffffffffUL;
}

/* ================================================================== */
/* tables shared by both directions                                   */
/* ================================================================== */
static const unsigned short len_base[29] = {
	3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
	35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const unsigned char len_extra[29] = {
	0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
	3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const unsigned short dist_base[30] = {
	1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
	257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
static const unsigned char dist_extra[30] = {
	0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
	7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
static const unsigned char cl_order[19] = {
	16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };

/* ================================================================== */
/* compression                                                        */
/* ================================================================== */
#define WSIZE      32768L
#define WMASK      (WSIZE - 1)
#define HBITS      14
#define HSIZE      (1 << HBITS)
#define HMASK      (HSIZE - 1)
#define HSHIFT     5
#define MIN_MATCH  3
#define MAX_MATCH  258
#define MIN_LOOKAHEAD (MAX_MATCH + MIN_MATCH + 1)
#define MAX_DIST   (WSIZE - MIN_LOOKAHEAD)
#define TOO_FAR    4096
#define NSYM       16384
#define OBUF       4096

struct zdef {
	zl_out_fn out;
	void *ctx;
	unsigned char *win;           /* 2 * WSIZE + slack */
	unsigned short *head, *prev;
	long strstart, lookahead, block_start;
	long match_start;
	int match_length, prev_length, match_available;
	unsigned ins_h;
	int hash_primed;
	int max_chain, max_lazy, good, nice;

	unsigned char *sym_lc;        /* literal, or match length - 3 */
	unsigned short *sym_dist;     /* 0 for a literal */
	int nsym;
	unsigned long lfreq[286], dfreq[30];

	unsigned long bitbuf;
	int bitcnt;
	unsigned char obuf[OBUF];
	int opos;
	int err;
};

static unsigned char len_code[256];       /* match length - 3 -> length code */
static unsigned char dist_code[512];      /* see dcode() */
static int code_tables_ready;

static void init_code_tables(void)
{
	int c, i, d;
	if (code_tables_ready) return;
	for (c = 0; c < 29; c++)
		for (i = 0; i < (1 << len_extra[c]); i++)
			if (len_base[c] - 3 + i < 256) len_code[len_base[c] - 3 + i] = c;
	len_code[255] = 28;                   /* length 258 */
	for (c = 0; c < 16; c++)
		for (i = 0; i < (1 << dist_extra[c]); i++) dist_code[dist_base[c] - 1 + i] = c;
	for (c = 16; c < 30; c++)
		for (d = (dist_base[c] - 1) >> 7, i = 0; i < (1 << (dist_extra[c] - 7)); i++)
			dist_code[256 + d + i] = c;
	code_tables_ready = 1;
}

static int dcode(unsigned dist)               /* dist >= 1 */
{
	return dist <= 256 ? dist_code[dist - 1] : dist_code[256 + ((dist - 1) >> 7)];
}

/* ---- bit output ---- */
static void out_flush(zdef *z)
{
	if (z->opos && !z->err && z->out(z->ctx, z->obuf, z->opos)) z->err = 1;
	z->opos = 0;
}

static void put_byte(zdef *z, int c)
{
	z->obuf[z->opos++] = (unsigned char)c;
	if (z->opos == OBUF) out_flush(z);
}

static void put_bits(zdef *z, unsigned long v, int n)
{
	z->bitbuf |= v << z->bitcnt;
	z->bitcnt += n;
	while (z->bitcnt >= 8) {
		put_byte(z, (int)(z->bitbuf & 0xff));
		z->bitbuf >>= 8;
		z->bitcnt -= 8;
	}
}

static void align_bits(zdef *z)
{
	if (z->bitcnt > 0) put_byte(z, (int)(z->bitbuf & 0xff));
	z->bitbuf = 0;
	z->bitcnt = 0;
}

/* ---- Huffman code construction ---- */
static void build_lengths(const unsigned long *freq, int n, int maxbits, unsigned char *len)
{
	unsigned long f[320], w[640];
	int parent[640], active[640];
	int i, m, nodes, maxlen;

	for (i = 0; i < n; i++) f[i] = freq[i];
	for (;;) {
		int na = 0;
		memset(len, 0, n);
		for (i = 0; i < n; i++) if (f[i]) { w[i] = f[i]; parent[i] = -1; active[na++] = i; }
		m = na;
		if (m == 0) return;
		if (m == 1) { len[active[0]] = 1; return; }
		nodes = n;
		while (na > 1) {
			int a = -1, b = -1, k;
			for (k = 0; k < na; k++) {
				if (a < 0 || w[active[k]] < w[active[a]]) { b = a; a = k; }
				else if (b < 0 || w[active[k]] < w[active[b]]) b = k;
			}
			w[nodes] = w[active[a]] + w[active[b]];
			parent[nodes] = -1;
			parent[active[a]] = parent[active[b]] = nodes;
			/* replace a by the new node, remove b */
			active[a] = nodes++;
			active[b] = active[--na];
		}
		maxlen = 0;
		for (i = 0; i < n; i++) {
			int d = 0, p;
			if (!f[i]) continue;
			for (p = parent[i]; p >= 0; p = parent[p]) d++;
			len[i] = (unsigned char)d;
			if (d > maxlen) maxlen = d;
		}
		if (maxlen <= maxbits) return;
		/* too deep: flatten the frequencies and try again */
		for (i = 0; i < n; i++) if (f[i]) f[i] = (f[i] + 1) / 2;
	}
}

static unsigned reverse_bits(unsigned code, int len)
{
	unsigned r = 0;
	while (len-- > 0) { r = (r << 1) | (code & 1); code >>= 1; }
	return r;
}

static void make_codes(const unsigned char *len, int n, unsigned short *code)
{
	int count[16], next[16], i, bits, c = 0;
	memset(count, 0, sizeof count);
	for (i = 0; i < n; i++) count[len[i]]++;
	count[0] = 0;
	for (bits = 1; bits < 16; bits++) {
		c = (c + count[bits - 1]) << 1;
		next[bits] = c;
	}
	for (i = 0; i < n; i++)
		if (len[i]) code[i] = (unsigned short)reverse_bits(next[len[i]]++, len[i]);
}

/* ---- blocks ---- */
static void emit_symbols(zdef *z, const unsigned char *ll, const unsigned short *lc,
                         const unsigned char *dl, const unsigned short *dc)
{
	int i;
	for (i = 0; i < z->nsym; i++) {
		unsigned dist = z->sym_dist[i];
		int v = z->sym_lc[i];
		if (!dist) {
			put_bits(z, lc[v], ll[v]);
		} else {
			int c = len_code[v], d = dcode(dist);
			put_bits(z, lc[257 + c], ll[257 + c]);
			if (len_extra[c]) put_bits(z, v + 3 - len_base[c], len_extra[c]);
			put_bits(z, dc[d], dl[d]);
			if (dist_extra[d]) put_bits(z, dist - dist_base[d], dist_extra[d]);
		}
	}
	put_bits(z, lc[256], ll[256]);
}

static unsigned long data_bits(zdef *z, const unsigned char *ll, const unsigned char *dl)
{
	unsigned long b = 0;
	int i;
	for (i = 0; i < 286; i++) {
		b += z->lfreq[i] * ll[i];
		if (i > 256) b += z->lfreq[i] * len_extra[i - 257];
	}
	for (i = 0; i < 30; i++) b += z->dfreq[i] * (dl[i] + dist_extra[i]);
	return b;
}

static void flush_block(zdef *z, int last)
{
	unsigned char ll[286], dl[30], fl[288], fd[30], cl[19];
	unsigned short lc[286], dc[30], flc[288], fdc[30], clc[19];
	unsigned char lens[316], rle_sym[316], rle_extra[316];
	unsigned long clfreq[19], dyn_bits, fix_bits, sto_bits = 0;
	int hlit, hdist, hclen, nrle = 0, i, total, stored_ok;
	long stored_len = z->strstart - z->block_start;

	z->lfreq[256] = 1;
	/* dynamic codes */
	build_lengths(z->lfreq, 286, 15, ll);
	{
		int any = 0;
		for (i = 0; i < 30; i++) if (z->dfreq[i]) any = 1;
		if (!any) z->dfreq[0] = 1;            /* at least one distance code */
	}
	build_lengths(z->dfreq, 30, 15, dl);
	for (hlit = 286; hlit > 257 && !ll[hlit - 1]; hlit--) ;
	for (hdist = 30; hdist > 1 && !dl[hdist - 1]; hdist--) ;
	total = hlit + hdist;
	memcpy(lens, ll, hlit);
	memcpy(lens + hlit, dl, hdist);
	/* run-length code the code lengths */
	memset(clfreq, 0, sizeof clfreq);
	for (i = 0; i < total; ) {
		int cur = lens[i], run = 1;
		while (i + run < total && lens[i + run] == cur) run++;
		i += run;
		if (cur == 0) {
			while (run >= 11) {
				int r = run > 138 ? 138 : run;
				rle_sym[nrle] = 18; rle_extra[nrle++] = r - 11; clfreq[18]++; run -= r;
			}
			if (run >= 3) { rle_sym[nrle] = 17; rle_extra[nrle++] = run - 3; clfreq[17]++; run = 0; }
			while (run-- > 0) { rle_sym[nrle] = 0; rle_extra[nrle++] = 0; clfreq[0]++; }
		} else {
			rle_sym[nrle] = cur; rle_extra[nrle++] = 0; clfreq[cur]++; run--;
			while (run >= 3) {
				int r = run > 6 ? 6 : run;
				rle_sym[nrle] = 16; rle_extra[nrle++] = r - 3; clfreq[16]++; run -= r;
			}
			while (run-- > 0) { rle_sym[nrle] = cur; rle_extra[nrle++] = 0; clfreq[cur]++; }
		}
	}
	build_lengths(clfreq, 19, 7, cl);
	for (hclen = 19; hclen > 4 && !cl[cl_order[hclen - 1]]; hclen--) ;
	dyn_bits = 3 + 14 + 3 * hclen + data_bits(z, ll, dl);
	for (i = 0; i < 19; i++) {
		dyn_bits += clfreq[i] * cl[i];
		if (i == 16) dyn_bits += clfreq[i] * 2;
		if (i == 17) dyn_bits += clfreq[i] * 3;
		if (i == 18) dyn_bits += clfreq[i] * 7;
	}
	/* fixed codes */
	for (i = 0; i < 288; i++) fl[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
	for (i = 0; i < 30; i++) fd[i] = 5;
	fix_bits = 3 + data_bits(z, fl, fd);
	/* stored */
	stored_ok = z->block_start >= 0 && stored_len >= 0;
	if (stored_ok) sto_bits = 3 + 7 + (stored_len + 4 * (1 + stored_len / 65535)) * 8;

	if (stored_ok && sto_bits <= fix_bits && sto_bits <= dyn_bits) {
		long done = 0;
		do {
			long n = stored_len - done > 65535 ? 65535 : stored_len - done;
			int fin = last && done + n == stored_len;
			put_bits(z, fin, 1);
			put_bits(z, 0, 2);
			align_bits(z);
			put_byte(z, (int)(n & 0xff)); put_byte(z, (int)(n >> 8));
			put_byte(z, (int)(~n & 0xff)); put_byte(z, (int)((~n >> 8) & 0xff));
			{
				long k;
				for (k = 0; k < n; k++) put_byte(z, z->win[z->block_start + done + k]);
			}
			done += n;
		} while (done < stored_len);
	} else if (fix_bits <= dyn_bits) {
		put_bits(z, last, 1);
		put_bits(z, 1, 2);
		make_codes(fl, 288, flc);
		make_codes(fd, 30, fdc);
		emit_symbols(z, fl, flc, fd, fdc);
	} else {
		put_bits(z, last, 1);
		put_bits(z, 2, 2);
		put_bits(z, hlit - 257, 5);
		put_bits(z, hdist - 1, 5);
		put_bits(z, hclen - 4, 4);
		for (i = 0; i < hclen; i++) put_bits(z, cl[cl_order[i]], 3);
		make_codes(cl, 19, clc);
		for (i = 0; i < nrle; i++) {
			int sy = rle_sym[i];
			put_bits(z, clc[sy], cl[sy]);
			if (sy == 16) put_bits(z, rle_extra[i], 2);
			else if (sy == 17) put_bits(z, rle_extra[i], 3);
			else if (sy == 18) put_bits(z, rle_extra[i], 7);
		}
		make_codes(ll, 286, lc);
		make_codes(dl, 30, dc);
		emit_symbols(z, ll, lc, dl, dc);
	}
	if (last) align_bits(z);
	memset(z->lfreq, 0, sizeof z->lfreq);
	memset(z->dfreq, 0, sizeof z->dfreq);
	z->nsym = 0;
	z->block_start = z->strstart;
}

/* ---- LZ77 ---- */
#define UPDATE_HASH(h, c) ((h) = (((h) << HSHIFT) ^ (c)) & HMASK)

static unsigned insert_string(zdef *z, long s)
{
	unsigned m;
	UPDATE_HASH(z->ins_h, z->win[s + MIN_MATCH - 1]);
	m = z->head[z->ins_h];
	z->prev[s & WMASK] = (unsigned short)m;
	z->head[z->ins_h] = (unsigned short)s;
	return m;
}

static int longest_match(zdef *z, unsigned cur)
{
	unsigned chain = z->max_chain;
	unsigned char *scan = z->win + z->strstart;
	int best = z->prev_length, len;
	long limit = z->strstart > MAX_DIST ? z->strstart - MAX_DIST : 0;
	int maxlen = MAX_MATCH;
	if (maxlen > z->lookahead) maxlen = (int)z->lookahead;
	if (z->prev_length >= z->good) chain >>= 2;
	do {
		unsigned char *m = z->win + cur;
		if (m[best] != scan[best] || m[best - 1] != scan[best - 1] ||
		    m[0] != scan[0] || m[1] != scan[1]) continue;
		len = 2;
		while (len < maxlen && m[len] == scan[len]) len++;
		if (len > best) {
			z->match_start = cur;
			best = len;
			if (len >= z->nice || len >= maxlen) break;
		}
	} while ((cur = z->prev[cur & WMASK]) > (unsigned long)limit && --chain != 0);
	return best;
}

static void tally_lit(zdef *z, int c)
{
	z->sym_lc[z->nsym] = (unsigned char)c;
	z->sym_dist[z->nsym++] = 0;
	z->lfreq[c]++;
}

static void tally_match(zdef *z, unsigned dist, int len)
{
	z->sym_lc[z->nsym] = (unsigned char)(len - MIN_MATCH);
	z->sym_dist[z->nsym++] = (unsigned short)dist;
	z->lfreq[257 + len_code[len - MIN_MATCH]]++;
	z->dfreq[dcode(dist)]++;
}

static void process(zdef *z, int flush)
{
	unsigned hash_head;
	long prev_match;

	if (!z->hash_primed && z->lookahead >= 2) {
		z->ins_h = z->win[z->strstart];
		UPDATE_HASH(z->ins_h, z->win[z->strstart + 1]);
		z->hash_primed = 1;
	}
	for (;;) {
		if (z->lookahead < MIN_LOOKAHEAD && !flush) return;
		if (z->lookahead == 0) break;
		hash_head = 0;
		if (z->lookahead >= MIN_MATCH) hash_head = insert_string(z, z->strstart);
		z->prev_length = z->match_length;
		prev_match = z->match_start;
		z->match_length = MIN_MATCH - 1;
		if (hash_head != 0 && z->prev_length < z->max_lazy && z->strstart - hash_head <= MAX_DIST) {
			z->match_length = longest_match(z, hash_head);
			if (z->match_length > z->lookahead) z->match_length = (int)z->lookahead;
			if (z->match_length == MIN_MATCH && z->strstart - z->match_start > TOO_FAR)
				z->match_length = MIN_MATCH - 1;
		}
		if (z->prev_length >= MIN_MATCH && z->match_length <= z->prev_length) {
			long max_insert = z->strstart + z->lookahead - MIN_MATCH;
			tally_match(z, (unsigned)(z->strstart - 1 - prev_match), z->prev_length);
			z->lookahead -= z->prev_length - 1;
			z->prev_length -= 2;
			do {
				if (++z->strstart <= max_insert) insert_string(z, z->strstart);
			} while (--z->prev_length != 0);
			z->match_available = 0;
			z->match_length = MIN_MATCH - 1;
			z->strstart++;
			if (z->nsym >= NSYM - 1) flush_block(z, 0);
		} else if (z->match_available) {
			tally_lit(z, z->win[z->strstart - 1]);
			if (z->nsym >= NSYM - 1) flush_block(z, 0);
			z->strstart++;
			z->lookahead--;
		} else {
			z->match_available = 1;
			z->strstart++;
			z->lookahead--;
		}
	}
}

static void slide(zdef *z)
{
	long i;
	memcpy(z->win, z->win + WSIZE, WSIZE);
	z->match_start -= WSIZE;
	z->strstart -= WSIZE;
	z->block_start -= WSIZE;
	for (i = 0; i < HSIZE; i++) z->head[i] = z->head[i] >= WSIZE ? (unsigned short)(z->head[i] - WSIZE) : 0;
	for (i = 0; i < WSIZE; i++) z->prev[i] = z->prev[i] >= WSIZE ? (unsigned short)(z->prev[i] - WSIZE) : 0;
}

zdef *zd_new(int level, zl_out_fn out, void *ctx)
{
	static const struct { short good, lazy, nice, chain; } cfg[10] = {
		{ 0, 0, 0, 0 }, { 4, 4, 8, 4 }, { 4, 5, 16, 8 }, { 4, 6, 32, 32 }, { 4, 4, 16, 16 },
		{ 8, 16, 32, 32 }, { 8, 16, 128, 128 }, { 8, 32, 128, 256 }, { 32, 128, 258, 1024 },
		{ 32, 258, 258, 4096 } };
	zdef *z = calloc(1, sizeof *z);
	if (!z) return 0;
	init_code_tables();
	if (level < 1) level = 1;
	if (level > 9) level = 9;
	z->win = calloc(2 * WSIZE + MAX_MATCH + 8, 1);
	z->head = calloc(HSIZE, sizeof(unsigned short));
	z->prev = calloc(WSIZE, sizeof(unsigned short));
	z->sym_lc = malloc(NSYM);
	z->sym_dist = malloc(NSYM * sizeof(unsigned short));
	if (!z->win || !z->head || !z->prev || !z->sym_lc || !z->sym_dist) { zd_free(z); return 0; }
	z->out = out;
	z->ctx = ctx;
	z->good = cfg[level].good;
	z->max_lazy = cfg[level].lazy;
	z->nice = cfg[level].nice;
	z->max_chain = cfg[level].chain;
	z->match_length = z->prev_length = MIN_MATCH - 1;
	return z;
}

int zd_write(zdef *z, const void *buf, long len)
{
	const unsigned char *p = buf;
	while (len > 0 && !z->err) {
		long room = 2 * WSIZE - (z->strstart + z->lookahead), n;
		if (room == 0) {
			slide(z);
			continue;
		}
		n = len < room ? len : room;
		memcpy(z->win + z->strstart + z->lookahead, p, n);
		z->lookahead += n;
		p += n;
		len -= n;
		process(z, 0);
	}
	return z->err ? -1 : 0;
}

int zd_finish(zdef *z)
{
	process(z, 1);
	if (z->match_available) {
		tally_lit(z, z->win[z->strstart - 1]);
		z->match_available = 0;
	}
	flush_block(z, 1);
	out_flush(z);
	return z->err ? -1 : 0;
}

void zd_free(zdef *z)
{
	if (!z) return;
	free(z->win); free(z->head); free(z->prev); free(z->sym_lc); free(z->sym_dist);
	free(z);
}

/* ================================================================== */
/* decompression                                                      */
/* ================================================================== */
#define FASTBITS 9

typedef struct {
	short count[16];
	short symbol[320];
	unsigned short fast[1 << FASTBITS];   /* (length << 12) | symbol, 0 = use slow path */
} huff;

enum { S_HEADER, S_STORED, S_CODES, S_DONE, S_ERROR };

struct zinf {
	zl_in_fn in;
	void *ctx;
	unsigned long bitbuf;
	int bitcnt, padbits;
	unsigned char win[WSIZE];
	unsigned long total;
	int state, last;
	long stored_left;
	int copy_len;
	unsigned copy_dist;
	huff lencode, distcode;
	const char *err;
};

static int need(zinf *z, int n)
{
	while (z->bitcnt < n) {
		int c = z->in(z->ctx);
		if (c < 0) { c = 0; z->padbits += 8; }
		z->bitbuf |= (unsigned long)c << z->bitcnt;
		z->bitcnt += 8;
	}
	return 0;
}

static int bits(zinf *z, int n)
{
	int v;
	if (n == 0) return 0;
	need(z, n);
	v = (int)(z->bitbuf & ((1UL << n) - 1));
	z->bitbuf >>= n;
	z->bitcnt -= n;
	if (z->bitcnt < z->padbits) { z->err = "unexpected end of data"; z->state = S_ERROR; }
	return v;
}

static int build_huff(huff *h, const unsigned char *len, int n)
{
	short offs[16];
	int i, left, code, l;
	memset(h->count, 0, sizeof h->count);
	memset(h->fast, 0, sizeof h->fast);
	for (i = 0; i < n; i++) h->count[len[i]]++;
	if (h->count[0] == n) return 0;          /* no codes: complete but empty */
	left = 1;
	for (l = 1; l < 16; l++) {
		left <<= 1;
		left -= h->count[l];
		if (left < 0) return -1;              /* over-subscribed */
	}
	offs[1] = 0;
	for (l = 1; l < 15; l++) offs[l + 1] = offs[l] + h->count[l];
	for (i = 0; i < n; i++) if (len[i]) h->symbol[offs[len[i]]++] = (short)i;
	/* fast table for codes up to FASTBITS long */
	code = 0;
	{
		int idx = 0;
		for (l = 1; l <= FASTBITS; l++) {
			int k;
			for (k = 0; k < h->count[l]; k++, idx++, code++) {
				unsigned r = reverse_bits(code, l), j;
				for (j = r; j < (1u << FASTBITS); j += 1u << l)
					h->fast[j] = (unsigned short)((l << 12) | h->symbol[idx]);
			}
			code <<= 1;
		}
	}
	return left;                                /* > 0: incomplete */
}

static int decode(zinf *z, const huff *h)
{
	int code = 0, first = 0, index = 0, l;
	unsigned e;
	need(z, FASTBITS);
	e = h->fast[z->bitbuf & ((1 << FASTBITS) - 1)];
	if (e) {
		int n = e >> 12;
		z->bitbuf >>= n;
		z->bitcnt -= n;
		if (z->bitcnt < z->padbits) { z->err = "unexpected end of data"; z->state = S_ERROR; return -1; }
		return e & 0xfff;
	}
	for (l = 1; l < 16; l++) {
		int count;
		code |= bits(z, 1);
		if (z->state == S_ERROR) return -1;
		count = h->count[l];
		if (code - count < first) return h->symbol[index + (code - first)];
		index += count;
		first += count;
		first <<= 1;
		code <<= 1;
	}
	z->err = "invalid code";
	z->state = S_ERROR;
	return -1;
}

static int fixed_ready;
static huff fixed_len, fixed_dist;

static int read_dynamic(zinf *z)
{
	unsigned char lens[320];
	int nlen, ndist, ncode, i;
	huff cl;
	nlen = bits(z, 5) + 257;
	ndist = bits(z, 5) + 1;
	ncode = bits(z, 4) + 4;
	if (nlen > 286 || ndist > 30) { z->err = "bad block header"; return -1; }
	memset(lens, 0, 19);
	for (i = 0; i < ncode; i++) lens[cl_order[i]] = (unsigned char)bits(z, 3);
	if (build_huff(&cl, lens, 19) != 0) { z->err = "bad code lengths"; return -1; }
	for (i = 0; i < nlen + ndist; ) {
		int sym = decode(z, &cl), rep, v = 0;
		if (sym < 0) return -1;
		if (sym < 16) { lens[i++] = (unsigned char)sym; continue; }
		if (sym == 16) {
			if (i == 0) { z->err = "repeat with no length"; return -1; }
			v = lens[i - 1];
			rep = 3 + bits(z, 2);
		} else if (sym == 17) rep = 3 + bits(z, 3);
		else rep = 11 + bits(z, 7);
		if (i + rep > nlen + ndist) { z->err = "too many lengths"; return -1; }
		while (rep--) lens[i++] = (unsigned char)v;
	}
	if (!lens[256]) { z->err = "no end-of-block code"; return -1; }
	i = build_huff(&z->lencode, lens, nlen);
	if (i < 0 || (i > 0 && nlen - z->lencode.count[0] != 1)) { z->err = "bad literal/length code"; return -1; }
	i = build_huff(&z->distcode, lens + nlen, ndist);
	if (i < 0 || (i > 0 && ndist - z->distcode.count[0] != 1)) { z->err = "bad distance code"; return -1; }
	return 0;
}

zinf *zi_new(zl_in_fn in, void *ctx)
{
	zinf *z = calloc(1, sizeof *z);
	if (!z) return 0;
	z->in = in;
	z->ctx = ctx;
	z->state = S_HEADER;
	if (!fixed_ready) {
		unsigned char l[288];
		int i;
		for (i = 0; i < 288; i++) l[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
		build_huff(&fixed_len, l, 288);
		for (i = 0; i < 30; i++) l[i] = 5;
		build_huff(&fixed_dist, l, 30);
		fixed_ready = 1;
	}
	return z;
}

long zi_read(zinf *z, void *buf, long len)
{
	unsigned char *out = buf;
	long n = 0;
	while (n < len) {
		if (z->copy_len > 0) {
			unsigned char c = z->win[(z->total - z->copy_dist) & WMASK];
			z->win[z->total++ & WMASK] = c;
			out[n++] = c;
			z->copy_len--;
			continue;
		}
		switch (z->state) {
		case S_DONE:
			return n;
		case S_ERROR:
			return n ? n : -1;
		case S_HEADER: {
			int type;
			if (z->last) { z->state = S_DONE; continue; }
			z->last = bits(z, 1);
			type = bits(z, 2);
			if (z->state == S_ERROR) continue;
			if (type == 0) {
				unsigned l, nl;
				int drop = z->bitcnt & 7;
				z->bitbuf >>= drop;
				z->bitcnt -= drop;
				l = bits(z, 16);
				nl = bits(z, 16);
				if (z->state == S_ERROR) continue;
				if (l != (~nl & 0xffff)) { z->err = "stored block length mismatch"; z->state = S_ERROR; continue; }
				z->stored_left = l;
				z->state = S_STORED;
			} else if (type == 1) {
				z->lencode = fixed_len;
				z->distcode = fixed_dist;
				z->state = S_CODES;
			} else if (type == 2) {
				if (read_dynamic(z) < 0) { z->state = S_ERROR; if (!z->err) z->err = "bad block"; continue; }
				z->state = S_CODES;
			} else {
				z->err = "invalid block type";
				z->state = S_ERROR;
			}
			continue;
		}
		case S_STORED: {
			unsigned char c;
			if (z->stored_left == 0) { z->state = S_HEADER; continue; }
			c = (unsigned char)bits(z, 8);
			if (z->state == S_ERROR) continue;
			z->win[z->total++ & WMASK] = c;
			out[n++] = c;
			z->stored_left--;
			continue;
		}
		case S_CODES: {
			int sym = decode(z, &z->lencode);
			if (sym < 0) continue;
			if (sym < 256) {
				z->win[z->total++ & WMASK] = (unsigned char)sym;
				out[n++] = (unsigned char)sym;
			} else if (sym == 256) {
				z->state = S_HEADER;
			} else {
				int d;
				sym -= 257;
				if (sym >= 29) { z->err = "invalid length code"; z->state = S_ERROR; continue; }
				z->copy_len = len_base[sym] + bits(z, len_extra[sym]);
				d = decode(z, &z->distcode);
				if (d < 0) { z->copy_len = 0; continue; }
				if (d >= 30) { z->err = "invalid distance code"; z->state = S_ERROR; z->copy_len = 0; continue; }
				z->copy_dist = dist_base[d] + bits(z, dist_extra[d]);
				if (z->copy_dist > z->total || z->copy_dist > WSIZE) {
					z->err = "distance too far back";
					z->state = S_ERROR;
					z->copy_len = 0;
				}
			}
			continue;
		}
		}
	}
	return n;
}

const char *zi_error(zinf *z) { return z->err ? z->err : "data error"; }

int zi_unused(zinf *z, unsigned char *buf, int max)
{
	int n = 0, drop = z->bitcnt & 7;
	z->bitbuf >>= drop;
	z->bitcnt -= drop;
	while (z->bitcnt - z->padbits >= 8 && n < max) {
		buf[n++] = (unsigned char)(z->bitbuf & 0xff);
		z->bitbuf >>= 8;
		z->bitcnt -= 8;
	}
	return n;
}

void zi_free(zinf *z) { free(z); }

/* ================================================================== */
/* gzip                                                               */
/* ================================================================== */
#define GZ_OS_ATARI 5                  /* RFC 1952: 5 = Atari TOS */

struct gzw {
	int fd;
	zdef *z;
	unsigned long crc, in, out;
	int err;
};

static int write_all(int fd, const unsigned char *p, long n)
{
	while (n > 0) {
		long w = write(fd, p, n);
		if (w <= 0) return -1;
		p += w;
		n -= w;
	}
	return 0;
}

static int gzw_out_fn(void *ctx, const unsigned char *buf, long len)
{
	gzw *g = ctx;
	g->out += len;
	return write_all(g->fd, buf, len);
}

gzw *gzw_open(int fd, int level, const char *name, long mtime)
{
	unsigned char h[10];
	gzw *g = calloc(1, sizeof *g);
	if (!g) return 0;
	g->fd = fd;
	g->z = zd_new(level, gzw_out_fn, g);
	if (!g->z) { free(g); return 0; }
	h[0] = 0x1f; h[1] = 0x8b; h[2] = 8;
	h[3] = name && *name ? 8 : 0;                  /* FNAME */
	h[4] = (unsigned char)mtime; h[5] = (unsigned char)(mtime >> 8);
	h[6] = (unsigned char)(mtime >> 16); h[7] = (unsigned char)(mtime >> 24);
	h[8] = level >= 9 ? 2 : level <= 1 ? 4 : 0;
	h[9] = GZ_OS_ATARI;
	if (write_all(fd, h, 10) < 0 ||
	    (name && *name && write_all(fd, (const unsigned char *)name, strlen(name) + 1) < 0)) {
		zd_free(g->z);
		free(g);
		return 0;
	}
	g->out = 10 + (name && *name ? strlen(name) + 1 : 0);
	return g;
}

int gzw_write(gzw *g, const void *buf, long len)
{
	g->crc = zl_crc32(g->crc, buf, len);
	g->in += len;
	if (zd_write(g->z, buf, len) < 0) g->err = 1;
	return g->err ? -1 : 0;
}

int gzw_close(gzw *g)
{
	unsigned char t[8];
	int r;
	if (zd_finish(g->z) < 0) g->err = 1;
	t[0] = (unsigned char)g->crc; t[1] = (unsigned char)(g->crc >> 8);
	t[2] = (unsigned char)(g->crc >> 16); t[3] = (unsigned char)(g->crc >> 24);
	t[4] = (unsigned char)g->in; t[5] = (unsigned char)(g->in >> 8);
	t[6] = (unsigned char)(g->in >> 16); t[7] = (unsigned char)(g->in >> 24);
	if (write_all(g->fd, t, 8) < 0) g->err = 1;
	g->out += 8;
	r = g->err ? -1 : 0;
	zd_free(g->z);
	free(g);
	return r;
}

long gzw_in(gzw *g) { return (long)g->in; }
long gzw_out(gzw *g) { return (long)g->out; }

struct gzr {
	int fd;
	unsigned char ibuf[4096];
	int ipos, ilen, eof;
	unsigned char pend[16];
	int npend, ppos;
	int plain, gzip, done;
	zinf *zi;
	unsigned long crc, size, in;
	char name[256];
	long mtime;
	const char *err;
};

static int gz_getc(void *ctx)
{
	gzr *g = ctx;
	if (g->ppos < g->npend) return g->pend[g->ppos++];
	if (g->ipos >= g->ilen) {
		long n;
		if (g->eof) return -1;
		n = read(g->fd, g->ibuf, sizeof g->ibuf);
		if (n <= 0) { g->eof = 1; return -1; }
		g->ilen = (int)n;
		g->ipos = 0;
		g->in += n;
	}
	return g->ibuf[g->ipos++];
}

/* read a gzip member header (after the 1f 8b already read) */
static int read_header(gzr *g)
{
	int flags, i, c;
	if (gz_getc(g) != 8) { g->err = "unknown compression method"; return -1; }
	flags = gz_getc(g);
	g->mtime = 0;
	for (i = 0; i < 4; i++) g->mtime |= (long)gz_getc(g) << (8 * i);
	gz_getc(g);                                     /* XFL */
	gz_getc(g);                                     /* OS */
	if (flags < 0 || (flags & 0xe0)) { g->err = "bad header flags"; return -1; }
	if (flags & 4) {                                /* FEXTRA */
		int xl = gz_getc(g);
		xl |= gz_getc(g) << 8;
		while (xl-- > 0) if (gz_getc(g) < 0) break;
	}
	g->name[0] = 0;
	if (flags & 8) {                                /* FNAME */
		i = 0;
		while ((c = gz_getc(g)) > 0) if (i < (int)sizeof g->name - 1) g->name[i++] = (char)c;
		g->name[i] = 0;
	}
	if (flags & 16) while ((c = gz_getc(g)) > 0) ;  /* FCOMMENT */
	if (flags & 2) { gz_getc(g); gz_getc(g); }     /* FHCRC */
	if (g->zi) zi_free(g->zi);
	g->zi = zi_new(gz_getc, g);
	if (!g->zi) { g->err = "out of memory"; return -1; }
	g->crc = 0;
	g->size = 0;
	return 0;
}

gzr *gzr_open(int fd, int allow_plain)
{
	gzr *g = calloc(1, sizeof *g);
	int a, b;
	if (!g) return 0;
	g->fd = fd;
	a = gz_getc(g);
	b = a >= 0 ? gz_getc(g) : -1;
	if (a == 0x1f && b == 0x8b) {
		g->gzip = 1;
		if (read_header(g) < 0) return g;
		return g;
	}
	if (!allow_plain) {
		g->err = "not in gzip format";
		return g;
	}
	g->plain = 1;
	/* give back the two bytes */
	g->npend = 0;
	g->ppos = 0;
	if (a >= 0) g->pend[g->npend++] = (unsigned char)a;
	if (b >= 0) g->pend[g->npend++] = (unsigned char)b;
	return g;
}

long gzr_read(gzr *g, void *buf, long len)
{
	unsigned char *out = buf;
	if (g->err) return -1;
	if (g->plain) {
		long n = 0;
		while (n < len && g->ppos < g->npend) out[n++] = g->pend[g->ppos++];
		if (n < len && g->ipos < g->ilen) {
			long k = g->ilen - g->ipos;
			if (k > len - n) k = len - n;
			memcpy(out + n, g->ibuf + g->ipos, k);
			g->ipos += (int)k;
			n += k;
		}
		if (n == 0 && !g->eof) {
			n = read(g->fd, buf, len);
			if (n < 0) { g->err = "read error"; return -1; }
			g->in += n > 0 ? n : 0;
		}
		return n;
	}
	for (;;) {
		long n;
		if (g->done) return 0;
		n = zi_read(g->zi, buf, len);
		if (n < 0) { g->err = zi_error(g->zi); return -1; }
		if (n > 0) {
			g->crc = zl_crc32(g->crc, buf, n);
			g->size += n;
			return n;
		}
		/* end of a member: the trailer, then maybe another member */
		{
			unsigned char un[16];
			unsigned long crc = 0, isize = 0;
			int k, nu = zi_unused(g->zi, un, sizeof un), a, b;
			/* bytes read ahead go back in front of the input */
			if (nu) {
				int rest = g->npend - g->ppos;
				unsigned char tmp[16];
				memcpy(tmp, un, nu);
				if (rest > 0 && nu + rest <= 16) memcpy(tmp + nu, g->pend + g->ppos, rest);
				else rest = 0;
				memcpy(g->pend, tmp, nu + rest);
				g->npend = nu + rest;
				g->ppos = 0;
			}
			for (k = 0; k < 4; k++) { int c = gz_getc(g); if (c < 0) { g->err = "unexpected end of file"; return -1; } crc |= (unsigned long)c << (8 * k); }
			for (k = 0; k < 4; k++) { int c = gz_getc(g); if (c < 0) { g->err = "unexpected end of file"; return -1; } isize |= (unsigned long)c << (8 * k); }
			if (crc != g->crc) { g->err = "crc error"; return -1; }
			if (isize != (g->size & 0xffffffffUL)) { g->err = "length error"; return -1; }
			a = gz_getc(g);
			if (a < 0) { g->done = 1; return 0; }
			b = gz_getc(g);
			if (a == 0x1f && b == 0x8b) {
				if (read_header(g) < 0) return -1;
				continue;
			}
			g->done = 1;                       /* trailing garbage is ignored */
			return 0;
		}
	}
}

int gzr_is_gzip(gzr *g) { return g->gzip; }
const char *gzr_name(gzr *g) { return g->name; }
long gzr_mtime(gzr *g) { return g->mtime; }
const char *gzr_error(gzr *g) { return g->err ? g->err : "error"; }
long gzr_in(gzr *g) { return (long)g->in - (g->ilen - g->ipos); }

void gzr_close(gzr *g)
{
	if (!g) return;
	if (g->zi) zi_free(g->zi);
	free(g);
}
