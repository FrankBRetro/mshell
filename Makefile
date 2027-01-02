# MSH tools - Copyright (c) 2026 Francis C Bullen
# Released under the MIT License; see the file LICENSE.
# SPDX-License-Identifier: MIT
#
# MSH tools for MultiTOS / MiNT
#
#   make                    build everything straight into MSHELL/
#   make OUT=/path/MSHELL   ... somewhere else, e.g. a Hatari GEMDOS drive
#   make host               build the shell and commands natively (for
#                           testing on Linux/macOS; MSHELL needs GEM)
#   make clean
#
# The install tree uses TOS 8.3 upper-case names throughout and is meant
# to be copied to the Atari as C:\APPS\MSHELL (MSHELL.INF assumes that path):
#
#   $(OUT)/MSHELL.PRG    MultiShell: the GEM console (MShell) with its tabs and windows
#   $(OUT)/MSHELL*.RSC   its menus and dialogs (English; DE, FR, IT, ES)
#   $(OUT)/MCPU.PRG      CPU time accounting under MagiC (AUTO folder or start it)
#   $(OUT)/MSHELL.INF    settings: PATH=C:\APPS\MSHELL\BIN, MANPATH=C:\APPS\MSHELL\MAN
#   $(OUT)/MSH.TTP       bash-like shell
#   $(OUT)/MSH.RC        start-up file of MSH
#   $(OUT)/ASH.TTP       MeagREDOS shell
#   $(OUT)/C/*.TTP       its file and disk commands (SYS:C), programs of their own
#   $(OUT)/S/SHELL-ST    Shell-Startup of ASH
#   $(OUT)/ENV/          global variables of ASH
#   $(OUT)/VSH.TTP       DCL (VMS) shell
#   $(OUT)/SYSEXE/*.TTP  its file verbs and HELP (SYS$SYSTEM), programs of their own
#   $(OUT)/SYLOGIN.COM   start-up procedure of VSH
#   $(OUT)/CPM.TTP       CP/M-style shell
#   $(OUT)/CPM/CMD/*.TTP its utilities (PIP, STAT, DUMP, SHOW, HELP), programs of their own
#   $(OUT)/DOS.TTP       DOS-style shell
#   $(OUT)/DOS/*.TTP     its utilities (DIR, COPY, XCOPY, FIND ...), programs of their own
#   $(OUT)/AUTOEXEC.BAT  its start-up batch file (made only if missing)
#   $(OUT)/RAMFS.PRG     RAM disk for RAM: (ASH starts it: U:\RAM)
#   $(OUT)/RAMFS.XFS     the same, for MiNT's boot folder (it becomes R:)
#   $(OUT)/CPM/A/        its drive A: (PROFILE.SUB, made only if missing), CPM/B/ drive B:
#   $(OUT)/BIN/*.TTP     the commands
#   $(OUT)/MAN/MAN1/*.1  manual pages
#   $(OUT)/MAN/MANA/*.A  manual pages of the MeagREDOS commands (8.3 names)
#   $(OUT)/DOC/*.TXT     the manuals: one per shell, the Unix commands, STREX
#   $(OUT)/STREX/*.REX   example STREX scripts for MShell's port, MSHELL.1
#
# Needs: m68k-atari-mint-gcc, MiNTLib and GEMlib (GNU make); libcmini for
# the shells' command programs (see LIBCMINI below; else MiNTLib).

CC      = m68k-atari-mint-gcc
CFLAGS  = -Os -fomit-frame-pointer -Wall          # -Os: smaller programs, less memory and quicker to load
LDFLAGS = -s
GEMLIB  = -lgem

# make HOST=1 OUT=build/host/MSHELL: for SpriNT inside another system (SpriNTtoMac, SpriNTtoDOS).  The shells and
# commands show what only its kernel tells: memory of 64-bit programs, processors, input and output, open files;
# the text about it is DOC/HOST/HOST.TXT.  Without it all is as an Atari needs it, and none of that is in there
ifeq ($(HOST),1)
CFLAGS += -DHOST_KERNEL
endif

