/* STRESS.REX - how quick MultiShell stays with its shells busy: it
   times switching tabs, switching windows and running a command in an
   idle tab, first with nothing running, then with busy tabs in two
   windows (a find filling the screen, gzip working the processor, du
   reading the disk, an ASH List ALL: all in the MSHELL folder, so it
   is a load, not a siege, and the run takes a few minutes at most), and says how much slower each got.
   Good for trying a kernel (SpriNT re-entrancy, say) or the BOOST setting.

     RX STRESS                  (REXXD must be running; MultiShell is
                                 started if it isn't, and quit again)
     RX STRESS 6 LIMIT 3        6 busy tabs (default 4, at most 10);
                                 FAILED when a loaded switch or command
                                 takes longer on average than 3 seconds
                                 (default 2)
     RX STRESS BOOST 0          with MultiShell's priority boost at 0 (off)
                                 or any other value (MiNT; put back after)
     RX STRESS COMPARE [BOOST n]  under the same load, timed once with
                                 the boost off and once with it at n
                                 (default 2), like for like

   It works in windows of its own and closes them at the end.  The times
   are also written to STRESS.LOG next to MSHELL.PRG.                   */

options results

parse source . . . logme .
logdir = ''
logk = max(lastpos('\', logme), lastpos('/', logme))
if logk > 0 then do
  logdir = left(logme, logk - 1)
  logk = max(lastpos('\', logdir), lastpos('/', logdir))
  logdir = left(logdir, logk)
end
call open 'stresslog', logdir'STRESS.LOG', 'W'
call writeln 'stresslog', 'STRESS.LOG' date() time()
trace off
port = 'MSHELL.1'
call setclip 'MSHELL_TEST_STARTED', ''
call setclip 'MSHELL_STRESS', ''
signal on syntax
/* RXTIMING() (STREX 0.12): how long each command spent with STREX, to
   tell its share from MultiShell's */
has_rxt = 1; probing = 1
x = rxtiming()
rxt_done:
probing = 0
if \show('P', port) then do
  call out 'Starting' logdir'MSHELL.PRG ...'
  address command 'RUN' logdir'MSHELL.PRG'
  do 30 while \show('P', port); call delay 50; end
  if \show('P', port) then do
    call out 'MultiShell did not open its port' port '(is REXXD running?).'
    exit 20
  end
  call setclip 'MSHELL_TEST_STARTED', 1
  call delay 50
end
address value port

args = translate(arg(1))
nbusy = word(args, 1)
if \datatype(nbusy, 'W') then nbusy = 4
nbusy = max(1, min(nbusy, 10))
limit = 2; want_boost = ''; compare = 0
do k = 1 to words(args)
  if word(args, k) = 'LIMIT' then limit = word(args, k + 1)
  if word(args, k) = 'BOOST' then want_boost = word(args, k + 1)
  if word(args, k) = 'COMPARE' then compare = 1
end
if \datatype(limit, 'N') then limit = 2
/* the priority boost: as it is, to put back at the end */
'BOOST'; old_boost = result
if rc > 0 then do
  old_boost = ''
  if want_boost <> '' | compare then call out '(no priority boost here: MiNT only)'
  want_boost = ''; compare = 0
end
if compare & \datatype(want_boost, 'W') then want_boost = 2
if want_boost <> '' & \compare then 'BOOST' want_boost
tests = 0; failed = 0; mine = ''
here = translate(strip(logdir, 'T', '\'), '/', '\')   /* MSHELL itself, with / for msh */
if here = '' then here = '.'
/* and for ASH: C:\APPS\MSHELL as DH0:APPS/MSHELL (A: B: are DF0: DF1:) */
ahere = 'SYS:'
if substr(here, 2, 1) = ':' then do
  dl = translate(left(here, 1))
  if dl = 'A' | dl = 'B' then ahere = 'DF'||(c2d(dl) - c2d('A'))||':'
  else ahere = 'DH'||(c2d(dl) - c2d('C'))||':'
  ahere = ahere || strip(substr(here, 4), 'T', '/')
end

'VERSION'; version = result
call out 'MultiShell under load:' nbusy 'busy tabs'
if old_boost <> '' & \compare then do; 'BOOST'; call out 'Priority boost:' result; end
call out ''

/* --- the windows: an idle tab in each, the busy tabs beside them --- */
'NEWWINDOW SHELL msh POS 0 20'; i1 = result
if rc > 0 then call give_up 'no window to work in'
mine = mine i1
'NEWWINDOW SHELL msh POS 40 60'; i2 = result
if rc > 0 then call give_up 'no second window'
mine = mine i2
'TABS'; r = result
w1 = window_of(r, i1); w2 = window_of(r, i2)
busy = ''; kinds = ''
do k = 1 to nbusy
  kind = word('FIND GZIP ASH DU', (k - 1) // 4 + 1)
  win = word(w1 w2, (k - 1) // 2 + 1)
  if kind = 'ASH' then 'NEWTAB WINDOW' win 'SHELL ash'
  else 'NEWTAB WINDOW' win 'SHELL msh'
  if rc > 0 then leave                         /* the window is full */
  busy = busy result; kinds = kinds kind
  mine = mine result
end
nbusy = words(busy)
do k = 1 to words(mine)
  if \at_prompt(word(mine, k)) then do
    t = word(mine, k)
    'STATUS' t; st = result '(RC' rc')'
    'GETTEXT' t 'LINES 4'; tx = translate(result, '|', '0a'x)
    call give_up 'tab' t 'did not reach its prompt: STATUS' st', its screen ends' left(tx, 160)
  end
end
call out 'Idle tabs' i1 'and' i2 '(windows' w1 'and' w2'), busy tabs' strip(busy)

/* --- the times, idle ----------------------------------------------- */
call measure 'idle'
idle_tab = avg_tab; idle_win = avg_win; idle_run = avg_run

/* --- the load ------------------------------------------------------- */
call out ''
call out 'Starting the load:'
do k = 1 to nbusy
  t = word(busy, k); kind = word(kinds, k)
  select
    when kind = 'FIND' then line = 'find' here '-print; find' here '-print; find' here '-print'
    when kind = 'GZIP' then line = 'gzip -6 -c' here'/VSH.TTP > /dev/null; gzip -6 -c' here'/ASH.TTP > /dev/null'
    when kind = 'DU' then line = 'du -a' here '> /dev/null; du -a' here '> /dev/null; du -a' here '> /dev/null'
    otherwise line = 'List' ahere 'ALL'
  end
  call out '  tab' t':' line
  'SEND' t line
  'SENDKEY' t 'RETURN'
end
call delay 100                                   /* let it get going */
if compare then do
  'BOOST 0'
  call measure 'boost 0'
  off_tab = avg_tab; off_win = avg_win; off_run = avg_run
  'BOOST' want_boost
  call measure 'boost' want_boost
end
else call measure 'loaded'
still = 0
do k = 1 to nbusy
  'STATUS' word(busy, k)
  if result = 'busy' then still = still + 1
end
call out '  ('still 'of' nbusy 'busy tabs were still busy at the end)'

/* --- how it went ----------------------------------------------------- */
call out ''
if compare then do
  call out 'Average times (seconds)      idle   boost 0  boost' left(want_boost, 3) '  boost helps by'
  call report3 'switching tabs     ', idle_tab, off_tab, avg_tab
  call report3 'switching windows  ', idle_win, off_win, avg_win
  call report3 'a command (true)   ', idle_run, off_run, avg_run
end
else do
  call out 'Average times (seconds)      idle    loaded   slower by'
  call report 'switching tabs     ', idle_tab, avg_tab
  call report 'switching windows  ', idle_win, avg_win
  call report 'a command (true)   ', idle_run, avg_run
end
call out ''
call check avg_tab <= limit, 'switching tabs under load:' avg_tab 's (limit' limit')'
call check avg_win <= limit, 'switching windows under load:' avg_win 's (limit' limit')'
call check avg_run <= limit * 2, 'a command under load:' avg_run 's (limit' limit * 2')'
call check still > 0, 'the load was still running while it was timed (else make it heavier)'

/* --- tidying up ------------------------------------------------------- */
if old_boost <> '' then 'BOOST' old_boost
do k = 1 to nbusy
  'SENDKEY' word(busy, k) '^C'
end
call delay 50
do k = words(mine) to 1 by -1
  'CLOSE' word(mine, k)
end
call out ''
call out version':' tests 'checks,' failed 'failed'
/* for STRESALL.REX: the numbers, in a clip (off_* empty without COMPARE) */
if \compare then do; off_tab = '-'; off_win = '-'; off_run = '-'; end
wb = want_boost; if wb = '' then wb = '-'
call setclip 'MSHELL_STRESS', nbusy wb idle_tab off_tab avg_tab idle_win off_win avg_win idle_run off_run avg_run still failed
call quit_mine
exit (failed > 0) * 10

/* ------------------------------------------------------------------------ */

/* the three times, averaged: tab switches (in window 1, the idle tab and
   its neighbour), window switches (the idle tab of each), and RUN true in
   the idle tab; also the slowest of each */
measure:
  parse arg label
  'STATS RESET'                               /* MultiShell's own times, from here */
  rx_n = 0; rx_look = 0; rx_reply = 0; rx_all = 0
  nb = word(busy, 1)                          /* a neighbour in window 1 */
  if window_of_tab(nb) <> w1 & nbusy > 2 then nb = word(busy, 3)
  if window_of_tab(nb) <> w1 then nb = i1
  slow_tab = 0; sum = 0
  do k = 1 to 4
    call time 'R'
    'SELECT' word(i1 nb, k // 2 + 1)
    e = time('E'); sum = sum + e; slow_tab = max(slow_tab, e)
    call rxt e
  end
  avg_tab = format(sum / 4, , 2)
  slow_win = 0; sum = 0
  do k = 1 to 4
    call time 'R'
    'SELECT' word(i1 i2, k // 2 + 1)
    e = time('E'); sum = sum + e; slow_win = max(slow_win, e)
    call rxt e
  end
  avg_win = format(sum / 4, , 2)
  'SELECT' i1
  slow_run = 0; sum = 0
  do k = 1 to 3
    call time 'R'
    'RUN' i1 'true TIMEOUT 30'
    e = time('E'); sum = sum + e; slow_run = max(slow_run, e)
    call rxt e
  end
  avg_run = format(sum / 3, , 2)
  call out '  'left(label':', 8) 'tab switch' avg_tab 's (slowest' slow_tab'),',
           'window switch' avg_win 's (slowest' slow_win'),',
           'command' avg_run 's (slowest' slow_run')'
  /* STREX's share: finding the port, then the command's round trip
     (MultiShell's work included); the rest of the time is RX itself */
  if has_rxt & rx_n > 0 then
    call out '          STREX: port lookup' format(rx_look / rx_n, , 0) 'ms, round trip',
             format(rx_reply / rx_n, , 0) 'ms, RX itself' format(max(0, rx_all * 1000 - rx_look - rx_reply) / rx_n, , 0),
             'ms (average of' rx_n 'commands)'
  /* how much of that was MultiShell itself (the rest: STREX's messages,
     and the shells) */
  'STATS'
  if rc = 0 then do
    parse var result . sel . rdr . rdmax . rdn . pas . pasmax . pasn . bytes . rwait . rbar . rrects . rrows .
    call out '          MultiShell itself: a SELECT' sel 'ms, a redraw' rdr 'ms (slowest' rdmax',' rdn 'of them),',
             'a pass over the tabs' pas 'ms (slowest' pasmax',' pasn 'passes),' bytes 'bytes of output read'
    if rwait <> '' then
      call out '          inside a redraw: waiting for the screen' rwait 'ms, the tab bar' rbar 'ms,',
               rrects 'visible pieces of the window,' rrows 'rows drawn'
  end
  return

/* add the last command's RXTIMING() to the sums (e: its seconds) */
rxt:
  if \has_rxt then return 0
  parse value rxtiming() with lk rp .
  if \datatype(lk, 'N') | \datatype(rp, 'N') then return 0
  rx_n = rx_n + 1; rx_look = rx_look + lk; rx_reply = rx_reply + rp; rx_all = rx_all + arg(1)
  return 0

report: procedure
  parse arg what, a, b
  if a > 0 then x = format(b / a, , 1)'x'
  else x = '-'
  call out '  'what right(a, 7) right(b, 9) right(x, 10)
  return 0

report3: procedure
  parse arg what, a, b, c
  if c > 0 then x = format(b / c, , 1)'x'
  else x = '-'
  call out '  'what right(a, 7) right(b, 9) right(c, 9) right(x, 12)
  return 0

check: procedure expose tests failed
  parse arg ok, what
  tests = tests + 1
  if ok then call out '  ok      ' what
  else do
    failed = failed + 1
    call out '  FAILED  ' what
  end
  return 0

/* the shell's prompt, within 15 seconds */
at_prompt: procedure
  parse arg tab
  do 60
    'STATUS' tab
    if rc > 0 then return 0
    if left(result, 6) = 'prompt' then return 1
    call delay 12
  end
  return 0

window_of_tab: procedure
  parse arg tab
  'TABS'
  return window_of(result, tab)

window_of: procedure
  parse arg list, tab
  do while list <> ''
    parse var list entry ';' list
    if word(entry, 1) = tab then return word(entry, 2)
  end
  return ''

give_up:
  parse arg why
  call out 'Stopped:' why
  if symbol('OLD_BOOST') = 'VAR' then if old_boost <> '' then 'BOOST' old_boost
  do k = words(mine) to 1 by -1
    'CLOSE' word(mine, k)
  end
  call quit_mine
  exit 20

syntax:
  if probing = 1 then do                       /* RXTIMING() isn't there (STREX before 0.12) */
    probing = 0; has_rxt = 0
    signal on syntax
    signal rxt_done
  end
  call out 'STREX error' rc 'in line' sigl': is MultiShell running, with REXXD?'
  call quit_mine
  exit 20

quit_mine:
  if getclip('MSHELL_TEST_STARTED') = 1 then do
    call setclip 'MSHELL_TEST_STARTED', ''
    address 'MSHELL.1' 'QUIT'
  end
  return

out: procedure
  parse arg line
  say line
  call writeln 'stresslog', line
  return
