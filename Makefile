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
#   $(OUT)/MSTERM.PRG    GEM console
#   $(OUT)/MSTERM*.RSC   its menus and dialogs (English; DE, FR, IT, ES)
#   $(OUT)/MCPU.PRG      CPU time accounting under MagiC (AUTO folder or start it)
#   $(OUT)/MSTERM.INF    settings: PATH=C:\APPS\MSHELL\BIN, MANPATH=C:\APPS\MSHELL\MAN
#   $(OUT)/MSH.TTP       bash-like shell
#   $(OUT)/MSH.RC        start-up file of MSH
#   $(OUT)/ASH.TTP       MeagREDOS shell
#   $(OUT)/S/SHELL-ST    Shell-Startup of ASH
#   $(OUT)/ENV/          global variables of ASH
#   $(OUT)/BIN/*.TTP     the commands
#   $(OUT)/MAN/MAN1/*.1  manual pages
#   $(OUT)/MAN/MANA/*.A  manual pages of the MeagREDOS commands (8.3 names)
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

# commands made from one source file
SIMPLE  = cp rm mv ls cat echo pwd mkdir chmod du df grep xargs cd man less \
          find sort uniq cut time vi selftest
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
APAGES  = $(foreach p,$(wildcard man/mana/*.a),$(MANA)/$(call uc8,$(basename $(notdir $(p)))).A)

RSCS    = $(OUT)/MSTERM.RSC $(OUT)/MSTERMDE.RSC $(OUT)/MSTERMFR.RSC $(OUT)/MSTERMIT.RSC $(OUT)/MSTERMES.RSC

all: $(OUT)/LICENSE $(OUT)/MSTERM.PRG $(OUT)/MCPU.PRG $(RSCS) $(OUT)/MSH.TTP $(OUT)/ASH.TTP $(OUT)/MSH.RC $(OUT)/MSTERM.INF $(OUT)/S/SHELL-ST \
     $(OUT)/ENV $(TOOLS) $(PAGES) $(APAGES)

$(OUT) $(BIN) $(MAN) $(MANA) $(OUT)/S $(OUT)/ENV:
	mkdir -p $@

# --- programs ------------------------------------------------------------
$(OUT)/MSTERM.PRG: src/term/msterm.c src/term/font6x8.c src/term/msterm_r.h | $(OUT)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ src/term/msterm.c src/term/font6x8.c $(GEMLIB)

# MSTerm's menus and dialogs: one resource file per language (English,
# German, French, Italian, Spanish), laid out and checked against the
# AES limits by tools/mkrsc.py, which also writes src/term/msterm_r.h
$(OUT)/MSTERM.RSC: tools/mkrsc.py | $(OUT)
	python3 tools/mkrsc.py $(OUT) src/term
$(filter-out $(OUT)/MSTERM.RSC,$(RSCS)) src/term/msterm_r.h: $(OUT)/MSTERM.RSC ;

# MCPU.PRG: CPU time accounting for MagiC (resident; read by ps and top)
$(OUT)/MCPU.PRG: src/cpu/mcpu.c $(C)/mcpu.h | $(OUT)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ src/cpu/mcpu.c

# MSH.TTP and ASH.TTP come from the same shell source; ASH adds the
# MeagREDOS commands in src/shell/meagre/ (-DWITH_MEAGRE)
$(OUT)/MSH.TTP: src/shell/msh.c $(C)/tosproc.h | $(OUT)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ src/shell/msh.c $(GEMLIB)

$(OUT)/ASH.TTP: src/shell/msh.c $(C)/tosproc.h $(MEAGRE) $(C)/procinfo.c $(C)/procinfo.h $(C)/mcpu.h | $(OUT)
	$(CC) $(CFLAGS) -DWITH_MEAGRE $(LDFLAGS) -o $@ src/shell/msh.c $(C)/procinfo.c $(GEMLIB)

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
$(BIN)/$(call uc,$(1)).TTP: $(C)/$(1).c $(C)/common.h $(C)/tosproc.h | $(BIN)
	$$(CC) $$(CFLAGS) $$(LDFLAGS) -o $$@ $(C)/$(1).c
endef

define ZTOOL_RULE
$(BIN)/$(call uc,$(1)).TTP: $(C)/$(1).c $(C)/zlite.c $(C)/zlite.h $(C)/archutil.h $(C)/common.h $(C)/tosproc.h | $(BIN)
	$$(CC) $$(CFLAGS) $$(LDFLAGS) -o $$@ $(C)/$(1).c $(C)/zlite.c
endef

define PTOOL_RULE
$(BIN)/$(call uc,$(1)).TTP: $(C)/$(1).c $(C)/procinfo.c $(C)/procinfo.h $(C)/mcpu.h $(C)/common.h $(C)/tosproc.h | $(BIN)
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

# --- native test build ---------------------------------------------------
HOSTCC     = cc
HOSTCFLAGS = -O2 -Wall -Wno-unused-result

host:
	mkdir -p host
	$(HOSTCC) $(HOSTCFLAGS) -o host/msh src/shell/msh.c
	$(HOSTCC) $(HOSTCFLAGS) -DWITH_MEAGRE -o host/ash src/shell/msh.c $(C)/procinfo.c
	for t in $(SIMPLE); do $(HOSTCC) $(HOSTCFLAGS) -o host/$$t $(C)/$$t.c || exit 1; done
	for t in $(ZTOOLS); do $(HOSTCC) $(HOSTCFLAGS) -o host/$$t $(C)/$$t.c $(C)/zlite.c || exit 1; done
	for t in $(PTOOLS); do $(HOSTCC) $(HOSTCFLAGS) -o host/$$t $(C)/$$t.c $(C)/procinfo.c || exit 1; done
	cp host/gzip host/gunzip; cp host/gzip host/zcat; cp host/zip host/unzip; cp host/uptime host/w

clean:
	rm -rf $(OUT) host

.PHONY: all host clean
