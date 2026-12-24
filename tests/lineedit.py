#!/usr/bin/env python3
# MSH tools - Copyright (c) 2026 Francis C Bullen
# Released under the MIT License; see the file LICENSE.
# SPDX-License-Identifier: MIT
"""
lineedit.py - the shells' line editor on lines longer than the window.

Each shell (host builds in host/: make host) runs on a pty 20 columns
wide, with a VT52 screen kept here as MShell keeps it (a filled row
leaves the cursor waiting at its end) and as the TOS console does (the
cursor goes to the next row at once).  After each key the edited line on
the screen, and the cursor, must be what the shell holds: typing past row
ends, ^A ^E ^F, inserting and deleting across a row end, ^K ^U, history,
^L, ^C, a line ending exactly at the right edge, and Tab's list of
completions in the middle of a wrapped line.

  make lineedit-test        (or: python3 tests/lineedit.py [host-dir])
"""
import os, pty, select, time, sys, fcntl, termios, struct, tempfile

class VT52:
    def __init__(s, cols, rows, deferred):
        s.c, s.r, s.deferred = cols, rows, deferred
        s.scr = [[' '] * cols for _ in range(rows)]
        s.x = s.y = 0; s.esc = 0; s.osc = False
    def lf(s):
        if s.y < s.r - 1: s.y += 1
        else: s.scr.pop(0); s.scr.append([' '] * s.c)
    def put(s, ch):
        o = ord(ch)
        if s.osc:
            if o == 7: s.osc = False
            return
        if s.esc == 1:
            s.esc = 0
            if ch == 'A': s.y = max(0, s.y - 1)
            elif ch == 'B': s.y = min(s.r - 1, s.y + 1)
            elif ch == 'C': s.x = min(s.c - 1, s.x + 1)
            elif ch == 'D': s.x = max(0, s.x - 1)
            elif ch == 'E': s.scr = [[' '] * s.c for _ in range(s.r)]; s.x = s.y = 0
            elif ch == 'H': s.x = s.y = 0
            elif ch == 'K':
                for i in range(min(s.x, s.c), s.c): s.scr[s.y][i] = ' '
            elif ch == 'J':
                for i in range(min(s.x, s.c), s.c): s.scr[s.y][i] = ' '
                for yy in range(s.y + 1, s.r): s.scr[yy] = [' '] * s.c
            elif ch == ']': s.osc = True
            elif ch == 'Y': s.esc = 2
            return
        if s.esc == 2: s.esc = 3; s.ty = o - 32; return
        if s.esc == 3: s.esc = 0; s.y = s.ty; s.x = o - 32; return
        if o == 27: s.esc = 1; return
        if ch == '\r': s.x = 0; return
        if ch == '\n': s.x = 0; s.lf(); return
        if ch == '\b':
            if s.x > 0: s.x -= 1
            return
        if o < 32: return
        if s.x >= s.c: s.x = 0; s.lf()            # deferred wrap
        s.scr[s.y][s.x] = ch; s.x += 1
        if not s.deferred and s.x >= s.c: s.x = 0; s.lf()   # TOS: at once
    def feed(s, data):
        for ch in data.decode('latin-1'): s.put(ch)
    def text(s):
        return [''.join(r) for r in s.scr]

def run(shell, deferred, prompt_re):
    cols, rows = 20, 12
    pid, fd = pty.fork()
    if pid == 0:
        os.environ['TERM'] = 'vt52'; os.environ['MSTERM'] = '1'; os.environ['HOME'] = WORK
        os.environ['PS1'] = '$ '
        os.chdir(WORK)
        os.execv(shell, [shell])
    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack('HHHH', rows, cols, 0, 0))
    vt = VT52(cols, rows, deferred)
    def pump(t=0.25):
        end = time.time() + t
        while time.time() < end:
            r, _, _ = select.select([fd], [], [], 0.05)
            if r:
                try: vt.feed(os.read(fd, 4096))
                except OSError: return
    pump(2.0)
    prompt_re = vt.text()[vt.y][:vt.x]
    fails = []
    def line_on_screen():
        # the rows from the last prompt row to the cursor's area, joined
        rows_ = vt.text()
        # find the last row starting with the prompt
        start = max(i for i, r in enumerate(rows_) if r.startswith(prompt_re))
        joined = ''.join(rows_[start:]).rstrip()
        return joined[len(prompt_re):], (vt.y - start) * cols + vt.x - len(prompt_re)
    def step(keys, want, wantpos, name):
        os.write(fd, keys); pump()
        got, gpos = line_on_screen()
        ok = got == want and gpos == wantpos
        if not ok: fails.append(name)
        print('  %-5s %-40s %s' % ('ok' if ok else 'FAIL', name, '' if ok else 'screen %r cursor %d, want %r cursor %d' % (got, gpos, want, wantpos)))
    A = 'echo abcdefghijklmnopqrstuvwxyz0123'          # 34 chars: wraps twice at 20 columns
    step(A.encode(), A, len(A), 'type past two row ends')
    step(b'\x01', A, 0, '^A: back to the start, two rows up')
    step(b'\x05', A, len(A), '^E: to the end')
    for _ in range(14): os.write(fd, b'\x02')
    pump()
    p = len(A) - 14
    step(b'X', A[:p] + 'X' + A[p:], p + 1, 'insert in the middle of row 2')
    B = A[:p] + 'X' + A[p:]
    step(b'\x7f' * 3, B[:p - 2] + B[p + 1:], p - 2, 'delete back across a row end')
    C = B[:p - 2] + B[p + 1:]
    step(b'\x0b', C[:p - 2], p - 2, '^K: cut to the end, rows clear')
    D = C[:p - 2]
    step(b'\x15', '', 0, '^U: the whole line')
    os.write(fd, A.encode() + b'\r'); pump(0.8)
    step(b'\x1bA', A, len(A), 'Up: the long line from history')
    step(b'\x0c', A, len(A), '^L: redrawn at the top')
    step(b'\x01\x06\x06\x06\x06\x06', A, 5, '^A then ^F x5')
    step(b'\x03', '', 0, '^C: a new prompt below')
    E = 'x' * (2 * cols - len(prompt_re))              # ends exactly at a row's end
    step(E.encode(), E, len(E), 'a line ending exactly at the right edge')
    step(b'y', E + 'y', len(E) + 1, 'one more: onto the next row')
    step(b'\x7f', E, len(E), 'and back over the row end')
    step(b'\x7f' * 2, E[:-2], len(E) - 2, 'two more back')
    step(b'\x15', '', 0, '^U')
    F = 'echo ' + 'z' * (cols - 2) + ' file_'
    os.write(fd, F.encode()); pump()
    step(b'\t\t', F, len(F), 'Tab Tab on a wrapped line: the list, then the line') if not shell.endswith(('cpm', 'dos', 'vsh')) else None
    os.write(fd, b'exit\r'); pump(0.5)
    try: os.kill(pid, 9)
    except OSError: pass
    return fails

HOST = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else 'host')
WORK = tempfile.mkdtemp(prefix='lineedit.')
for f in ('file_one.txt', 'file_two.txt'): open(os.path.join(WORK, f), 'w').close()
total = 0
for shell, pr in [(os.path.join(HOST, n), '') for n in ('msh', 'ash', 'vsh', 'cpm', 'dos')]:
    for deferred in (True, False):
        print('%s, %s wrap:' % (shell, 'MShell (deferred)' if deferred else 'TOS (immediate)'))
        f = run(shell, deferred, pr)
        total += len(f)
print('failures:', total)
sys.exit(1 if total else 0)
