/* IDLESTAT.REX - MultiShell's own times while you use it: resets its
   STATS, waits (10 seconds, or the number given), then shows how long a
   pass over the tabs and a redraw took in that time.  Run it, then
   leave MultiShell idle or click about in it until it reports.

     RX STREX\IDLESTAT [seconds]                                        */
options results
parse arg secs .
if \datatype(secs, 'W') then secs = 10
address 'MSHELL.1'
'STATS RESET'
if rc > 0 then do; say 'MultiShell is not running (or has no STATS)'; exit 10; end
say 'Measuring for' secs 'seconds...'
call delay secs * 50
'STATS'
parse var result . sel . rdr . rdmax . rdn . pas . pasmax . pasn . bytes . rwait . rbar . rrects . rrows .
say 'passes over the tabs:' pasn', each' pas 'ms on average (slowest' pasmax 'ms)'
say 'redraws:' rdn', each' rdr 'ms on average (slowest' rdmax 'ms);',
    'waiting for the screen' rwait 'ms, tab bar' rbar 'ms,' rrects 'pieces,' rrows 'rows'
say 'output read:' bytes 'bytes'
busy = pasn * pas + rdn * rdr
say 'MultiShell was busy (not waiting for events) about' format(busy * 100 / (secs * 1000), , 0)'% of the time'
exit 0
