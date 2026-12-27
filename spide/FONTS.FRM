; SpIDE form
form fonts "MShell - console font (GDOS)" dialog 360 256
label lfont 16 12 80 16 "Font:"
list name 16 32 328 112 "" change=on_font_name
label lsize 16 156 64 16 "Size:"
button less 88 156 24 16 "-" click=on_font_size tag=-1
label size 120 156 56 16 "" 
button more 184 156 24 16 "+" click=on_font_size tag=1
label kind 16 180 328 16 ""
label note 16 200 328 16 "Fixed-width fonts suit a console best."
button ok 128 228 104 16 "OK" default click=on_font_ok
button cancel 240 228 104 16 "Cancel" cancel
