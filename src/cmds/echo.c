/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * echo - print arguments
 *   echo [-neE] [string...]
 */
#include "common.h"

int main(int argc, char **argv)
{
	int i = 1, nl = 1, esc = 0, first = 1;

	while (i < argc && argv[i][0] == '-' && argv[i][1] &&
	       strspn(argv[i] + 1, "neE") == strlen(argv[i] + 1)) {
		const char *f;
		for (f = argv[i] + 1; *f; f++) {
			if (*f == 'n') nl = 0;
			else if (*f == 'e') esc = 1;
			else esc = 0;
		}
		i++;
	}
	for (; i < argc; i++) {
		const char *s = argv[i];
		if (!first) putchar(' ');
		first = 0;
		for (; *s; s++) {
			if (!esc || *s != '\\' || !s[1]) { putchar(*s); continue; }
			s++;
			switch (*s) {
			case 'n': putchar('\n'); break;
			case 't': putchar('\t'); break;
			case 'r': putchar('\r'); break;
			case 'a': putchar(7); break;
			case 'b': putchar(8); break;
			case 'e': putchar(27); break;
			case 'f': putchar(12); break;
			case 'v': putchar(11); break;
			case '\\': putchar('\\'); break;
			case 'c': return 0;
			case '0': {                       /* \0nnn octal */
				int v = 0, k;
				for (k = 0; k < 3 && s[1] >= '0' && s[1] <= '7'; k++) v = v * 8 + (*++s - '0');
				putchar(v);
				break;
			}
			default: putchar('\\'); putchar(*s);
			}
		}
	}
	if (nl) putchar('\n');
	return 0;
}
