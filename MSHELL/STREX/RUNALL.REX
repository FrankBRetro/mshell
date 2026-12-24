/* RUNALL.REX - starts MultiShell (if it isn't running) and runs every
   test: TERMTEST.REX (MultiShell itself, through its port MSHELL.1),
   JOBTEST.REX (MSH's job control, on MiNT), then MSHELL's selftest
   of every shell and command, in an MSH tab of its own
   so it can be watched.  At the end it says how both went.

     RX STREX\RUNALL           (from the MSHELL folder; REXXD must run)
     RX STREX\RUNALL SLOW      TERMTEST slowly enough to watch the looks

   RC is 0 when everything passed, else 10 (20 if a test couldn't run).
   The selftest tab stays open when something failed, to scroll through. */

options results

/* everything said also goes to RUNALL.LOG next to MSHELL.PRG (the folder
   above this script), so the results can be read afterwards */
parse source . . . logme .
logdir = ''
logk = max(lastpos('\', logme), lastpos('/', logme))
if logk > 0 then do
  logdir = left(logme, logk - 1)
  logk = max(lastpos('\', logdir), lastpos('/', logdir))
  logdir = left(logdir, logk)
end
call open 'alllog', logdir'RUNALL.LOG', 'W'
call writeln 'alllog', 'RUNALL.LOG' date() time()
trace off                     /* failing commands are reported below, not traced */
parse upper arg opt .
port = 'MSHELL.1'

/* where we are: MSHELL\STREX\RUNALL.REX, so MSHELL.PRG is one folder up */
parse source . . . me .
here = ''; top = ''
k = max(lastpos('\', me), lastpos('/', me))
if k > 0 then here = left(me, k)                     /* ...\STREX\ */
if here <> '' then do
  up = left(here, length(here) - 1)
  k = max(lastpos('\', up), lastpos('/', up))
  if k > 0 then top = left(up, k)                    /* ...\MSHELL\ */
end
prog = top'MSHELL.PRG'

call out 'MultiShell: every test'
call out ''

/* --- MultiShell, started if need be -------------------------------- */
started = 0
if ~show('P', port) then do
  call out 'Starting' prog '...'
  address command 'RUN' prog
  if rc > 0 then do
    call out 'Could not start' prog'.'
    exit 20
  end
  do 30 while ~show('P', port); call delay 50; end
  if ~show('P', port) then do
    call out 'MultiShell did not open its port' port '(is REXXD running?).'
    exit 20
  end
  started = 1
  call delay 50                                       /* its first window */
end
address value port
'VERSION'
call out 'Testing' result'.'
call out ''

/* --- 1: TERMTEST, MultiShell itself --------------------------------- */
call out '--- TERMTEST: MultiShell through its port'
address REXX here'TERMTEST.REX' opt          /* runs it; RC is its exit code */
term = rc
address value port
call out ''

/* --- 1b: JOBTEST, MSH's job control --------------------------------- */
call out '--- JOBTEST: job control in an MSH tab'
address REXX here'JOBTEST.REX'
jobs = rc
address value port
call out ''

/* --- 2: the selftest of every shell and command ---------------------- */
call out '--- selftest all: every shell and command (this takes a while)'
if top <> '' & pos(':', top) > 0 then 'NEWTAB SHELL msh DIR' left(top, length(top) - 1)
else 'NEWTAB SHELL msh'
if rc > 0 then do
  call out 'Could not open a tab for the selftest.'
  exit 20
end
tab = result
do 50 until left(result, 6) = 'prompt'              /* its prompt, within 10 s */
  call delay 10
  'STATUS' tab
end
'SELECT' tab
'RUN' tab 'selftest all'
self = rc
/* its last lines: "N tests: N passed, N failed" and "failed: ..." */
'GETTEXT' tab 'LINES 6'
text = result
summary = ''; which = ''
do while text <> ''
  parse var text line '0A'x text
  if pos(' tests: ', line) > 0 then summary = strip(line)
  if left(line, 7) = 'failed:' then which = strip(line)
end
if self = 0 then 'CLOSE' tab
call out ''

/* --- how it went --------------------------------------------------- */
call out '=== Results'
if term = 0 then call out 'TERMTEST: all passed'
else if term = 10 then call out 'TERMTEST: some FAILED (see above)'
else if term = 5 then call out 'TERMTEST: not found next to RUNALL.REX'
else call out 'TERMTEST: could not run (RC' term')'
if jobs = 0 then call out 'JOBTEST: all passed'
else if jobs = 5 then call out 'JOBTEST: skipped (no pseudo-terminals here: MagiC)'
else if jobs = 10 then call out 'JOBTEST: some FAILED (see above)'
else call out 'JOBTEST: could not run (RC' jobs')'
if summary = '' then summary = 'no summary (see tab' tab')'
call out 'selftest:' summary
if which <> '' then call out '         ' which '(the tab stays open)'
call out '(logs: RUNALL.LOG, TERMTEST.LOG, JOBTEST.LOG and SELFTEST.LOG next to MSHELL.PRG)'
if term = 0 & self = 0 & (jobs = 0 | jobs = 5) then do
  call out 'Everything passed.'
  exit 0
end
exit max(term, 10)

/* say a line, and write it to the log */
out: procedure
  parse arg line
  say line
  call writeln 'alllog', line
  return
