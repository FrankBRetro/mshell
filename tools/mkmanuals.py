#!/usr/bin/env python3
# MSH tools - Copyright (c) 2026 Francis C Bullen
# Released under the MIT License; see the file LICENSE.
# SPDX-License-Identifier: MIT
"""
mkmanuals.py - write the shell manuals in DOC/: MSH.TXT, ASH.TXT, VSH.TXT,
CPM.TXT, DOS.TXT, the Unix commands in UNIX.TXT, and README.TXT.

Each manual has a getting-started chapter (written here), the shell in
detail (from its man page), a command reference made from the shell's own
command table in the C sources - so the templates, qualifiers and switches
are the ones the shell really uses - and a quick reference.

Plain ASCII, CR LF, 76 columns: readable with less, TYPE, any Atari editor.
Run from the top directory:  python3 tools/mkmanuals.py
"""
import os, re, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mkmeagreman                                  # ASH's command texts (D)

OUT = 'DOC'
W = 76
MAN = 'man/man1'
VERSION = re.search(r'MSHELL_VERSION\s+"([^"]+)"', open('src/version.h').read()).group(1)
YEAR = '2026'


# ------------------------------------------------------------------ #
# text layout                                                          #
# ------------------------------------------------------------------ #
def wrap(text, indent=0, first=None, width=W):
    """words of text, filled to width; first: the first line's indent"""
    words = text.split()
    if first is None: first = indent
    lines, cur, ind = [], '', first
    for w in words:
        if cur and ind + len(cur) + 1 + len(w) > width:
            lines.append(' ' * ind + cur)
            cur, ind = w, indent
        else:
            cur = cur + ' ' + w if cur else w
    if cur or not lines: lines.append(' ' * ind + cur)
    return lines

def wrap_at(prefix, text, sep, width=W):
    """prefix + text, broken after sep (',' or ' | ') with a hanging indent"""
    parts = text.split(sep)
    lines, cur, ind = [], prefix, len(prefix)
    for i, p in enumerate(parts):
        piece = p + (sep.rstrip() if i < len(parts) - 1 else '')
        if len(cur) + len(piece) > width and cur.strip() and cur != prefix:
            lines.append(cur.rstrip())
            cur = ' ' * ind + piece.lstrip()
        else:
            cur += piece if cur == prefix or sep == ',' else ' ' + piece.lstrip()
        if sep != ',' and i < len(parts) - 1: pass
    lines.append(cur.rstrip())
    return lines

def tagged(tag, text, indent=2, tagw=14):
    """'tag   text...' with text in a column; a long tag on its own line"""
    o = []
    if len(tag) < tagw - 1:
        body = wrap(text, indent + tagw, indent + tagw)
        o.append(' ' * indent + tag.ljust(tagw) + body[0].lstrip())
        o += body[1:]
    else:
        o.append(' ' * indent + tag)
        if text.strip(): o += wrap(text, indent + tagw)
    return o

def rule(ch='-'):
    return [ch * W]

def heading(n, title):
    t = '%s  %s' % (n, title.upper()) if n else title
    return ['', ''] + rule('=') + [t] + rule('=') + ['']

def subheading(title):
    return ['', title, '-' * len(title), '']

def fmt(src, indent=2):
    """the little markup of the chapters written here:
         blank line     paragraph break
         '= Title'      a sub-heading
         '- text'       a bullet (continuation lines start with blanks)
         '| text'       a line kept as it is (examples, tables)
         'tag :: text'  a tagged paragraph (one line)
       anything else is running text"""
    o, para, bullet = [], [], None
    def flush():
        nonlocal bullet
        if para:
            o.extend(wrap(' '.join(para), indent))
            del para[:]
        if bullet is not None:
            b = wrap(bullet, indent + 2)
            b[0] = ' ' * indent + '* ' + b[0].lstrip()
            o.extend(b)
            bullet = None
    def sep():
        if o and o[-1] != '': o.append('')
    prev = None
    for line in src.strip('\n').split('\n'):
        s = line.strip()
        kind = ('blank' if not s else 'verb' if line.startswith('|') else 'head' if s.startswith('= ')
                else 'tag' if ' :: ' in s else 'bul' if s.startswith('- ')
                else 'cont' if bullet is not None and line.startswith(' ') else 'text')
        if kind != prev and kind not in ('cont',) and not (kind == 'text' and prev == 'text'):
            flush()
            if kind != 'blank' and prev not in (None, 'blank') and not (kind == prev): sep()
        if kind == 'blank':
            flush(); sep()
        elif kind == 'verb':
            o.append((' ' * (indent + 2) + line[2:]).rstrip() if len(line) > 2 else '')
        elif kind == 'head':
            flush()
            while o and o[-1] == '': o.pop()
            o.extend(subheading(s[2:]))
        elif kind == 'tag':
            tag, text = s.split(' :: ', 1)
            o.extend(tagged(tag, text, indent))
        elif kind == 'bul':
            flush(); bullet = s[2:]
        elif kind == 'cont':
            bullet += ' ' + s
        else:
            para.append(s)
        if kind != 'cont': prev = kind
    flush()
    out = []
    for line in o:
        if line == '' and (not out or out[-1] == ''): continue
        out.append(line)
    while out and out[-1] == '': out.pop()
    out.append('')
    return out


# ------------------------------------------------------------------ #
# man pages to text (the subset of -man the MSHELL pages use)          #
# ------------------------------------------------------------------ #
ESC = [(r'\(->', '->'), (r'\(em', '--'), (r'\(en', '-'), (r'\(bu', '*'), (r'\(co', '(c)'),
       (r'\(mu', 'x'), (r'\-', '-'), (r'\e', '\\'), (r'\&', ''), (r'\|', ''), (r'\ ', ' '),
       (r'\fB', ''), (r'\fI', ''), (r'\fR', ''), (r'\fP', ''), (r'\(aq', "'")]

def unesc(t):
    t = t.replace('\\\\', '\x02')
    for a, b in ESC: t = t.replace(a, b)
    return t.replace('\x02', '\\')

def margs(rest):
    """a macro's arguments: words, "quoted" ones kept together"""
    a, cur, q, i = [], '', False, 0
    while i < len(rest):
        c = rest[i]
        if c == '"': q = not q
        elif c == ' ' and not q:
            if cur: a.append(cur)
            cur = ''
        else: cur += c
        i += 1
    if cur: a.append(cur)
    return a

