; SpIDE form
form glass "See-through" dialog 344 152 done=on_glass_done
label who 16 14 312 16 ""
check theme 16 40 312 16 "As Window > Theme... says" click=on_glass_change hint="For the text of this tab, as for the rest of the window"
label lsolid 16 66 48 16 "Solid:"
slider solid 72 66 200 16 "10 100 5" change=on_glass_slide hint="Letters are always solid"
label number 284 66 48 16 ""
check blur 72 90 256 16 "Blurred below" click=on_glass_change
button ok 16 120 80 20 "OK" default click=on_glass_ok hint="Also for new tabs with this shell"
button every 132 120 80 20 "All tabs" click=on_glass_ok tag=1 hint="All windows, and new tabs with any shell"
button cancel 248 120 80 20 "Cancel" cancel
