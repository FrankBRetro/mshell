| ---------------------------------------------------------------------
| sprthrd.S - threads of a program under SpriNT: see sprthrd.h
|
| SpriNT. Copyright (C) 2026 Francis C Bullen
| SPDX-License-Identifier: MIT
|
| For GCC (m68k-atari-mint), with ints of 32 bits; a short is a long on the
| stack.  Runs on the 68000.  d0-d1/a0-a1 are free as in any C function; TOS
| may change d2 and a2, too, so those are kept.
| ---------------------------------------------------------------------
	.text
	.globl	_spr_thread, _spr_thread_exit, _spr_thread_join, _spr_thread_self
	.globl	_spr_wait, _spr_wakeup, _thr_swap

_spr_thread:				| (entry, arg, stack, size, flags)
	movem.l	d2/a2,-(sp)
	lea	12+20(sp),a0
	move.l	-(a0),-(sp)
	move.l	-(a0),-(sp)
	move.l	-(a0),-(sp)
	move.l	-(a0),-(sp)
	move.l	-(a0),-(sp)
	move.w	#0x1f8,-(sp)
	trap	#1
	lea	22(sp),sp
	movem.l	(sp)+,d2/a2
	rts

_spr_thread_exit:			| (value)
	move.l	4(sp),-(sp)
	move.w	#0x1f9,-(sp)
	trap	#1
	addq.l	#6,sp
	rts

_spr_thread_join:			| (tid, value, ms)
	movem.l	d2/a2,-(sp)
	move.l	12+8(sp),-(sp)
	move.l	12+4+4(sp),-(sp)
	move.w	12+0+8+2(sp),-(sp)
	move.w	#0x1fa,-(sp)
	trap	#1
	lea	12(sp),sp
	movem.l	(sp)+,d2/a2
	rts

_spr_thread_self:
	movem.l	d2/a2,-(sp)
	move.w	#0x1fb,-(sp)
	trap	#1
	addq.l	#2,sp
	movem.l	(sp)+,d2/a2
	rts

_spr_wait:				| (addr, expected, ms)
	movem.l	d2/a2,-(sp)
	move.l	12+8(sp),-(sp)
	move.l	12+4+4(sp),-(sp)
	move.l	12+0+8(sp),-(sp)
	move.w	#0x1fc,-(sp)
	trap	#1
	lea	14(sp),sp
	movem.l	(sp)+,d2/a2
	rts

_spr_wakeup:				| (addr, n)
	movem.l	d2/a2,-(sp)
	move.l	12+4(sp),-(sp)
	move.l	12+0+4(sp),-(sp)
	move.w	#0x1fd,-(sp)
	trap	#1
	lea	10(sp),sp
	movem.l	(sp)+,d2/a2
	rts

| long thr_swap(volatile long *p, long n): what was there; n is there now.
| The 68000 has no such thing for a long.  TAS takes the highest bit, which the
| numbers do not use, as "somebody is changing this"; nobody is for long.
_thr_swap:
	move.l	4(sp),a0
1:	tas	(a0)
	bmi.s	2f
	move.l	(a0),d0
	and.l	#0x7fffffff,d0
	move.l	8(sp),(a0)
	rts
2:	move.l	a2,-(sp)
	move.l	d2,-(sp)
	move.w	#0xff,-(sp)		| Syield()
	trap	#1
	addq.l	#2,sp
	move.l	(sp)+,d2
	move.l	(sp)+,a2
	bra.s	_thr_swap

| short thr_aes(void *pb): the AES with this parameter block
	.globl	_thr_aes
_thr_aes:
	movem.l	d2/a2,-(sp)
	move.l	12(sp),d1
	move.w	#200,d0
	trap	#2
	movem.l	(sp)+,d2/a2
	rts