def man_text(path, skip=(), base=2):
    """[(section, [lines])] of a man page"""
    src = open(path).read().split('\n')
    secs, title, lines = [], None, []
    para, nofill, ind = [], False, base
    tp, tp_tag, tp_w = False, None, 8
    def flush():
        nonlocal tp_tag
        text = ' '.join(para).strip()
        del para[:]
        if tp_tag is not None:
            tag = unesc(tp_tag)
            body = unesc(text)
            if len(tag) < tp_w:
                b = wrap(body, ind + tp_w, ind + tp_w) if body else ['']
                lines.append(' ' * ind + tag.ljust(tp_w) + b[0].lstrip())
                lines.extend(b[1:])
            else:
                lines.append(' ' * ind + tag)
                if body: lines.extend(wrap(body, ind + tp_w))
            tp_tag = None
            return
        if text:
            lines.extend(wrap(unesc(text), ind))
    def blank():
        if lines and lines[-1] != '': lines.append('')
    for raw in src:
        if raw.startswith('.\\"') or raw.startswith("'\\\""): continue
        if tp and not raw.startswith('.'):
            tp_tag, tp = raw, False
            continue
        if raw.startswith('.'):
            m = raw[1:].split(' ', 1)
            mac, rest = m[0], (m[1] if len(m) > 1 else '')
            a = margs(rest)
            if mac in ('B', 'I', 'SM', 'SB'):
                txt = ' '.join(a)
                if tp: tp_tag, tp = txt, False
                else: para.append(txt)
                continue
            if mac in ('BI', 'IB', 'BR', 'RB', 'IR', 'RI'):
                txt = ''.join(a)
                if tp: tp_tag, tp = txt, False
                else: para.append(txt)
                continue
            if mac == 'TH': continue
            flush()
            if mac == 'SH':
                if title is not None: secs.append((title, lines))
                title, lines = unesc(' '.join(a)), []
                ind, nofill, tp_w = base, False, 8
            elif mac == 'SS':
                blank(); lines.append(' ' * (base - 1 if base else 0) + unesc(' '.join(a))); lines.append('')
            elif mac in ('PP', 'LP', 'P'):
                blank(); ind = base; tp_w = 8
            elif mac == 'TP':
                blank(); tp = True
                if a: tp_w = min(max(int(re.sub(r'\D', '', a[0]) or 8), 6), 16)
                ind = base
            elif mac == 'IP':
                blank()
                tp_tag = a[0] if a else ''
                tp_w = 4
            elif mac == 'nf': nofill = True
            elif mac == 'fi': nofill = False
            elif mac == 'br': pass
            elif mac == 'sp': blank()
            elif mac == 'RS': ind += 4
            elif mac == 'RE': ind = max(base, ind - 4)
            continue
        if nofill:
            lines.append(' ' * (ind + 2) + unesc(raw))
            continue
        if not raw.strip():
            flush(); blank(); continue
        para.append(raw)
    flush()
    if title is not None: secs.append((title, lines))
    return [(t, l) for t, l in secs if t not in skip]

def man_section(path, name):
    for t, l in man_text(path):
        if t == name: return l
    return []

def man_chapter(path, skip):
    o = []
    for t, l in man_text(path, skip):
        o.extend(subheading(t.capitalize() if t.isupper() else t))
        while l and l[0] == '': l = l[1:]
        while l and l[-1] == '': l = l[:-1]
        o.extend(l)
    return o


# ------------------------------------------------------------------ #
# C tables                                                             #
# ------------------------------------------------------------------ #
def c_defines(src):
    d = {}
    for m in re.finditer(r'^#define\s+(\w+)\s+((?:"(?:[^"\\]|\\.)*"\s*)+)$', src, re.M):
        d[m.group(1)] = ''.join(c_str(s) for s in re.findall(r'"((?:[^"\\]|\\.)*)"', m.group(2)))
    return d

def c_str(s):
    return (s.replace('\\\\', '\x02').replace('\\"', '"').replace('\\n', '\n').replace('\\t', '\t')
             .replace("\\'", "'").replace('\x02', '\\'))

def macro_src(path, extra=None):
    """a table header of KIND(field, ...) lines (cmdtab.h, verbs.h) as a C
    table "TABLE[] = { {field, ...}, ... }"; extra maps a KIND to a field
    put after the first three (ASH's internal flag)"""
    src = open(path).read()
    out, i = [], 0
    for m in re.finditer(r'^([A-Z]+)\(', src, re.M):
        kind = m.group(1)
        if kind in ('define',): continue
        j, depth, inq = m.end(), 1, False
        while depth:
            c = src[j]
            if inq:
                if c == '\\': j += 1
                elif c == '"': inq = False
            elif c == '"': inq = True
            elif c == '(': depth += 1
            elif c == ')': depth -= 1
            j += 1
        fields = src[m.end():j - 1]
        if extra and kind in extra:
            parts = split_top(fields)
            fields = ', '.join(parts[:3] + [extra[kind]] + parts[3:])
        out.append('{ ' + fields + ' },')
    defines = '\n'.join(re.findall(r'^#define\s+\w+\s+"[^\n]*$', src, re.M))
    return defines + '\nTABLE[] = {\n' + '\n'.join(out) + '\n{ 0 }\n};\n'

def split_top(s):
    parts, cur, depth, inq, k = [], '', 0, False, 0
    while k < len(s):
        c = s[k]
        if inq:
            cur += c
            if c == '\\': cur += s[k + 1]; k += 1
            elif c == '"': inq = False
        elif c == '"': inq = True; cur += c
        elif c == ',' and depth == 0: parts.append(cur.strip()); cur = ''
        else:
            depth += {'(': 1, ')': -1}.get(c, 0); cur += c
        k += 1
    parts.append(cur.strip())
    return parts

def c_table(path, marker, src=None):
    """the entries of a { {...}, {...} } table: lists of fields (str, int, name or None)"""
    if src is None: src = open(path).read()
    defs = c_defines(src)
    i = src.index(marker)
    i = src.index('{', i + len(marker) - 1 if marker.endswith('{') else i) + 1
    entries, depth, field, fields, inq, cur = [], 0, None, [], False, ''
    toks = []
    # tokenise up to the table's closing brace
    j = i
    while True:
        c = src[j]
        if src.startswith('/*', j):
            j = src.index('*/', j) + 2; continue
        if src.startswith('//', j):
            j = src.index('\n', j); continue
        if c == '"':
            k = j + 1
            while src[k] != '"':
                k += 2 if src[k] == '\\' else 1
            toks.append(('s', c_str(src[j + 1:k])))
            j = k + 1; continue
        if c in '{},':
            toks.append((c, c))
            if c == '}' and depth == 0: break
            depth += {'{': 1, '}': -1}.get(c, 0)
            j += 1; continue
        if c.isalnum() or c in '_@-':
            k = j
            while k < len(src) and (src[k].isalnum() or src[k] in '_'): k += 1
            if k == j: k = j + 1
            toks.append(('w', src[j:k]))
            j = k; continue
        j += 1
    # entries
    cur, fld, inent = [], None, False
    for t, v in toks:
        if t == '{': inent, cur, fld = True, [], None
        elif t == '}':
            if inent:
                cur.append(fld); entries.append(cur); inent = False
        elif t == ',':
            if inent: cur.append(fld); fld = None
        elif inent:
            if t == 's': fld = (fld or '') + v if isinstance(fld, str) or fld is None else v
            elif t == 'w':
                if v in defs: fld = (fld or '') + defs[v] if isinstance(fld, str) or fld is None else defs[v]
                elif v == '0': fld = None if fld is None else fld
                elif re.match(r'^-?\d+$', v): fld = int(v)
                else: fld = fld if isinstance(fld, str) else v
    return [e for e in entries if e and e[0]]


