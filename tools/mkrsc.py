#!/usr/bin/env python3
# MSH tools - Copyright (c) 2026 Francis C Bullen
# Released under the MIT License; see the file LICENSE.
# SPDX-License-Identifier: MIT
"""
mkrsc.py - build MSTerm's GEM resource files, one per language (EFIGS)

    python3 tools/mkrsc.py OUTDIR [HEADERDIR]

writes OUTDIR/MSTERM.RSC (English, the default) and MSTERMDE.RSC,
MSTERMFR.RSC, MSTERMIT.RSC, MSTERMES.RSC, plus HEADERDIR/msterm_r.h with
the tree, object and string numbers (the same in every language).

The menus and dialogs are laid out here from each language's own texts,
and every file is checked against the limits of the oldest AES (TOS 1.0)
before it is written, so a translation can't make a menu or alert that
crashes it:
  - the menu bar and every drop-down fit on a 640 pixel wide screen;
  - a drop-down's saved background fits the AES's menu buffer, a quarter
    of the screen (8000 bytes on an ST), in ST medium and ST high;
  - alerts: at most 5 lines of 30 characters and 3 buttons of 10;
  - dialogs fit a 640x200 screen (78 x 23 characters).
Dialogs carry the 3D flags of AES 3.40 (TOS 4, MagiC); older AESes
ignore them and draw the classic look.
"""
import os
import struct
import sys

# ---------------------------------------------------------------- AES
G_BOX, G_TEXT, G_BOXTEXT, G_IMAGE, G_USERDEF, G_IBOX, G_BUTTON, G_BOXCHAR, \
    G_STRING, G_FTEXT, G_FBOXTEXT, G_ICON, G_TITLE = range(20, 33)
SELECTABLE, DEFAULT, EXIT, EDITABLE, RBUTTON, LASTOB, TOUCHEXIT = 1, 2, 4, 8, 16, 32, 64
FL3DIND, FL3DBAK, FL3DACT = 0x0200, 0x0400, 0x0600
DISABLED, OUTLINED = 8, 16
TED_TYPES = (G_TEXT, G_BOXTEXT, G_FTEXT, G_FBOXTEXT)
STR_TYPES = (G_STRING, G_BUTTON, G_TITLE)

ALT, SHIFT = '\x07', '\x01'          # Atari symbols for Alternate and Shift

# Unicode -> Atari ST character set (the accented letters we use)
ATARI = {
    'ç': 0x87, 'ü': 0x81, 'é': 0x82, 'â': 0x83, 'ä': 0x84, 'à': 0x85, 'ê': 0x88,
    'ë': 0x89, 'è': 0x8A, 'ï': 0x8B, 'î': 0x8C, 'ì': 0x8D, 'Ä': 0x8E, 'É': 0x90,
    'ô': 0x93, 'ö': 0x94, 'ò': 0x95, 'û': 0x96, 'ù': 0x97, 'Ö': 0x99, 'Ü': 0x9A,
    'ß': 0x9E, 'á': 0xA0, 'í': 0xA1, 'ó': 0xA2, 'ú': 0xA3, 'ñ': 0xA4, 'Ñ': 0xA5,
    '¿': 0xA8, '¡': 0xAD, 'À': 0xB6, 'Ç': 0x80,
}


def atari(s):
    out = bytearray()
    for ch in s:
        if ord(ch) < 128:
            out.append(ord(ch))
        elif ch in ATARI:
            out.append(ATARI[ch])
        else:
            raise SystemExit("mkrsc: no Atari character for %r in %r" % (ch, s))
    return bytes(out)


# ---------------------------------------------------------------- texts
# keys shared by all languages; English is the reference
EN = dict(
    t_desk=" MSTerm ", t_file=" File ", t_edit=" Edit ", t_view=" View ",
    about="About MSTerm...",
    newwin="New window", newtab="New tab", closetab="Close tab",
    env="Environment...", restart="Restart shell", clear="Clear scrollback",
    quit="Quit",
    copy="Copy", paste="Paste", selall="Select all",
    fsys="System font", fsys8="System font 8x8", f6x8="6x8 font",
    fgdos="GDOS font...", ffile="MeagRE font...",
    inverse="Inverse colours", mcol="MeagRE colours", medit="MeagRE colour settings...",
    nexttab="Next tab", prevtab="Previous tab",
    # Environment dialog
    env_title="MSTerm - shell environment",
    lab_shell="Own shell:", lab_start="Start in:", lab_extra="Extra:",
    shell="Shell:", sh_msh="MSH (MiNT)", sh_ash="ASH (MeagRE)", sh_own="Own shell",
    env_note="Own shell: any program, run when chosen. Extra: NAME=value ...",
    ok="OK", save="Save", cancel="Cancel",
    # colour dialog
    col_title="MSTerm - MeagRE colours",
    col_note="MeagRE $RGB values, 0-F for each gun",
    col_bg="Background:", col_text="Text:", col_cur="Cursor:",
    # font dialog
    font_title="MSTerm - console font (GDOS)",
    font_font="Font:", font_size="Size:",
    font_note="Fixed-width fonts suit a console best.",
    pt="%d pt", fixed="fixed width", prop="proportional", fontof="(font %d of %d)",
    # About box
    ab_title="MSTerm",
    ab_line1="GEM console for MiNT and MagiC",
    ab_line2="Windows, tabs, VT52, scroll-back,",
    ab_line3="copy & paste, GDOS fonts.",
    ab_pty="Shells run on pseudo-terminals.",
    ab_pipe="Shells run on plain pipes.",
    ab_copy="Copyright (c) 2026 Francis C Bullen",
    al_hex6="[1][ Each colour is six hex | digits RRGGBB, 0-9 and | A-F, e.g. 1E1E2E. ][ OK ]",
    theme="Colour theme...",
    th_title="MSTerm - colour theme",
    th_n0="System",
    th_n1="Paper",
    th_n2="Solarized",
    th_n3="Midnight",
    th_n4="Amber",
    th_n5="Phosphor",
    th_n6="Ocean",
    th_n7="Custom",
    th_lbg="Background:",
    th_lfg="Text:",
    th_lcur="Cursor:",
    th_note="Colours as RRGGBB in hex; typing makes them Custom.",
    th_note2="For MSH windows; ASH windows keep the MeagRE colours.",
    apply="Apply",
    close="Close",
    # alerts
    al_fontopen="[1][ Can't open the font file. ][ OK ]",
    al_fontbad="[1][ That is not a font MSTerm | can read: a MeagRE diskfont | (FONTS:topaz/8 ...) or a raw | 8x8 / 8x16 font of 2048 or | 4096 bytes. ][ OK ]",
    al_needcol="[1][ The MeagRE colours need a | colour screen (4 or more | colours). ][ OK ]",
    al_hex="[1][ Each colour is three hex | digits, 0-9 and A-F, | e.g. 05A. ][ OK ]",
    al_maxtabs="[1][ This window already has | the maximum number of tabs. ][ OK ]",
    al_nomemsh="[3][ Not enough memory for | another shell. ][ OK ]",
    al_nowin="[1][ No more windows available. ][ OK ]",
    al_aeswin="[3][ The AES has no more | windows. ][ OK ]",
    al_clip="[3][ Cannot write the clipboard | (SCRAP.TXT). ][ OK ]",
    al_ownshell="[1][ Own shell is chosen but no | program is set: MSH is | used until one is. ][ OK ]",
    al_inf="[3][ Could not write | MSTERM.INF. ][ OK ]",
    al_restart="[2][ The new settings apply to | shells started from now on. | Restart the shell in this | tab now? ][Restart|Later]",
    al_nogdos="[1][ No GDOS is loaded. | Install NVDI, SpeedoGDOS, | FSMGDOS or AMCGDOS to use | other fonts. ][ OK ]",
    al_nofonts="[1][ GDOS has no fonts to offer. | Check your ASSIGN.SYS | or font folder. ][ OK ]",
    al_quit="[2][ Quit MSTerm and end | all running shells? ][Quit|Cancel]",
    al_closewin="[2][ Close this window and | all the shells in its tabs? ][Close|Cancel]",
    al_nomem="[3][ MSTerm: not enough memory. ][ Quit ]",
    al_lowres="[3][ MSTerm needs a screen at | least 640 pixels wide. ][ Quit ]",
    # terminal messages
    tm_startdir="[cannot change to start directory %s]",
    tm_nopty="[no pseudo-tty available: using pipes, local line editing]",
    tm_restarted="[shell restarted]",
    tm_finished="[process finished - press a key to close the tab, Alt-R to restart]",
    tm_cantstart="Cannot start %s (error %ld)",
)

