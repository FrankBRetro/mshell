/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * vms/proc.c - VSH: running a command line (assignments, symbols as
 * commands, verbs, foreign commands), command procedures (@file with
 * IF/THEN/ELSE/ENDIF, GOTO, GOSUB, ON, EXIT), HELP, the verb table and
 * the parts msh calls: the prompt, the window title, start-up.
 */

/* ---------------------------------------------------------------- */
/* command procedures                                                 */
/* ---------------------------------------------------------------- */
#define V_MAXIF 32
enum { IF_RUN, IF_WAIT, IF_DONE, IF_OUTER };   /* running, waiting for ELSE, after the THEN part, an outer IF is false */

typedef struct {
	char **line;
	int n, pc;
	char vname[400];              /* F$ENVIRONMENT("PROCEDURE") */
	int ifs[V_MAXIF], nif;
	int gosub[16], ngosub;
	int on_level;                 /* 0 WARNING, 2 ERROR, 4 SEVERE_ERROR */
	char on_action[300];
	int on_off;                   /* SET NOON */
	int done;
} v_proc;

#define V_MAXPROC 16
static v_proc *v_procs[V_MAXPROC];
static int v_nproc;
static int v_stopping;                /* STOP: every procedure ends */

static v_proc *v_cur(void) { return v_nproc ? v_procs[v_nproc - 1] : 0; }
static int v_in_procedure(void) { return v_nproc > 0; }

static const char *v_current_proc_name(void)
{
	v_proc *p = v_cur();
	return p ? p->vname : "";
}

static void v_set_on(int on)
{
	v_proc *p = v_cur();
	if (p) p->on_off = !on;
}

static void v_stop_all(void)
{
	int i;
	v_stopping = 1;
	for (i = 0; i < v_nproc; i++) v_procs[i]->done = 1;
}

/* the line is "LABEL:" (or "LABEL: command"): the label's length */
static int v_label_len(const char *s)
{
	int k = 0;
	while (isalnum((unsigned char)s[k]) || s[k] == '_' || s[k] == '$') k++;
	if (k < 2 || s[k] != ':' || s[k + 1] == ':' || s[k + 1] == '=') return 0;
	return k;
}

/* where a command line of a procedure starts (after "$" and a label) */
static const char *v_proc_text(const char *l, char *label, int max)
{
	int k;
	while (*l == ' ' || *l == '\t') l++;
	if (*l != '$') return 0;
	l++;
	while (*l == ' ' || *l == '\t') l++;
	if (label) label[0] = 0;
	if ((k = v_label_len(l)) != 0) {
		if (label) snprintf(label, max, "%.*s", k, l);
		l += k + 1;
		while (*l == ' ' || *l == '\t') l++;
	}
	return l;
}

static int v_goto(const char *label)
{
	v_proc *p = v_cur();
	int i;
	if (!p) {
		v_msg("DCL", 'W', "USGOTO", "target of GOTO not found - check spelling and presence of label");
		v_msg_item(label);
		return -1;
	}
	for (i = 0; i < p->n; i++) {
		char l[64];
		if (v_proc_text(p->line[i], l, sizeof l) && l[0] && !strcasecmp(l, label)) {
			p->pc = i;
			p->nif = 0;
			return 0;
		}
	}
	v_msg("DCL", 'W', "USGOTO", "target of GOTO not found - check spelling and presence of label");
	v_msg_item(label);
	p->done = 1;
	return -1;
}

/* the next line of data (not starting with "$") in the procedure */
static int v_next_data_line(char *buf, int max)
{
	v_proc *p = v_cur();
	const char *l;
	if (!p || p->pc >= p->n) return -1;
	l = p->line[p->pc];
	{
		const char *t = l;
		while (*t == ' ' || *t == '\t') t++;
		if (*t == '$') return -1;
	}
	p->pc++;
	snprintf(buf, max, "%s", l);
	return 0;
}

static int v_skipping(void)
{
	v_proc *p = v_cur();
	return p && p->nif && p->ifs[p->nif - 1] != IF_RUN;
}