# ------------------------------------------------------------------ #
# the chapters written here                                            #
# ------------------------------------------------------------------ #
COMMON_EDIT = """
All five shells share one line editor, so the keys are the same
everywhere:

Left Right :: move the cursor (also ^B ^F)
Up Down :: step through earlier commands (the history)
^A ^E :: start / end of the line (also Clr/Home)
Backspace Delete :: delete before / under the cursor
^K ^U ^W :: delete to the end / to the start of the line / the word before
^R :: search the history: type part of an earlier command; ^R again finds an older one, Return runs it
Tab :: complete a command or file name; press it twice to see the choices
^L :: clear the screen
^C :: abandon the line, or interrupt the program that is running
^Z :: stop the program that is running and get the prompt back (FG continues it)
^D :: on an empty line, leave the shell

The history is saved when the shell ends and is there again next time.
"""

MSHELL_START = """
The shells run in MShell, the MShell terminal (MSHELL.PRG), in windows
and tabs. File > Environment... (Alt-E) chooses the shell a new tab runs:
MSH, ASH, VSH, CP/M, DOS or a program of your own, and its settings:
PATH, HOME, the start folder and any other variables. View > Custom colours...
sets a tab's colours, and View > Shell colours turns them on or off. File > New tab (Alt-T) opens another tab,
File > New shell... (Alt-M) a tab or a window of any shell, and every shell can also be started by its name from another one
(msh, ash, vsh, cpm, dos).
"""

INTRO = {
'msh': """
MSH is the bash-like shell of MSHELL: the Unix way of working, with
pipes, redirection, job control and the Unix commands in the BIN folder
(ls, cp, grep, less, vi, tar ...). It is the default shell of MShell.

= A first session

| $ pwd                     where am I?
| $ ls -l                   what is here, in detail
| $ cd /dev/c/apps          change directory (C:\\APPS works too)
| $ cat readme.txt | less   read a file a screen at a time
| $ grep -i atari *.txt     search files for text
| $ cp notes.txt notes.bak  copy a file
| $ mkdir work && cd work   make a directory, and go into it
| $ man ls                  the manual page of a command
| $ help                    the shell's own (builtin) commands
| $ tutorial                a safe, guided tour

= Paths

MiNT gives every drive a Unix-style path: C:\\APPS\\MSHELL is
/dev/c/apps/mshell (also c:/apps/mshell or u:/c/apps/mshell), and MSH
shows paths that way. TOS paths with backslashes can be typed as they
are. On TOS drives names are 8.3 and case doesn't matter.

= Programs

A command that isn't a builtin is looked for in the folders of PATH,
with or without its .TTP, .PRG or .TOS. GEM programs (.PRG, .APP) are
started through the AES, so they open their windows as usual; open
starts a program on its own, without waiting for it.

= Getting help

help lists the builtins, man <command> shows a manual page, and
appendix A below lists every Unix command with what it does. UNIX.TXT
has all their manual pages.
""",

'ash': """
ASH is the MeagREDOS shell: the commands, templates, paths, patterns,
variables and scripts of the Amiga's shell, on the Atari. Every
MeagREDOS command is built in, so nothing needs to be installed in a C:
directory. Other TOS and GEM programs run as well.

= A first session

| 1.SYS:> Dir                   what is here (folders first)
| 1.SYS:> List #?.txt           the text files, with sizes and dates
| 1.SYS:> CD RAM:               change directory (RAM: is the RAM disk)
| 1.RAM:> Copy SYS:README TO RAM:
| 1.RAM:> Type README NUMBER    show a file, with line numbers
| 1.RAM:> Delete README
| 1.RAM:> Assign WORK: C:\\PROJECTS   a name for a folder: WORK:
| 1.RAM:> Help                  the list of commands
| 1.RAM:> Copy ?                a command's template, then its arguments
| 1.RAM:> Tutorial              a safe, guided tour

The prompt shows the CLI number and the current directory.

= Templates

Every command reads its arguments through a template, as on the
MeagRE: Copy's is FROM/M/A,TO/A,ALL/S,... Arguments go by position or
by keyword: Copy a TO b and Copy FROM a TO b are the same. Typing
the command and ? shows the template and asks for the arguments.

/A :: required: the command needs it
/K :: keyword: only given with its name (TO RAM:)
/S :: switch: the name alone turns it on (ALL, QUIET)
/N :: a number
/M :: several values (files, patterns)
/F :: the rest of the line, as it is
NAME=N :: N is a short form of NAME

= Paths and devices

SYS: is the MSHELL folder, RAM: the RAM disk, DF0: and DF1: drives A:
and B:, DH0: DH1: ... drives C: D: ...; a single letter is the Atari
drive (C: is drive C). / goes up a level (CD /), : to the root of the
drive. Assign gives any folder a name of its own; assigns are saved in
ASSIGN.LST and every shell sees them.

= Patterns

#? matches anything (* works too), ? one character, (a|b) a or b, ~x
anything but x, [a-z] a class. Case never matters.

= The Unix commands

The Unix commands of MSHELL are kept apart, under UNIX:. UNIX:ls runs
ls; Path UNIX: ADD puts them all on the path; MShell's "Unix commands in
..." setting does that from the start. Tar, Zip, UnZip, GZip and GUnZip
are MeagREDOS commands that run them with templates.
""",

'vsh': """
VSH is a DCL shell after the one of VMS: verbs and /QUALIFIERS, VMS file
specifications, logical names, symbols, lexical functions and command
procedures. Its tabs are green on black.

= A first session

| $ SHOW DEFAULT                  where am I?
| $ DIRECTORY                     what is here
| $ DIR/SIZE/DATE *.TXT           abbreviated verb, qualifiers, wildcard
| $ SET DEFAULT [.WORK]           go down into WORK
| $ SET DEFAULT [-]               and back up
| $ TYPE/PAGE README.TXT          read a file a screen at a time
| $ COPY NOTES.TXT NOTES.BAK
| $ DELETE NOTES.BAK;*            DELETE needs a version: ;* is all
| $ WRITE SYS$OUTPUT 6*7          expressions
| $ HELP DIRECTORY                a verb and its qualifiers
| $ TUTORIAL                      a safe, guided tour

= Verbs and qualifiers

A command is a verb, its parameters and qualifiers that start with /.
Verbs and qualifiers can be shortened to any unambiguous start: DIR is
DIRECTORY, /SI is /SIZE. A missing parameter is asked for (_File:).
Case doesn't matter.

= File specifications

device:[directory]name.type;version - C:[APPS.MSHELL]README.TXT;1.
[.SUB] is below the current directory, [-] the one above, [000000]
the root and [...] all directories below. The device is a drive letter
or a logical name (DEFINE WORK C:[PROJECTS], then DIR WORK:). TOS has
one version of a file, shown as ;1. TOS paths work too.

= Symbols

X = 6*7 sets a symbol, 'X' uses it. DIR :== DIRECTORY/SIZE makes a
command of your own, and LS :== $UNIX:LS a foreign command that runs a
program with the rest of the line. DEFINE DCL$PATH UNIX: makes all the
Unix commands work by their names.

= Command procedures

@NAME runs NAME.COM: lines starting with $ are commands, with labels,
GOTO, GOSUB, IF ... THEN ... ELSE ... ENDIF, ON ERROR, and P1 to P8 as
its parameters. SYS$LOGIN:LOGIN.COM runs when VSH starts (and the
MSHELL folder's SYLOGIN.COM before it).
""",

'cpm': """
CPM is a shell in the style of CP/M's console command processor: an A>
prompt, drives A: to P:, user areas, and the CP/M 2.2 and CP/M 3
utilities (PIP, STAT, SUBMIT, DUMP ...) built in. It works on Atari files
and runs Atari programs; it can't run CP/M-80 (8080 or Z80) programs.
Its tabs are amber on black.

= A first session

| A>DIR                       the files of drive A:, four to a line
| A>DIR [FULL]                with sizes, records and attributes
| A>TYPE NOTES.TXT            show a file
| A>PIP COPY.TXT=NOTES.TXT    copy: destination = source
| A>PIP B:=*.TXT              copy to drive B:, keeping the names
| A>REN NEW.TXT=OLD.TXT       rename: new = old
| A>ERA NEW.TXT               erase
| A>STAT                      space and sizes
| A>B:                        make B: the current drive
| B>USER 3                    user area 3 (prompt 3B>)
| A>HELP PIP                  a command explained
| A>TUTORIAL                  a safe, guided tour

= Drives and user areas

CP/M has no folders. Each drive is an Atari folder: CPM\\A, CPM\\B ...
next to CPM.TTP (A: and B: are made at the first start), or any folder
given with MOUNT C: C:\\WORK or CPM_A ... CPM_P in the environment. User
areas 1 to 15 are sub-folders 1 to 15 of the drive's folder, made when
first used; user area 0 is the folder itself.

= Names and options

Names are 8.3 and upper case, with * and ? as wildcards. Options go in
square brackets after the command: DIR [FULL], PIP X=Y[V]. ! puts
several commands on one line.

= SUBMIT files

A .SUB file holds commands, with $1 $2 ... for the words after its
name. SUBMIT NAME runs it, as does NAME alone. A:PROFILE.SUB runs when
CPM starts.
""",

'dos': """
DOS is a shell in the style of MS-DOS's COMMAND.COM: a C:\\> prompt,
drive letters, backslashes, /switches, the commands of DOS 5 and 6 built
in, and batch files. It works on Atari files and runs Atari programs; it
can't run PC programs (.COM and .EXE). Its tabs are light grey on black.

= A first session

| C:\\>CD                        where am I?
| C:\\>DIR                       what is here
| C:\\>DIR /W /P                 wide, a screen at a time
| C:\\>CD APPS\\MSHELL            change directory (CD.. goes up)
| C:\\APPS\\MSHELL>TYPE README.TXT | MORE
| C:\\APPS\\MSHELL>COPY NOTES.TXT A:\\
| C:\\APPS\\MSHELL>REN *.TXT *.BAK  rename with wildcards
| C:\\APPS\\MSHELL>DEL *.BAK
| C:\\APPS\\MSHELL>D:              make D: the current drive
| C:\\>HELP COPY                 a command explained
| C:\\>TUTORIAL                  a safe, guided tour

= Switches and wildcards

Switches start with / and can follow the command straight away:
DIR/W, CD.., ECHO. all work as on DOS. * and ? are wildcards, matched
against the name and the extension apart: *.TXT, REPORT?.DOC. DIRCMD
holds DIR's default switches, COPYCMD=/Y stops COPY asking before it
overwrites.

= Programs

A command that isn't built in is looked for in the current folder and
then in the folders of PATH, as .BAT, .PRG, .TTP, .TOS, .APP or .GTP.
> >> < and | redirect and pipe, through temporary files as DOS did.

= Batch files

A .BAT file runs by its name, with %1 to %9 for the words after it and
%NAME% for variables; @ and ECHO OFF stop lines being shown. GOTO,
IF ERRORLEVEL / EXIST / ==, FOR %%F IN (*.TXT) DO, CALL, SHIFT, PAUSE
and CHOICE work as on DOS. AUTOEXEC.BAT next to DOS.TTP runs when DOS
starts.
""",
}