DE = dict(
    t_desk=" MSTerm ", t_file=" Datei ", t_edit=" Bearbeiten ", t_view=" Ansicht ",
    about="Über MSTerm...",
    newwin="Neues Fenster", newtab="Neuer Tab", closetab="Tab schließen",
    env="Umgebung...", restart="Shell neu starten", clear="Puffer löschen",
    quit="Beenden",
    copy="Kopieren", paste="Einfügen", selall="Alles auswählen",
    fsys="Systemschrift", fsys8="Systemschrift 8x8", f6x8="6x8-Schrift",
    fgdos="GDOS-Schrift...", ffile="MeagRE-Schrift...",
    inverse="Farben umkehren", mcol="MeagRE-Farben", medit="MeagRE-Farbwerte...",
    nexttab="Nächster Tab", prevtab="Voriger Tab",
    env_title="MSTerm - Shell-Umgebung",
    lab_shell="Shell-Prg:", lab_start="Start in:", lab_extra="Extra:",
    shell="Shell:", sh_msh="MSH (MiNT)", sh_ash="ASH (MeagRE)", sh_own="Eigene",
    env_note="Eigene: beliebiges Programm, startet bei Wahl. Extra: NAME=Wert ...",
    ok="OK", save="Sichern", cancel="Abbruch",
    col_title="MSTerm - MeagRE-Farben",
    col_note="MeagRE-$RGB-Werte, je Farbe 0-F",
    col_bg="Hintergrund:", col_text="Text:", col_cur="Cursor:",
    font_title="MSTerm - Konsolenschrift (GDOS)",
    font_font="Schrift:", font_size="Größe:",
    font_note="Für eine Konsole passen feste Breiten am besten.",
    pt="%d Pt", fixed="feste Breite", prop="proportional", fontof="(Schrift %d von %d)",
    ab_title="MSTerm",
    ab_line1="GEM-Konsole für MiNT und MagiC",
    ab_line2="Fenster, Tabs, VT52, Puffer,",
    ab_line3="Kopieren & Einfügen, GDOS-Schriften.",
    ab_pty="Shells laufen auf Pseudo-Terminals.",
    ab_pipe="Shells laufen über einfache Pipes.",
    ab_copy="Copyright (c) 2026 Francis C Bullen",
    al_hex6="[1][ Jede Farbe besteht aus | sechs Hex-Ziffern RRGGBB, | z.B. 1E1E2E. ][ OK ]",
    theme="Farbschema...",
    th_title="MSTerm - Farbschema",
    th_n0="System",
    th_n1="Papier",
    th_n2="Solarized",
    th_n3="Mitternacht",
    th_n4="Bernstein",
    th_n5="Phosphor",
    th_n6="Ozean",
    th_n7="Eigenes",
    th_lbg="Hintergrund:",
    th_lfg="Text:",
    th_lcur="Cursor:",
    th_note="Farben als RRGGBB (hex); Tippen macht sie zu Eigenes.",
    th_note2="Für MSH-Fenster; ASH-Fenster behalten die MeagRE-Farben.",
    apply="Anwenden",
    close="Schließen",
    al_fontopen="[1][ Die Zeichensatzdatei kann | nicht geöffnet werden. ][ OK ]",
    al_fontbad="[1][ Diesen Zeichensatz kann | MSTerm nicht lesen: nur | MeagRE-Diskfonts oder rohe | 8x8-/8x16-Zeichensätze mit | 2048 oder 4096 Bytes. ][ OK ]",
    al_needcol="[1][ Die MeagRE-Farben brauchen | einen Farbbildschirm (4 oder | mehr Farben). ][ OK ]",
    al_hex="[1][ Jede Farbe besteht aus drei | Hex-Ziffern, 0-9 und A-F, | z.B. 05A. ][ OK ]",
    al_maxtabs="[1][ Dieses Fenster hat schon | die größte Anzahl Tabs. ][ OK ]",
    al_nomemsh="[3][ Nicht genug Speicher für | eine weitere Shell. ][ OK ]",
    al_nowin="[1][ Keine weiteren Fenster | verfügbar. ][ OK ]",
    al_aeswin="[3][ Das AES hat keine Fenster | mehr frei. ][ OK ]",
    al_clip="[3][ Das Klemmbrett (SCRAP.TXT) | kann nicht geschrieben | werden. ][ OK ]",
    al_ownshell="[1][ Eigene Shell gewählt, aber | kein Programm angegeben: | bis dahin läuft MSH. ][ OK ]",
    al_inf="[3][ MSTERM.INF kann nicht | geschrieben werden. ][ OK ]",
    al_restart="[2][ Die neuen Einstellungen | gelten für neu gestartete | Shells. Die Shell in | diesem Tab neu starten? ][Neustart|Später]",
    al_nogdos="[1][ Kein GDOS geladen. | Für andere Schriften NVDI, | SpeedoGDOS, FSMGDOS oder | AMCGDOS installieren. ][ OK ]",
    al_nofonts="[1][ GDOS bietet keine | Schriften an. ASSIGN.SYS | oder Schriftordner prüfen. ][ OK ]",
    al_quit="[2][ MSTerm beenden und alle | laufenden Shells beenden? ][Beenden|Abbruch]",
    al_closewin="[2][ Dieses Fenster und alle | Shells in seinen Tabs | schließen? ][Schließen|Abbruch]",
    al_nomem="[3][ MSTerm: nicht genug | Speicher. ][ Ende ]",
    al_lowres="[3][ MSTerm braucht einen | Bildschirm mit mindestens | 640 Punkten Breite. ][ Ende ]",
    tm_startdir="[kann nicht in den Startordner %s wechseln]",
    tm_nopty="[kein Pseudo-TTY: Pipes, Zeilen werden lokal bearbeitet]",
    tm_restarted="[Shell neu gestartet]",
    tm_finished="[Prozess beendet - Taste schließt den Tab, Alt-R startet neu]",
    tm_cantstart="%s kann nicht gestartet werden (Fehler %ld)",
)

