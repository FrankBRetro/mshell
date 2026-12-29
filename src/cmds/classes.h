/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/* classes.h - SpriNT's four classes of priority, for snice and srenice */
#ifndef CLASSES_H
#define CLASSES_H

#include <string.h>
#include <ctype.h>

static const struct { const char *name; short nice; const char *what; } class_tab[4] =
{
	{ "Low",       20, "only gets what nobody else wants" },
	{ "Normal",     0, "as every program starts" },
	{ "Display",   -5, "goes before the normal ones: what has to move smoothly" },
	{ "Real time", -20, "runs at once: music, MIDI. For a little work at the right moment" }
};

/* the class a nice value is in */
static int class_of(int nice)
{
	return nice <= -20 ? 3 : nice < 0 ? 2 : nice < 20 ? 1 : 0;
}

/* "real time" in one argument or two, "real-time", "realtime", "real", "r": the class, or -1.
 * *used: how many arguments that were */
static int class_named(int argc, char **argv, int *used)
{
	char b[16];
	const char *s = argc > 0 ? argv[0] : "";
	int i, n = 0;

	*used = 1;
	for (; *s && n < 15; s++)
		if (*s != '-' && *s != '_' && *s != ' ') b[n++] = tolower((unsigned char)*s);
	b[n] = 0;
	if (!n || *s || argv[0][0] == '-') return -1;
	if (!strcmp(b, "rt")) return 3;
	for (i = 0; i < 4; i++)
	{
		const char *c = i == 3 ? "realtime" : class_tab[i].name;
		int k;

		for (k = 0; k < n && b[k] == tolower((unsigned char)c[k]); k++)
			;
		if (k < n) continue;
		if (i == 3 && !strcmp(b, "real") && argc > 1 && (!strcmp(argv[1], "time") || !strcmp(argv[1], "Time"))) *used = 2;
		return i;
	}
	return -1;
}

static void class_list(FILE *f)
{
	int i;

	for (i = 0; i < 4; i++) fprintf(f, "  %-10s %s\n", class_tab[i].name, class_tab[i].what);
}

#endif
