/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/* suspend.h - Ctrl-Z in the programs that have the whole screen (vi, less, top): the
 * terminal has to be as the shell needs it before they stop, and the screen has to be
 * drawn again when fg brings them back */
#ifndef SUSPEND_H
#define SUSPEND_H

#include <signal.h>
#ifdef __MINT__
#include <mintbind.h>
#include <sys/ioctl.h>
#endif

/* a shell without job control starts its programs with this signal ignored: stopped,
 * nobody could bring them back */
static int can_suspend(void)
{
	static int can = -1;

	if (can < 0)
	{
		void (*was)(int) = signal(SIGTSTP, SIG_IGN);

		can = was != SIG_ERR && was != SIG_IGN;
		if (can) signal(SIGTSTP, was);
	}
	return can;
}

/* on: ^Z is not a signal any more but a key, for a program that stops by itself.  Not with
 * tcsetattr(): MiNTLib does not hand it on to the kernel */
static __attribute__((unused)) void stop_key(int tty, int on)
{
#ifdef __MINT__
	static struct ltchars was;
	static int off;
	struct ltchars t;

	if (on && !off && Fcntl(tty, (long)&was, TIOCGLTC) >= 0)
	{
		t = was;
		t.t_suspc = t.t_dsuspc = 0;
		off = Fcntl(tty, (long)&t, TIOCSLTC) >= 0;
	}
	else if (!on && off)
	{
		Fcntl(tty, (long)&was, TIOCSLTC);
		off = 0;
	}
#else
	(void)tty;
	(void)on;
#endif
}

/* stop, with all of the job (man waits for less); back when somebody goes on with us */
static void stop_here(void)
{
	fflush(stdout);
	kill(0, SIGSTOP);
}

#endif