FR = dict(
    t_desk=" MSTerm ", t_file=" Fichier ", t_edit=" Edition ", t_view=" Affichage ",
    about="A propos de MSTerm...",
    newwin="Nouvelle fenêtre", newtab="Nouvel onglet", closetab="Fermer l'onglet",
    env="Environnement...", restart="Relancer le shell", clear="Effacer l'historique",
    quit="Quitter",
    copy="Copier", paste="Coller", selall="Tout sélectionner",
    fsys="Police système", fsys8="Police système 8x8", f6x8="Police 6x8",
    fgdos="Police GDOS...", ffile="Police MeagRE...",
    inverse="Inverser les couleurs", mcol="Couleurs MeagRE", medit="Régler les couleurs...",
    nexttab="Onglet suivant", prevtab="Onglet précédent",
    env_title="MSTerm - environnement du shell",
    lab_shell="Programme:", lab_start="Dossier:", lab_extra="Extra:",
    shell="Shell:", sh_msh="MSH (MiNT)", sh_ash="ASH (MeagRE)", sh_own="Autre",
    env_note="Autre: tout programme, lancé dès le choix. Extra: NOM=valeur ...",
    ok="OK", save="Sauver", cancel="Annuler",
    col_title="MSTerm - couleurs MeagRE",
    col_note="Valeurs MeagRE $RGB, 0-F par canon",
    col_bg="Fond:", col_text="Texte:", col_cur="Curseur:",
    font_title="MSTerm - police de la console (GDOS)",
    font_font="Police:", font_size="Taille:",
    font_note="Une police à chasse fixe convient le mieux.",
    pt="%d pt", fixed="chasse fixe", prop="proportionnelle", fontof="(police %d sur %d)",
    ab_title="MSTerm",
    ab_line1="Console GEM pour MiNT et MagiC",
    ab_line2="Fenêtres, onglets, VT52, historique,",
    ab_line3="copier-coller, polices GDOS.",
    ab_pty="Les shells utilisent des pseudo-terminaux.",
    ab_pipe="Les shells utilisent de simples pipes.",
    ab_copy="Copyright (c) 2026 Francis C Bullen",
    al_hex6="[1][ Chaque couleur compte six | chiffres hexa RRGGBB, | p.ex. 1E1E2E. ][ OK ]",
    theme="Thème de couleurs...",
    th_title="MSTerm - thème de couleurs",
    th_n0="Système",
    th_n1="Papier",
    th_n2="Solarized",
    th_n3="Minuit",
    th_n4="Ambre",
    th_n5="Phosphore",
    th_n6="Océan",
    th_n7="Perso",
    th_lbg="Fond:",
    th_lfg="Texte:",
    th_lcur="Curseur:",
    th_note="Couleurs en RRGGBB (hexa); la saisie choisit Perso.",
    th_note2="Pour les fenêtres MSH; ASH garde les couleurs MeagRE.",
    apply="Appliquer",
    close="Fermer",
    al_fontopen="[1][ Impossible d'ouvrir le | fichier de police. ][ OK ]",
    al_fontbad="[1][ MSTerm ne sait pas lire | cette police: seulement les | diskfonts MeagRE ou les | polices brutes 8x8 / 8x16 | de 2048 ou 4096 octets. ][ OK ]",
    al_needcol="[1][ Les couleurs MeagRE exigent | un écran couleur (4 couleurs | ou plus). ][ OK ]",
    al_hex="[1][ Chaque couleur compte trois | chiffres hexa, 0-9 et A-F, | p.ex. 05A. ][ OK ]",
    al_maxtabs="[1][ Cette fenêtre a déjà le | nombre maximal d'onglets. ][ OK ]",
    al_nomemsh="[3][ Pas assez de mémoire | pour un autre shell. ][ OK ]",
    al_nowin="[1][ Plus de fenêtre | disponible. ][ OK ]",
    al_aeswin="[3][ L'AES n'a plus de | fenêtre libre. ][ OK ]",
    al_clip="[3][ Impossible d'écrire le | presse-papiers (SCRAP.TXT). ][ OK ]",
    al_ownshell="[1][ Autre shell choisi mais | aucun programme indiqué: | MSH sert en attendant. ][ OK ]",
    al_inf="[3][ Impossible d'écrire | MSTERM.INF. ][ OK ]",
    al_restart="[2][ Les nouveaux réglages valent | pour les shells lancés | désormais. Relancer le shell | de cet onglet? ][Relancer|Plus tard]",
    al_nogdos="[1][ Aucun GDOS chargé. | Installez NVDI, SpeedoGDOS, | FSMGDOS ou AMCGDOS pour | d'autres polices. ][ OK ]",
    al_nofonts="[1][ GDOS n'offre aucune police. | Vérifiez ASSIGN.SYS ou | le dossier des polices. ][ OK ]",
    al_quit="[2][ Quitter MSTerm et arrêter | tous les shells? ][Quitter|Annuler]",
    al_closewin="[2][ Fermer cette fenêtre et | tous les shells de ses | onglets? ][Fermer|Annuler]",
    al_nomem="[3][ MSTerm: pas assez de | mémoire. ][ Quitter ]",
    al_lowres="[3][ MSTerm exige un écran | d'au moins 640 points | de large. ][ Quitter ]",
    tm_startdir="[impossible d'aller au dossier de départ %s]",
    tm_nopty="[pas de pseudo-tty: pipes, édition de ligne locale]",
    tm_restarted="[shell relancé]",
    tm_finished="[processus terminé - une touche ferme l'onglet, Alt-R relance]",
    tm_cantstart="Impossible de lancer %s (erreur %ld)",
)

