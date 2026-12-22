/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * inverse - MSTerm's inverse colours for this shell
 *   inverse [on | off | toggle]
 *
 * Sends MSTerm the escape ESC ] 777 ; inverse ; on BEL (or off, or
 * toggle): the windows of this shell (MSH, ASH or VSH) are drawn with
 * text and background swapped, as View > Inverse colours does.
 */
#include "common.h"

static void usage(void)
{
	fprintf(stderr, "usage: inverse [on | off | toggle]\n");
	exit(2);
}

int main(int argc, char **argv)
{
	const char *what = "toggle";
	if (argc > 2) usage();
	if (argc == 2) {
		if (!strcmp(argv[1], "--help")) usage();
		if (strcmp(argv[1], "on") && strcmp(argv[1], "off") && strcmp(argv[1], "toggle")) usage();
		what = argv[1];
	}
	if (!getenv("MSTERM")) {
		fprintf(stderr, "inverse: only in MSTerm windows\n");
		return 1;
	}
	printf("\033]777;inverse;%s\007", what);
	fflush(stdout);
	return 0;
}