QUICK = {
'msh': """
| pwd  cd DIR  cd -  cd ~         where am I / go there / back / home
| ls -l  ls -a  ls -lt            list: long / all / newest first
| cp A B   mv A B   rm A          copy / move or rename / delete
| mkdir D  rmdir D  rm -r D       make / remove a directory
| cat F  less F  tail F  head     show files
| grep -i TEXT FILES              search
| find . -name '*.c'              find files
| tar czf X.tgz DIR  unzip X.zip  archives
| ps  top  kill %1                processes
| a | b   a > f   a >> f   a < f  pipes and redirection
| a && b   a || b   a ; b   a &   conditional, sequence, background
| jobs  fg  bg  ^Z                job control
| export N=V  echo $N  unset N    variables
| alias ll='ls -l'                aliases (in MSH.RC to keep them)
| history  !!  !n  ^R             history
| man CMD  help  tutorial         help
""",
'ash': """
| Dir  List  List #?.c            list a directory
| CD DIR  CD /  CD :  DIR         change directory (implied CD)
| Copy A TO B [ALL]               copy (ALL: with everything inside)
| Rename A TO B   Delete A [ALL]  rename / delete
| MakeDir D                       make a directory
| Type F [NUMBER] [HEX]           show a file
| Search FILES TEXT               search
| Assign N: DIR   Assign N:       give / remove a device name
| Set N V  SetEnv N V  Echo $N    variables (local / global)
| Alias N STRING                  aliases (in S:Shell-Startup)
| Run CMD  Status  Break N        background, processes, ^C
| If WARN ... Else ... EndIf      scripts (Execute FILE or FILE)
| Path UNIX: ADD                  the Unix commands by their names
| CMD ?  Help  Tutorial           template, commands, tour
| man a CMD                       a command's manual page
""",
'vsh': """
| SHOW DEFAULT  SET DEFAULT [.X]  where am I / go to [.X] [-] dev:[dir]
| DIRECTORY[/SIZE/DATE/FULL]      list
| TYPE[/PAGE] F                   show a file
| COPY A B   RENAME A B           copy / rename
| DELETE F;*   PURGE              delete (a version is required)
| CREATE/DIRECTORY [.D]           make a directory
| SEARCH FILES TEXT               search
| X = 1   X :== text   'X'        symbols
| DEFINE N dev:[dir]              logical names
| @PROC P1 P2                     run a command procedure (.COM)
| PIPE A | B > F                  pipes
| SPAWN  RUN  STOP  SHOW SYSTEM   processes
| RECALL/ALL                      history
| HELP  HELP verb  TUTORIAL       help
| LOGOUT                          leave
""",
'cpm': """
| DIR [FULL]  DIR *.TXT           list
| TYPE F   DUMP F                 show a file / in hex
| PIP NEW=OLD   PIP B:=*.*        copy
| PIP NEW=A,B                     join files
| REN NEW=OLD   ERA F             rename / erase
| STAT  STAT F $R/O               space, sizes, attributes
| B:   USER 3                     change drive / user area
| MOUNT C: C:\\WORK                 any Atari folder as a drive
| SUBMIT F $1 ...   F             run a .SUB file
| SETDEF                          where programs are looked for
| A!B                             two commands on one line
| HELP  HELP CMD  TUTORIAL        help
| EXIT                            leave
""",
'dos': """
| CD  CD DIR  CD..  CD\\           where am I / change directory
| D:                              change drive
| DIR [/W /P /S /B /A /O]         list
| TYPE F   MORE < F               show a file
| COPY A B   COPY A+B C           copy / join
| XCOPY SRC DST /S /E             copy folders
| REN *.TXT *.BAK   MOVE A D      rename / move
| DEL F   DELTREE D               delete
| MD D   RD D                     make / remove a directory
| FIND "TEXT" F   SORT < F        search / sort
| TREE /F   ATTRIB +R F           folders / attributes
| SET N=V   ECHO %N%   PATH       variables
| PROMPT $P$G                     the prompt
| A | B   A > F   A >> F          pipes and redirection
| X.BAT %1 ... GOTO IF FOR CALL   batch files
| HELP  HELP CMD  TUTORIAL        help
""",
}