IT = dict(
    t_desk=" MSTerm ", t_file=" File ", t_edit=" Modifica ", t_view=" Vista ",
    about="Informazioni su MSTerm...",
    newwin="Nuova finestra", newtab="Nuova scheda", closetab="Chiudi scheda",
    env="Ambiente...", restart="Riavvia la shell", clear="Cancella la cronologia",
    quit="Esci",
    copy="Copia", paste="Incolla", selall="Seleziona tutto",
    fsys="Font di sistema", fsys8="Font di sistema 8x8", f6x8="Font 6x8",
    fgdos="Font GDOS...", ffile="Font MeagRE...",
    inverse="Inverti i colori", mcol="Colori MeagRE", medit="Imposta colori MeagRE...",
    nexttab="Scheda seguente", prevtab="Scheda precedente",
    env_title="MSTerm - ambiente della shell",
    lab_shell="Programma:", lab_start="Avvia in:", lab_extra="Extra:",
    shell="Shell:", sh_msh="MSH (MiNT)", sh_ash="ASH (MeagRE)", sh_own="Altra",
    env_note="Altra: qualsiasi programma, avviato se scelto. Extra: NOME=valore ...",
    ok="OK", save="Salva", cancel="Annulla",
    col_title="MSTerm - colori MeagRE",
    col_note="Valori MeagRE $RGB, 0-F per canale",
    col_bg="Sfondo:", col_text="Testo:", col_cur="Cursore:",
    font_title="MSTerm - font della console (GDOS)",
    font_font="Font:", font_size="Corpo:",
    font_note="Per una console i font a passo fisso sono i migliori.",
    pt="%d pt", fixed="passo fisso", prop="proporzionale", fontof="(font %d di %d)",
    ab_title="MSTerm",
    ab_line1="Console GEM per MiNT e MagiC",
    ab_line2="Finestre, schede, VT52, cronologia,",
    ab_line3="copia e incolla, font GDOS.",
    ab_pty="Le shell usano pseudo-terminali.",
    ab_pipe="Le shell usano semplici pipe.",
    ab_copy="Copyright (c) 2026 Francis C Bullen",
    al_hex6="[1][ Ogni colore ha sei cifre | esadecimali RRGGBB, | p.es. 1E1E2E. ][ OK ]",
    theme="Tema di colori...",
    th_title="MSTerm - tema di colori",
    th_n0="Sistema",
    th_n1="Carta",
    th_n2="Solarized",
    th_n3="Mezzanotte",
    th_n4="Ambra",
    th_n5="Fosforo",
    th_n6="Oceano",
    th_n7="Personale",
    th_lbg="Sfondo:",
    th_lfg="Testo:",
    th_lcur="Cursore:",
    th_note="Colori come RRGGBB (esad.); scrivere sceglie Personale.",
    th_note2="Per le finestre MSH; ASH tiene i colori MeagRE.",
    apply="Applica",
    close="Chiudi",
    al_fontopen="[1][ Impossibile aprire il | file del font. ][ OK ]",
    al_fontbad="[1][ MSTerm non sa leggere | questo font: solo diskfont | MeagRE o font grezzi | 8x8 / 8x16 di 2048 o | 4096 byte. ][ OK ]",
    al_needcol="[1][ I colori MeagRE richiedono | uno schermo a colori (4 o | più colori). ][ OK ]",
    al_hex="[1][ Ogni colore ha tre cifre | esadecimali, 0-9 e A-F, | p.es. 05A. ][ OK ]",
    al_maxtabs="[1][ Questa finestra ha già il | numero massimo di schede. ][ OK ]",
    al_nomemsh="[3][ Memoria insufficiente | per un'altra shell. ][ OK ]",
    al_nowin="[1][ Nessuna altra finestra | disponibile. ][ OK ]",
    al_aeswin="[3][ L'AES non ha più | finestre libere. ][ OK ]",
    al_clip="[3][ Impossibile scrivere gli | appunti (SCRAP.TXT). ][ OK ]",
    al_ownshell="[1][ Scelta un'altra shell ma | nessun programma indicato: | intanto si usa MSH. ][ OK ]",
    al_inf="[3][ Impossibile scrivere | MSTERM.INF. ][ OK ]",
    al_restart="[2][ Le nuove impostazioni | valgono per le shell avviate | da ora. Riavviare la shell | di questa scheda? ][Riavvia|Dopo]",
    al_nogdos="[1][ Nessun GDOS caricato. | Installare NVDI, SpeedoGDOS, | FSMGDOS o AMCGDOS per | altri font. ][ OK ]",
    al_nofonts="[1][ GDOS non offre alcun font. | Controllare ASSIGN.SYS o | la cartella dei font. ][ OK ]",
    al_quit="[2][ Uscire da MSTerm e | chiudere tutte le shell? ][Esci|Annulla]",
    al_closewin="[2][ Chiudere questa finestra e | tutte le shell delle sue | schede? ][Chiudi|Annulla]",
    al_nomem="[3][ MSTerm: memoria | insufficiente. ][ Esci ]",
    al_lowres="[3][ MSTerm richiede uno | schermo largo almeno | 640 punti. ][ Esci ]",
    tm_startdir="[impossibile passare alla cartella iniziale %s]",
    tm_nopty="[nessun pseudo-tty: pipe, modifica della riga locale]",
    tm_restarted="[shell riavviata]",
    tm_finished="[processo terminato - un tasto chiude la scheda, Alt-R riavvia]",
    tm_cantstart="Impossibile avviare %s (errore %ld)",
)

