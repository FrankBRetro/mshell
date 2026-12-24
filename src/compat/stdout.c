/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * stdout.c - standard output in a buffer, written a line at a time (see cmini.h).
 */
#include "real.h"

static char obuf[1024];
static int olen, oexit;

void x_flush_out(void)
{
	if (olen) {
		int n = olen;
		olen = 0;
		fwrite(obuf, 1, (size_t)n, stdout);   /* (text mode: CR LF) */
	}
}
static void out_bytes(const char *p, size_t n)
{
	int nl = 0;
	if (!oexit) { oexit = 1; atexit(x_flush_out); }
	if (olen + n > sizeof obuf) {
		x_flush_out();
		if (n > sizeof obuf / 2) { fwrite(p, 1, n, stdout); return; }
	}
	memcpy(obuf + olen, p, n);
	olen += (int)n;
	if (memchr(p, '\n', n)) nl = 1;
	if (nl) x_flush_out();                    /* a line at a time */
}

size_t x_fwrite(const void *p, size_t sz, size_t n, FILE *s)
{
	if (s == stdout) { out_bytes(p, sz * n); return n; }
	if (s == stderr) x_flush_out();
	return fwrite(p, sz, n, s);
}
int x_vfprintf(FILE *s, const char *f, va_list ap)
{
	char tmp[512], *b = tmp;
	va_list ap2;
	int n;
	va_copy(ap2, ap);
	n = vsnprintf(tmp, sizeof tmp, f, ap);
	if (n >= (int)sizeof tmp) {
		b = malloc((size_t)n + 1);
		if (b) vsnprintf(b, (size_t)n + 1, f, ap2);
		else { b = tmp; n = sizeof tmp - 1; }
	}
	va_end(ap2);
	if (n > 0) x_fwrite(b, 1, (size_t)n, s);
	if (b != tmp) free(b);
	return n;
}
int x_vprintf(const char *f, va_list ap) { return x_vfprintf(stdout, f, ap); }
int x_printf(const char *f, ...)
{
	va_list ap;
	int n;
	va_start(ap, f);
	n = x_vfprintf(stdout, f, ap);
	va_end(ap);
	return n;
}
int x_fprintf(FILE *s, const char *f, ...)
{
	va_list ap;
	int n;
	va_start(ap, f);
	n = x_vfprintf(s, f, ap);
	va_end(ap);
	return n;
}
int x_putc(int c, FILE *s)
{
	char ch = (char)c;
	if (s == stdout) { out_bytes(&ch, 1); return (unsigned char)c; }
	if (s == stderr) x_flush_out();
	return fputc(c, s);
}
int x_putchar(int c) { return x_putc(c, stdout); }
int x_fputs(const char *t, FILE *s)
{
	size_t n = strlen(t);
	if (s == stdout) { out_bytes(t, n); return (int)n; }
	if (s == stderr) x_flush_out();
	return fputs(t, s);
}
int x_puts(const char *t) { x_fputs(t, stdout); x_putc('\n', stdout); return 1; }
int x_fflush(FILE *s)
{
	if (!s || s == stdout) x_flush_out();
	return s ? fflush(s) : 0;
}
int x_fclose(FILE *s)
{
	if (s == stdout) x_flush_out();
	cmini_rb_close(s);
	return fclose(s);
}
char *x_fgets(char *b, int n, FILE *s)
{
	char *r;
	x_flush_out();
	if (cmini_rb_gets(s, b, n, &r) == 0) return r;
	return fgets(b, n, s);
}
int x_ungetc(int c, FILE *s)
{
	int r;
	if (cmini_rb_ungetc(s, c, &r) == 0) return r;
	return ungetc(c, s);
}
int x_feof(FILE *s)
{
	int r;
	if (cmini_rb_eof(s, &r) == 0) return r;
	return feof(s);
}
long x_ftell(FILE *s)
{
	long r;
	if (cmini_rb_tell(s, &r) == 0) return r;
	return ftell(s);
}
int x_fseek(FILE *s, long off, int whence)
{
	cmini_rb_drop(s);
	return fseek(s, off, whence);
}
void x_rewind(FILE *s)
{
	cmini_rb_drop(s);
	rewind(s);
}
int x_fgetc(FILE *s)
{
	int c;
	if (s == stdin) x_flush_out();
	if (cmini_rb_getc(s, &c) == 0) return c;
	return fgetc(s);
}
size_t x_fread(void *p, size_t sz, size_t n, FILE *s)
{
	size_t r;
	if (s == stdin) x_flush_out();
	if (cmini_rb_read(s, p, sz, n, &r) == 0) return r;
	return fread(p, sz, n, s);
}
ssize_t x_read(int fd, void *b, size_t n)
{
	long r;
	x_flush_out();
	r = Fread((short)fd, (long)n, b);
	return r < 0 ? cmini_err(r) : (ssize_t)r;
}
ssize_t x_write(int fd, const void *b, size_t n)
{
	long r;
	if (fd == 1 || fd == 2) x_flush_out();
	r = Fwrite((short)fd, (long)n, b);
	return r < 0 ? cmini_err(r) : (ssize_t)r;
}