NAMES = {
    'msh': ('MSH', 'the bash-like shell', 'MSH.TTP'),
    'ash': ('ASH', 'the MeagREDOS shell', 'ASH.TTP'),
    'vsh': ('VSH', 'the DCL shell', 'VSH.TTP'),
    'cpm': ('CPM', 'the CP/M shell', 'CPM.TTP'),
    'dos': ('DOS', 'the DOS shell', 'DOS.TTP'),
}

SELFTEST = {
    'msh': "selftest msh checks the shell, selftest all every shell and command.",
    'ash': "SelfTest checks ASH (SelfTest ALL every shell and command).",
    'vsh': "SELFTEST checks VSH (SELFTEST/ALL every shell and command).",
    'cpm': "SELFTEST checks CPM (SELFTEST ALL every shell and command).",
    'dos': "SELFTEST checks DOS (SELFTEST /ALL every shell and command).",
}


# ------------------------------------------------------------------ #
# command references                                                   #
# ------------------------------------------------------------------ #
MSH_B = {
'cd': ("Changes the current directory. Without an argument goes to $HOME; - goes back to the previous directory (and prints it). Paths may be Unix-style (/dev/c/apps) or TOS-style (C:\\APPS); ~ is $HOME. On TOS drives case doesn't matter.",
       ['cd /dev/c/apps/mshell', 'cd ..', 'cd -', 'cd ~/work']),
'pwd': ("Prints the current directory, Unix-style.", ['pwd']),
'echo': ("Prints its arguments separated by spaces, then a newline. -n leaves out the newline; -e understands \\n (newline), \\t (tab) and \\e (ESC), so it can send VT52 sequences to MShell.",
         ['echo Hello $USER', 'echo -n "no newline"', 'echo -e "one\\ntwo"']),
'export': ("Sets variables for the shell and every program it starts (NAME=value alone does the same). Without arguments lists them all.",
           ['export PATH=$PATH:/dev/d/tools', 'export PAGER=less', 'export']),
'unset': ("Removes variables.", ['unset PAGER']),
'set': ("Lists all variables with their values.", ['set']),
'exit': ("Leaves the shell, with exit status n (default: the last command's). ^D on an empty line does the same. When jobs are stopped, the first exit (or ^D) only warns; a second one leaves.",
         ['exit', 'exit 1']),
'history': ("Lists the commands typed before, numbered (with n, only the last n). -c clears the history. !n runs command n again, !! the last one, !text the last one starting with text.",
            ['history 20', '!42', '!make', 'history -c']),
'alias': ("Defines a short name for a command line; the rest of the line typed after the alias is added to it. Without arguments lists the aliases. Put aliases in MSH.RC to have them in every shell.",
          ["alias ll='ls -l'", "alias ..='cd ..'", 'alias']),
'unalias': ("Removes aliases.", ['unalias ll']),
'type': ("Tells what each name would run: an alias (and its text), a builtin, or a program and its path.", ['type ls cd ll']),
'which': ("The same as type.", ['which vi']),
'source': ("Runs the commands in a file in this shell, so variables, aliases and cd stay in effect afterwards (a script started by its name runs in a new shell).",
           ['source MSH.RC', '. ~/aliases.sh']),
'.': ("The same as source.", []),
'jobs': ("Lists the jobs of this shell: their numbers, whether they are running or stopped, and their command lines. -l adds the process IDs.", ['jobs', 'jobs -l']),
'fg': ("Brings a job to the foreground and gives it the terminal, continuing it if it was stopped. Without an argument, the current job (the one marked +).",
       ['fg', 'fg %2']),
'bg': ("Continues a stopped job in the background, as if it had been started with &.", ['bg %1']),
'kill': ("Sends a signal to processes or jobs: TERM by default, or -sig given by name or number (-9, -KILL, -INT, -STOP, -CONT ...). kill -l lists the signal names.",
         ['kill %1', 'kill -KILL 42', 'kill -l']),
'wait': ("Waits until background jobs have finished: all of them, or the job or process given.", ['make all & wait', 'wait %1']),
'clear': ("Clears the screen and, in MShell, the scroll-back too. -x keeps the scroll-back. ^L clears the screen while typing.", ['clear', 'clear -x']),
'test': ("Answers with its exit status, for && and ||: 0 if it is so. Texts: = != -n -z. Numbers: -eq -ne -lt -le -gt -ge. Files: -e (is there) -f (a file) -d (a folder) -s (not empty) -r -w -x, and A -nt B, A -ot B (newer, older). ! is not, -a and, -o or, ( ) in quotes.",
         ['test -f notes.txt && less notes.txt', 'test -d /c/apps || mkdir /c/apps', 'test "$TERM" = vt52 && echo small']),
'[': ("The same as test, with a ] at the end.", ['[ -d /c/temp ] || mkdir /c/temp']),
'help': ("Lists the builtins, the operators and the keys.", ['help']),
'true': ("Does nothing, successfully (exit status 0).", ['while true; do ...']),
'false': ("Does nothing, unsuccessfully (exit status 1).", []),
}

