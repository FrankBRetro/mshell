/* The entries of the menu bar, and the entries of the MShell above that they stand for. Their texts come from its MSHELL.RSC, in the user's language.
 * Copyright (c) 2026 Francis C Bullen. SPDX-License-Identifier: MIT (see ../LICENSE) */
#define COMMANDS(X) \
    X(newwin, I_NEWWIN) X(newtab, I_NEWTAB) X(newpick, I_NEWPICK) X(closetab, I_CLOSETAB) X(splittab, I_SPLITTAB) X(opensess, I_OPENSESS) \
    X(savesess, I_SAVESESS) X(env, I_ENV) X(restart, I_RESTART) X(clear, I_CLEAR) X(quit, I_QUIT) X(copy, I_COPY) X(paste, I_PASTE) X(selall, I_SELALL) \
    X(fsys, I_FSYS) X(fsys8, I_FSYS8) X(f6x8, I_F6X8) X(fgdos, I_FGDOS) X(ffile, I_FFILE) X(inverse, I_INVERSE) X(cols, I_MEAGRECOL) X(custom, I_MEAGREEDIT) \
    X(boost, I_BOOST) X(next, I_NEXTTAB) X(prev, I_PREVTAB)