ES = dict(
    t_desk=" MSTerm ", t_file=" Archivo ", t_edit=" Edición ", t_view=" Ver ",
    about="Acerca de MSTerm...",
    newwin="Nueva ventana", newtab="Nueva pestaña", closetab="Cerrar pestaña",
    env="Entorno...", restart="Reiniciar el shell", clear="Borrar el historial",
    quit="Salir",
    copy="Copiar", paste="Pegar", selall="Seleccionar todo",
    fsys="Fuente del sistema", fsys8="Fuente sistema 8x8", f6x8="Fuente 6x8",
    fgdos="Fuente GDOS...", ffile="Fuente MeagRE...",
    inverse="Invertir colores", mcol="Colores MeagRE", medit="Ajustar colores MeagRE...",
    nexttab="Pestaña siguiente", prevtab="Pestaña anterior",
    env_title="MSTerm - entorno del shell",
    lab_shell="Programa:", lab_start="Iniciar en", lab_extra="Extra:",
    shell="Shell:", sh_msh="MSH (MiNT)", sh_ash="ASH (MeagRE)", sh_own="Otro",
    env_note="Otro: cualquier programa, se inicia al elegirlo. Extra: NOMBRE=valor ...",
    ok="OK", save="Guardar", cancel="Cancelar",
    col_title="MSTerm - colores MeagRE",
    col_note="Valores MeagRE $RGB, 0-F por canal",
    col_bg="Fondo:", col_text="Texto:", col_cur="Cursor:",
    font_title="MSTerm - fuente de la consola (GDOS)",
    font_font="Fuente:", font_size="Tamaño:",
    font_note="Para una consola, mejor una fuente de ancho fijo.",
    pt="%d pt", fixed="ancho fijo", prop="proporcional", fontof="(fuente %d de %d)",
    ab_title="MSTerm",
    ab_line1="Consola GEM para MiNT y MagiC",
    ab_line2="Ventanas, pestañas, VT52, historial,",
    ab_line3="copiar y pegar, fuentes GDOS.",
    ab_pty="Los shells usan pseudoterminales.",
    ab_pipe="Los shells usan pipes simples.",
    ab_copy="Copyright (c) 2026 Francis C Bullen",
    al_hex6="[1][ Cada color son seis cifras | hexadecimales RRGGBB, | p.ej. 1E1E2E. ][ OK ]",
    theme="Tema de colores...",
    th_title="MSTerm - tema de colores",
    th_n0="Sistema",
    th_n1="Papel",
    th_n2="Solarized",
    th_n3="Medianoche",
    th_n4="Ambar",
    th_n5="Fósforo",
    th_n6="Océano",
    th_n7="Propio",
    th_lbg="Fondo:",
    th_lfg="Texto:",
    th_lcur="Cursor:",
    th_note="Colores en RRGGBB (hex); al escribir se elige Propio.",
    th_note2="Para ventanas MSH; ASH mantiene los colores MeagRE.",
    apply="Aplicar",
    close="Cerrar",
    al_fontopen="[1][ No se puede abrir el | archivo de la fuente. ][ OK ]",
    al_fontbad="[1][ MSTerm no sabe leer esta | fuente: solo diskfonts | MeagRE o fuentes simples | 8x8 / 8x16 de 2048 o | 4096 bytes. ][ OK ]",
    al_needcol="[1][ Los colores MeagRE exigen | una pantalla en color (4 o | más colores). ][ OK ]",
    al_hex="[1][ Cada color son tres | cifras hexadecimales, 0-9 | y A-F, p.ej. 05A. ][ OK ]",
    al_maxtabs="[1][ Esta ventana ya tiene el | máximo de pestañas. ][ OK ]",
    al_nomemsh="[3][ No hay memoria para | otro shell. ][ OK ]",
    al_nowin="[1][ No quedan ventanas | disponibles. ][ OK ]",
    al_aeswin="[3][ El AES no tiene más | ventanas libres. ][ OK ]",
    al_clip="[3][ No se puede escribir el | portapapeles (SCRAP.TXT). ][ OK ]",
    al_ownshell="[1][ Se eligió otro shell pero | no hay programa indicado: | mientras tanto se usa MSH. ][ OK ]",
    al_inf="[3][ No se puede escribir | MSTERM.INF. ][ OK ]",
    al_restart="[2][ Los nuevos ajustes valen | para los shells iniciados | desde ahora. ¿Reiniciar el | shell de esta pestaña? ][Reiniciar|Luego]",
    al_nogdos="[1][ No hay ningún GDOS. | Instale NVDI, SpeedoGDOS, | FSMGDOS o AMCGDOS para | usar otras fuentes. ][ OK ]",
    al_nofonts="[1][ GDOS no ofrece fuentes. | Revise ASSIGN.SYS o la | carpeta de fuentes. ][ OK ]",
    al_quit="[2][ ¿Salir de MSTerm y cerrar | todos los shells? ][Salir|Cancelar]",
    al_closewin="[2][ ¿Cerrar esta ventana y | todos los shells de sus | pestañas? ][Cerrar|Cancelar]",
    al_nomem="[3][ MSTerm: no hay memoria | suficiente. ][ Salir ]",
    al_lowres="[3][ MSTerm necesita una | pantalla de al menos | 640 puntos de ancho. ][ Salir ]",
    tm_startdir="[no se puede ir a la carpeta inicial %s]",
    tm_nopty="[sin pseudo-tty: pipes, edición de línea local]",
    tm_restarted="[shell reiniciado]",
    tm_finished="[proceso terminado - una tecla cierra la pestaña, Alt-R reinicia]",
    tm_cantstart="No se puede iniciar %s (error %ld)",
)

LANGS = [("", EN), ("DE", DE), ("FR", FR), ("IT", IT), ("ES", ES)]

# free strings, in this order (alerts first, then texts used at run time)
FREE = ["al_fontopen", "al_fontbad", "al_needcol", "al_hex", "al_maxtabs", "al_nomemsh",
        "al_nowin", "al_aeswin", "al_clip", "al_ownshell", "al_inf", "al_restart",
        "al_nogdos", "al_nofonts", "al_quit", "al_closewin", "al_nomem", "al_lowres",
        "al_hex6",
        "tm_startdir", "tm_nopty", "tm_restarted", "tm_finished", "tm_cantstart",
        "pt", "fixed", "prop", "fontof", "ab_pty", "ab_pipe"]

# printf conversions each free string must keep, in order
FORMATS = {"tm_startdir": ["%s"], "tm_cantstart": ["%s", "%ld"], "pt": ["%d"],
           "fontof": ["%d", "%d"]}


# ---------------------------------------------------------------- trees
class Ob:
    def __init__(self, name, type, x=0, y=0, w=0, h=1, flags=0, state=0, spec=0,
                 text=None, ted=None, kids=None):
        self.name, self.type, self.x, self.y, self.w, self.h = name, type, x, y, w, h
        self.flags, self.state, self.spec, self.text, self.ted = flags, state, spec, text, ted
        self.kids = kids or []


def ted(text, tmpl="", valid="", font=3, just=0, color=0x1100, txtlen=None):
    return dict(text=text, tmpl=tmpl, valid=valid, font=font, just=just, color=color,
                txtlen=txtlen)


