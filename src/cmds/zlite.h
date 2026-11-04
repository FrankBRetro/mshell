/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * zlite - small deflate/inflate and gzip streams for the MSH tools
 *
 * Written for the Atari ST: compression needs about 200 KB, decompression
 * about 40 KB.  Produces and reads standard deflate data (RFC 1951) and
 * gzip files (RFC 1952), compatible with GNU gzip, zlib and PKZIP.
 */
#ifndef ZLITE_H
#define ZLITE_H

unsigned long zl_crc32(unsigned long crc, const void *buf, long len);

/* ---- raw deflate compression ---- */
typedef struct zdef zdef;
typedef int (*zl_out_fn)(void *ctx, const unsigned char *buf, long len);  /* 0 = ok */

zdef *zd_new(int level, zl_out_fn out, void *ctx);   /* level 1..9 */
int   zd_write(zdef *z, const void *buf, long len);  /* 0 = ok, -1 = output error */
int   zd_finish(zdef *z);                            /* ends the stream */
void  zd_free(zdef *z);

/* ---- raw deflate decompression (pulls input bytes) ---- */
typedef struct zinf zinf;
typedef int (*zl_in_fn)(void *ctx);                  /* next byte, or -1 at end */

zinf *zi_new(zl_in_fn in, void *ctx);
long  zi_read(zinf *z, void *buf, long len);         /* >0 bytes, 0 = end of stream, -1 = error */
const char *zi_error(zinf *z);
int   zi_unused(zinf *z, unsigned char *buf, int max);  /* whole bytes read ahead after the end */
void  zi_free(zinf *z);

/* ---- gzip files ---- */
typedef struct gzw gzw;
gzw  *gzw_open(int fd, int level, const char *name, long mtime);
int   gzw_write(gzw *g, const void *buf, long len);  /* 0 = ok */
int   gzw_close(gzw *g);                             /* writes the trailer; 0 = ok */
long  gzw_in(gzw *g);                                /* bytes written in */
long  gzw_out(gzw *g);                               /* compressed bytes out */

typedef struct gzr gzr;
/* allow_plain: data that is not gzip is passed through unchanged */
gzr  *gzr_open(int fd, int allow_plain);
long  gzr_read(gzr *g, void *buf, long len);         /* >0, 0 = end, -1 = error */
int   gzr_is_gzip(gzr *g);
const char *gzr_name(gzr *g);                        /* original name, or "" */
long  gzr_mtime(gzr *g);
const char *gzr_error(gzr *g);
long  gzr_in(gzr *g);                                /* compressed bytes read */
void  gzr_close(gzr *g);

#endif
