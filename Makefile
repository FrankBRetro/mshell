# MSH tools - Copyright (c) 2026 Francis C Bullen
# Released under the MIT License; see the file LICENSE.
# SPDX-License-Identifier: MIT
#
# MSH tools for MultiTOS / MiNT
#
#   make                    build everything straight into MSHELL/
#   make OUT=/path/MSHELL   ... somewhere else, e.g. a Hatari GEMDOS drive
#   make host               build the shell and commands natively (for
#                           testing on Linux/macOS; MSTERM needs GEM)
#   make clean
#
# The install tree uses TOS 8.3 upper-case names throughout and is meant
# to be copied to the Atari as C:\APPS\MSHELL (MSTERM.INF assumes that path):
#
#   $(OUT)/MSHELL.PRG    MultiShell: the GEM console (MSTerm) with its tabs and windows
#   $(OUT)/MSTERM*.RSC   its menus and dialogs (English; DE, FR, IT, ES)
#   $(OUT)/MCPU.PRG      CPU time accounting under MagiC (AUTO folder or start it)
#   $(OUT)/MSTERM.INF    settings: PATH=C:\APPS\MSHELL\BIN, MANPATH=C:\APPS\MSHELL\MAN
#   $(OUT)/MSH.TTP       bash-like shell
#   $(OUT)/MSH.RC        start-up file of MSH
#   $(OUT)/ASH.TTP       MeagREDOS shell
#   $(OUT)/S/SHELL-ST    Shell-Startup of ASH
#   $(OUT)/ENV/          global variables of ASH
#   $(OUT)/VSH.TTP       DCL (VMS) shell
#   $(OUT)/SYLOGIN.COM   start-up procedure of VSH
#   $(OUT)/CPM.TTP       CP/M-style shell
#   $(OUT)/DOS.TTP       DOS-style shell
#   $(OUT)/AUTOEXEC.BAT  its start-up batch file (made only if missing)
#   $(OUT)/RAMFS.PRG     RAM disk for RAM: (ASH starts it: U:\RAM)
#   $(OUT)/RAMFS.XFS     the same, for MiNT's boot folder (it becomes R:)
#   $(OUT)/CPM/A/        its drive A: (PROFILE.SUB, made only if missing), CPM/B/ drive B:
#   $(OUT)/BIN/*.TTP     the commands
#   $(OUT)/MAN/MAN1/*.1  manual pages
#   $(OUT)/MAN/MANA/*.A  manual pages of the MeagREDOS commands (8.3 names)
#   $(OUT)/DOC/*.TXT     the manuals: one per shell, the Unix commands, STREX
#   $(OUT)/STREX/*.REX   example STREX scripts for MSTerm's port, MSHELL.1
#
# Needs: m68k-atari-mint-gcc, MiNTLib and GEMlib (GNU make).

CC      = m68k-atari-mint-gcc
CFLAGS  = -O2 -fomit-frame-pointer -Wall
LDFLAGS = -s
GEMLIB  = -lgem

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
          find sort uniq cut tail time vi inverse tutorial selftest date
# commands that use the compression library
ZTOOLS  = gzip tar zip
# commands that read the process table
PTOOLS  = ps top uptime
# second names for the same program
ALIASES = gunzip:gzip zcat:gzip unzip:zip w:uptime

uc      = $(shell echo '$(1)' | tr a-z A-Z)
# upper case, name part cut to 8 characters (TOS 8.3)
uc8     = $(shell echo '$(1)' | cut -c1-8 | tr a-z A-Z)

TOOLS   = $(foreach t,$(SIMPLE) $(ZTOOLS) $(PTOOLS),$(BIN)/$(call uc,$(t)).TTP) \
          $(foreach a,$(ALIASES),$(BIN)/$(call uc,$(firstword $(subst :, ,$(a)))).TTP)