def menu_tree(L, problems):
    # (title key, [(item key or None for a separator, shortcut, name)])
    menus = [
        ("t_desk", "D_DESK", [("about", "", "I_ABOUT"), (None, "", "I_DSEP")]
         + [("acc%d" % i, "", "I_ACC%d" % i) for i in range(1, 7)]),
        ("t_file", "D_FILE", [("newwin", ALT + "N", "I_NEWWIN"), ("newtab", ALT + "T", "I_NEWTAB"),
                              ("closetab", ALT + "W", "I_CLOSETAB"), (None, "", "I_FSEP0"),
                              ("env", ALT + "E", "I_ENV"), ("restart", ALT + "R", "I_RESTART"),
                              (None, "", "I_FSEP1"), ("clear", ALT + "K", "I_CLEAR"),
                              (None, "", "I_FSEP"), ("quit", ALT + "Q", "I_QUIT")]),
        ("t_edit", "D_EDIT", [("copy", ALT + "C", "I_COPY"), ("paste", ALT + "V", "I_PASTE"),
                              (None, "", "I_ESEP"), ("selall", ALT + "A", "I_SELALL")]),
        ("t_view", "D_VIEW", [("fsys", ALT + "1", "I_FSYS"), ("fsys8", ALT + "2", "I_FSYS8"),
                              ("f6x8", ALT + "3", "I_F6X8"), ("fgdos", ALT + "G", "I_FGDOS"),
                              ("ffile", ALT + "4", "I_FFILE"), (None, "", "I_VSEP"),
                              ("inverse", ALT + "I", "I_INVERSE"), ("mcol", ALT + "P", "I_MEAGRECOL"),
                              ("medit", "", "I_MEAGREEDIT"), ("theme", ALT + "H", "I_THEME"),
                              (None, "", "I_VSEP2"),
                              ("nexttab", "^Tab", "I_NEXTTAB"),
                              ("prevtab", "^" + SHIFT + "Tab", "I_PREVTAB")]),
    ]
    acc = {"acc%d" % i: "Desk Accessory %d" % i for i in range(1, 7)}
    titles, drops, x = [], [], 0
    tnames = {"t_desk": "T_DESK", "t_file": "T_FILE", "t_edit": "T_EDIT", "t_view": "T_VIEW"}
    for tkey, dname, items in menus:
        t = L[tkey]
        titles.append(Ob(tnames[tkey], G_TITLE, x, 0, len(t), 0x0301, text=t))
        # item texts: "  label   shortcut "
        lab = [(L.get(k) or acc.get(k)) if k else None for k, s, n in items]
        sc = [s for k, s, n in items]
        # the shortcuts line up in a column after the longest label that
        # has one; a label without a shortcut may run into that column
        sw = max(len(s) for s in sc)
        lw = max([len(a) for a, s in zip(lab, sc) if a and s] or [0])
        w = max([2 + lw + 2 + sw + 1 if sw else 0]
                + [2 + len(a) + 1 for a, s in zip(lab, sc) if a and not s])
        if dname == "D_DESK":
            w = max(w, 22)
        kids = []
        for i, (k, s, n) in enumerate(items):
            if k is None:
                kids.append(Ob(n, G_STRING, 0, i, w, 1, state=DISABLED, text="-" * w))
            else:
                txt = ("  " + lab[i].ljust(lw) + "  " + s.rjust(sw) + " ") if s else \
                    ("  " + lab[i]).ljust(w)
                if dname == "D_DESK":
                    txt = txt.rstrip().ljust(w - 2)
                kids.append(Ob(n, G_STRING, 0, i, w, 1, text=txt))
        dx = 2 + x
        if dname == "D_DESK":
            dx = 2
        if dx + w > 80:
            dx = 80 - w                       # keep it on a 640 pixel screen
        drops.append(Ob(dname, G_BOX, dx, 0, w, len(items), spec=0x00FF1100, kids=kids))
        x += len(t)
    if x + 2 > 80:
        problems.append("menu bar is %d characters wide" % (x + 2))
    # the saved background of a drop-down must fit a quarter of the screen
    for d in drops:
        pw = d.w * 8 + 2 * 3                    # outline and shadow
        for mode, planes, ch in (("ST medium", 2, 8), ("ST high", 1, 16)):
            words = (pw + 15) // 16 + 1
            need = words * 2 * planes * (d.h * ch + 6)
            WORST[0] = max(WORST[0], need)
            if need > 8000:
                problems.append("%s drop-down needs %d bytes of menu buffer in %s (8000)"
                                % (d.name, need, mode))
    active = Ob("M_ACTIVE", G_IBOX, 2, 0, x, 0x0301, kids=titles)
    bar = Ob("M_BAR", G_BOX, 0, 0, 80, 0x0201, spec=0x00001100, kids=[active])
    screen = Ob("M_SCREEN", G_IBOX, 0, 0x0301, 80, 19, kids=drops)
    return Ob("M_ROOT", G_IBOX, 0, 0, 80, 25, kids=[bar, screen])


def button(name, text, x, y, w=None, flags=SELECTABLE | EXIT, look=FL3DACT, state=0):
    return Ob(name, G_BUTTON, x, y, w or max(len(text) + 4, 8), 1,
              flags=flags | look, state=state, text=text)


def right_buttons(specs, right, y):
    """buttons ending at column right, 2 apart; specs = (name, text, flags)"""
    obs, x = [], right
    for name, text, flags in reversed(specs):
        w = max(len(text) + 4, 8)
        x -= w
        obs.insert(0, button(name, text, x, y, w, flags))
        x -= 2
    return obs


def dialog(name, w, h, kids):
    return Ob(name, G_BOX, 0, 0, w, h, flags=FL3DBAK, state=OUTLINED, spec=0x00021100, kids=kids)


WORST = [0]
SLEN = 64                                  # length of a setting (msterm.c)


def env_tree(L):
    w = SLEN + 14
    kids = [Ob("DL_TITLE", G_STRING, 2, 1, len(L["env_title"]), 1, text=L["env_title"])]
    labels = ["PATH:", "HOME:", "MANPATH:", "PAGER:", L["lab_shell"], L["lab_start"], L["lab_extra"]]
    # the editable fields first (their numbers follow each other), then
    # their labels: plain strings, so only the fields themselves look like
    # input lines on a 3D background
    for i in range(len(labels)):
        kids.append(Ob("DL_F%d" % i, G_FTEXT, 13, 3 + i, SLEN, 1, flags=EDITABLE,
                       ted=ted("", "_" * SLEN, "X" * SLEN, txtlen=SLEN + 1)))
    for i, lab in enumerate(labels):
        kids.append(Ob("DL_L%d" % i, G_STRING, 2, 3 + i, len(lab), 1, text=lab))
    y = len(labels) + 4
    kids.append(Ob("DL_PLABEL", G_STRING, 2, y, len(L["shell"]), 1, text=L["shell"]))
    x = 4 + len(L["shell"])
    for name, key in (("DL_PMINT", "sh_msh"), ("DL_PMEAGRE", "sh_ash"), ("DL_POWN", "sh_own")):
        b = button(name, L[key], x, y, flags=SELECTABLE | RBUTTON, look=FL3DIND)
        kids.append(b)
        x += b.w + 2
    kids.append(Ob("DL_NOTE", G_STRING, 2, y + 2, len(L["env_note"]), 1, text=L["env_note"]))
    kids += right_buttons([("DL_OK", L["ok"], SELECTABLE | DEFAULT | EXIT),
                           ("DL_SAVE", L["save"], SELECTABLE | EXIT),
                           ("DL_CANCEL", L["cancel"], SELECTABLE | EXIT)], w - 2, y + 4)
    return dialog("DL_BOX", w, y + 6, kids)


def colour_tree(L):
    labs = [L["col_bg"], L["col_text"], L["col_cur"]]
    lw = max(len(a) for a in labs) + 1
    w = max(44, len(L["col_title"]) + 4, len(L["col_note"]) + 4)
    kids = [Ob("CD_TITLE", G_STRING, 2, 1, len(L["col_title"]), 1, text=L["col_title"]),
            Ob("CD_NOTE", G_STRING, 2, 2, len(L["col_note"]), 1, text=L["col_note"])]
    for i, name in enumerate(("CD_BG", "CD_TEXT", "CD_CUR")):
        kids.append(Ob(name, G_FTEXT, 4 + lw, 4 + i, 4, 1, flags=EDITABLE,
                       ted=ted("", "$___", "XXX", txtlen=4)))
    for i, (name, lab) in enumerate(zip(("CD_LBG", "CD_LTEXT", "CD_LCUR"), labs)):
        kids.append(Ob(name, G_STRING, 4, 4 + i, len(lab), 1, text=lab))
    kids.append(button("CD_WB13", "Workbench 1.3", 4, 8, 17))
    kids.append(button("CD_WB20", "Workbench 2.0", 23, 8, 17))
    kids += right_buttons([("CD_OK", L["ok"], SELECTABLE | DEFAULT | EXIT),
                           ("CD_CANCEL", L["cancel"], SELECTABLE | EXIT)], w - 2, 11)
    return dialog("CD_BOX", w, 13, kids)


