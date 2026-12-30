/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef DOSPATH_H
#define DOSPATH_H

/* the whole path, as TOS has it: C:\DIR\NAME */
static void whole(const char *name, char *out, int max)
{
	char s[300];
	int n;

	_unx2dos(name, s, sizeof s);
	if (s[0] && s[1] == ':' && s[2] == '\\') { strncpy(out, s, max - 1); out[max - 1] = 0; }
	else {
		out[0] = s[0] && s[1] == ':' ? (char)(s[0] & ~32) : (char)('A' + Dgetdrv());
		out[1] = ':';
		if (s[0] == '\\') strcpy(out + 2, s);
		else {
			if (Dgetpath(out + 2, out[0] - 'A' + 1) < 0) out[2] = 0;
			n = strlen(out);
			if (out[n - 1] != '\\') { out[n++] = '\\'; out[n] = 0; }
			if (n + strlen(s) < (size_t)max) strcpy(out + n, s[1] == ':' ? s + 2 : s);
		}
	}
	/* U:\C\DIR is C:\DIR */
	if ((out[0] | 32) == 'u' && out[2] == '\\' && out[3] && (out[4] == '\\' || !out[4]) && ((out[3] | 32) >= 'a' && (out[3] | 32) <= 'z')) {
		char drive = (char)(out[3] & ~32);
		memmove(out + 2, out + 4, strlen(out + 4) + 1);
		out[0] = drive;
		if (!out[2]) strcpy(out + 2, "\\");
	}
	while ((n = strlen(out)) > 3 && out[n - 1] == '\\') out[n - 1] = 0;
	while (n > 2 && out[n - 1] == '.' && out[n - 2] == '\\') { out[n > 4 ? n - 2 : n - 1] = 0; n = strlen(out); }
}

#endif
