/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * vms/parse.c - VSH: DCL command lines taken apart: verbs that may be
 * abbreviated, parameters (with comma lists) and /QUALIFIERS (with
 * values, value lists and /NO forms).
 */

#define V_MAXP 8
#define V_MAXQ 32

typedef struct {
	char name[32];       /* the full name from the verb's list */
	char *value;         /* 0: no value */
	int neg;             /* /NOname */
} v_qual;

struct v_verb;

typedef struct {
	const struct v_verb *verb;
	char word[32];        /* the verb as typed */
	strlist p[V_MAXP];    /* parameters; each a list of comma-separated items */
	int np;
	v_qual q[V_MAXQ];
	int nq;
	char *rest;           /* raw verbs: the rest of the line */
} v_cmd;

typedef int (*v_fn)(v_cmd *c);

typedef struct v_verb {
	const char *name;
	v_fn fn;
	const char *quals;    /* "LOG,CONFIRM,OUTPUT=" (= takes a value) */
	int minp, maxp;
	const char *prompts;  /* "_From|_To" for missing parameters */
	int raw;              /* the text after the verb's qualifiers, unparsed */
	const char *format;
	const char *help;
} v_verb;

static void v_cmd_init(v_cmd *c)
{
	int i;
	memset(c, 0, sizeof *c);
	for (i = 0; i < V_MAXP; i++) linit(&c->p[i]);
}

static void v_cmd_free(v_cmd *c)
{
	int i;
	for (i = 0; i < V_MAXP; i++) lfree(&c->p[i]);
	for (i = 0; i < c->nq; i++) free(c->q[i].value);
	free(c->rest);
}

/* the keyword word in a list "A,B=,C": 1 found (full name in out),
 * 0 unknown, -1 ambiguous.  *takes: the keyword takes a value */
static int v_kw(const char *list, const char *word, char *out, int *takes)
{
	char l[600], *tok, *ctx = 0;
	int found = 0, exact = 0;
	size_t n = strlen(word);
	if (!n) return 0;
	snprintf(l, sizeof l, "%s", list);
	for (tok = strtok_r(l, ",", &ctx); tok; tok = strtok_r(0, ",", &ctx)) {
		char name[40];
		int t = 0;
		size_t k = strlen(tok);
		if (k && tok[k - 1] == '=') { t = 1; tok[--k] = 0; }
		snprintf(name, sizeof name, "%s", tok);
		if (!strcasecmp(name, word)) {
			strcpy(out, name);
			if (takes) *takes = t;
			exact = 1;
			break;
		}
		if (n <= k && !strncasecmp(name, word, n)) {
			if (!found) { strcpy(out, name); if (takes) *takes = t; }
			found++;
		}
	}
	if (exact) return 1;
	if (found == 1) return 1;
	return found > 1 ? -1 : 0;
}

/* a parameter or value token: up to a blank or '/', "quotes" kept as
 * text (without the quotes); outside quotes in upper case, as DCL does */
static const char *v_token(const char *p, str *o, int stop_comma)
{
	sinit(o);
	while (*p && *p != ' ' && *p != '\t' && *p != '/') {
		if (stop_comma && *p == ',') break;
		if (*p == '"') {
			p++;
			while (*p) {
				if (*p == '"') {
					if (p[1] == '"') { sadd(o, '"'); p += 2; continue; }
					p++;
					break;
				}
				sadd(o, *p++);
			}
			continue;
		}
		sadd(o, (char)toupper((unsigned char)*p));
		p++;
	}
	return p;
}

/* split "A,B,C" (outside quotes) into the list */
static void v_split_commas(const char *raw, strlist *l)
{
	str o;
	const char *p = raw;
	int inq = 0;
	sinit(&o);
	for (; *p; p++) {
		if (*p == '"') { inq = !inq; sadd(&o, *p); continue; }
		if (*p == ',' && !inq) { ladd(l, xstrdup(o.s)); o.len = 0; o.s[0] = 0; continue; }
		sadd(&o, *p);
	}
	ladd(l, xstrdup(o.s));
	free(o.s);
}

/* unquote "..." items of a list in place */
static void v_unquote_list(strlist *l)
{
	int i;
	for (i = 0; i < l->n; i++) {
		str o;
		v_token(l->v[i], &o, 0);
		free(l->v[i]);
		l->v[i] = o.s;
	}
}