/* read a procedure, continuation lines ("-" at the end) joined */
static int v_load_proc(const char *host, v_proc *p)
{
	FILE *f = fopen(host, "r");
	char line[1024];
	str cont;
	int have = 0, cap = 0;
	if (!f) return -1;
	p->line = 0;
	p->n = 0;
	sinit(&cont);
	while (fgets(line, sizeof line, f)) {
		char *e = line + strlen(line), *t;
		while (e > line && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
		if (have) {
			t = line;
			while (*t == ' ' || *t == '\t') t++;
			if (*t == '$') t++;                      /* "$ " on a continuation line */
			sadds(&cont, t);
		} else sadds(&cont, line);
		/* a command line ending in "-" goes on (outside quotes and comments) */
		{
			char *s = cont.s;
			int inq = 0, cmd;
			char *last = 0;
			while (*s == ' ' || *s == '\t') s++;
			cmd = *s == '$';
			for (; *s; s++) {
				if (*s == '"') inq = !inq;
				if (*s == '!' && !inq) break;
				if (*s != ' ' && *s != '\t') last = s;
			}
			if (cmd && last && *last == '-') {
				*last = 0;
				cont.len = (int)strlen(cont.s);
				have = 1;
				continue;
			}
		}
		if (p->n == cap) { cap = cap ? cap * 2 : 64; p->line = realloc(p->line, cap * sizeof(char *)); }
		p->line[p->n++] = xstrdup(cont.s);
		cont.len = 0;
		cont.s[0] = 0;
		have = 0;
	}
	if (cont.len) {
		if (p->n == cap) { cap = cap ? cap * 2 : 64; p->line = realloc(p->line, cap * sizeof(char *)); }
		p->line[p->n++] = xstrdup(cont.s);
	}
	free(cont.s);
	fclose(f);
	return 0;
}

static void v_free_proc(v_proc *p)
{
	int i;
	for (i = 0; i < p->n; i++) free(p->line[i]);
	free(p->line);
	free(p);
}

/* has the last command's severity reached the ON level? */
static int v_on_hit(v_proc *p)
{
	int sev = (int)(v_status & 7);
	if (p->on_off) return 0;
	if (sev == V_SUCCESS || sev == V_INFO) return 0;
	if (sev == V_WARNING) return p->on_level == 0;
	if (sev == V_ERROR) return p->on_level <= 2;
	return 1;                                         /* severe */
}

static int v_run_proc(const char *host, const char *vname, v_cmd *args)
{
	v_proc *p;
	int i, k;
	long st;
	if (v_nproc == V_MAXPROC) { v_msg("DCL", 'F', "PROCDEPTH", "command procedures nested too deeply"); return -1; }
	p = calloc(1, sizeof *p);
	if (!p || v_load_proc(host, p) < 0) {
		v_msg("DCL", 'E', "OPENIN", "error opening %s as input", vname);
		v_rms(errno);
		free(p);
		return -1;
	}
	snprintf(p->vname, sizeof p->vname, "%s", vname);
	p->on_level = 2;
	strcpy(p->on_action, "EXIT");
	v_procs[v_nproc++] = p;
	v_level++;
	/* P1 ... P8 */
	for (k = 0; k < 8; k++) {
		char pn[4];
		str v;
		sprintf(pn, "P%d", k + 1);
		sinit(&v);
		if (args && k + 1 < args->np)
			for (i = 0; i < args->p[k + 1].n; i++) { if (i) sadd(&v, ','); sadds(&v, args->p[k + 1].v[i]); }
		v_sym_set(pn, v.s, 0, 0);
		free(v.s);
	}
	v_status = V_SUCCESS;
	while (!p->done && p->pc < p->n && !got_int && !v_stopping) {
		const char *l = p->line[p->pc++], *t = v_proc_text(l, 0, 0);
		if (!t) continue;                                 /* data not read by anything */
		if (v_verify && !v_skipping()) { printf("%s\n", l); fflush(stdout); }
		if (!*t) continue;
		v_exec(t);
		if (p->done) break;
		if (!v_skipping() && v_on_hit(p)) {
			char act[300];
			snprintf(act, sizeof act, "%s", p->on_action);
			p->on_level = 2;                           /* ON is used once, then ON ERROR THEN EXIT */
			strcpy(p->on_action, "EXIT");
			st = v_status;
			v_exec(act);
			if (!strncasecmp(act, "EXIT", 4)) v_status = st;
		}
	}
	if (got_int && !p->done) { v_msg("DCL", 'W', "CONTROLY", "operation interrupted by CTRL/Y"); }
	st = v_status;
	v_sym_drop_level(v_level);
	v_level--;
	v_nproc--;
	v_free_proc(p);
	if (!v_nproc) v_stopping = 0;
	v_status = st;
	return 0;
}

/* @file [p1 ... p8] */
static int c_at(v_cmd *c)
{
	strlist t;
	char vs[500];
	const char *spec = v_p(c, 0);
	int r;
	if (!spec) { v_msg("DCL", 'W', "INSFPRM", "missing command parameters - supply all required parameters"); return 0; }
	linit(&t);
	r = v_expand(spec, ".COM", 0, &t);
	if (r <= 0 || !v_exists(t.v[0])) {
		v_msg("DCL", 'E', "OPENIN", "error opening %s as input", spec);
		if (r == -2) v_msg2("RMS", 'F', "DEV", "error in device name or inappropriate device type for operation");
		else v_msg2("RMS", 'E', "FNF", "file not found");
		lfree(&t);
		return 0;
	}
	v_vms_spec(t.v[0], vs, sizeof vs);
	v_run_proc(t.v[0], vs, c);
	lfree(&t);
	return 0;
}

/* ---------------------------------------------------------------- */
/* IF, THEN, ELSE, ENDIF, GOTO, GOSUB, RETURN, EXIT, ON               */
/* ---------------------------------------------------------------- */
/* the position of the word THEN (outside quotes) in text, or 0 */
static const char *v_find_then(const char *text)
{
	const char *p;
	int inq = 0;
	for (p = text; *p; p++) {
		if (*p == '"') inq = !inq;
		if (inq) continue;
		if ((p == text || p[-1] == ' ' || p[-1] == ')' || p[-1] == '\t' || p[-1] == '"') &&
		    !strncasecmp(p, "THEN", 4) && (!p[4] || p[4] == ' ' || p[4] == '\t' || p[4] == '$'))
			return p;
	}
	return 0;
}

static int c_if(v_cmd *c)
{
	const char *text = c->rest ? c->rest : "", *th = v_find_then(text);
	v_proc *p = v_cur();
	char cond[600];
	int r;
	snprintf(cond, sizeof cond, "%.*s", th ? (int)(th - text) : (int)strlen(text), text);
	if (!th && !p) {
		v_msg("DCL", 'W', "NOTHEN", "IF command does not contain a THEN clause");
		return 0;
	}
	r = v_eval_true(cond);
	if (r < 0) return 0;
	v_status = V_SUCCESS;
	if (th) {
		const char *after = th + 4;
		while (*after == ' ' || *after == '\t') after++;
		if (*after == '$') { after++; while (*after == ' ') after++; }
		if (*after) {
			if (r) v_exec(after);
			return 0;
		}
	}
	/* a block: THEN (on this line or the next), ELSE, ENDIF */
	if (!p) { v_msg("DCL", 'W', "NOTHEN", "IF command does not contain a THEN clause"); return 0; }
	if (p->nif == V_MAXIF) { v_msg("DCL", 'F', "NESTING", "IF blocks nested too deeply"); p->done = 1; return 0; }
	p->ifs[p->nif++] = r ? IF_RUN : IF_WAIT;
	return 0;
}

static int c_then(v_cmd *c) { (void)c; v_status = V_SUCCESS; return 0; }

static int c_else(v_cmd *c)
{
	v_proc *p = v_cur();
	(void)c;
	if (!p || !p->nif) { v_msg("DCL", 'W', "INVELSE", "ELSE without an IF block"); return 0; }
	if (p->ifs[p->nif - 1] == IF_RUN) p->ifs[p->nif - 1] = IF_DONE;
	else if (p->ifs[p->nif - 1] == IF_WAIT) p->ifs[p->nif - 1] = IF_RUN;
	v_status = V_SUCCESS;
	return 0;
}

static int c_endif(v_cmd *c)
{
	v_proc *p = v_cur();
	(void)c;
	if (!p || !p->nif) { v_msg("DCL", 'W', "INVENDIF", "ENDIF without an IF block"); return 0; }
	p->nif--;
	v_status = V_SUCCESS;
	return 0;
}

static int c_goto(v_cmd *c)
{
	if (v_goto(v_p(c, 0)) == 0) v_status = V_SUCCESS;
	return 0;
}

static int c_gosub(v_cmd *c)
{
	v_proc *p = v_cur();
	int pc;
	if (!p) { v_goto(v_p(c, 0)); return 0; }
	pc = p->pc;
	if (p->ngosub == 16) { v_msg("DCL", 'F', "NESTING", "GOSUB nested too deeply"); p->done = 1; return 0; }
	if (v_goto(v_p(c, 0)) == 0) {
		p->gosub[p->ngosub++] = pc;
		v_status = V_SUCCESS;
	}
	return 0;
}

static int c_return(v_cmd *c)
{
	v_proc *p = v_cur();
	if (!p || !p->ngosub) { v_msg("DCL", 'W', "NOGOSUB", "RETURN without GOSUB"); return 0; }
	p->pc = p->gosub[--p->ngosub];
	if (c->np) { v_val v; if (v_eval(v_p(c, 0), &v) == 0) { v_status = v_as_int(&v); v_val_free(&v); } }
	else v_status = V_SUCCESS;
	return 0;
}

static int c_exit(v_cmd *c)
{
	v_proc *p = v_cur();
	long st = v_status;
	if (c->rest) {
		const char *s = c->rest;
		while (*s == ' ') s++;
		if (*s) { v_val v; if (v_eval(s, &v) == 0) { st = v_as_int(&v); v_val_free(&v); } }
	}
	if (p) p->done = 1;
	v_status = st;
	return 0;
}

/* ON WARNING | ERROR | SEVERE_ERROR | CONTROL_Y THEN command */
static int c_on(v_cmd *c)
{
	const char *text = c->rest ? c->rest : "", *th = v_find_then(text);
	char kw[40], full[40];
	int k = 0, r;
	v_proc *p = v_cur();
	while (*text == ' ') text++;
	while ((isalnum((unsigned char)text[k]) || text[k] == '_') && k < 39) { kw[k] = text[k]; k++; }
	kw[k] = 0;
	if (!th) { v_msg("DCL", 'W', "NOTHEN", "ON command does not contain a THEN clause"); return 0; }
	r = v_kw("WARNING,ERROR,SEVERE_ERROR,CONTROL_Y", kw, full, 0);
	if (r <= 0) { v_msg("DCL", 'W', "IVKEYW", "unrecognized keyword - check validity and spelling"); v_msg_item(kw); return 0; }
	if (p && strcmp(full, "CONTROL_Y")) {
		const char *a = th + 4;
		while (*a == ' ') a++;
		if (*a == '$') a++;
		while (*a == ' ') a++;
		p->on_level = !strcmp(full, "WARNING") ? 0 : !strcmp(full, "ERROR") ? 2 : 4;
		snprintf(p->on_action, sizeof p->on_action, "%s", a);
	}
	v_status = V_SUCCESS;
	return 0;
}

static const v_verb *v_find_verb(const char *word, int *ambiguous);

/* ---------------------------------------------------------------- */
/* the verbs                                                          */
/* ---------------------------------------------------------------- */
#define VERBI(n, f, q, a, b, p, r, fm, h) { n, f, q, a, b, p, r, 0, 0 },
#define VERBX(n, f, q, a, b, p, r, fm, h) { n, 0, q, a, b, p, r, 0, 0 },
static const v_verb v_verbs[] = {
#include "verbs.h"
	{ 0, 0, 0, 0, 0, 0, 0, 0, 0 }
};

/* a verb from what was typed: exact, or a unique abbreviation (only
 * the first four characters count, as in DCL) */
static const v_verb *v_find_verb(const char *word, int *ambiguous)
{
	int i, found = -1, n = 0;
	char w[8];
	size_t len;
	*ambiguous = 0;
	for (i = 0; v_verbs[i].name; i++) if (!strcasecmp(v_verbs[i].name, word)) return &v_verbs[i];
	snprintf(w, sizeof w, "%.4s", word);
	len = strlen(w);
	if (!len) return 0;
	for (i = 0; v_verbs[i].name; i++)
		if (!strncasecmp(v_verbs[i].name, w, len)) { found = i; n++; }
	/* DCL's own short forms */
	if (n > 1) {
		static const char *pref[][2] = { { "D", "DIRECTORY" }, { "DE", "DEFINE" }, { "DEL", "DELETE" }, { "DI", "DIRECTORY" },
		                                 { "E", "EDIT" }, { "S", "SHOW" }, { "SE", "SET" }, { "R", "RUN" }, { "T", "TYPE" },
		                                 { "C", "CONTINUE" }, { "CO", "COPY" }, { "EX", "EXIT" }, { "G", "GOTO" }, { "W", "WRITE" },
		                                 { "RE", "RECALL" }, { 0, 0 } };
		int k;
		for (k = 0; pref[k][0]; k++)
			if (!strcasecmp(w, pref[k][0])) {
				for (i = 0; v_verbs[i].name; i++) if (!strcmp(v_verbs[i].name, pref[k][1])) return &v_verbs[i];
			}
		*ambiguous = 1;
		return 0;
	}
	return n == 1 ? &v_verbs[found] : 0;
}

/* ---------------------------------------------------------------- */
/* one command line                                                   */
/* ---------------------------------------------------------------- */
/* "NAME = value", "NAME == value", "NAME := text", "NAME :== text" */
static int v_assignment(const char *s)
{
	const char *p = s, *name_end;
	char name[64];
	int global = 0, text = 0;
	while (isalnum((unsigned char)*p) || *p == '_' || *p == '$' || *p == '*') p++;
	name_end = p;
	if (name_end == s) return 0;
	while (*p == ' ' || *p == '\t') p++;
	if (*p == ':' && p[1] == '=') { text = 1; p++; }
	if (*p != '=') return 0;
	p++;
	if (*p == '=') { global = 1; p++; }
	snprintf(name, sizeof name, "%.*s", (int)(name_end - s), s);
	while (*p == ' ' || *p == '\t') p++;
	if (text) {
		/* the text, quotes removed; unquoted parts compressed */
		str o;
		const char *q = p;
		int inq = 0, sp = 0;
		sinit(&o);
		for (; *q; q++) {
			if (*q == '"') {
				if (inq && q[1] == '"') { sadd(&o, '"'); q++; continue; }
				inq = !inq;
				continue;
			}
			if (!inq && (*q == ' ' || *q == '\t')) { if (!sp && o.len) sadd(&o, ' '); sp = 1; continue; }
			sp = 0;
			sadd(&o, inq ? *q : (char)toupper((unsigned char)*q));
		}
		while (o.len && o.s[o.len - 1] == ' ') o.s[--o.len] = 0;
		v_sym_set(name, o.s, global, 0);
		free(o.s);
	} else {
		v_val v;
		char *t;
		if (!*p) { v_sym_set(name, "", global, 0); v_status = V_SUCCESS; return 1; }
		if (v_eval(p, &v) < 0) return 1;
		t = v_as_str(&v);
		v_sym_set(name, t, global, !v.is_str);
		free(t);
		v_val_free(&v);
	}
	v_status = V_SUCCESS;
	return 1;
}

/* a command that is not a verb: DCL$PATH ("automatic foreign commands") */
static int v_dcl_path(const char *word, const char *rest)
{
	const char *path = v_lnm_get("DCL$PATH");
	char list[420], *tok, *ctx = 0;
	if (!path) return 0;
	snprintf(list, sizeof list, "%s", path);
	for (tok = strtok_r(list, ",", &ctx); tok; tok = strtok_r(0, ",", &ctx)) {
		char spec[500];
		strlist t;
		while (*tok == ' ') tok++;
		snprintf(spec, sizeof spec, "%s%s", tok, word);
		linit(&t);
		if (v_expand(spec, 0, 0, &t) > 0) {
			char *prog = find_program(t.v[0]);
			if (prog) {
				lfree(&t);
				v_run_program(prog, rest, 0);
				free(prog);
				return 1;
			}
			{
				/* a command procedure on DCL$PATH */
				char com[600];
				snprintf(com, sizeof com, "%s.COM", t.v[0]);
				if (v_exists(com)) {
					v_cmd a;
					v_cmd_init(&a);
					ladd(&a.p[0], xstrdup(com));
					a.np = 1;
					v_parse_args(rest, &v_verbs[0], &a);
					v_run_proc(com, spec, &a);
					v_cmd_free(&a);
					lfree(&t);
					return 1;
				}
			}
		}
		lfree(&t);
	}
	return 0;
}

static int v_exec_text(const char *text, int depth);

/* /OUTPUT=file: the command's standard output into the file */
static int v_redirect(v_cmd *c, int *saved)
{
	const char *o = v_qval(c, "OUTPUT");
	char *h;
	int fd;
	*saved = -1;
	if (!o || v_is_tt(o)) return 0;
	if (c->verb && (c->verb->fn == c_gzip || c->verb->fn == c_gunzip)) return 0;   /* their own /OUTPUT */
	if (!(h = v_host_path(o, ".LIS", "DCL"))) return -1;
	fflush(stdout);
	fd = open(h, O_WRONLY | O_CREAT | O_TRUNC, 0666);
	if (fd < 0) {
		v_msg("DCL", 'E', "OPENOUT", "error opening %s as output", o);
		v_rms(errno);
		free(h);
		return -1;
	}
	*saved = dup(1);
	dup2(fd, 1);
	close(fd);
	free(h);
	return 0;
}

static void v_unredirect(int saved)
{
	if (saved < 0) return;
	fflush(stdout);
	dup2(saved, 1);
	close(saved);
}

/* ---------------------------------------------------------------- */
/* the verbs kept as programs in MSHELL\SYSEXE                        */
/* ---------------------------------------------------------------- */
/* the logical names go to them in VSH_LNM: "Sname=value" (system) or
 * "Pname=value", one a line */
static void v_export_lnms(void)
{
	str o;
	int i;
	sinit(&o);
	for (i = 0; i < v_nlnm; i++) {
		if (o.len) sadd(&o, '\n');
		sadd(&o, v_lnms[i].system ? 'S' : 'P');
		sadds(&o, v_lnms[i].name);
		sadd(&o, '=');
		sadds(&o, v_lnms[i].value);
	}
	setenv("VSH_LNM", o.s, 1);
	free(o.s);
}

/* run one with the rest of the line (qualifiers and parameters, as typed)
 * in VSH_ARGS; its exit code is the severity, 8 added for the inhibit bit */
static void v_run_ext(const v_verb *vb, const char *rest)
{
	char prog[500];
	str o;
	int rc, k, n;
	n = snprintf(prog, sizeof prog, "%sSYSEXE/", v_base);
	for (k = 0; vb->name[k] && k < 8 && n < (int)sizeof prog - 6; k++) prog[n++] = vb->name[k];
	strcpy(prog + n, ".TTP");
	v_export_lnms();
	setenv("VSH_INTERACTIVE", interactive && !v_level ? "1" : "0", 1);
	sinit(&o);
	sadds(&o, "VSH_ARGS=");
	v_shq(&o, rest);
	sadd(&o, ' ');
	v_shq(&o, prog);
	fflush(stdout);
	rc = run_line(o.s);
	free(o.s);
	if (rc == 126 || rc == 127) {
		v_msg("DCL", 'W', "ACTIMAGE", "error activating image %s", prog);
		return;
	}
	v_status = (rc & 7) | ((rc & 8) ? 0x10000000L : 0);
}

static int v_exec_text(const char *s, int depth)
{
	char word[64];
	const char *p = s, *rest;
	const v_verb *vb;
	int amb, k = 0, saved;
	v_cmd c;
	v_sym *y;

	while (*s == ' ' || *s == '\t' || *s == '$') s++;
	if (!*s) return 0;
	/* skipped by an IF block: only the block words count */
	if (v_skipping()) {
		v_proc *pr = v_cur();
		while ((isalpha((unsigned char)s[k]) || s[k] == '_') && k < 63) { word[k] = s[k]; k++; }
		word[k] = 0;
		if (!strcasecmp(word, "IF")) {
			const char *th = v_find_then(s);
			const char *after = th ? th + 4 : 0;
			if (after) while (*after == ' ' || *after == '\t') after++;
			if (!th || !*after) pr->ifs[pr->nif++] = IF_OUTER;           /* a block inside a skipped one */
		} else if (!strcasecmp(word, "ELSE")) {
			if (pr->ifs[pr->nif - 1] == IF_WAIT) pr->ifs[pr->nif - 1] = IF_RUN;
			else if (pr->ifs[pr->nif - 1] == IF_RUN) pr->ifs[pr->nif - 1] = IF_DONE;
		} else if (!strcasecmp(word, "ENDIF")) pr->nif--;
		return 0;
	}
	if (*s == '@') {
		v_verb at = v_verbs[0];
		v_cmd_init(&c);
		snprintf(c.word, sizeof c.word, "@");
		if (v_parse_args(s + 1, &at, &c) == 0 && v_redirect(&c, &saved) == 0) {
			c_at(&c);
			v_unredirect(saved);
		}
		v_cmd_free(&c);
		return 0;
	}
	if (v_assignment(s)) return 0;
	p = s;
	while (*p && *p != ' ' && *p != '\t' && *p != '/' && k < 63) word[k++] = *p++;
	word[k] = 0;
	rest = p;
	/* a symbol as a command: its value replaces the word (once) */
	if (depth == 0 && (y = v_sym_find(word, 0)) != 0) {
		if (y->value[0] == '$') {
			/* a foreign command */
			char *prog = v_find_program(y->value + 1);
			if (!prog) {
				v_msg("DCL", 'W', "ACTIMAGE", "error activating image %s", y->value + 1);
				v_msg2("RMS", 'E', "FNF", "file not found");
				return 0;
			}
			v_run_program(prog, rest, 0);
			free(prog);
			return 0;
		}
		{
			str o;
			sinit(&o);
			sadds(&o, y->value);
			sadds(&o, rest);
			v_exec_text(o.s, depth + 1);
			free(o.s);
			return 0;
		}
	}
	vb = v_find_verb(word, &amb);
	if (!vb) {
		if (amb) {
			v_msg("DCL", 'W', "ABVERB", "ambiguous command verb - supply more characters");
			v_msg_item(word);
			return 0;
		}
		if (v_dcl_path(word, rest)) return 0;
		v_msg("DCL", 'W', "IVVERB", "unrecognized command verb - check validity and spelling");
		v_msg_item(word);
		return 0;
	}
	if (!vb->fn) {                      /* a program in MSHELL\SYSEXE */
		v_run_ext(vb, rest);
		return 0;
	}
	v_cmd_init(&c);
	c.verb = vb;
	snprintf(c.word, sizeof c.word, "%s", word);
	if (vb->raw) {
		/* the verb's own qualifiers, then the rest as it is */
		while (*p == '/') if (!(p = v_parse_qual(p, vb->quals, &c))) { v_cmd_free(&c); return 0; }
		while (*p == ' ' || *p == '\t') p++;
		c.rest = xstrdup(p);
	} else {
		if (v_parse_args(rest, vb, &c) < 0 || v_prompt_params(vb, &c) < 0) { v_cmd_free(&c); return 0; }
	}
	if (v_redirect(&c, &saved) == 0) {
		got_int = 0;
		vb->fn(&c);
		v_unredirect(saved);
	}
	fflush(stdout);
	fflush(stderr);
	v_cmd_free(&c);
	return 0;
}

/* one command (from the terminal or a procedure): symbols substituted */
static int v_exec(const char *line)
{
	char *s = v_substitute(line);
	int r = v_exec_text(s, 0);
	free(s);
	return r;
}

/* ---------------------------------------------------------------- */
/* what msh calls                                                     */
/* ---------------------------------------------------------------- */
static str v_cont;                     /* a line ending in "-" waits for the rest */
static int v_cont_on;

static const char *meagre_prompt(void)
{
	return v_cont_on ? "_$ " : v_prompt_str;
}

static void meagre_title(void)
{
	char d[400], t[80];
	v_vms_cwd(d, sizeof d);
	snprintf(t, sizeof t, "%.40s", d);
	set_title(t);
}

/* Tab completion of "SYS$LOGIN:", "[.SUB]", "C:[APPS]": the host folder
 * (folders complete without a separator: they are NAME.DIR in DCL) */
static int meagre_complete_dir(const char *dir, char *host, int max, char *sep)
{
	v_spec sp;
	if (v_parse_spec(dir, &sp) < 0) return 0;
	snprintf(host, max, "%s", sp.dir);
	v_fix_case(host, max);
	*sep = 0;
	return 1;
}

static void meagre_complete_cmds(const char *base, strlist *out)
{
	int i;
	size_t n = strlen(base);
	for (i = 0; v_verbs[i].name; i++)
		if (!strncasecmp(v_verbs[i].name, base, n)) {
			char w[40];
			int k;
			/* in the case the word was started in */
			for (k = 0; v_verbs[i].name[k] && k < 39; k++)
				w[k] = (char)(n && islower((unsigned char)base[0]) ? tolower((unsigned char)v_verbs[i].name[k]) : v_verbs[i].name[k]);
			w[k] = 0;
			ladd(out, xstrdup(w));
		}
	for (i = 0; i < v_nsym; i++)
		if (v_syms[i].level < 0 && !strncasecmp(v_syms[i].name, base, n)) ladd(out, xstrdup(v_syms[i].name));
}

/* a line typed at the prompt */
static int v_main_line(const char *line)
{
	const char *s = line;
	int inq = 0;
	const char *last = 0;
	for (; *s; s++) {
		if (*s == '"') inq = !inq;
		if (*s == '!' && !inq) break;
		if (*s != ' ' && *s != '\t') last = s;
	}
	if (!v_cont.s) sinit(&v_cont);
	if (last && *last == '-') {
		size_t l = (size_t)(last - line);
		int i;
		for (i = 0; i < (int)l; i++) sadd(&v_cont, line[i]);
		v_cont_on = 1;
		return 0;
	}
	sadds(&v_cont, line);
	v_cont_on = 0;
	v_exec(v_cont.s);
	v_cont.len = 0;
	v_cont.s[0] = 0;
	return 0;
}

static void v_logout(int full)
{
	char t[40];
	int i;
	for (i = 0; i < 8; i++) if (v_chans[i].f) fclose(v_chans[i].f);
	v_timestr(time(0), t, 1);
	printf("  %-12s logged out at %s\n", v_procname[0] ? v_procname : v_user_name(), t);
	if (full) printf("  Accounting information:\n  Buffered I/O count: 0   Peak working set size: 0\n");
	fflush(stdout);
	if (interactive) save_history_file();
	leave(0);
}

/* SYS$SYSTEM and the other logical names */
static void vms_init(const char *argv0)
{
	const char *b, *p, *home = getenv("HOME"), *u = getenv("ASH_UNIX");
	char *dir, val[420], tmp[420];
	if (self_path) argv0 = self_path;
	for (b = p = argv0; *p; p++) if (*p == '/' || *p == '\\') b = p + 1;
	if (b != argv0) snprintf(v_base, sizeof v_base, "%.*s", (int)(b - argv0), argv0);
	else if (getcwd(v_base, sizeof v_base - 1)) strcat(v_base, "/");
	for (dir = v_base; *dir; dir++) if (*dir == '\\') *dir = '/';
	if (getenv("VSH_SYS")) snprintf(v_base, sizeof v_base, "%s/", getenv("VSH_SYS"));
	v_host_to_vmsdir(v_base, val, sizeof val);
	v_lnm_set("SYS$SYSTEM", val, 1);
	v_lnm_set("SYS$MANAGER", val, 1);
	snprintf(tmp, sizeof tmp, "%sBIN/", v_base);
	v_host_to_vmsdir(tmp, val, sizeof val);
	v_lnm_set("UNIX", val, 1);
	if (home && *home && v_is_dir(home)) {
		char h2[420];
		snprintf(h2, sizeof h2, "%s/", home);
		v_host_to_vmsdir(h2, val, sizeof val);
	} else v_host_to_vmsdir(v_base, val, sizeof val);
	v_lnm_set("SYS$LOGIN", val, 1);
	{
		const char *t = getenv("TMPDIR");
		char t2[420];
		if (!t || !*t) t = getenv("TEMP");
#ifdef __MINT__
		if (!t || !*t) t = v_is_dir("u:/ram") ? "u:/ram" : v_is_dir("u:/tmp") ? "u:/tmp" : "c:/";
#else
		if (!t || !*t) t = "/tmp";
#endif
		snprintf(t2, sizeof t2, "%s/", t);
		v_host_to_vmsdir(t2, val, sizeof val);
		v_lnm_set("SYS$SCRATCH", val, 1);
	}
	{
		v_hpath hp;
		v_cwd(&hp);
		if (hp.drive) { sprintf(val, "%c:", hp.drive); v_lnm_set("SYS$DISK", val, 0); }
	}
	v_lnm_set("SYS$OUTPUT", "TTA0:", 0);
	v_lnm_set("SYS$INPUT", "TTA0:", 0);
	v_lnm_set("SYS$COMMAND", "TTA0:", 0);
	v_lnm_set("SYS$ERROR", "TTA0:", 0);
	v_lnm_set("TT", "TTA0:", 0);
	snprintf(val, sizeof val, "%s::", v_node_name());
	v_lnm_set("SYS$NODE", val, 1);
	/* "Unix commands in ASH" (and VSH): the Unix commands as they are */
	if (u && atoi(u) > 0) v_lnm_set("DCL$PATH", "UNIX:", 0);
}

/* the start-up procedures: SYS$SYSTEM:SYLOGIN.COM, SYS$LOGIN:LOGIN.COM */
static void vms_startup(void)
{
	static const char *names[2] = { "SYS$SYSTEM:SYLOGIN.COM", "SYS$LOGIN:LOGIN.COM" };
	int i;
	for (i = 0; i < 2; i++) {
		strlist t;
		linit(&t);
		if (v_expand(names[i], 0, 0, &t) > 0 && v_exists(t.v[0])) {
			char vs[500];
			v_vms_spec(t.v[0], vs, sizeof vs);
			v_run_proc(t.v[0], vs, 0);
		}
		lfree(&t);
	}
}

/* vsh -c "command" or vsh file.COM p1 ...: one command or procedure */
static int vms_run_args(const char *cmd, int argc, char **argv)
{
	if (cmd) {
		v_exec(cmd);
		return (int)(v_status & 7) == V_SUCCESS || (int)(v_status & 7) == V_INFO ? 0 : (int)(v_status & 7) == V_WARNING ? 1 : 2;
	}
	{
		v_cmd a;
		int i;
		v_cmd_init(&a);
		for (i = 0; i < argc && a.np < V_MAXP; i++) { ladd(&a.p[a.np], xstrdup(argv[i])); a.np++; }
		c_at(&a);
		v_cmd_free(&a);
	}
	return (int)(v_status & 7) == V_SUCCESS ? 0 : 2;
}