def ref_msh():
    tab = c_table('src/shell/msh.c', 'builtins[] = {')
    o = fmt("""
These commands are built into MSH. Everything else - ls, cp, grep and
the rest - is a program in the BIN folder: see appendix A, and UNIX.TXT
for their full manual pages.
""")
    for e in tab:
        name, fn, help_ = e[0], e[1], e[2]
        m = re.match(r'(.*?)\s{2,}(.*)', help_)
        use, what = (m.group(1), m.group(2)) if m else (help_, '')
        desc, ex = MSH_B.get(name, (what[:1].upper() + what[1:] + '.', []))
        o.extend(rule('-'))
        o.append(name.ljust(24) + ('- ' + what if what else '').rjust(W - 24))
        o.append('')
        o.append('  Usage:  ' + use)
        o.append('')
        o.extend(wrap(desc, 2))
        if ex:
            o.append('')
            o.append('  Examples:')
            for x in ex: o.append('    ' + x)
        o.append('')
    return o

def ash_template_words(t):
    o = []
    for part in t.split(','):
        if not part: continue
        bits = part.split('/')
        name, mods = bits[0], bits[1:]
        alias = ''
        if '=' in name: name, alias = name.split('=', 1)
        kinds = []
        for m in mods:
            kinds.append({'A': 'required', 'K': 'keyword', 'S': 'switch', 'N': 'number',
                          'M': 'several', 'F': 'rest of line', 'T': 'toggle'}.get(m, m))
        o.append((name + ('=' + alias if alias else ''), ', '.join(kinds)))
    return o

def ref_ash():
    tab = c_table(None, 'TABLE[] = {', macro_src('src/shell/meagre/cmdtab.h', {'CMDI': '1', 'CMDB': '0', 'CMDX': '2'}))
    o = fmt("""
Every command below is built into ASH. The template shows its arguments
(see "Templates" in chapter 1); typing the command followed by ? shows
it in the shell too. man a <command> gives the same page in the shell.
""")
    for e in tab:
        name, tmpl, fn, internal, short = (e + [None] * 5)[:5]
        desc, ex, notes = mkmeagreman.D.get(name, (short, [], ''))
        o.extend(rule('-'))
        o.append(name.upper().ljust(24) + ('- ' + short if short else '').rjust(W - 24))
        o.append('')
        o.extend(wrap_at('  Template:  %s ' % name, tmpl, ',') if tmpl else
                 ['  Template:  %s (no arguments)' % name])
        o.append('')
        o.extend(wrap(desc, 2))
        if notes:
            o.append('')
            o.extend(wrap('On MiNT: ' + notes, 2))
        if ex:
            o.append('')
            o.append('  Examples:')
            for x in ex: o.append('    ' + x)
        o.append('')
    return o

def ref_vsh():
    tab = c_table(None, 'TABLE[] = {', macro_src('src/shell/vms/verbs.h'))
    o = fmt("""
Each verb with its format, what it does, its parameters (asked for when
missing) and its qualifiers. Verbs and qualifiers can be shortened to
any start that is not ambiguous. HELP verb shows the same in the shell;
HELP LEXICALS, SYMBOLS, LOGICALS, SPECIFY and FOREIGN cover the rest
(chapter 2).
""")
    for e in tab:
        name, fn, quals, minp, maxp, prompts, raw, form, help_ = (e + [None] * 9)[:9]
        if not help_: continue
        o.extend(rule('-'))
        o.append(name)
        o.append('')
        if form and '    ' in form and len(form) > W - 11:
            fs = [f.strip() for f in form.split('    ') if f.strip()]
            o.append('  Format:  ' + fs[0])
            o.extend('           ' + f for f in fs[1:])
        elif form: o.extend(wrap_at('  Format:  ', form, ' | '))
        o.append('')
        o.extend(wrap(help_, 2))
        if prompts:
            ps = [p.lstrip('_') for p in prompts.split('|')]
            o.append('')
            o.extend(wrap('Parameters: ' + ', '.join('P%d %s' % (i + 1, p) for i, p in enumerate(ps))
                          + ('' if (minp or 0) else ' (optional)') + '.', 14, 2))
        if quals:
            qs = []
            for q in quals.split(','):
                if not q: continue
                qs.append('/' + (q[:-1] + '=value' if q.endswith('=') else q))
            o.append('')
            o.extend(wrap('Qualifiers: ' + '  '.join(qs), 14, 2))
        o.append('')
    return o

def ref_table(path, marker, note):
    tab = c_table(None, marker, macro_src(path))
    o = fmt(note)
    seen = {}
    for e in tab:
        name, fn, use, help_ = (e + [None] * 4)[:4]
        o.extend(rule('-'))
        o.append(name)
        o.append('')
        o.append('  ' + (use or name))
        o.append('')
        if help_: o.extend(wrap(help_, 2))
        o.append('')
    return o

def ref_cpm():
    return ref_table('src/shell/cpm/cmdtab.h', 'TABLE[] = {', """
The commands built into CPM. [options] go in square brackets; d: is a
drive, afn an ambiguous (wildcard) file name. HELP command shows the
same in the shell. A name that is not a command runs a .SUB file or an
Atari program of that name.
""")

def ref_dos():
    return ref_table('src/shell/dos/cmdtab.h', 'TABLE[] = {', """
The commands built into DOS. HELP command shows the same in the shell.
A name that is not a command runs a batch file or an Atari program of
that name, from the current folder or the PATH.
""")


# ------------------------------------------------------------------ #
# the Unix commands                                                    #
# ------------------------------------------------------------------ #
NOT_BIN = {'msh', 'ash', 'vsh', 'cpm', 'dos', 'mshell', 'ramfs', 'mcpu'}

def unix_pages():
    return sorted(f[:-2] for f in os.listdir(MAN) if f.endswith('.1') and f[:-2] not in NOT_BIN)

def unix_summary():
    o = []
    for n in unix_pages():
        name = man_section(os.path.join(MAN, n + '.1'), 'NAME')
        line = ' '.join(l.strip() for l in name).strip()
        what = line.split(' - ', 1)[1] if ' - ' in line else line
        o.extend(tagged(n, what, 2, 10))
    return o

def unix_manual():
    o = title_block('UNIX', 'The Unix commands of MSHELL', None)
    o += fmt("""
These commands are programs in the BIN folder of MSHELL (C:\\APPS\\MSHELL\\BIN
when installed as the README says). MSH runs them by name. In ASH they are
UNIX:ls and so on (Path UNIX: ADD puts them on the path), in VSH with
DEFINE DCL$PATH UNIX:, and in CPM and DOS when MShell's "Unix commands
in ..." setting is on. man <command> shows each page in the shell.
""")
    o += ['', 'CONTENTS', '']
    o += unix_summary()
    for n in unix_pages():
        nm = ' '.join(l.strip() for l in man_section(os.path.join(MAN, n + '.1'), 'NAME')).strip()
        o.extend(heading('', nm.split(' - ', 1)[0]))
        if ' - ' in nm: o.extend(wrap(nm.split(' - ', 1)[1][:1].upper() + nm.split(' - ', 1)[1][1:] + '.', 2))
        o.extend(man_chapter(os.path.join(MAN, n + '.1'), ('NAME', 'SEE ALSO', 'AUTHOR')))
    return o