def font_tree(L):
    lw = max(len(L["font_font"]), len(L["font_size"])) + 1
    x0 = 2 + lw + 1
    w = max(48, x0 + 38, len(L["font_title"]) + 4, len(L["font_note"]) + 4)
    kids = [Ob("FD_TITLE", G_STRING, 2, 1, len(L["font_title"]), 1, text=L["font_title"]),
            Ob("FD_FLABEL", G_STRING, 2, 3, len(L["font_font"]), 1, text=L["font_font"]),
            button("FD_PREV", "\x04", x0, 3, 3, flags=TOUCHEXIT),
            Ob("FD_NAME", G_BUTTON, x0 + 4, 3, 30, 1, flags=FL3DBAK, text=" " * 29),
            button("FD_NEXT", "\x03", x0 + 35, 3, 3, flags=TOUCHEXIT),
            Ob("FD_SLABEL", G_STRING, 2, 5, len(L["font_size"]), 1, text=L["font_size"]),
            button("FD_MINUS", "-", x0, 5, 3, flags=TOUCHEXIT),
            Ob("FD_SIZE", G_BUTTON, x0 + 4, 5, 10, 1, flags=FL3DBAK, text=" " * 11),
            button("FD_PLUS", "+", x0 + 15, 5, 3, flags=TOUCHEXIT),
            Ob("FD_KIND", G_STRING, x0 + 4, 7, w - x0 - 6, 1, text=" " * 39),
            Ob("FD_NOTE", G_STRING, 2, 8, len(L["font_note"]), 1, text=L["font_note"])]
    kids += right_buttons([("FD_OK", L["ok"], SELECTABLE | DEFAULT | EXIT),
                           ("FD_CANCEL", L["cancel"], SELECTABLE | EXIT)], w - 2, 10)
    return dialog("FD_BOX", w, 12, kids)


def about_tree(L):
    lines = [L["ab_line1"], L["ab_line2"], L["ab_line3"], L["ab_pty"], L["ab_pipe"], L["ab_copy"]]
    w = max(40, max(len(s) for s in lines) + 6)

    def centred(name, text, y, font=3):
        return Ob(name, G_TEXT, 1, y, w - 2, 1,
                  ted=ted(text, "", "", font=font, just=2, color=0x1100))
    kids = [centred("AB_TITLE", L["ab_title"], 1),
            centred("AB_LINE1", L["ab_line1"], 3),
            centred("AB_LINE2", L["ab_line2"], 5),
            centred("AB_LINE3", L["ab_line3"], 6),
            centred("AB_MODE", " " * max(len(L["ab_pty"]), len(L["ab_pipe"])), 8),
            centred("AB_COPY", L["ab_copy"], 10)]
    kids[0].state = 0
    b = button("AB_OK", L["ok"], 0, 12, flags=SELECTABLE | DEFAULT | EXIT)
    b.x = (w - b.w) // 2
    kids.append(b)
    return dialog("AB_BOX", w, 14, kids)


