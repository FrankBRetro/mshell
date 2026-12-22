/* WORKSPC.REX - opens a workspace in MShell: a DOS tab and an MSH tab in
   one folder, and a VSH window beside them.
     RX WORKSPC C:\PROJECTS\GAME          (default: MShell's start folder) */
parse arg dir
if dir = '' then where = ''; else where = 'DIR' dir
options results
address 'MSHELL.1'
'NEWWINDOW SHELL dos' where
if rc > 0 then do; say 'Could not open a window: is MShell running?'; exit 10; end
dostab = result
'NEWTAB SHELL msh' where
mshtab = result
'NEWWINDOW SHELL vsh' where 'POS 40 60'
'SELECT' dostab
say 'Workspace: DOS tab' dostab', MSH tab' mshtab'.'
