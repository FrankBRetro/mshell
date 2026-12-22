/* RUNTEST.REX - runs MSHELL's selftest in a tab of its own and reports
   the result; the tab closes afterwards.
     RX RUNTEST [shell]          (msh, ash, vsh, cpm, dos; default all)  */
parse arg what .
if what = '' then what = 'all'
options results
address 'MSHELL.1'
'NEWTAB SHELL msh'
if rc > 0 then do; say 'Could not open a tab: is MShell running?'; exit 10; end
tab = result
do until left(result, 6) = 'prompt'     /* wait for the shell's prompt */
  call delay 10
  'STATUS' tab
end
say 'Running selftest' what'...'
'RUN' tab '"selftest' what '>SELFTEST.OUT"'
status = rc
'RUN' tab '"grep tests: SELFTEST.OUT"'
'GETTEXT' tab 'LINES 2'
parse var result summary '0A'x .
say summary
if status > 0 then do
  'RUN' tab '"grep failed: SELFTEST.OUT"'
  'GETTEXT' tab 'LINES 2'
  parse var result failed '0A'x .
  say failed
end
'CLOSE' tab
exit status
