/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * date - show or set the date and time
 *   date [-u] [+format]
 *   date [-u] MMDDhhmm[[CC]YY][.ss]       (set the clock: on the Atari)
 *
 * Without a format: "Tue Dec 22 22:02:00 2026" (with the time zone when
 * TZ names one).  The format is printed with these replaced:
 *   %a %A  weekday, short and long     %b %B  month, short and long (%h = %b)
 *   %d %e  day of the month 01-31, 1-31  %m  month 01-12
 *   %y %Y  year, 2 and 4 digits         %C  century
 *   %H %I  hour 00-23, 01-12            %M %S  minutes, seconds   %p  AM/PM
 *   %j     day of the year 001-366      %u %w  weekday 1-7 (Mon), 0-6 (Sun)
 *   %D = %m/%d/%y  %F = %Y-%m-%d  %T = %H:%M:%S  %R = %H:%M  %r = %I:%M:%S %p
 *   %c = the default  %s  seconds since 1970  %Z  time zone  %n %t %%
 * The formatting is done here, so it is the same on every C library.
 *
 * Setting the clock uses GEMDOS (Tsetdate/Tsettime: MiNT's and MagiC's
 * time; the hardware clock as TOS keeps it).
 */
#include "common.h"
#include <time.h>
#include <ctype.h>
#ifdef __MINT__
#include <mint/osbind.h>
#endif

static const char *wday[7] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
static const char *mon[12] = { "January", "February", "March", "April", "May", "June", "July",
                               "August", "September", "October", "November", "December" };

static void usage(void)
{
	fprintf(stderr, "usage: date [-u] [+format]\n"
	                "       date [-u] MMDDhhmm[[CC]YY][.ss]\n");
	exit(2);
}

static void out_n(int width, long v)
{
	printf("%0*ld", width, v);
}

static void fmt(const char *f, const struct tm *tm, time_t t, int utc)
{
	for (; *f; f++) {
		int h12;
		if (*f != '%' || !f[1]) { putchar(*f); continue; }
		h12 = tm->tm_hour % 12 ? tm->tm_hour % 12 : 12;
		switch (*++f) {
		case 'a': printf("%.3s", wday[tm->tm_wday]); break;
		case 'A': fputs(wday[tm->tm_wday], stdout); break;
		case 'b': case 'h': printf("%.3s", mon[tm->tm_mon]); break;
		case 'B': fputs(mon[tm->tm_mon], stdout); break;
		case 'C': out_n(2, (tm->tm_year + 1900) / 100); break;
		case 'd': out_n(2, tm->tm_mday); break;
		case 'e': printf("%2d", tm->tm_mday); break;
		case 'm': out_n(2, tm->tm_mon + 1); break;
		case 'y': out_n(2, (tm->tm_year + 1900) % 100); break;
		case 'Y': printf("%d", tm->tm_year + 1900); break;
		case 'H': out_n(2, tm->tm_hour); break;
		case 'I': out_n(2, h12); break;
		case 'M': out_n(2, tm->tm_min); break;
		case 'S': out_n(2, tm->tm_sec); break;
		case 'p': fputs(tm->tm_hour < 12 ? "AM" : "PM", stdout); break;
		case 'j': out_n(3, tm->tm_yday + 1); break;
		case 'u': printf("%d", tm->tm_wday ? tm->tm_wday : 7); break;
		case 'w': printf("%d", tm->tm_wday); break;
		case 'D': fmt("%m/%d/%y", tm, t, utc); break;
		case 'F': fmt("%Y-%m-%d", tm, t, utc); break;
		case 'T': fmt("%H:%M:%S", tm, t, utc); break;
		case 'R': fmt("%H:%M", tm, t, utc); break;
		case 'r': fmt("%I:%M:%S %p", tm, t, utc); break;
		case 'c': fmt("%a %b %e %H:%M:%S %Y", tm, t, utc); break;
		case 's': printf("%ld", (long)t); break;
		case 'Z': {
			const char *z = utc ? "UTC" : getenv("TZ");
			if (z) {
				/* "GMT0BST": the name in front of the offset */
				while (*z && (isalpha((unsigned char)*z))) putchar(*z++);
			}
			break;
		}
		case 'n': putchar('\n'); break;
		case 't': putchar('\t'); break;
		case '%': putchar('%'); break;
		default: putchar('%'); putchar(*f); break;
		}
	}
}