PAGES   = $(foreach p,$(wildcard man/man1/*.1),$(MAN)/$(call uc,$(notdir $(p))))
DOCS    = $(patsubst DOC/%,$(OUT)/DOC/%,$(wildcard DOC/*.TXT))
REXXS   = $(patsubst STREX/%,$(OUT)/STREX/%,$(wildcard STREX/*.REX))
APAGES  = $(foreach p,$(wildcard man/mana/*.a),$(MANA)/$(call uc8,$(basename $(notdir $(p)))).A)

RSCS    = $(OUT)/MSTERM.RSC $(OUT)/MSTERMDE.RSC $(OUT)/MSTERMFR.RSC $(OUT)/MSTERMIT.RSC $(OUT)/MSTERMES.RSC

all: $(OUT)/LICENSE $(OUT)/MSHELL.PRG $(OUT)/MCPU.PRG $(RSCS) $(OUT)/MSH.TTP $(OUT)/ASH.TTP $(OUT)/VSH.TTP $(OUT)/SYLOGIN.COM $(OUT)/CPM.TTP $(OUT)/DOS.TTP $(OUT)/AUTOEXEC.BAT $(OUT)/RAMFS.PRG $(OUT)/RAMFS.XFS $(OUT)/CPM/A/PROFILE.SUB $(OUT)/CPM/B $(OUT)/MSH.RC $(OUT)/MSTERM.INF $(OUT)/S/SHELL-ST \
     $(OUT)/ENV $(TOOLS) $(PAGES) $(APAGES) $(DOCS) $(REXXS)

$(OUT) $(BIN) $(MAN) $(MANA) $(OUT)/S $(OUT)/ENV $(OUT)/DOC $(OUT)/STREX:
	mkdir -p $@

# --- programs ------------------------------------------------------------
# (with the STREX SDK, src/term/rxsdk.c: the port MSHELL.1 while REXXD runs)
$(OUT)/MSHELL.PRG: src/term/msterm.c src/term/msrexx.c src/term/rxsdk.c src/term/rexxst.h src/term/font6x8.c src/term/msterm_r.h src/version.h $(C)/faststat.h | $(OUT)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ src/term/msterm.c src/term/font6x8.c src/term/rxsdk.c $(GEMLIB)
	rm -f $(OUT)/MSTERM.PRG     # its old name

# MSTerm's menus and dialogs: one resource file per language (English,
# German, French, Italian, Spanish), laid out and checked against the
# AES limits by tools/mkrsc.py, which also writes src/term/msterm_r.h
$(OUT)/MSTERM.RSC: tools/mkrsc.py src/version.h | $(OUT)
	python3 tools/mkrsc.py $(OUT) src/term
$(filter-out $(OUT)/MSTERM.RSC,$(RSCS)) src/term/msterm_r.h: $(OUT)/MSTERM.RSC ;

# MCPU.PRG: CPU time accounting for MagiC (resident; read by ps and top)
$(OUT)/MCPU.PRG: src/cpu/mcpu.c $(C)/mcpu.h | $(OUT)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ src/cpu/mcpu.c

# MSH.TTP and ASH.TTP come from the same shell source; ASH adds the
# MeagREDOS commands in src/shell/meagre/ (-DWITH_MEAGRE)
$(OUT)/MSH.TTP: src/shell/msh.c src/version.h $(C)/tosproc.h $(C)/faststat.h | $(OUT)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ src/shell/msh.c $(GEMLIB)

$(OUT)/ASH.TTP: src/shell/msh.c src/version.h $(C)/tosproc.h $(C)/faststat.h $(MEAGRE) $(C)/procinfo.c $(C)/procinfo.h $(C)/mcpu.h | $(OUT)
	$(CC) $(CFLAGS) -DWITH_MEAGRE $(LDFLAGS) -o $@ src/shell/msh.c $(C)/procinfo.c $(GEMLIB)

# VSH.TTP, the DCL (VMS) shell: the files in src/shell/vms/ (-DWITH_VMS)
$(OUT)/VSH.TTP: src/shell/msh.c src/version.h $(C)/tosproc.h $(C)/faststat.h $(VMS) $(C)/procinfo.c $(C)/procinfo.h $(C)/mcpu.h | $(OUT)
	$(CC) $(CFLAGS) -DWITH_VMS $(LDFLAGS) -o $@ src/shell/msh.c $(C)/procinfo.c $(GEMLIB)

$(OUT)/SYLOGIN.COM: SYLOGIN.COM | $(OUT)
	cp SYLOGIN.COM $@

# CPM.TTP, the CP/M-style shell: the files in src/shell/cpm/ (-DWITH_CPM)
$(OUT)/CPM.TTP: src/shell/msh.c src/version.h $(C)/tosproc.h $(C)/faststat.h $(CPM) $(C)/procinfo.c $(C)/procinfo.h $(C)/mcpu.h | $(OUT)
	$(CC) $(CFLAGS) -DWITH_CPM $(LDFLAGS) -o $@ src/shell/msh.c $(C)/procinfo.c $(GEMLIB)

# DOS.TTP, the DOS-style shell: the files in src/shell/dos/ (-DWITH_DOS)
$(OUT)/DOS.TTP: src/shell/msh.c src/version.h $(C)/tosproc.h $(C)/faststat.h $(DOS) $(C)/procinfo.c $(C)/procinfo.h $(C)/mcpu.h | $(OUT)
	$(CC) $(CFLAGS) -DWITH_DOS $(LDFLAGS) -o $@ src/shell/msh.c $(C)/procinfo.c $(GEMLIB)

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
$(OUT)/MSTERM.INF: | $(OUT)
	test -f $@ || cp msterm.inf $@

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
$(BIN)/$(call uc,$(1)).TTP: $(C)/$(1).c $(C)/procinfo.c $(C)/procinfo.h $(C)/mcpu.h $(C)/common.h $(C)/tosproc.h $(C)/faststat.h | $(BIN)
	$$(CC) $$(CFLAGS) $$(LDFLAGS) -o $$@ $(C)/$(1).c $(C)/procinfo.c
endef

define ALIAS_RULE
$(BIN)/$(call uc,$(1)).TTP: $(BIN)/$(call uc,$(2)).TTP
	cp $$< $$@
endef

define PAGE_RULE
$(MAN)/$(call uc,$(notdir $(1))): $(1) | $(MAN)
	cp $$< $$@
endef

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
$(OUT)/DOC/%.TXT: DOC/%.TXT | $(OUT)/DOC
	cp $< $@

$(OUT)/STREX/%.REX: STREX/%.REX | $(OUT)/STREX
	cp $< $@

# --- native test build ---------------------------------------------------
HOSTCC     = cc
HOSTCFLAGS = -O2 -Wall -Wno-unused-result

# the line editor on wrapped lines, through a VT52 screen like MSTerm's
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

clean:
	rm -rf $(OUT) host

.PHONY: all host clean