# ------------------------------------------------------------------ #
# a manual                                                             #
# ------------------------------------------------------------------ #
def title_block(short, long_, prog):
    t = 'MSHELL %s - %s' % (short, long_)
    o = rule('=')
    o.append(t.center(W).rstrip())
    o.append(('MShell %s for MiNT, MultiTOS and MagiC' % VERSION).center(W).rstrip())
    o.append(('Copyright (c) %s Francis C Bullen - MIT License' % YEAR).center(W).rstrip())
    o += rule('=')
    o.append('')
    return o

def manual(key):
    short, long_, prog = NAMES[key]
    refs = {'msh': ref_msh, 'ash': ref_ash, 'vsh': ref_vsh, 'cpm': ref_cpm, 'dos': ref_dos}
    skip = {'msh': ('NAME', 'SEE ALSO', 'AUTHOR', 'BUILTINS', 'COMMAND LINE EDITING'),
            'ash': ('NAME', 'SEE ALSO', 'AUTHOR'),
            'vsh': ('NAME', 'SEE ALSO', 'AUTHOR'),
            'cpm': ('NAME', 'SEE ALSO', 'AUTHOR', 'COMMANDS'),
            'dos': ('NAME', 'SEE ALSO', 'AUTHOR', 'COMMANDS')}[key]
    chapters = ['Getting started', 'The %s shell in detail' % short, 'Command reference',
                'Quick reference']
    if key == 'msh': chapters.append('Appendix A: the Unix commands')
    o = title_block(short, long_.capitalize(), prog)
    o += ['', 'CONTENTS', '']
    for i, c in enumerate(chapters):
        o.append('  %s  %s' % (str(i + 1) + '.' if not c.startswith('Appendix') else '  ', c))
    # 1
    o += heading('1', chapters[0])
    o += fmt(INTRO[key])
    o += subheading('Starting %s' % short)
    o += fmt(MSHELL_START + """
%s is the program %s next to MSHELL.PRG. Started with -c "command" it
runs that one command and ends; with a script's name it runs the script.
""" % (short, prog))
    o += subheading('Editing the command line')
    o += fmt(COMMON_EDIT)
    o += subheading('Safe to try')
    o += fmt("""
TUTORIAL (tutorial in MSH) walks through the shell step by step in a
practice folder of its own, removed at the end, and runs only the
commands it asks for, so nothing of yours can be changed. %s
""" % SELFTEST[key])
    # 2
    o += heading('2', chapters[1])
    o += man_chapter(os.path.join(MAN, key + '.1'), skip)
    # 3
    o += heading('3', chapters[2])
    o += refs[key]()
    # 4
    o += heading('4', chapters[3])
    o += fmt(QUICK[key])
    if key == 'msh':
        o += heading('', chapters[4].upper())
        o += fmt("""
The programs in MSHELL's BIN folder. man <command> shows a page in the
shell; UNIX.TXT has them all.
""")
        o += unix_summary()
    return o

