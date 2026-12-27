/* STRESALL.REX - every stress test: starts MultiShell (if it isn't
   running) and runs STRESS.REX with 2 and 4 busy tabs (8 too with FULL), each timed
   with MultiShell's priority boost off and on under the same load (on
   MiNT; under MagiC, where there is no boost, once each), then puts the
   numbers side by side.  For comparing kernels (SpriNT's re-entrancy)
   or BOOST settings like for like.

     RX STREX\STRESALL              (from the MSHELL folder; REXXD must run)
     RX STREX\STRESALL BOOST 4      the boost on at 4 instead of 2
     RX STREX\STRESALL LIMIT 3      FAILED past 3 seconds instead of 2
     RX STREX\STRESALL FULL         with 8 busy tabs as well (a long run)
     RX STREX\STRESALL SPIDE        the version made with SpIDE, SPIDE\MSHELL.PRG
                                    (quit any other MShell first)

   RC is 0 when every run passed, else 10 (20 if one couldn't run).
   Everything said also goes to STRESALL.LOG next to MSHELL.PRG.      */

options results

parse source . . . me .
here = ''; top = ''
k = max(lastpos('\', me), lastpos('/', me))
if k > 0 then here = left(me, k)                     /* ...\STREX\ */
if here <> '' then do
  up = left(here, length(here) - 1)
  k = max(lastpos('\', up), lastpos('/', up))
  if k > 0 then top = left(up, k)                    /* ...\MSHELL\ */
end
call open 'salllog', top'STRESALL.LOG', 'W'
call writeln 'salllog', 'STRESALL.LOG' date() time()
trace off
port = 'MSHELL.1'

args = translate(arg(1))
boost = 2; limit = 2; full = 0; prog = 'MSHELL.PRG'
do k = 1 to words(args)
  if word(args, k) = 'BOOST' & datatype(word(args, k + 1), 'W') then boost = word(args, k + 1)
  if word(args, k) = 'LIMIT' & datatype(word(args, k + 1), 'N') then limit = word(args, k + 1)
  if word(args, k) = 'FULL' then full = 1
  if word(args, k) = 'SPIDE' then prog = 'SPIDE\MSHELL.PRG'
end

call out 'MultiShell: every stress test'
call out ''

/* --- MultiShell, started if need be (and quit again at the end) ------ */
started = 0
if \show('P', port) then do
  call out 'Starting' top || prog '...'
  address command 'RUN' top || prog
  do 30 while \show('P', port); call delay 50; end
  if \show('P', port) then do
    call out 'MultiShell did not open its port' port '(is REXXD running?).'
    exit 20
  end
  started = 1
  call delay 50
end
address value port
'VERSION'; v = result
if started then call out 'Testing' v',' top || prog'.'
else call out 'Testing' v', the one that was running already.'
'BOOST'
has_boost = rc = 0
if has_boost then call out 'Priority boost now' result'; each run compares 0 and' boost'.'
else call out 'No priority boost here (MagiC or TOS): one timing per run.'
/* STREX's own boost (0.12: REXXD runs above the shells, STREX_BOOST, 2 by
   default): read from ps, so the log says what it was without your having
   to remember */

strex = '(read after the runs)'

/* --- the runs ------------------------------------------------------- */
sizes = '2 4'
if full then sizes = '2 4 8'                    /* FULL: 8 busy tabs too (slow) */
worst = 0
do r = 1 to words(sizes)
  n = word(sizes, r)
  opts = n 'LIMIT' limit
  if has_boost then opts = opts 'COMPARE BOOST' boost
  call out '--- STRESS' opts
  call setclip 'MSHELL_STRESS', ''
  address REXX here'STRESS.REX' opts
  rcs.r = rc
  worst = max(worst, rc)
  res.r = getclip('MSHELL_STRESS')
  address value port
  /* its details (STRESS.LOG, which the next run writes over) into ours */
  if open('one', top'STRESS.LOG', 'R') then do
    do while \eof('one')
      ln = readln('one')
      if ln <> '' | \eof('one') then call writeln 'salllog', '  |' ln
    end
    call close 'one'
  end
  call out ''
end

/* --- side by side ---------------------------------------------------- */
/* STREX's own boost, read from ps now the runs are over (its window
   can't get in their way) */
if has_boost then strex = strex_boost()
else strex = 'no boost (MagiC or TOS)'
call out 'STREX:' strex
call out ''
call out '=== Results (average seconds)'
if has_boost then do
  call out '      ' center('tab switch', 21) center('window switch', 21) center('a command', 21)
  g = right('idle', 7) || right('off', 7) || right('on', 7)
  call out '  tabs' || g || g || g
  call out '        (off: boost 0, on: boost' boost'; STREX:' strex')'
end
else do
  call out '      ' center('tab switch', 16) center('window switch', 16) center('a command', 16)
  g = right('idle', 7) || right('loaded', 7) || '  '
  call out '  tabs' || g || g || g
end
do r = 1 to words(sizes)
  if res.r = '' then do
    call out right(word(sizes, r), 6) '  (no result: RC' rcs.r')'
    iterate
  end
  parse var res.r nb wb it ot at iw ow aw ir or ar still fl
  verdict = word('ok FAILED', (fl > 0) + 1)
  if has_boost then
    call out right(nb, 6) || f(it) || f(ot) || f(at) || f(iw) || f(ow) || f(aw) || f(ir) || f(or) || f(ar) '  ' verdict
  else
    call out right(nb, 6) || f(it) || f(at) || '  ' || f(iw) || f(aw) || '  ' || f(ir) || f(ar) '  ' verdict
end
call out ''
call out '(STRESALL.LOG has every run''s details too)'
if started then 'QUIT'
if worst = 0 then do
  call out 'Every stress test passed.'
  exit 0
end
exit max(worst, 10)

/* REXXD's priority, from ps -l in a tab of its own: "boost n" when it
   runs n above the rest, else why not */
strex_boost: procedure expose port
  'NEWWINDOW SHELL msh POS 0 20'
  if rc > 0 then return 'REXXD''s priority unknown (no window)'
  t = result
  r = 'REXXD''s priority unknown (ps doesn''t list it)'
  do 60                                        /* its prompt first: RUN needs it */
    'STATUS' t
    if left(result, 6) = 'prompt' then leave
    call delay 12
  end
  'RUN' t 'ps -l' 'TIMEOUT 30'
  rr = rc
  'GETTEXT' t
  txt = result
  all = translate(txt, '|', '0a'x)
  r = r '[RUN RC' rr', screen:' strip(left(space(all), 200))']'
  do while txt <> ''
    parse var txt ln '0a'x txt
    /* PID PPID PGRP S PRI NI TIME MEM COMMAND */
    if words(ln) < 9 | \datatype(word(ln, 1), 'W') then iterate
    if pos('REXXD', translate(subword(ln, 9))) = 0 then iterate
    ni = word(ln, 6)
    if \datatype(ni, 'W') then r = 'REXXD''s priority unknown (ps gives no nice value)'
    else if ni < 0 then r = 'REXXD boosted by' (-ni)
    else r = 'REXXD not boosted (STREX before 0.12, or STREX_BOOST=0)'
    leave
  end
  'CLOSE' t
  return r

f: procedure
  parse arg v
  return right(v, 7)

out: procedure
  parse arg line
  say line
  call writeln 'salllog', line
  return
