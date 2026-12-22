$! SYLOGIN.COM - run by VSH, the DCL shell, when it starts
$! (then SYS$LOGIN:LOGIN.COM, your own one, if there is one)
$!
$! Foreign commands: the Unix commands under short names.  Remove the
$! "!" to have them, or DEFINE DCL$PATH UNIX: to have them all.
$! LS   :== $UNIX:LS
$! GREP :== $UNIX:GREP
$! VI   :== $UNIX:VI
$!
$! A short form many VMS users had in their LOGIN.COM
$ HOME :== SET DEFAULT SYS$LOGIN
$ EXIT
