; SpIDE form
form shell "MShell" window 280 88 sizable frame=title,close,full,size,icon,right
toolbar bar 0 0 136 24 "=WINDOW.IMG ~New window\n=TAB.IMG ~New tab\n=SHELL.IMG ~New shell\n=CLOSE.IMG ~Close this tab\n-" click=on_bar
toolbar more 136 0 144 24 "=COPY.IMG ~Copy\n=PASTE.IMG ~Paste\n-\n=TITLE.IMG ~GDOS font\n=COLOURS.IMG ~This tab's colours\n=OPTIONS.IMG ~Environment" across=stretch click=on_more
canvas view 0 24 280 64 "" across=stretch down=stretch draw=on_view_draw click=on_view_click
