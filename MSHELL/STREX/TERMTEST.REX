/* TERMTEST.REX - unit tests for MultiShell (MSHELL.PRG) itself, through
   its STREX port MSHELL.1: tabs and windows, every shell, running
   commands, typing and line editing, the screen text, the folder, clear,
   inverse, waiting and time-outs, the look of tabs (system font sizes,
   GDOS fonts, the colour presets, custom colours, inverse with colours,
   each tab keeping its own in several windows), and the errors it
   should give.

     RX TERMTEST              (REXXD must be running; MultiShell is
                              started if it isn't, and quit again)
     RX TERMTEST SLOW         the same, slowly enough to watch the looks

   It works in tabs and a window of its own and closes them at the end,
   so the tabs you have open are left alone. Each test says ok or FAILED;
   the last line counts them, and RC is 10 when any failed.             */

options results

/* everything said also goes to TERMTEST.LOG next to MSHELL.PRG (the folder
   above this script), so the results can be read afterwards */
parse source . . . logme .
logdir = ''
logk = max(lastpos('\', logme), lastpos('/', logme))
if logk > 0 then do
  logdir = left(logme, logk - 1)
  logk = max(lastpos('\', logdir), lastpos('/', logdir))
  logdir = left(logdir, logk)
end
call open 'termlog', logdir'TERMTEST.LOG', 'W'
call writeln 'termlog', 'TERMTEST.LOG' date() time()
trace off                     /* failed commands are expected here: no trace lines */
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
tests = 0; failed = 0; mine = ''; wtabs = ''
parse upper arg opt .
pace = 0; if opt = 'SLOW' then pace = 40     /* fiftieths of a second */

call out 'MultiShell unit tests'
call out ''

/* --- the port and the version --------------------------------------- */
'VERSION'; r = result
call check rc = 0 & left(r, 7) = 'MShell ', 'VERSION gives "MShell x"', r
version = r
'TABS'; r = result
call check rc = 0, 'TABS answers'
before = count_tabs(r)

/* --- a tab of MSH ----------------------------------------------------- */
'NEWTAB SHELL msh'; r = result
call check rc = 0 & datatype(r, 'W'), 'NEWTAB SHELL msh gives a tab number', r
if \datatype(r, 'W') then call give_up 'no tab to work in'
t = r; mine = mine t
call check at_prompt(t), 'the new tab reaches its prompt'
'TABS'; r = result
call check count_tabs(r) = before + 1, 'TABS lists one more tab', r
call check shell_of(r, t) = 'MSH', 'TABS shows the tab as MSH', r
'SELECT' t
call check rc = 0, 'SELECT the new tab'
'STATUS' t; r = result
call check rc = 0 & left(r, 6) = 'prompt', 'STATUS says "prompt n" at the prompt', r

/* --- running commands ------------------------------------------------ */
'RUN' t '"echo TT_HELLO"'
call check rc = 0, 'RUN echo: RC 0', rc
'GETTEXT' t 'LINES 3'; r = result
call check has_line(r, 'TT_HELLO'), 'GETTEXT shows the output line', r
'RUN' t 'false'
call check rc = 1, 'RUN false: RC 1 (its exit status)', rc
'STATUS' t; r = result
call check r = 'prompt 1', 'STATUS gives the last exit status', r
'RUN' t 'true'
call check rc = 0, 'RUN true: RC 0', rc
'GETCWD' t; r = result
call check rc = 0 & r <> '', 'GETCWD gives the folder', r
was = r
'RUN' t '"cd .."'
'GETCWD' t; r = result
call check r <> was & abbrev(was, r), 'cd .. : GETCWD follows it', r

/* --- typing and line editing ------------------------------------------ */
'SEND' t 'echo TT_ABZ'
call check rc = 0, 'SEND types text'
'SENDKEY' t 'BACKSPACE'
call check rc = 0, 'SENDKEY BACKSPACE'
'SENDKEY' t 'LEFT'
call check rc = 0, 'SENDKEY LEFT'
'SENDKEY' t 'RIGHT'
call check rc = 0, 'SENDKEY RIGHT'
'SEND' t 'C'                  /* the line is now "echo TT_ABC" */
'SENDKEY' t 'RETURN'
call check rc = 0, 'SENDKEY RETURN'
call check wait_line(t, 'TT_ABC'), 'the edited line ran: Backspace took a letter out'
call at_prompt t
'SEND' t 'echo TT_NEVER'
'SENDKEY' t '^C'
call check rc = 0, 'SENDKEY ^C'
call check at_prompt(t), 'after ^C the shell is at its prompt'
call delay 25
'GETTEXT' t 'LINES 5'; r = result
call check \has_line(r, 'TT_NEVER'), '^C threw the typed line away', r
'SENDKEY' t 'NOSUCHKEY'
call check rc = 10, 'SENDKEY of an unknown key: RC 10', rc

/* --- waiting --------------------------------------------------------- */
'WAITFOR' t '"TT_NOT_COMING" TIMEOUT 2'
call check rc = 5, 'WAITFOR times out with RC 5', rc
'RUN' t '"echo TT_TIMED" TIMEOUT 20'
call check rc = 0, 'RUN with TIMEOUT', rc

/* --- the screen: clear and inverse ----------------------------------- */
'RUN' t '"echo TT_BEFORE_CLEAR"'
'CLEAR' t
call check rc = 0, 'CLEAR'
call delay 25
'GETTEXT' t; r = result
call check pos('TT_BEFORE_CLEAR', r) = 0, 'CLEAR empties the screen', r
'INVERSE' t 'ON'
call check rc = 0, 'INVERSE ON'
'INVERSE' t 'TOGGLE'
call check rc = 0, 'INVERSE TOGGLE'
'INVERSE' t 'OFF'
call check rc = 0, 'INVERSE OFF'
'INVERSE' t 'SIDEWAYS'
call check rc = 10, 'INVERSE with a wrong word: RC 10', rc

/* --- a window, and every shell in it ---------------------------------- */
'NEWWINDOW SHELL msh POS 40 60 480 200'; r = result
call check rc = 0 & datatype(r, 'W'), 'NEWWINDOW gives a tab number', r
if datatype(r, 'W') then do
  w1 = r; mine = mine w1; wtabs = w1
  call check at_prompt(w1), 'the new window reaches its prompt'
  'TABS'; r = result
  win = window_of(r, w1)
  call check win <> '' & win <> window_of(r, t), 'it is in a window of its own', r
  do s = 1 to 4
    sh = word('ash vsh cpm dos', s)
    'NEWTAB WINDOW' win 'SHELL' sh; r = result
    call check rc = 0 & datatype(r, 'W'), 'NEWTAB WINDOW n SHELL' sh, r
    if \datatype(r, 'W') then iterate
    n = r; mine = mine n; wtabs = wtabs n
    call check at_prompt(n), sh 'reaches its prompt'
    'TABS'; r = result
    call check window_of(r, n) = win & shell_of(r, n) = translate(sh), sh 'is in that window', r
  end
end

/* --- the look: system font sizes and GDOS fonts ----------------------- */
/* every tab of the window gets each system font size, and draws in it */
if wtabs = '' then wtabs = t
do i = 1 to words(wtabs)
  n = word(wtabs, i)
  'SELECT' n
  do f = 1 to 3
    fn = word('SYSTEM SYS8 6X8', f)
    'FONT' n fn; r = result
    call check rc = 0 & word(r, 1) = fn & datatype(word(r, 2), 'W') & datatype(word(r, 3), 'W'),,
      'FONT' fn 'in tab' n '('shell_of_tab(n)')', r
    call show_text n, 'TT_FONT_'fn
    cell.fn = subword(r, 2, 2)
  end
end
call check cell.6X8 = '6 8', 'FONT 6X8: 6 x 8 cells', cell.6X8
call check word(cell.SYS8, 1) = 8, 'FONT SYS8: 8 pixels wide', cell.SYS8
call check word(cell.SYSTEM, 2) >= word(cell.SYS8, 2), 'FONT SYSTEM: as tall as SYS8 or taller',,
  cell.SYSTEM '/' cell.SYS8
'FONT' t; r = result
call check rc = 0 & words(r) >= 3, 'FONT with no font gives the tab''s', r

/* each tab keeps its own font, also one that isn't in front */
if words(wtabs) >= 3 then do
  a = word(wtabs, 1); b = word(wtabs, 2); c = word(wtabs, 3)
  'SELECT' a
  'FONT' a '6X8'
  'FONT' b 'SYSTEM'
  'FONT' c 'SYS8'               /* b and c aren't in front */
  'FONT' a; r = result
  call check word(r, 1) = '6X8', 'a tab keeps its font when others change', r
  'SELECT' c
  call show_text c, 'TT_HIDDEN_FONT'
  'FONT' c; r = result
  call check word(r, 1) = 'SYS8', 'a font set while the tab was behind shows when it comes forward', r
  'FONT' b; r = result
  call check word(r, 1) = 'SYSTEM', 'and the tab between keeps its own', r
end
'FONT' t 'SYS8'
'FONT' word(wtabs, 1) '6X8'
'FONT' t; r = result
call check word(r, 1) = 'SYS8', 'tabs in two windows keep their own fonts', r

/* GDOS fonts at a range of sizes, when there are any */
'FONTS'; r = result
call check rc = 0, 'FONTS answers', r
gd = 0
do while r <> '' & gd < 3
  parse var r fid fname ';' r
  if fid = 1 then iterate              /* the system font: not a GDOS one */
  gd = gd + 1
  last = 0
  do z = 1 to 5
    pt = word('8 9 10 14 18', z)
    'FONT' t 'GDOS' fid pt; g = result
    call check rc = 0 & word(g, 1) = 'GDOS' & word(g, 4) = fid,,
      'FONT GDOS' fid '('strip(fname)')' pt'pt', g
    call show_text t, 'TT_GDOS_'fid'_'pt
    if datatype(word(g, 3), 'W') then do
      call check word(g, 3) >= last, '  'pt'pt is no smaller than the size before', g
      last = word(g, 3)
    end
  end
end
if gd = 0 then call out '  (no GDOS fonts: the GDOS font tests are skipped)'
'FONT' t 'GDOS 9999 10'
call check rc = 10, 'FONT GDOS of a font that isn''t there: RC 10', rc
'FONT' t 'WINGDINGS'
call check rc = 10, 'FONT with an unknown font: RC 10', rc
'FONT' t 'SYSTEM'

/* --- the look: colour presets and custom colours ---------------------- */
'PRESETS'; r = result
call check rc = 0 & wordpos('OCEAN', r) > 0 & wordpos('STANDARD', r) > 0, 'PRESETS lists the sets', r
presets = r
havecol = 0
'PRESET' t 'OCEAN'
if rc = 10 then do
  call out '  (fewer than 4 colours on this screen: the colour tests are skipped)'
  'COLOURS' t 'ON'
  call check rc = 10, 'COLOURS ON without a palette: RC 10', rc
end
else do
  havecol = 1
  /* the colour dialog's sets: background, text, -, cursor */
  pal.WB13 = '05A FFF 002 F80';     pal.WB20 = 'AAA 000 FFF 68B'
  pal.VMS = '000 0C0 060 0F0';      pal.AMBER = '100 FB0 000 FE8'
  pal.PAPER = 'FED 333 998 28C';    pal.SOLAR = '033 999 466 B80'
  pal.MIDNIGHT = '223 CDE 779 EBE'; pal.PHOSPHOR = '021 3F6 283 AFA'
  pal.OCEAN = '124 DDE 789 7DC'
  /* every set, round the tabs of the window and the first tab */
  all = t wtabs
  do i = 1 to words(presets)
    ps = word(presets, i)
    n = word(all, 1 + (i - 1) // words(all))
    'SELECT' n
    'PRESET' n ps; r = result
    if ps = 'STANDARD' then
      call check rc = 0 & word(r, 1) = 'ON', 'PRESET STANDARD (the shell''s own) in tab' n, r
    else call check rc = 0 & r = 'ON' pal.ps, 'PRESET' ps 'in tab' n '('shell_of_tab(n)')', r
    call show_text n, 'TT_PRESET_'ps
  end

  /* custom colours, in hex, with or without $, any case */
  cust = '000 FFF 888 F00;$F00 $0F0 $00F $FF0;fed 333 998 28c;0 F 5 A;777 111 444 FFF'
  want = '000 FFF 888 F00;F00 0F0 00F FF0;FED 333 998 28C;000 00F 005 00A;777 111 444 FFF'
  k = 0
  do while cust <> ''
    parse var cust c1 ';' cust
    parse var want w1c ';' want
    k = k + 1
    n = word(all, 1 + k // words(all))
    'SELECT' n
    'COLOURS' n c1; r = result
    call check rc = 0 & r = 'ON' w1c, 'COLOURS' c1 'in tab' n, r
    call show_text n, 'TT_CUSTOM_'k
  end
  'COLORS' t '357 BDF 9AC 0F8'; r = result
  call check rc = 0 & r = 'ON 357 BDF 9AC 0F8', 'COLORS (US spelling) as COLOURS', r

  /* each tab keeps its own colours: in front, behind, and in two windows */
  if words(wtabs) >= 2 then do
    a = word(wtabs, 1); b = word(wtabs, 2)
    'SELECT' a
    'PRESET' a 'OCEAN'
    'PRESET' b 'AMBER'          /* b is behind a */
    'PRESET' t 'PAPER'          /* t is in the first window */
    'COLOURS' a; r = result
    call check r = 'ON' pal.OCEAN, 'a tab keeps its colours when a tab behind it changes', r
    'SELECT' b
    call show_text b, 'TT_BEHIND'
    'COLOURS' b; r = result
    call check r = 'ON' pal.AMBER, 'colours set while the tab was behind show when it comes forward', r
    'SELECT' a
    'COLOURS' a; r = result
    call check r = 'ON' pal.OCEAN, 'and back: the first tab''s colours again', r
    'COLOURS' t; r = result
    call check r = 'ON' pal.PAPER, 'the other window keeps its own colours', r
  end

  /* colours with inverse, and with the fonts */
  'INVERSE' t 'ON'
  call show_text t, 'TT_INVERSE_PAPER'
  'COLOURS' t; r = result
  call check r = 'ON' pal.PAPER, 'INVERSE leaves the colours alone', r
  do f = 1 to 3
    fn = word('6X8 SYS8 SYSTEM', f)
    'FONT' t fn
    call show_text t, 'TT_PAPER_'fn
  end
  'INVERSE' t 'OFF'

  /* off and on again: the tab's colours come back */
  'COLOURS' t 'OFF'; r = result
  call check rc = 0 & r = 'OFF', 'COLOURS OFF: the desktop''s colours', r
  call show_text t, 'TT_OFF'
  'COLOURS' t 'ON'; r = result
  call check rc = 0 & r = 'ON' pal.PAPER, 'COLOURS ON: the tab''s own colours back', r
  call show_text t, 'TT_ON'

  /* mistakes */
  'COLOURS' t 'GGG 000 000 000'
  call check rc = 10, 'COLOURS with a colour that isn''t hex: RC 10', rc
  'COLOURS' t '000 FFF'
  call check rc = 10, 'COLOURS with too few colours: RC 10', rc
  'COLOURS' t '000 FFF 888 F00 111'
  call check rc = 10, 'COLOURS with too many colours: RC 10', rc
  'COLOURS' t '1000 FFF 888 F00'
  call check rc = 10, 'COLOURS with a colour over FFF: RC 10', rc
  'PRESET' t 'TARTAN'
  call check rc = 10, 'PRESET of a set that isn''t there: RC 10', rc
  'COLOURS' t; r = result
  call check r = 'ON' pal.PAPER, 'the mistakes left the colours alone', r
end

/* --- a second window, every shell, each in its own look --------------- */
'NEWWINDOW SHELL dos POS 120 140 420 180'; r = result
call check rc = 0 & datatype(r, 'W'), 'a second NEWWINDOW (dos)', r
if datatype(r, 'W') then do
  w2 = r; mine = mine w2
  call at_prompt w2
  'TABS'; r = result
  win2 = window_of(r, w2)
  call check win2 <> '' & win2 <> win & win2 <> window_of(r, t), 'it is a third window', r
  looks = 'OCEAN 6X8;AMBER SYS8;VMS SYSTEM;MIDNIGHT 6X8;PHOSPHOR SYS8'
  do s = 1 to 4
    sh = word('msh ash vsh cpm', s)
    'NEWTAB WINDOW' win2 'SHELL' sh; r = result
    if \datatype(r, 'W') then iterate
    n = r; mine = mine n
    call at_prompt n
    parse var looks lp lf ';' looks
    'FONT' n lf
    if havecol then 'PRESET' n lp
    call show_text n, 'TT_'translate(sh)'_'lp'_'lf
    'FONT' n; r = result
    call check word(r, 1) = lf, sh 'in the third window draws in' lf, r
  end
  'TABS'; r = result
  call check count_tabs(r) >= before + 11, 'TABS lists all the new tabs', count_tabs(r)
end

/* --- ASH: the AmigaDOS console's pause --------------------------------- */
/* typing while a command runs holds its output back; Backspace or Ctrl-X
 * lets it go on, Return too (the line runs next); Ctrl-C breaks, Ctrl-D
 * stops the script after its command */
'NEWTAB SHELL ash'; r = result
call check rc = 0 & datatype(r, 'W'), 'NEWTAB SHELL ash for the pause', r
if datatype(r, 'W') then do
  a = r; mine = mine a
  call at_prompt a
  'RUN' a 'Echo >T:ttp1 "Wait 3"'
  'RUN' a 'Echo >>T:ttp1 "Echo TT_HELD_OUT"'
  'RUN' a 'Echo >T:ttp2 "Wait 3"'
  'RUN' a 'Echo >>T:ttp2 "Echo TT_D_NOT"'
  'RUN' a 'Echo >T:ttp3 "Execute T:ttp2"'
  'RUN' a 'Echo >>T:ttp3 "Echo TT_D_OUTER"'
  'CLEAR' a

  call start_script a, 'T:ttp1'
  'SEND' a 'x'
  call delay 200                       /* the script ends meanwhile */
  'GETTEXT' a 'LINES 6'; r = result
  call check \has_line(r, 'TT_HELD_OUT'), 'ASH: a key holds the output back', r
  'STATUS' a; r = result
  call check r = 'busy', 'ASH: the prompt waits too', r
  'SENDKEY' a 'BACKSPACE'
  call check wait_line(a, 'TT_HELD_OUT'), 'ASH: Backspace lets the output go on'
  call check at_prompt(a), 'ASH: and the prompt comes back'

  'CLEAR' a
  call start_script a, 'T:ttp1'
  'SEND' a 'abc'
  call delay 100
  'SENDKEY' a '^X'
  call check wait_line(a, 'TT_HELD_OUT'), 'ASH: Ctrl-X lets it go on'
  call at_prompt a
  'GETTEXT' a 'LINES 6'; r = result
  call check pos('abc', r) = 0, 'ASH: Ctrl-X threw the typed line away', r

  'CLEAR' a
  call start_script a, 'T:ttp1'
  'SEND' a 'Echo TT_TYPED_AHEAD'
  'SENDKEY' a 'RETURN'
  call check wait_line(a, 'TT_HELD_OUT'), 'ASH: Return lets it go on'
  call check wait_line(a, 'TT_TYPED_AHEAD'), 'ASH: and the typed line runs next'

  call at_prompt a
  'CLEAR' a
  call start_script a, 'T:ttp1'
  'SEND' a 'x'
  'SENDKEY' a '^C'
  call check at_prompt(a), 'ASH: Ctrl-C while held: back at the prompt'
  'GETTEXT' a 'LINES 6'; r = result
  call check has_line(r, '***Break') & \has_line(r, 'TT_HELD_OUT'), 'ASH: Ctrl-C broke the script', r

  'CLEAR' a
  call start_script a, 'T:ttp3'
  'SENDKEY' a '^D'
  call check wait_line(a, 'TT_D_OUTER'), 'ASH: Ctrl-D: the outer script goes on'
  call at_prompt a
  'GETTEXT' a 'LINES 6'; r = result
  call check \has_line(r, 'TT_D_NOT'), 'ASH: Ctrl-D stopped the inner script after its command', r

  'RUN' a 'Delete T:ttp1 T:ttp2 T:ttp3 QUIET'

  /* NewShell opens a window, as on the Amiga; NewShell TAB a tab */
  'TABS'; was = result
  'RUN' a 'NewShell "CON:40/40/420/160/TT Window"'
  call delay 50
  'TABS'; r = result
  n = new_tab(was, r)
  call check n <> '' & window_of(r, n) <> window_of(r, a) & shell_of(r, n) = 'ASH',,
    'ASH: NewShell opens an ASH in a window of its own', r
  if n <> '' then do; mine = mine n; call at_prompt n; end
  'TABS'; was = result
  'RUN' a 'NewShell TAB'
  call delay 50
  'TABS'; r = result
  n = new_tab(was, r)
  call check n <> '' & window_of(r, n) = window_of(r, a), 'ASH: NewShell TAB opens a tab in its window', r
  if n <> '' then do; mine = mine n; call at_prompt n; end
end

/* --- a shell that ends ------------------------------------------------ */
'NEWTAB SHELL msh'; r = result
if datatype(r, 'W') then do
  e = r; mine = mine e
  call at_prompt e
  'RUN' e 'exit'
  call check rc = 10, 'RUN exit: RC 10 when the shell ends', rc
  'STATUS' e; r = result
  call check (rc = 0 & r = 'ended') | rc = 10, 'STATUS: "ended" (or the tab has gone)', r
  'SEND' e 'x'
  call check rc = 10, 'SEND to an ended shell: RC 10', rc
end

/* --- errors ------------------------------------------------------------ */
'SELECT 999'
call check rc = 10, 'SELECT of a tab that isn''t there: RC 10', rc
'STATUS 999'
call check rc = 10, 'STATUS of a tab that isn''t there: RC 10', rc
'NEWTAB SHELL nosuchshell'
call check rc = 10, 'NEWTAB with an unknown shell: RC 10', rc
'NOSUCHCOMMAND' t
call check rc = 20, 'an unknown command: RC 20', rc

/* --- tidying up ------------------------------------------------------- */
do i = words(mine) to 1 by -1
  'CLOSE' word(mine, i)
end
call delay 25
'TABS'; r = result
call check count_tabs(r) = before, 'CLOSE: the tabs are as they were', r

call out ''
call out version':' tests 'tests,' failed 'failed'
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

/* a moment to see what changed, with SLOW */
look_pause: procedure expose pace
  if pace > 0 then call delay pace
  return 0

/* RUN a line in a tab, to draw text in its look */
show_text: procedure expose pace
  parse arg tab, text
  sh = shell_of_tab(tab)
  if sh = 'VSH' then 'RUN' tab 'WRITE SYS$OUTPUT "'text'"'   /* DCL has no echo */
  else if sh = 'CPM' then 'RUN' tab text                   /* nor CP/M: it shows "TEXT?" */
  else 'RUN' tab '"echo' text'"'
  call look_pause
  return rc

/* the shell of a tab, from TABS */
shell_of_tab: procedure
  parse arg tab
  'TABS'
  return shell_of(result, tab)

/* ASH: start a script and give it a moment to get going */
start_script: procedure
  parse arg tab, script
  'SEND' tab 'Execute' script
  'SENDKEY' tab 'RETURN'
  call delay 25
  return 0

/* the first tab in the TABS list now that wasn't in was */
new_tab: procedure
  parse arg was, now
  old = ''
  do while was <> ''
    parse var was entry ';' was
    old = old word(entry, 1)
  end
  do while now <> ''
    parse var now entry ';' now
    if wordpos(word(entry, 1), old) = 0 then return word(entry, 1)
  end
  return ''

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

/* an output line on the screen, within 10 seconds */
wait_line: procedure
  parse arg tab, line
  do 40
    'GETTEXT' tab 'LINES 6'
    if rc = 0 then if has_line(result, line) then return 1
    call delay 12
  end
  return 0

/* how many tabs TABS listed ("tab window shell folder;...") */
count_tabs: procedure
  parse arg list
  if list = '' then return 0
  n = 1
  do while pos(';', list) > 0
    parse var list . ';' list
    n = n + 1
  end
  return n

/* the window and the shell of a tab, from TABS */
window_of: procedure
  parse arg list, tab
  do while list <> ''
    parse var list entry ';' list
    if word(entry, 1) = tab then return word(entry, 2)
  end
  return ''
shell_of: procedure
  parse arg list, tab
  do while list <> ''
    parse var list entry ';' list
    if word(entry, 1) = tab then return word(entry, 3)
  end
  return ''

/* is line a line of its own in text (not just part of the typed command)? */
has_line: procedure
  parse arg text, line
  text = '0a'x || text || '0a'x
  return pos('0a'x || line || '0a'x, text) > 0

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
  call writeln 'termlog', line
  return