STREX_DOC = """
STREX is the Atari's ARexx: a scripting language whose scripts can drive
programs that have a "port". MShell has one, MSHELL.1, whenever STREX's
REXXD is running; without REXXD (or with STREX=OFF in the environment)
MShell works as before. A second copy of MShell is MSHELL.2.

Scripts can open windows and tabs with any shell in any folder, type
into them, run commands and wait for them to finish, wait for text to
appear, and read what is on the screen - so a script can set up a whole
workspace, or run a build or a test and pass the result on to EdWord,
Fbench or any other program with a port.

= Running scripts

Every shell has a command for it, as the Amiga's shell had: RX script
[arguments] in ASH, VSH, CPM and DOS, and rx in MSH (STREX's RX on the
PATH). RX must be on the PATH, or in the folder the variable STREX names
(set it in MShell's Environment dialog, Extra: STREX=C:\\STREX). The
script's return code becomes the shell's: RC in ASH, $STATUS in VSH,
ERRORLEVEL in DOS, $? in MSH.

= A first script

| /* HELLO.REX */
| options results
| address 'MSHELL.1'
| 'NEWTAB SHELL dos DIR C:\\APPS'      /* a DOS tab in C:\\APPS */
| tab = result
| 'RUN' tab '"DIR /W"'                /* waits until DIR has finished */
| 'GETTEXT' tab 'LINES 5'             /* the last lines of the screen */
| say result

= Tabs

Commands that work on a tab take its number first: the number NEWTAB or
NEWWINDOW gave, or one from TABS. CURRENT (or *) is the tab in front.
Numbers stay the same while a tab is open; a closed tab's number is used
again later.

= Waiting

RUN types a command at the shell's prompt and answers when the shell
shows its prompt again, with the command's exit status as RC. WAITFOR
answers when a piece of text appears in the tab's output. Both wait
without stopping MShell: you can go on typing in other tabs, and other
scripts can use the port meanwhile. RUN needs the shell to be at its
prompt (STATUS says whether it is); it works with MSHELL's own shells,
which tell MShell when they show their prompt.

= Commands

VERSION :: RESULT "MShell @VERSION@".
TABS :: RESULT the open tabs, separated by semicolons: "tab window shell folder;...".
NEWWINDOW [SHELL s] [DIR folder] [POS x y [w h]] :: opens a window with one tab: shell msh, ash, vsh, cpm, dos or own, starting in the folder. RESULT the tab's number.
NEWTAB [WINDOW n] [SHELL s] [DIR folder] :: a new tab in window n (default: the one in front). RESULT the tab's number.
SELECT tab :: brings the tab, and its window, to the front.
CLOSE tab :: closes the tab (and its window, when it was the last one).
SEND tab text :: types the text into the tab. \\n is Return, \\t Tab, \\e Esc, \\\\ a backslash.
SENDKEY tab key :: presses one key: RETURN, TAB, ESC, BACKSPACE, DELETE, UP, DOWN, LEFT, RIGHT, HOME, or ^X for Control and a letter (^C interrupts the program that is running).
RUN tab command [TIMEOUT s] :: types the command and Return, and waits until the shell's prompt is back. RC is the command's exit status. RC 5 if the shell is busy, or the time ran out.
WAITFOR tab text [TIMEOUT s] :: waits until the text appears in output that comes after this command (60 seconds at most unless TIMEOUT says otherwise; TIMEOUT 0 waits for ever). RC 5 if the time ran out.
GETTEXT tab [LINES n] :: RESULT the screen up to the cursor's line, or the last n lines (the scroll-back too), separated by line feeds ('0A'x).
GETCWD tab :: RESULT the folder the shell is in (as it last told MShell).
TABAT tab :: RESULT "x y h": a point on the tab (in the tab bar, or the text when the window has one tab) and the height of a menu line, for a script that clicks with MOUSECLICK, e.g. a right-click for the tab's job menu.
LASTMENU :: RESULT "x y first chosen cx cy": the last popup menu MShell showed (the job menu, New shell): where it was opened, its first line, the line chosen (0 for none) and where the mouse was when it closed. For finding out why a script's click missed.
BOOST [n] :: RESULT MultiShell's priority boost over the shells (MiNT): how much higher it runs, 0 when off. With n (0 to 10) it sets it first, as View > Boost MultiShell does; RC 5 where there are no priorities (MagiC).
JOBS tab :: RESULT MSH's background and stopped jobs as it last told MShell (at its prompt), a line each: "id R command" (running) or "id S command" (stopped); nothing when there are none. RC 5 for a shell that doesn't report jobs (the other shells, or MSH under MagiC). The same list is in the tab's right-click menu.
STATUS tab :: RESULT "prompt n" (at its prompt, the last command's status n), "busy" or "ended".
CLEAR tab :: clears the screen and the scroll-back.
INVERSE tab [ON|OFF|TOGGLE] :: inverse colours for the tab's shell, as the inverse command.
FONT tab [SYSTEM|SYS8|6X8|GDOS id [points]|FILE] :: the tab's font, as the View menu sets it (only that tab). RESULT the font it draws with and its cell size, "SYS8 8 8"; a GDOS font also gives its id and size, "GDOS w h id points". With no font, the tab's. RC 10 for a font that isn't there.
FONTS :: RESULT the GDOS fonts, "id name;id name;...".
COLOURS tab [ON|OFF|bg text - cursor] :: the tab's own colours, as View > Colours sets them: four $RGB values in hex (0-F a gun), ON for the ones it had, OFF for the desktop's. RESULT "ON bg text - cursor" or "OFF". RC 10 on a screen with fewer than 4 colours. (COLORS too.)
PRESET tab name :: one of the Colours dialog's sets: STANDARD (the shell's own), WB13, WB20, VMS, AMBER, PAPER, SOLAR, MIDNIGHT, PHOSPHOR, OCEAN. RESULT as COLOURS.
PRESETS :: RESULT the names of the sets.
OPENSESSION name :: opens a saved session (a .MSS file; a plain name is looked for next to MSHELL.PRG).
SAVESESSION name :: saves the open windows and tabs as a session.
QUIT :: closes MShell.

Errors: RC 10 for a tab that isn't there or a command that failed, 20
for an unknown command.

= Examples

In the STREX folder next to MSHELL.PRG:

| RX STREX\\WORKSPC C:\\PROJECTS\\GAME
|     a DOS tab and an MSH tab in that folder, and a VSH window
| RX STREX\\RUNTEST dos
|     runs selftest dos in a tab of its own and says how it went
| RX STREX\\TERMTEST [SLOW]
|     unit tests for MShell itself, through this port: tabs, windows,
|     every shell, typing, waiting, fonts, colours and the errors
|     (MultiShell is started if it isn't running, and quit after)
| RX STREX\\JOBTEST
|     unit tests for MSH's job control (MiNT): ^Z, fg, bg, jobs,
|     kill %n, ^C, wait and stopped pipelines, typed into an MSH tab
|     (MultiShell started if need be, as for TERMTEST)
| RX STREX\\STRESS [n] [LIMIT s] [BOOST b] [COMPARE]
|     how quick MultiShell stays under load: times tab switches, window
|     switches and a command in an idle tab, then again with n busy tabs
|     (find, gzip, du, an ASH List ALL; 4 unless given) and says how much
|     slower each got; FAILED past s seconds (2). For trying a kernel
|     (SpriNT's re-entrancy, say) or the BOOST setting: BOOST n times it
|     with the boost at n, COMPARE [BOOST n] with it off and at n (2)
|     under the same load
| RX STREX\\STRESALL [BOOST n] [LIMIT s] [FULL]
|     every stress test: starts MultiShell if it isn't running, runs
|     STRESS with 2 and 4 busy tabs (FULL: 8 too), each COMPAREd with the boost off
|     and at n (2) on MiNT, and puts the times side by side
| RX STREX\\RUNALL [SLOW]
|     every test at once: starts MultiShell if it isn't running, runs
|     TERMTEST, JOBTEST, then selftest all in a tab of its own, and
|     says how they went (RC 0 when everything passed)
"""

def strex_manual():
    o = title_block('STREX', 'Scripting MShell with STREX', None)
    o += fmt(STREX_DOC.replace('@VERSION@', VERSION))
    return o

def readme():
    o = title_block('DOC', 'The manuals', None)
    o += fmt("""
One manual for each shell of MSHELL, and one for the Unix commands. Each
shell's manual starts with a short getting-started chapter, then the
shell in detail, a reference of every command it has built in (with its
template, qualifiers or switches) and a one-page quick reference.

MSH.TXT :: MSH, the bash-like shell (MSH.TTP)
ASH.TXT :: ASH, the MeagREDOS shell (ASH.TTP)
VSH.TXT :: VSH, the DCL shell of VMS (VSH.TTP)
CPM.TXT :: CPM, the CP/M shell (CPM.TTP)
DOS.TXT :: DOS, the DOS shell (DOS.TTP)
UNIX.TXT :: the Unix commands in BIN (ls, grep, less, vi, tar ...)
STREX.TXT :: scripting MShell with STREX (the Atari's ARexx)

Read them with less (less DOC/ASH.TXT), TYPE, MORE or any text editor.
MShell itself, the terminal, is described in man mshell.
""")
    return o

def save(name, lines):
    keep = []
    for l in lines:
        l = l.rstrip()
        if l == '' and len(keep) >= 2 and keep[-1] == '' and keep[-2] == '': continue
        keep.append(l)
    text = '\r\n'.join(keep).rstrip() + '\r\n'
    bad = sorted(set(c for c in text if ord(c) > 126 or (ord(c) < 32 and c not in '\r\n')))
    if bad:
        print('%s: non-ASCII characters %r' % (name, bad))
        text = ''.join(c if ord(c) < 127 else '?' for c in text)
    long_ = [l for l in text.split('\r\n') if len(l) > W]
    with open(os.path.join(OUT, name), 'w', newline='') as f:
        f.write(text)
    print('%-9s %6d bytes, %5d lines%s' % (name, len(text), text.count('\n'),
          ', %d lines wider than %d' % (len(long_), W) if long_ else ''))

def main():
    os.makedirs(OUT, exist_ok=True)
    for k in ('msh', 'ash', 'vsh', 'cpm', 'dos'):
        save(k.upper() + '.TXT', manual(k))
    save('UNIX.TXT', unix_manual())
    save('STREX.TXT', strex_manual())
    save('README.TXT', readme())

if __name__ == '__main__':
    main()