/* one qualifier at p ('/'); returns the text after it, 0 on an error */
static const char *v_parse_qual(const char *p, const char *quals, v_cmd *c)
{
	char word[40], full[40];
	int k = 0, takes = 0, r, neg = 0;
	p++;
	while ((isalnum((unsigned char)*p) || *p == '_' || *p == '$') && k < 39) word[k++] = *p++;
	word[k] = 0;
	r = quals ? v_kw(quals, word, full, &takes) : 0;
	if (r == 0 && !strncasecmp(word, "NO", 2) && quals) {
		r = v_kw(quals, word + 2, full, &takes);
		neg = r == 1;
	}
	if (r <= 0) {
		if (r < 0) v_msg("DCL", 'W', "ABKEYW", "ambiguous keyword - supply more characters");
		else v_msg("DCL", 'W', "IVQUAL", "unrecognized qualifier - check validity, spelling, and placement");
		v_msg_item(word);
		return 0;
	}
	if (c->nq == V_MAXQ) return p;
	snprintf(c->q[c->nq].name, sizeof c->q[0].name, "%s", full);
	c->q[c->nq].neg = neg;
	c->q[c->nq].value = 0;
	if (*p == '=' || *p == ':') {
		str o;
		p++;
		if (*p == '(') {
			int depth = 0;
			sinit(&o);
			p++;
			while (*p && !(*p == ')' && depth == 0)) {
				if (*p == '(') depth++;
				if (*p == ')') depth--;
				sadd(&o, *p++);
			}
			if (*p == ')') p++;
		} else p = v_token(p, &o, 0);
		if (!takes) {
			v_msg("DCL", 'W', "NOVALU", "value not allowed - remove value specification");
			v_msg_item(full);
			free(o.s);
			return 0;
		}
		c->q[c->nq].value = o.s;
	}
	c->nq++;
	return p;
}

/* the parameters and qualifiers of the text after the verb */
static int v_parse_args(const char *p, const v_verb *vb, v_cmd *c)
{
	while (*p) {
		while (*p == ' ' || *p == '\t') p++;
		if (!*p) break;
		if (*p == '/') {
			if (!(p = v_parse_qual(p, vb->quals, c))) return -1;
			continue;
		}
		{
			str raw;
			const char *s = p;
			int inq = 0;
			sinit(&raw);
			/* the raw parameter, quotes kept so commas in them survive */
			while (*s && (inq || (*s != ' ' && *s != '\t' && *s != '/'))) {
				if (*s == '"') inq = !inq;
				sadd(&raw, *s++);
			}
			p = s;
			if (c->np == vb->maxp || c->np == V_MAXP) {
				v_msg("DCL", 'W', "MAXPARM", "too many parameters - reenter command with fewer parameters");
				v_msg_item(raw.s);
				free(raw.s);
				return -1;
			}
			v_split_commas(raw.s, &c->p[c->np]);
			v_unquote_list(&c->p[c->np]);
			c->np++;
			free(raw.s);
		}
	}
	return 0;
}

/* qualifier lookups: 1 given, 0 given as /NO..., -1 not given */
static int v_q(v_cmd *c, const char *name)
{
	int i;
	for (i = c->nq - 1; i >= 0; i--) if (!strcasecmp(c->q[i].name, name)) return c->q[i].neg ? 0 : 1;
	return -1;
}

static int v_qon(v_cmd *c, const char *name) { return v_q(c, name) == 1; }

static const char *v_qval(v_cmd *c, const char *name)
{
	int i;
	for (i = c->nq - 1; i >= 0; i--) if (!strcasecmp(c->q[i].name, name) && !c->q[i].neg) return c->q[i].value;
	return 0;
}

/* the first item of parameter k, or 0 */
static const char *v_p(v_cmd *c, int k)
{
	return k < c->np && c->p[k].n ? c->p[k].v[0] : 0;
}

/* read a line from the terminal (cooked) */
static int v_read_tty(char *buf, int max)
{
	int n = 0;
	unsigned char ch;
	int r = 0;
	while (n < max - 1 && (r = (int)read(0, &ch, 1)) == 1 && ch != '\n') {
		if (ch == '\r') continue;
		if (ch == 26 && n == 0) { buf[0] = 0; return -1; }      /* ^Z */
		buf[n++] = (char)ch;
	}
	buf[n] = 0;
	if (n == 0 && r != 1) return -1;
	return n;
}

/* missing parameters: asked for ("_File: "), as DCL does */
static int v_prompt_params(const v_verb *vb, v_cmd *c)
{
	char prompts[200], *tok, *ctx = 0;
	int k = 0;
	if (c->np >= vb->minp) return 0;
	if (!interactive || v_level > 0 || !vb->prompts) {
		v_msg("DCL", 'W', "INSFPRM", "missing command parameters - supply all required parameters");
		return -1;
	}
	snprintf(prompts, sizeof prompts, "%s", vb->prompts);
	for (tok = strtok_r(prompts, "|", &ctx); tok; tok = strtok_r(0, "|", &ctx), k++) {
		char line[400];
		if (k < c->np) continue;
		if (k >= vb->minp) break;
		for (;;) {
			printf("%s: ", tok);
			fflush(stdout);
			if (v_read_tty(line, sizeof line) < 0 || got_int) {
				v_msg("DCL", 'W', "INSFPRM", "missing command parameters - supply all required parameters");
				return -1;
			}
			if (line[0]) break;
		}
		/* the answer may hold qualifiers too */
		if (v_parse_args(line, vb, c) < 0) return -1;
	}
	return c->np >= vb->minp ? 0 : -1;
}