OUT     = MSHELL
BIN     = $(OUT)/BIN
MAN     = $(OUT)/MAN/MAN1
MANA    = $(OUT)/MAN/MANA
C       = src/cmds
MEAGRE  = $(wildcard src/shell/meagre/*.c)
VMS     = $(wildcard src/shell/vms/*.c)
CPM     = $(wildcard src/shell/cpm/*.c)
DOS     = $(wildcard src/shell/dos/*.c)

# commands made from one source file
SIMPLE  = cp rm mv ls cat echo pwd mkdir chmod du df grep xargs cd man less \
          find sort uniq wc cut tail time sleep vi inverse tutorial selftest date \
          head touch tee rmdir tr nice snice uname cmp diff hexdump basename seq sed
# commands that use the compression library
ZTOOLS  = gzip tar zip
# commands that read the process table
PTOOLS  = ps pstree top uptime killall renice srenice free lsof
# second names for the same program
ALIASES = gunzip:gzip zcat:gzip unzip:zip w:uptime dirname:basename close:open

uc      = $(shell echo '$(1)' | tr a-z A-Z)
# upper case, name part cut to 8 characters (TOS 8.3)
uc8     = $(shell echo '$(1)' | cut -c1-8 | tr a-z A-Z)

# --- the shells' commands kept as programs of their own ------------------
# ASH keeps its file commands (CMDX in src/shell/meagre/cmdtab.h) as
# programs in SYS:C, as the Amiga does in C:, so the shell itself stays
# small.  They are built with libcmini, a small C library (as TaskMan is),
# when it is in LIBCMINI - by default ../libcmini, beside this folder -
# and with MiNTLib otherwise:
#   make LIBCMINI=/opt/libcmini     libcmini somewhere else
#   make LIBCMINI=                  MiNTLib
LIBCMINI ?= $(abspath ../libcmini)
ifneq ($(LIBCMINI),)
ifeq ($(wildcard $(LIBCMINI)/lib/crt0.o $(LIBCMINI)/lib/libcmini.a),)
$(warning libcmini not found in $(LIBCMINI): the C commands are built with MiNTLib)
override LIBCMINI :=
endif
endif
ifneq ($(LIBCMINI),)
XCFLAGS  = -DLIBCMINI -I$(LIBCMINI)/include
XLDFLAGS = -nostdlib $(LIBCMINI)/lib/crt0.o -L$(LIBCMINI)/lib
XLIBS    = -lgem -lcmini -lgcc -lcmini
else
XCFLAGS  =
XLDFLAGS =
XLIBS    = -lgem
endif
XFLAGS   = $(CFLAGS) -Wno-unused-function $(XCFLAGS)

# The shells themselves (MSH, ASH, VSH, CPM, DOS) and their command
# programs are built with libcmini too, with src/compat/ standing in for
# the parts of MiNTLib it lacks (processes, signals, terminals, folders:
# a small library made from the GEMDOS and MiNT calls).  The shells come
# out about half the size, and that is in memory for every shell window.
#   make SHELL_MINTLIB=1            the shells with MiNTLib
AR       = m68k-atari-mint-ar
CBUILD   = .build
ifneq ($(LIBCMINI),)
COMPAT_H   = $(wildcard src/compat/*.h src/compat/sys/*.h)
COMPAT_OBJ = $(patsubst src/compat/%.c,$(CBUILD)/compat/%.o,$(wildcard src/compat/*.c))
COMPAT     = $(CBUILD)/libcompat.a
ECFLAGS    = $(CFLAGS) -Wno-unused-function -DLIBCMINI -Isrc/compat -I$(LIBCMINI)/include
EFLAGS     = $(ECFLAGS)
ELIBS      = $(COMPAT) $(XLIBS)
ifeq ($(SHELL_MINTLIB),)
SCFLAGS  = $(CFLAGS) -DLIBCMINI -Isrc/compat -I$(LIBCMINI)/include
SLDFLAGS = $(LDFLAGS) $(XLDFLAGS)
SLIBS    = $(COMPAT) $(XLIBS)
endif
else
EFLAGS   = $(XFLAGS)
ELIBS    = $(XLIBS)
endif
SCFLAGS  ?= $(CFLAGS)
SLDFLAGS ?= $(LDFLAGS)
SLIBS    ?= $(GEMLIB)

# "Name:c_function" of each, from the table
ACMDS   := $(shell sed -n 's/^CMDX."\([A-Za-z0-9]*\)", ".*", \(c_[a-z0-9_]*\), ".*/\1:\2/p' src/shell/meagre/cmdtab.h)
ACMD_TTPS = $(foreach c,$(ACMDS),$(OUT)/C/$(call uc8,$(firstword $(subst :, ,$(c)))).TTP)
# DOS's (DCMDX in src/shell/dos/cmdtab.h), in MSHELL\DOS
DCMDS   := $(shell sed -n 's/^DCMDX."\([A-Z]*\)", \(cm_[a-z0-9_]*\),.*/\1:\2/p' src/shell/dos/cmdtab.h)
DCMDS   := $(filter-out ERASE:% RENAME:%,$(DCMDS))     # (the same programs as DEL and REN)
DCMD_TTPS = $(foreach c,$(DCMDS),$(OUT)/DOS/$(call uc8,$(firstword $(subst :, ,$(c)))).TTP)
# CPM's (CCMDX in src/shell/cpm/cmdtab.h), in MSHELL\CPM\CMD
CCMDS   := $(shell sed -n 's/^CCMDX."\([A-Z]*\)", \(cm_[a-z0-9_]*\),.*/\1:\2/p' src/shell/cpm/cmdtab.h)
CCMD_TTPS = $(foreach c,$(CCMDS),$(OUT)/CPM/CMD/$(call uc8,$(firstword $(subst :, ,$(c)))).TTP)
# VSH's (VERBX in src/shell/vms/verbs.h), in MSHELL\SYSEXE (SYS$SYSTEM)
VCMDS   := $(shell sed -n 's/^VERBX."\([A-Z]*\)", \(c_[a-z0-9_]*\),.*/\1:\2/p' src/shell/vms/verbs.h)
VCMD_TTPS = $(foreach c,$(VCMDS),$(OUT)/SYSEXE/$(call uc8,$(firstword $(subst :, ,$(c)))).TTP)
SHELLH  = src/shell/util.h src/shell/extcmd.h

TOOLS   = $(foreach t,$(SIMPLE) $(ZTOOLS) $(PTOOLS) open vcon,$(BIN)/$(call uc,$(t)).TTP) \
          $(foreach a,$(ALIASES),$(BIN)/$(call uc,$(firstword $(subst :, ,$(a)))).TTP)
PAGES   = $(foreach p,$(wildcard man/man1/*.1),$(MAN)/$(call uc,$(notdir $(p))))
DOCS    = $(patsubst DOC/%,$(OUT)/DOC/%,$(wildcard DOC/*.TXT))
ifeq ($(HOST),1)
DOCS   += $(OUT)/DOC/HOST.TXT
endif
REXXS   = $(patsubst STREX/%,$(OUT)/STREX/%,$(wildcard STREX/*.REX))
APAGES  = $(foreach p,$(wildcard man/mana/*.a),$(MANA)/$(call uc8,$(basename $(notdir $(p)))).A)

RSCS    = $(OUT)/MSHELL.RSC $(OUT)/MSHELLDE.RSC $(OUT)/MSHELLFR.RSC $(OUT)/MSHELLIT.RSC $(OUT)/MSHELLES.RSC

all: $(OUT)/LICENSE $(OUT)/MSHELL.PRG $(OUT)/MCPU.PRG $(RSCS) $(OUT)/MSH.TTP $(OUT)/ASH.TTP $(OUT)/VSH.TTP $(OUT)/SYLOGIN.COM $(OUT)/CPM.TTP $(OUT)/DOS.TTP $(OUT)/AUTOEXEC.BAT $(OUT)/RAMFS.PRG $(OUT)/RAMFS.XFS $(OUT)/CPM/A/PROFILE.SUB $(OUT)/CPM/B $(OUT)/MSH.RC $(OUT)/MSHELL.INF $(OUT)/S/SHELL-ST \
     $(OUT)/ENV $(TOOLS) $(ACMD_TTPS) $(DCMD_TTPS) $(CCMD_TTPS) $(VCMD_TTPS) $(PAGES) $(APAGES) $(DOCS) $(REXXS)

$(OUT) $(BIN) $(MAN) $(MANA) $(OUT)/S $(OUT)/ENV $(OUT)/DOC $(OUT)/STREX $(OUT)/C $(OUT)/DOS $(OUT)/CPM/CMD $(OUT)/SYSEXE:
	mkdir -p $@

# the compat library (see above)
$(CBUILD)/compat/%.o: src/compat/%.c $(COMPAT_H)
	@mkdir -p $(CBUILD)/compat
	$(CC) $(ECFLAGS) -c -o $@ $<
$(CBUILD)/libcompat.a: $(COMPAT_OBJ)
	rm -f $@
	$(AR) rcs $@ $(COMPAT_OBJ)

# --- programs ------------------------------------------------------------
# (with the STREX SDK, src/term/rxsdk.c: the port MSHELL.1 while REXXD runs;
# built with libcmini when it is there, as the shells' commands are: half
# the size of a MiNTLib build; make MSHELL_MINTLIB=1 for MiNTLib)
$(OUT)/MSHELL.PRG: src/term/mshell.c src/term/msrexx.c src/term/rxsdk.c src/term/sprthrd.c src/term/sprthrd.h src/term/sprthr.S src/term/rexxst.h src/term/font6x8.c src/term/mshell_r.h src/version.h $(C)/faststat.h | $(OUT)
ifeq ($(MSHELL_MINTLIB),)
	$(CC) $(XFLAGS) $(LDFLAGS) $(XLDFLAGS) -o $@ src/term/mshell.c src/term/font6x8.c src/term/rxsdk.c src/term/sprthrd.c src/term/sprthr.S $(XLIBS)
else
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ src/term/mshell.c src/term/font6x8.c src/term/rxsdk.c src/term/sprthrd.c src/term/sprthr.S $(GEMLIB)
endif
	rm -f $(OUT)/MSTERM.PRG $(OUT)/MSTERM*.RSC $(MAN)/MSTERM.1   # the old names

# MShell's menus and dialogs: one resource file per language (English,
# German, French, Italian, Spanish), laid out and checked against the
# AES limits by tools/mkrsc.py, which also writes src/term/mshell_r.h
$(OUT)/MSHELL.RSC: tools/mkrsc.py src/version.h | $(OUT)
	python3 tools/mkrsc.py $(OUT) src/term
$(filter-out $(OUT)/MSHELL.RSC,$(RSCS)) src/term/mshell_r.h: $(OUT)/MSHELL.RSC ;

# MCPU.PRG: CPU time accounting for MagiC (resident; read by ps and top)
$(OUT)/MCPU.PRG: src/cpu/mcpu.c $(C)/mcpu.h | $(OUT)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ src/cpu/mcpu.c

# MSH.TTP and ASH.TTP come from the same shell source; ASH adds the
# MeagREDOS commands in src/shell/meagre/ (-DWITH_MEAGRE)
$(OUT)/MSH.TTP: src/shell/msh.c $(SHELLH) $(COMPAT) src/version.h $(C)/tosproc.h $(C)/faststat.h | $(OUT)
	$(CC) $(SCFLAGS) $(SLDFLAGS) -o $@ src/shell/msh.c $(SLIBS)

$(OUT)/ASH.TTP: src/shell/msh.c $(SHELLH) $(COMPAT) src/shell/meagre/cmdtab.h src/version.h $(C)/tosproc.h $(C)/faststat.h $(MEAGRE) $(C)/procinfo.c $(C)/procinfo.h $(C)/meminfo.h $(C)/mcpu.h | $(OUT)
	$(CC) $(SCFLAGS) -DWITH_MEAGRE $(SLDFLAGS) -o $@ src/shell/msh.c $(C)/procinfo.c $(SLIBS)

# VSH.TTP, the DCL (VMS) shell: the files in src/shell/vms/ (-DWITH_VMS)
$(OUT)/VSH.TTP: src/shell/msh.c $(SHELLH) $(COMPAT) src/shell/vms/verbs.h src/version.h $(C)/tosproc.h $(C)/faststat.h $(VMS) $(C)/procinfo.c $(C)/procinfo.h $(C)/meminfo.h $(C)/mcpu.h | $(OUT)
	$(CC) $(SCFLAGS) -DWITH_VMS $(SLDFLAGS) -o $@ src/shell/msh.c $(C)/procinfo.c $(SLIBS)

$(OUT)/SYLOGIN.COM: SYLOGIN.COM | $(OUT)
	cp SYLOGIN.COM $@

# CPM.TTP, the CP/M-style shell: the files in src/shell/cpm/ (-DWITH_CPM)
$(OUT)/CPM.TTP: src/shell/msh.c $(SHELLH) $(COMPAT) src/shell/cpm/cmdtab.h src/version.h $(C)/tosproc.h $(C)/faststat.h $(CPM) $(C)/procinfo.c $(C)/procinfo.h $(C)/meminfo.h $(C)/mcpu.h | $(OUT)
	$(CC) $(SCFLAGS) -DWITH_CPM $(SLDFLAGS) -o $@ src/shell/msh.c $(C)/procinfo.c $(SLIBS)

# DOS.TTP, the DOS-style shell: the files in src/shell/dos/ (-DWITH_DOS)
$(OUT)/DOS.TTP: src/shell/msh.c $(SHELLH) $(COMPAT) src/shell/dos/cmdtab.h src/version.h $(C)/tosproc.h $(C)/faststat.h $(DOS) $(C)/procinfo.c $(C)/procinfo.h $(C)/meminfo.h $(C)/mcpu.h | $(OUT)
	$(CC) $(SCFLAGS) -DWITH_DOS $(SLDFLAGS) -o $@ src/shell/msh.c $(C)/procinfo.c $(SLIBS)

# its sample AUTOEXEC.BAT only if there is none (it's yours to change)
$(OUT)/AUTOEXEC.BAT: | $(OUT)
	cp AUTOEXEC.BAT $@

# RAMFS: a MiNT file system, so built like the kernel: 16-bit ints, no C
# library, its first function first (MiNT calls the first instruction of
# an .XFS; GEMDOS starts a program there).  One file, two names.
RAMFS_CFLAGS = -mshort -O2 -fomit-frame-pointer -fno-toplevel-reorder -ffreestanding -fno-builtin \
               -fno-tree-loop-distribute-patterns -nostdlib -nostartfiles -Wall
$(OUT)/RAMFS.XFS: src/ramfs/ramfs.c | $(OUT)
	$(CC) $(RAMFS_CFLAGS) $(LDFLAGS) -o $@ src/ramfs/ramfs.c

$(OUT)/RAMFS.PRG: $(OUT)/RAMFS.XFS
	cp $(OUT)/RAMFS.XFS $@

# its drives A: and B:; the sample PROFILE.SUB only if there is none (it's yours to change)
$(OUT)/CPM/A $(OUT)/CPM/B:
	mkdir -p $@

$(OUT)/CPM/A/PROFILE.SUB: | $(OUT)/CPM/A
	cp PROFILE.SUB $@

$(OUT)/S/SHELL-ST: S/SHELL-ST | $(OUT)/S
	cp S/SHELL-ST $@

$(OUT)/LICENSE: LICENSE | $(OUT)
	cp LICENSE $@

$(OUT)/MSH.RC: msh.rc | $(OUT)
	cp msh.rc $@

# only installed when there is none: after that it holds your settings
$(OUT)/MSHELL.INF: | $(OUT)
	test -f $@ || (test -f $(OUT)/MSTERM.INF && cp $(OUT)/MSTERM.INF $@) || cp mshell.inf $@

# --- commands ------------------------------------------------------------
define SIMPLE_RULE
$(BIN)/$(call uc,$(1)).TTP: $(C)/$(1).c $(C)/common.h $(C)/tosproc.h $(C)/faststat.h | $(BIN)
	$$(CC) $$(CFLAGS) $$(LDFLAGS) -o $$@ $(C)/$(1).c
endef

define ZTOOL_RULE
$(BIN)/$(call uc,$(1)).TTP: $(C)/$(1).c $(C)/zlite.c $(C)/zlite.h $(C)/archutil.h $(C)/common.h $(C)/tosproc.h $(C)/faststat.h | $(BIN)
	$$(CC) $$(CFLAGS) $$(LDFLAGS) -o $$@ $(C)/$(1).c $(C)/zlite.c
endef

define PTOOL_RULE
$(BIN)/$(call uc,$(1)).TTP: $(C)/$(1).c $(C)/procinfo.c $(C)/procinfo.h $(C)/meminfo.h $(C)/mcpu.h $(C)/common.h $(C)/tosproc.h $(C)/faststat.h | $(BIN)
	$$(CC) $$(CFLAGS) $$(LDFLAGS) -o $$@ $(C)/$(1).c $(C)/procinfo.c
endef

# open talks to the AES, and to the desktop with the STREX SDK
$(BIN)/SNICE.TTP $(BIN)/SRENICE.TTP: $(C)/classes.h

$(BIN)/VCON.TTP: $(C)/vcon.c $(C)/dospath.h $(C)/common.h | $(BIN)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(C)/vcon.c $(GEMLIB)

$(BIN)/OPEN.TTP: $(C)/open.c $(C)/dospath.h src/term/rxsdk.c src/term/rexxst.h $(C)/common.h $(C)/tosproc.h $(C)/faststat.h | $(BIN)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(C)/open.c src/term/rxsdk.c $(GEMLIB)

define ALIAS_RULE
$(BIN)/$(call uc,$(1)).TTP: $(BIN)/$(call uc,$(2)).TTP
	cp $$< $$@
endef

define PAGE_RULE
$(MAN)/$(call uc,$(notdir $(1))): $(1) | $(MAN)
	cp $$< $$@
endef

# ASH's commands in SYS:C (one program each, from src/shell/meagre/ext.c)
define ACMD_RULE
$(OUT)/C/$(call uc8,$(1)).TTP: src/shell/meagre/ext.c $(MEAGRE) $(SHELLH) $(COMPAT) $(C)/tosproc.h src/version.h | $(OUT)/C
	$$(CC) $$(EFLAGS) -DEXT_NAME='"$(1)"' -DEXT_FN=$(2) $$(LDFLAGS) $$(XLDFLAGS) -o $$@ src/shell/meagre/ext.c $$(ELIBS)
endef
$(foreach c,$(ACMDS),$(eval $(call ACMD_RULE,$(firstword $(subst :, ,$(c))),$(word 2,$(subst :, ,$(c))))))

# DOS's commands in MSHELL\DOS (one program each, from src/shell/dos/ext.c)
define DCMD_RULE
$(OUT)/DOS/$(call uc8,$(1)).TTP: src/shell/dos/ext.c $(DOS) src/shell/dos/cmdtab.h $(SHELLH) $(COMPAT) $(C)/tosproc.h src/version.h | $(OUT)/DOS
	$$(CC) $$(EFLAGS) -DEXT_NAME='"$(1)"' -DEXT_FN=$(2) $$(LDFLAGS) $$(XLDFLAGS) -o $$@ src/shell/dos/ext.c $$(ELIBS)
endef
$(foreach c,$(DCMDS),$(eval $(call DCMD_RULE,$(firstword $(subst :, ,$(c))),$(word 2,$(subst :, ,$(c))))))

# CPM's utilities in MSHELL\CPM\CMD (one program each, from src/shell/cpm/ext.c)
define CCMD_RULE
$(OUT)/CPM/CMD/$(call uc8,$(1)).TTP: src/shell/cpm/ext.c $(CPM) src/shell/cpm/cmdtab.h $(SHELLH) $(COMPAT) $(C)/tosproc.h src/version.h | $(OUT)/CPM/CMD
	$$(CC) $$(EFLAGS) -DEXT_NAME='"$(1)"' -DEXT_FN=$(2) $$(LDFLAGS) $$(XLDFLAGS) -o $$@ src/shell/cpm/ext.c $$(ELIBS)
endef
$(foreach c,$(CCMDS),$(eval $(call CCMD_RULE,$(firstword $(subst :, ,$(c))),$(word 2,$(subst :, ,$(c))))))

# VSH's verbs in MSHELL\SYSEXE (one program each, from src/shell/vms/ext.c)
define VCMD_RULE
$(OUT)/SYSEXE/$(call uc8,$(1)).TTP: src/shell/vms/ext.c $(VMS) src/shell/vms/verbs.h $(SHELLH) $(COMPAT) $(C)/tosproc.h src/version.h | $(OUT)/SYSEXE
	$$(CC) $$(EFLAGS) -DEXT_NAME='"$(1)"' -DEXT_FN=$(2) $$(LDFLAGS) $$(XLDFLAGS) -o $$@ src/shell/vms/ext.c $$(ELIBS)
endef
$(foreach c,$(VCMDS),$(eval $(call VCMD_RULE,$(firstword $(subst :, ,$(c))),$(word 2,$(subst :, ,$(c))))))

$(foreach t,$(SIMPLE),$(eval $(call SIMPLE_RULE,$(t))))
$(foreach t,$(ZTOOLS),$(eval $(call ZTOOL_RULE,$(t))))
$(foreach t,$(PTOOLS),$(eval $(call PTOOL_RULE,$(t))))
$(foreach a,$(ALIASES),$(eval $(call ALIAS_RULE,$(word 1,$(subst :, ,$(a))),$(word 2,$(subst :, ,$(a))))))
$(foreach p,$(wildcard man/man1/*.1),$(eval $(call PAGE_RULE,$(p))))

define APAGE_RULE
$(MANA)/$(call uc8,$(basename $(notdir $(1)))).A: $(1) | $(MANA)
	cp $$< $$@
endef
$(foreach p,$(wildcard man/mana/*.a),$(eval $(call APAGE_RULE,$(p))))

# the MeagREDOS pages are made from the command table: python3 tools/mkmeagreman.py

# the manuals in DOC/ (made by python3 tools/mkmanuals.py, from the man
# pages and the shells' command tables; run it after changing either)
$(OUT)/DOC/HOST.TXT: DOC/HOST/HOST.TXT | $(OUT)/DOC
	cp $< $@

$(OUT)/DOC/%.TXT: DOC/%.TXT | $(OUT)/DOC
	cp $< $@

$(OUT)/STREX/%.REX: STREX/%.REX | $(OUT)/STREX
	cp $< $@

# --- native test build ---------------------------------------------------
HOSTCC     = cc
HOSTCFLAGS = -O2 -Wall -Wno-unused-result

# the line editor on wrapped lines, through a VT52 screen like MShell's
lineedit-test: host
	python3 tests/lineedit.py host

host:
	mkdir -p host
	$(HOSTCC) $(HOSTCFLAGS) -o host/msh src/shell/msh.c
	$(HOSTCC) $(HOSTCFLAGS) -DWITH_MEAGRE -o host/ash src/shell/msh.c $(C)/procinfo.c
	$(HOSTCC) $(HOSTCFLAGS) -DWITH_VMS -o host/vsh src/shell/msh.c $(C)/procinfo.c
	$(HOSTCC) $(HOSTCFLAGS) -DWITH_CPM -o host/cpm src/shell/msh.c $(C)/procinfo.c
	$(HOSTCC) $(HOSTCFLAGS) -DWITH_DOS -o host/dos src/shell/msh.c $(C)/procinfo.c
	for t in $(SIMPLE); do $(HOSTCC) $(HOSTCFLAGS) -o host/$$t $(C)/$$t.c || exit 1; done
	for t in $(ZTOOLS); do $(HOSTCC) $(HOSTCFLAGS) -o host/$$t $(C)/$$t.c $(C)/zlite.c || exit 1; done
	for t in $(PTOOLS); do $(HOSTCC) $(HOSTCFLAGS) -o host/$$t $(C)/$$t.c $(C)/procinfo.c || exit 1; done
	cp host/gzip host/gunzip; cp host/gzip host/zcat; cp host/zip host/unzip; cp host/uptime host/w
	mkdir -p host/C
	for c in $(ACMDS); do n=$${c%%:*}; f=$${c##*:}; t=`echo $$n | cut -c1-8 | tr a-z A-Z`; \
	  $(HOSTCC) $(HOSTCFLAGS) -Wno-unused-function -DEXT_NAME="\"$$n\"" -DEXT_FN=$$f -o host/C/$$t.TTP src/shell/meagre/ext.c || exit 1; done
	mkdir -p host/SYSEXE
	for c in $(VCMDS); do n=$${c%%:*}; f=$${c##*:}; t=`echo $$n | cut -c1-8`; \
	  $(HOSTCC) $(HOSTCFLAGS) -Wno-unused-function -DEXT_NAME="\"$$n\"" -DEXT_FN=$$f -o host/SYSEXE/$$t.TTP src/shell/vms/ext.c || exit 1; done
	mkdir -p host/CPM/CMD
	for c in $(CCMDS); do n=$${c%%:*}; f=$${c##*:}; t=`echo $$n | cut -c1-8`; \
	  $(HOSTCC) $(HOSTCFLAGS) -Wno-unused-function -DEXT_NAME="\"$$n\"" -DEXT_FN=$$f -o host/CPM/CMD/$$t.TTP src/shell/cpm/ext.c || exit 1; done
	mkdir -p host/DOS
	for c in $(DCMDS); do n=$${c%%:*}; f=$${c##*:}; t=`echo $$n | cut -c1-8`; \
	  $(HOSTCC) $(HOSTCFLAGS) -Wno-unused-function -DEXT_NAME="\"$$n\"" -DEXT_FN=$$f -o host/DOS/$$t.TTP src/shell/dos/ext.c || exit 1; done

clean:
	rm -rf $(OUT) host $(CBUILD)

.PHONY: all host clean
