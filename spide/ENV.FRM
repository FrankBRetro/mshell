; SpIDE form
form setup "MShell - shell environment" dialog 576 312
label lshell 16 16 72 16 "Shell:"
radio s0 96 16 72 16 "MSH" click=on_env_shell tag=0
radio s1 176 16 72 16 "ASH" click=on_env_shell tag=1
radio s2 256 16 72 16 "VSH" click=on_env_shell tag=2
radio s3 336 16 72 16 "CP/M" click=on_env_shell tag=3
radio s4 416 16 72 16 "DOS" click=on_env_shell tag=4
radio s5 496 16 72 16 "Own" click=on_env_shell tag=5
label l0 16 48 88 16 "PATH:"
edit e0 112 48 448 16 "" max=64
label l1 16 72 88 16 "HOME:"
edit e1 112 72 448 16 "" max=64
label l2 16 96 88 16 "MANPATH:"
edit e2 112 96 448 16 "" max=64
label l3 16 120 88 16 "PAGER:"
edit e3 112 120 448 16 "" max=64
label l4 16 144 88 16 "Own shell:"
edit e4 112 144 448 16 "" max=64
label l5 16 168 88 16 "Start in:"
edit e5 112 168 448 16 "" max=64
label l6 16 192 88 16 "Extra:"
edit e6 112 192 448 16 "" max=64
label lfont 16 220 88 16 "Font:"
combo font 112 220 176 16 "System\n8x8\n6x8"
check unix 16 244 544 16 "Unix commands (ls, grep ...) in ASH, VSH, CP/M, DOS"
label note 16 264 544 16 ""
button ok 224 288 104 16 "OK" default click=on_env_ok tag=1
button save 340 288 104 16 "Save" click=on_env_ok tag=2
button cancel 456 288 104 16 "Cancel" cancel
