/* JOBTEST.REX - unit tests for MSH's job control, through MultiShell's
   STREX port MSHELL.1: a program stopped with ^Z and brought back with fg,
   bg and a background job stopped when it reads the terminal (SIGTTIN),
   jobs, kill %n, ^C, wait, a stopped pipeline, the job list MSH gives
   MultiShell (JOBS), and the right-click job menu itself, clicked with
   STREX's MOUSE and MOUSECLICK (STREX 0.12 or later: the pointer moves
   by itself for a moment, so leave the mouse alone while it runs).  Each test types into
   an MSH tab as you would and reads the screen (and the job list MSH
   gives MultiShell, where typing could go astray).

     RX JOBTEST               (REXXD must be running; MultiShell is
                              started if it isn't, and quit again)

   Job control needs MiNT's pseudo-terminals, so under MagiC (where
   MultiShell talks to the shells through pipes) it says so and stops
   with RC 5.  It works in a tab of its own and closes it at the end.
   Each test says ok or FAILED; the last line counts them, and RC is 10
   when any failed.                                                     */

options results

/* everything said also goes to JOBTEST.LOG next to MSHELL.PRG */
parse source . . . logme .
logdir = ''
logk = max(lastpos('\', logme), lastpos('/', logme))
if logk > 0 then do
  logdir = left(logme, logk - 1)
  logk = max(lastpos('\', logdir), lastpos('/', logdir))
  logdir = left(logdir, logk)
end
call open 'joblog', logdir'JOBTEST.LOG', 'W'
call writeln 'joblog', 'JOBTEST.LOG' date() time()
trace off
port = 'MSHELL.1'
call setclip 'MSHELL_TEST_STARTED', ''
signal on syntax
/* MultiShell: started from the folder above this script (MSHELL\STREX\)
   if it isn't running yet, and quit again at the end */
if \show('P', port) then do
  call out 'Starting' logdir'MSHELL.PRG ...'
  address command 'RUN' logdir'MSHELL.PRG'
  do 30 while \show('P', port); call delay 50; end
  if \show('P', port) then do
    call out 'MultiShell did not open its port' port '(is REXXD running?).'
    exit 20
  end
  call setclip 'MSHELL_TEST_STARTED', 1
  call delay 50                       /* its first window */
end
address value port
tests = 0; failed = 0

call out 'MSH job control tests'
call out ''

'VERSION'; version = result
'NEWTAB SHELL msh'; t = result
if rc > 0 | \datatype(t, 'W') then call give_up 'no tab to work in'
if \at_prompt(t) then call give_up 'the new tab did not reach its prompt'
'SELECT' t

/* pseudo-terminals, or MagiC's pipes? */
'RUN' t '"echo JT_PIPE=$MSTERM_PIPE."'
'GETTEXT' t 'LINES 3'
if pos('JT_PIPE=1.', result) > 0 then do
  call out 'MultiShell is using pipes here (MagiC): no job control to test.'
  'CLOSE' t
  call quit_mine
  exit 5
end

/* --- a program in the foreground, ^Z, jobs, fg ---------------------- */
call type t, 'cat'
call delay 50
call type t, 'JT_ONE'
call check seen(t, 'JT_ONE', 2), 'cat in the foreground gets the typed line (terminal handed over)'
'SENDKEY' t '^Z'
call check wait_text(t, 'Stopped'), '^Z stops it: "Stopped" is reported'
call check at_prompt(t), 'and the shell is back at its prompt'
'RUN' t 'jobs'
'GETTEXT' t 'LINES 4'; r = result
call check pos('Stopped', r) > 0 & pos('cat', r) > 0, 'jobs lists it as Stopped', r
call type t, 'fg'
call delay 50
call type t, 'JT_TWO'
call check seen(t, 'JT_TWO', 2), 'fg brings it back: it reads the terminal again'
'SENDKEY' t '^D'
call check at_prompt(t), '^D ends it: back at the prompt'
'RUN' t '"echo JT_RC=$?"'
call check wait_text(t, 'JT_RC=0'), 'its exit status is 0'

/* --- bg: a background job that reads the terminal stops (SIGTTIN) --- */
call type t, 'cat'
call delay 50
'SENDKEY' t '^Z'
call at_prompt t
'RUN' t 'bg'
r = job_state(t, 'S')                 /* JOBS: no typing, which cat could take */
call check r = 'S', 'bg: it reads the terminal and is stopped again (SIGTTIN)', 'JOBS gives' r
if r = 'S' then do
  'RUN' t '"kill -9 %1"'
  call delay 50
  call check no_jobs(t), 'kill -9 %1 ends the stopped job'
end
else do
  /* cat is reading the keyboard beside the shell: nothing typed can be
     trusted in this tab now, so carry on in a new one */
  call out '            (cat still reads the keyboard: going on in a new tab)'
  call fresh_tab
end

/* --- cat & : a background job doesn't read the keyboard --------------- */
'RUN' t '"cat &"'
call delay 50
'RUN' t 'true'
call check job_state(t, '') = '', 'cat & reads nothing (its input is NUL:) and is done at once'

/* --- ^C ---------------------------------------------------------------- */
call type t, 'cat'
call delay 50
'SENDKEY' t '^C'
call check at_prompt(t), '^C ends a foreground program'
'RUN' t '"echo JT_INT=$?."'
'GETTEXT' t 'LINES 3'; r = result
call check pos('JT_INT=', r) > 0 & pos('JT_INT=0.', r) = 0, 'its exit status is not 0', r
'RUN' t '"echo JT_ALIVE"'
call check wait_text(t, 'JT_ALIVE'), 'the shell itself carried on'

/* --- a background job that finishes; wait -------------------------- */
'RUN' t '"echo JT_BACK > JT_BG.TMP &"'
'RUN' t 'wait'
call check rc = 0, 'wait for the background job: status 0', rc
'RUN' t '"cat JT_BG.TMP"'
call check wait_text(t, 'JT_BACK'), 'the background job ran'
'RUN' t '"rm JT_BG.TMP"'
call check no_jobs(t), 'and it is no longer a job'

/* --- a pipeline: ^Z stops all of it, fg brings it back -------------- */
call type t, 'cat | cat'
call delay 50
call type t, 'JT_THREE'
call check seen(t, 'JT_THREE', 2), 'cat | cat passes the line through'
'SENDKEY' t '^Z'
call check wait_text(t, 'Stopped'), '^Z stops the pipeline'
call at_prompt t
'RUN' t 'jobs'
'GETTEXT' t 'LINES 4'; r = result
call check pos('cat | cat', r) > 0 & pos('Stopped', r) > 0, 'jobs shows the whole pipeline Stopped', r
call type t, 'fg'
call delay 50
call type t, 'JT_FOUR'
call check seen(t, 'JT_FOUR', 2), 'fg: both of them run again'
'SENDKEY' t '^D'
call check at_prompt(t), '^D ends the pipeline'
call check no_jobs(t), 'no jobs are left'

/* --- kill %n (SIGTERM) on a stopped job ------------------------------- */
call type t, 'cat'
call delay 50
'SENDKEY' t '^Z'
call at_prompt t
'RUN' t '"kill %1"'
call delay 50
call check no_jobs(t), 'kill %1 (SIGTERM) ends a stopped job (continued so it gets it)'

/* --- ^C ends a whole pipeline ----------------------------------------- */
call type t, 'cat | cat'
call delay 50
'SENDKEY' t '^C'
call check at_prompt(t), '^C ends cat | cat'
call check no_jobs(t), 'and leaves no job behind'

/* --- two stopped jobs: fg %1, then fg %2 ------------------------------ */
call type t, 'cat'
call delay 50
'SENDKEY' t '^Z'
call at_prompt t
call type t, 'cat'
call delay 50
'SENDKEY' t '^Z'
call at_prompt t
'JOBS' t; r = translate(result, ' ', '0a'x)
call check pos('1 S cat', r) > 0 & pos('2 S cat', r) > 0, 'two stopped jobs, [1] and [2]', r
call type t, 'fg %1'
call delay 50
call type t, 'JT_FIVE'
call check seen(t, 'JT_FIVE', 2), 'fg %1 brings back the first'
'SENDKEY' t '^D'
call at_prompt t
'JOBS' t; r = translate(result, ' ', '0a'x)
call check pos('2 S cat', r) > 0 & pos('1 S', r) = 0, 'the second is still stopped', r
call type t, 'fg %2'
call delay 50
call type t, 'JT_SIX'
call check seen(t, 'JT_SIX', 2), 'fg %2 brings back the second'
'SENDKEY' t '^D'
call at_prompt t
call check no_jobs(t), 'and then no jobs are left'

/* --- ^C in the other shells: signals reach a waiting shell ----------- */
'NEWTAB SHELL ash'; a = result
if rc = 0 & datatype(a, 'W') then do
  call at_prompt a
  call type a, 'Wait 30'
  call delay 75
  'SENDKEY' a '^C'
  call check wait_text(a, '***Break'), 'ASH: ^C breaks Wait 30 (***Break)'
  call check at_prompt(a), 'and ASH is back at its prompt'
  'CLOSE' a
end
'NEWTAB SHELL vsh'; v = result
if rc = 0 & datatype(v, 'W') then do
  call at_prompt v
  call type v, 'WAIT 00:00:30'
  call delay 75
  'SENDKEY' v '^C'
  call check at_prompt(v), 'VSH: ^C ends WAIT 00:00:30 early'
  'CLOSE' v
end
'SELECT' t

/* --- the job manager: a right-click on the tab ------------------------ */
/* (with the mouse driven as the real one: MOUSE and MOUSECLICK) */
if mouse() = '' then call out '  (no mouse to drive here: the job menu is left out)'
else do
  parse value mouse() with ox oy .             /* to put the pointer back */
  call type t, 'cat'
  call delay 50
  'SENDKEY' t '^Z'
  call at_prompt t
  'TABAT' t; parse var result mx my lh .
  call check rc = 0 & datatype(lh, 'W'), 'TABAT gives the tab''s place', mx my lh
  /* the first menu has the job at the pointer, the second Bring to the
     foreground there, Continue in the background below it, Kill below that.
     An AES may put the line's top or its middle at the pointer, so each
     click goes a quarter of a line below the pointer's height: inside the
     line either way */
  call right_click mx, my
  call mouseclick mx + 2 * lh, my + lh % 4     /* the job */
  call delay 40
  call mouseclick mx + 2 * lh, my + lh % 4     /* Bring to the foreground */
  call delay 50
  call type t, 'JT_MENU'
  call check seen(t, 'JT_MENU', 2), 'job menu, Bring to the foreground: cat reads the terminal again'
  'SENDKEY' t '^D'
  call check at_prompt(t), 'and ^D ends it'
  call type t, 'cat'
  call delay 50
  'SENDKEY' t '^Z'
  call at_prompt t
  call right_click mx, my
  call mouseclick mx + 2 * lh, my + lh % 4     /* the job */
  call delay 40
  call mouseclick mx + 2 * lh, my + 2 * lh + lh % 4   /* Kill */
  call delay 50
  r = job_state(t, '')
  'LASTMENU'; lm = result
  call check r = '', 'job menu, Kill: the job is gone', 'JOBS gives' r'; clicked' mx + 2 * lh my + 2 * lh + lh % 4', LASTMENU' lm
  if r = 'R' then call fresh_tab          /* bg was hit instead: cat reads the keyboard */
  call mouse ox, oy
end

/* --- tidying up ------------------------------------------------------- */
'CLOSE' t
call out ''
call out version':' tests 'job control tests,' failed 'failed'
call quit_mine
exit (failed > 0) * 10

/* ------------------------------------------------------------------------ */

check: procedure expose tests failed
  parse arg ok, what, got
  tests = tests + 1
  if ok then call out '  ok      ' what
  else do
    failed = failed + 1
    call out '  FAILED  ' what
    if got <> '' then call out '            got:' left(translate(got, ' ', '0a'x), 60)
  end
  return 0

/* a right-click (held long enough for MultiShell to see it); its menu
   opens when the button goes up */
right_click: procedure
  parse arg x, y
  call mouse x, y, 'RIGHT'
  call delay 8
  call mouse x, y, 'NONE'
  call delay 40
  return 0

/* the state of the (first) job as the shell reports it (JOBS): R, S,
   or '' when there is none; waits up to 4 seconds for the one wanted */
job_state: procedure
  parse arg tab, want
  st = '?'
  do 16
    'JOBS' tab
    if rc > 0 then return '?'
    r = translate(result, ' ', '0a'x)
    st = ''
    if r <> '' then st = word(r, 2)
    if st = want then return st
    call delay 12
  end
  return st

/* a new MSH tab in place of t (when t can't be trusted any more) */
fresh_tab:
  'CLOSE' t
  'NEWTAB SHELL msh'; t = result
  if rc > 0 | \datatype(t, 'W') then call give_up 'no new tab to work in'
  if \at_prompt(t) then call give_up 'the new tab did not reach its prompt'
  'SELECT' t
  return

/* type a line, as if at the keyboard */
type: procedure
  parse arg tab, line
  'SEND' tab line
  'SENDKEY' tab 'RETURN'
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

/* text somewhere in the last lines, within 10 seconds */
wait_text: procedure
  parse arg tab, text
  do 40
    'GETTEXT' tab 'LINES 6'
    if rc = 0 then if pos(text, result) > 0 then return 1
    call delay 12
  end
  return 0

/* text n times in the last lines (typed, then printed back), within 10 s */
seen: procedure
  parse arg tab, text, n
  do 40
    'GETTEXT' tab 'LINES 8'
    if rc = 0 then do
      r = result; k = 0
      do while pos(text, r) > 0
        k = k + 1
        r = substr(r, pos(text, r) + length(text))
      end
      if k >= n then return 1
    end
    call delay 12
  end
  return 0

/* no jobs left: jobs prints nothing (tried for a few seconds) */
no_jobs: procedure
  parse arg tab
  do 10
    'RUN' tab '"echo JT_MARK; jobs; echo JT_END"'
    'GETTEXT' tab 'LINES 8'
    r = result
    a = lastpos('JT_MARK', r); b = lastpos('JT_END', r)
    if a > 0 & b > a then do
      mid = strip(translate(substr(r, a + 7, b - a - 7), '  ', '0a0d'x))
      /* "echo JT_END" itself is on the typed line, so look past it */
      if pos('[', mid) = 0 then return 1
    end
    call delay 25
  end
  return 0

give_up:
  parse arg why
  call out 'Stopped:' why
  call quit_mine
  exit 20

syntax:
  call out 'STREX error' rc 'in line' sigl': is MultiShell running, with REXXD?'
  call quit_mine
  exit 20

/* MultiShell quits again if this script started it (a clip, not a
   variable: this can be reached from inside a procedure) */
quit_mine:
  if getclip('MSHELL_TEST_STARTED') = 1 then do
    call setclip 'MSHELL_TEST_STARTED', ''
    address 'MSHELL.1' 'QUIT'
  end
  return

/* say a line, and write it to the log */
out: procedure
  parse arg line
  say line
  call writeln 'joblog', line
  return
