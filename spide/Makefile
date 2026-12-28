# MShell for SpriNTtoMac - Copyright (c) 2026 Francis C Bullen. SPDX-License-Identifier: MIT (see ../LICENSE)
#
#   make            MSHELL.PRG, for a 68030
#   make test       runs test/run.py on the simulated Atari
#   make clean
#
# It is a SpIDE project, built with spcc and spasm from the spasm project beside this repository (SPASM to change that).
# The terminal is the MShell of the folder above, whose source is used as it is; the windows and dialogs are this one's own.

SPASM  ?= ../../spasm
PYTHON ?= python3
BIN     = $(abspath $(SPASM))/bin
LIB     = $(abspath $(SPASM))/lib
NAME    = MSHELL
SRC     = $(wildcard *.C *.H *.FRM *.IMG ../src/term/*.c ../src/term/*.h) $(NAME).PRJ
STACK   ?= 65536

# another processor, and another place:  make SPIDE_CPU=68000 SPIDE=/some/where/NAME.PRG
SPIDE_CPU = 68030
SPIDE     = $(NAME).PRG

# on an ST memory counts: the version for the 68000 has no looks of other systems, see-through windows and hints, and the stack of the MShell above
ifeq ($(SPIDE_CPU),68000)
WITHOUT   = hints,looks,glass
STACK     = 32768
endif

all: $(SPIDE)

$(SPIDE): $(SRC) $(wildcard $(LIB)/*.c $(LIB)/*.h)
	@$(MAKE) -s -C $(SPASM) tools library
	$(BIN)/spform "-L$(LIB)" $(if $(WITHOUT),-without=$(WITHOUT)) $(NAME).PRJ
	$(BIN)/spcc -quiet @BUILD.RSP -m$(SPIDE_CPU)
	$(BIN)/spasm -quiet -nosym -DSTACK=$(STACK) -Ftos -tos-flags=7 -o $@ BUILD.S
	@rm -f BUILD.S BUILD.RSP FORMS.S
	@ls -l $@

test: all
	EMU_CPU=68030 $(PYTHON) -W ignore test/run.py "$(abspath $(SPASM))" $(NAME).PRG

clean:
	rm -f $(NAME).PRG BUILD.S BUILD.RSP FORMS.S FORMS.H EXPORTS.H

.PHONY: all test clean
