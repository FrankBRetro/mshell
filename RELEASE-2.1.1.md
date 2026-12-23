# MShell 2.1.1

- MagiC: MultiShell starts MCPU.PRG itself when it isn't installed yet,
  so ps and top show CPU times (TIME, %CPU and an [idle] line) without
  MCPU having to be in the AUTO folder. The new `-q` switch keeps MCPU's
  messages off the GEM screen; MCPU in AUTO still works as before.