/* two digits from s (0-99), or -1 */
static int two(const char *s)
{
	if (!isdigit((unsigned char)s[0]) || !isdigit((unsigned char)s[1])) return -1;
	return (s[0] - '0') * 10 + (s[1] - '0');
}

/* date MMDDhhmm[[CC]YY][.ss]: 0 when set */
static int set_clock(const char *a, int utc)
{
	const struct tm *now;
	time_t t = time(0);
	int len, mo, d, h, mi, y, s = 0;
	const char *dot = strchr(a, '.');
	len = dot ? (int)(dot - a) : (int)strlen(a);
	now = utc ? gmtime(&t) : localtime(&t);
	if (len != 8 && len != 10 && len != 12) return -1;
	mo = two(a); d = two(a + 2); h = two(a + 4); mi = two(a + 6);
	y = now->tm_year + 1900;
	if (len == 10) { int yy = two(a + 8); if (yy < 0) return -1; y = yy < 70 ? 2000 + yy : 1900 + yy; }
	if (len == 12) { int cc = two(a + 8), yy = two(a + 10); if (cc < 0 || yy < 0) return -1; y = cc * 100 + yy; }
	if (dot) { s = two(dot + 1); if (s < 0 || dot[3]) return -1; }
	if (mo < 1 || mo > 12 || d < 1 || d > 31 || h < 0 || h > 23 || mi < 0 || mi > 59 || s > 59) return -1;
	if (y < 1980 || y > 2107) {
		fprintf(stderr, "date: the Atari's clock holds 1980 to 2107\n");
		return 1;
	}
#ifdef __MINT__
	if (utc) {
		/* UTC given: as local time, the TZ offset of now */
		struct tm g = *gmtime(&t), l = *localtime(&t);
		long off = ((l.tm_hour - g.tm_hour) * 60L + (l.tm_min - g.tm_min));
		if (l.tm_yday != g.tm_yday) off += (l.tm_yday > g.tm_yday || l.tm_year > g.tm_year) ? 1440 : -1440;
		mi += (int)off;
		while (mi < 0) { mi += 60; h--; }
		while (mi >= 60) { mi -= 60; h++; }
		if (h < 0 || h > 23) {
			fprintf(stderr, "date: with -u, give a time on the same day here\n");
			return 1;
		}
	}
	if (Tsetdate((unsigned)(((y - 1980) << 9) | (mo << 5) | d)) < 0 ||
	    Tsettime((unsigned)((h << 11) | (mi << 5) | (s / 2))) < 0) {
		fprintf(stderr, "date: the clock could not be set\n");
		return 1;
	}
	return 0;
#else
	(void)utc;
	fprintf(stderr, "date: setting the clock is only done on the Atari\n");
	return 1;
#endif
}

int main(int argc, char **argv)
{
	int i, utc = 0;
	const char *f = 0, *set = 0;
	time_t t;
	const struct tm *tm;
	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-u")) utc = 1;
		else if (argv[i][0] == '+') f = argv[i] + 1;
		else if (isdigit((unsigned char)argv[i][0]) && !set) set = argv[i];
		else usage();
	}
	if (set) {
		int r = set_clock(set, utc);
		if (r < 0) {
			fprintf(stderr, "date: %s: not MMDDhhmm[[CC]YY][.ss]\n", set);
			return 2;
		}
		if (r > 0) return 1;
	}
	t = time(0);
	tm = utc ? gmtime(&t) : localtime(&t);
	if (!tm) { fprintf(stderr, "date: no time\n"); return 1; }
	if (f) fmt(f, tm, t, utc);
	else {
		/* "Tue Dec 22 22:02:00 GMT 2026": the zone only when one is named */
		const char *z = utc ? "UTC" : getenv("TZ");
		fmt("%a %b %e %H:%M:%S ", tm, t, utc);
		if (z && isalpha((unsigned char)*z)) { fmt("%Z", tm, t, utc); putchar(' '); }
		fmt("%Y", tm, t, utc);
	}
	putchar('\n');
	return 0;
}
