; SpIDE form
form colours "MShell - colours" dialog 480 240 close=on_col_done
label lshell 16 12 96 16 "Shell:"
label shell 120 12 120 16 ""
label h0 160 32 16 16 "R"
label h1 280 32 16 16 "G"
label h2 400 32 16 16 "B"
label l0 16 52 100 16 "Background:"
slider s00 120 52 88 16 "0 15" change=on_col_slide tag=0
label v00 212 52 24 16 ""
slider s01 240 52 88 16 "0 15" change=on_col_slide tag=1
label v01 332 52 24 16 ""
slider s02 360 52 88 16 "0 15" change=on_col_slide tag=2
label v02 452 52 24 16 ""
label l1 16 76 100 16 "Text:"
slider s10 120 76 88 16 "0 15" change=on_col_slide tag=3
label v10 212 76 24 16 ""
slider s11 240 76 88 16 "0 15" change=on_col_slide tag=4
label v11 332 76 24 16 ""
slider s12 360 76 88 16 "0 15" change=on_col_slide tag=5
label v12 452 76 24 16 ""
label l2 16 100 100 16 "Cursor:"
slider s20 120 100 88 16 "0 15" change=on_col_slide tag=6
label v20 212 100 24 16 ""
slider s21 240 100 88 16 "0 15" change=on_col_slide tag=7
label v21 332 100 24 16 ""
slider s22 360 100 88 16 "0 15" change=on_col_slide tag=8
label v22 452 100 24 16 ""
button p0 14 136 84 16 "Standard" click=on_col_set tag=0
button p1 106 136 84 16 "WB 1.3" click=on_col_set tag=1
button p2 198 136 84 16 "WB 2.0" click=on_col_set tag=2
button p3 290 136 84 16 "VMS" click=on_col_set tag=3
button p4 382 136 84 16 "Amber" click=on_col_set tag=4
button p5 14 164 84 16 "Paper" click=on_col_set tag=5
button p6 106 164 84 16 "Solarized" click=on_col_set tag=6
button p7 198 164 84 16 "Midnight" click=on_col_set tag=7
button p8 290 164 84 16 "Phosphor" click=on_col_set tag=8
button p9 382 164 84 16 "Ocean" click=on_col_set tag=9
button ok 248 208 104 16 "OK" default click=on_col_ok
button cancel 364 208 104 16 "Cancel" cancel