def theme_tree(L):
    names = [L["th_n%d" % i] for i in range(8)]
    bw = max(len(n) for n in names) + 4
    labs = [L["th_lbg"], L["th_lfg"], L["th_lcur"]]
    lw = max(len(a) for a in labs) + 1
    pw = 28                                   # the preview
    w = max(2 + 2 * bw + 2 + 2 + pw + 2, len(L["th_note"]) + 4, len(L["th_note2"]) + 4,
            len(L["th_title"]) + 4)
    kids = [Ob("TH_TITLE", G_STRING, 2, 1, len(L["th_title"]), 1, text=L["th_title"])]
    for i, n in enumerate(names):
        kids.append(button("TH_T%d" % i, n, 2 + (i // 4) * (bw + 2), 3 + 2 * (i % 4), bw,
                           flags=SELECTABLE | RBUTTON, look=FL3DIND))
    for i, name in enumerate(("TH_BG", "TH_FG", "TH_CUR")):
        kids.append(Ob(name, G_FTEXT, 2 + lw + 1, 11 + i, 7, 1, flags=EDITABLE,
                       ted=ted("", "#______", "XXXXXX", txtlen=7)))
    for i, (name, lab) in enumerate(zip(("TH_LBG", "TH_LFG", "TH_LCUR"), labs)):
        kids.append(Ob(name, G_STRING, 2, 11 + i, len(lab), 1, text=lab))
    kids.append(Ob("TH_PREVIEW", G_BOX, w - pw - 2, 3, pw, 11, spec=0x00FF1101))
    kids.append(Ob("TH_NOTE", G_STRING, 2, 15, len(L["th_note"]), 1, text=L["th_note"]))
    kids.append(Ob("TH_NOTE2", G_STRING, 2, 16, len(L["th_note2"]), 1, text=L["th_note2"]))
    kids += right_buttons([("TH_APPLY", L["apply"], SELECTABLE | DEFAULT | EXIT),
                           ("TH_SAVE", L["save"], SELECTABLE | EXIT),
                           ("TH_CLOSE", L["close"], SELECTABLE | EXIT)], w - 2, 18)
    return dialog("TH_BOX", w, 20, kids)


TREES = [("TR_MENU", menu_tree), ("TR_ENV", env_tree), ("TR_COLOUR", colour_tree),
         ("TR_FONT", font_tree), ("TR_ABOUT", about_tree), ("TR_THEME", theme_tree)]


# ---------------------------------------------------------------- checks
def check_alert(key, s, problems):
    try:
        assert s[0] == "[" and s[2:4] == "][" and s.endswith("]")
        body, buttons = s[4:-1].split("][")
    except (AssertionError, ValueError):
        problems.append("%s: not an alert" % key)
        return
    lines = body.split("|")
    if len(lines) > 5:
        problems.append("%s: %d lines (5 at most)" % (key, len(lines)))
    for ln in lines:
        if len(ln) > 30 + 2:               # the spaces round the text don't count
            problems.append("%s: line '%s' is %d characters (30)" % (key, ln, len(ln.strip())))
        elif len(ln.strip()) > 30:
            problems.append("%s: line '%s' is %d characters (30)" % (key, ln, len(ln.strip())))
    bl = buttons.split("|")
    if len(bl) > 3:
        problems.append("%s: %d buttons (3 at most)" % (key, len(bl)))
    for b in bl:
        if len(b) > 10:
            problems.append("%s: button '%s' is %d characters (10)" % (key, b, len(b)))


def check_tree(root, problems):
    if root.name == "M_ROOT":
        return
    if root.w > 78 or root.h > 23:
        problems.append("%s is %dx%d characters (78x23 at most)" % (root.name, root.w, root.h))
    for k in root.kids:
        if k.x + k.w > root.w or k.y + (k.h & 0xff) > root.h:
            problems.append("%s.%s sticks out of the dialog (%d+%d > %d)"
                            % (root.name, k.name, k.x, k.w, root.w))
    kids = sorted(root.kids, key=lambda o: (o.y, o.x))
    for a in kids:
        for b in kids:
            if a is not b and a.y == b.y and a.x < b.x and a.x + a.w > b.x:
                problems.append("%s: %s and %s overlap" % (root.name, a.name, b.name))


def check_formats(key, s, problems):
    want = FORMATS.get(key, [])
    got = []
    i = 0
    while i < len(s):
        if s[i] == "%":
            j = i + 1
            while j < len(s) and s[j] in "-0123456789l":
                j += 1
            conv = s[i:j + 1]
            if conv != "%%":
                got.append(conv.replace("-", "").lstrip("%").lstrip("0123456789"))
            i = j + 1
        else:
            i += 1
    if [g for g in got] != [w.lstrip("%") for w in want]:
        problems.append("%s: conversions %s, expected %s" % (key, got, want))


# ---------------------------------------------------------------- writer
def flatten(root):
    obs = []

    def walk(o, parent):
        idx = len(obs)
        obs.append([o, -1, -1, -1])
        first = last = -1
        for k in o.kids:
            ki = walk(k, idx)
            if first < 0:
                first = ki
            else:
                obs[last][1] = ki
            last = ki
        obs[idx][2], obs[idx][3] = first, last
        if last >= 0:
            obs[last][1] = idx
        return idx
    walk(root, -1)
    obs[0][1] = -1
    return obs


def build(L):
    problems = []
    for k in EN:
        if k not in L:
            problems.append("missing text %s" % k)
    for k in FREE:
        if k.startswith("al_"):
            check_alert(k, L[k], problems)
        check_formats(k, L[k], problems)
    for k in ("lab_shell", "lab_start", "lab_extra"):
        if len(L[k]) > 10:
            problems.append("%s '%s' is longer than 10" % (k, L[k]))
    trees = []
    for tname, fn in TREES:
        root = fn(L, problems) if fn is menu_tree else fn(L)
        check_tree(root, problems)
        trees.append((tname, flatten(root)))
    return trees, problems


def write_rsc(path, L, trees):
    strings = bytearray()

    def addstr(s):
        off = len(strings)
        strings.extend(atari(s) + b"\0")
        return off
    # pass 1: strings and TEDINFOs
    hdr = 36
    teds, objrecs = [], []
    for tname, obs in trees:
        for o, nxt, head, tail in obs:
            if o.type in STR_TYPES:
                spec = ("str", addstr(o.text))
            elif o.type in TED_TYPES:
                t = o.ted
                txtlen = t["txtlen"] or len(t["text"]) + 1
                text = t["text"] + "\0" * (txtlen - len(t["text"]) - 1)
                p_text = addstr(text)
                p_tmpl = addstr(t["tmpl"])
                p_valid = addstr(t["valid"])
                teds.append((p_text, p_tmpl, p_valid, t["font"], t["just"], t["color"],
                             txtlen, len(t["tmpl"]) + 1))
                spec = ("ted", len(teds) - 1)
            else:
                spec = ("val", o.spec)
            objrecs.append((o, nxt, head, tail, spec))
    if len(strings) & 1:
        strings.append(0)
    # free strings
    frstr_offs = [addstr(L[k]) for k in FREE]
    if len(strings) & 1:
        strings.append(0)
    o_string = hdr
    o_object = o_string + len(strings)
    o_tedinfo = o_object + 24 * len(objrecs)
    o_trindex = o_tedinfo + 28 * len(teds)
    o_frstr = o_trindex + 4 * len(trees)
    end = o_frstr + 4 * len(FREE)

    out = bytearray()
    out += struct.pack(">18H", 0, o_object, o_tedinfo, end, end, o_frstr, o_string, end, end,
                       o_trindex, len(objrecs), len(trees), len(teds), 0, 0, len(FREE), 0, end)
    out += strings
    # mark the last object of every tree
    lastob = set()
    n = 0
    for tname, obs in trees:
        n += len(obs)
        lastob.add(n - 1)
    for i, (o, nxt, head, tail, spec) in enumerate(objrecs):
        flags = o.flags | (LASTOB if i in lastob else 0)
        kind, v = spec
        if kind == "str":
            s = o_string + v
        elif kind == "ted":
            s = o_tedinfo + 28 * v
        else:
            s = v
        out += struct.pack(">hhhHHHIHHHH", nxt, head, tail, o.type, flags, o.state, s,
                           o.x, o.y, o.w, o.h)
    for p_text, p_tmpl, p_valid, font, just, color, txtlen, tmplen in teds:
        out += struct.pack(">IIIhhhHhhhh", o_string + p_text, o_string + p_tmpl,
                           o_string + p_valid, font, 0, just, color, 0, 0, txtlen, tmplen)
    t0 = 0
    for tname, obs in trees:
        out += struct.pack(">I", o_object + 24 * t0)
        t0 += len(obs)
    for off in frstr_offs:
        out += struct.pack(">I", o_string + off)
    assert len(out) == end, (len(out), end)
    if end > 32767:
        raise SystemExit("mkrsc: %s is over 32 KB" % path)
    with open(path, "wb") as f:
        f.write(out)


def write_header(path, trees):
    lines = ["/* msterm_r.h - MSTerm's resource numbers, made by tools/mkrsc.py:",
             " * don't edit; change the script and run it again. */",
             "#ifndef MSTERM_R_H", "#define MSTERM_R_H", ""]
    for i, (tname, obs) in enumerate(trees):
        lines.append("#define %-14s %d" % (tname, i))
    for tname, obs in trees:
        lines.append("")
        lines.append("/* %s */" % tname)
        for i, (o, nxt, head, tail) in enumerate(obs):
            lines.append("#define %-14s %d" % (o.name, i))
        lines.append("#define %-14s %d" % (tname[3:] + "_COUNT", len(obs)))
    lines.append("")
    lines.append("/* free strings (alerts and texts) */")
    for i, k in enumerate(FREE):
        name = k.upper() if k[:3] in ("al_", "tm_") else "FS_" + k.upper()
        lines.append("#define %-14s %d" % (name, i))
    lines += ["", "#endif", ""]
    text = "\n".join(lines)
    if os.path.exists(path) and open(path).read() == text:
        return
    with open(path, "w") as f:
        f.write(text)


def main():
    if len(sys.argv) < 2:
        raise SystemExit("usage: mkrsc.py OUTDIR [HEADERDIR]")
    outdir = sys.argv[1]
    hdir = sys.argv[2] if len(sys.argv) > 2 else None
    names = None
    bad = False
    built = []
    for suffix, L in LANGS:
        trees, problems = build(L)
        sig = [[o.name for o, a, b, c in obs] for t, obs in trees]
        if names is None:
            names = sig
        elif sig != names:
            problems.append("objects differ from English")
        if problems:
            bad = True
            for p in problems:
                print("mkrsc: %s: %s" % (suffix or "EN", p), file=sys.stderr)
        built.append((suffix, L, trees))
    if bad:
        raise SystemExit(1)
    for suffix, L, trees in built:
        write_rsc(os.path.join(outdir, "MSTERM%s.RSC" % suffix), L, trees)
    if hdir:
        write_header(os.path.join(hdir, "msterm_r.h"), built[0][2])


if __name__ == "__main__":
    main()
