Host-Tests für den XML-Teil von Core0
=====================================

Zweck
-----
Die Tests übersetzen xml_lexer.c, xml_parser_funcs.c, xml_parser_main.c,
xml_feeder.c, gui_editdef.c und circbuf.c unverändert für den PC und prüfen
Lexer, Parser, I2C-Feeder und die Beispieldateien in XML/XML-Examples.
Hardware und CrossWorks sind nicht nötig. Die Test-IDs entsprechen dem
Umbauplan (analyse/XML-Umbauplan.md, Abschnitt 7).

  LEX   Ereignisse des Lexers, auch bei Eingabe Zeichen für Zeichen
  PAR   Parser: GUI-Aufrufe und Fehlermeldungen
  BP    höchstens eine IPC-Nachricht je Lexer-Ereignis, BUSY-Flag
  FED   I2C-Feeder: Paketlänge, 0x04, abgebrochene Pakete, GET_DP,
        Ausgabepuffer, PARSER_RESET, Überlauf
  DPS   Datenpunkt setzen (I2C_CMD_SET_DP)
  INT   jede Beispieldatei, gesendet wie vom Raspi (i2c.gz: Reset, 32-Byte-
        Pakete, Statusabfrage dazwischen, 0x04 am Ende), dazu mit Paketgrößen
        1, 7 und 64, die das gleiche Ergebnis liefern müssen. INT_15 alle
        Dateien hintereinander, INT_16 10.000 Zufallseingaben.

Ergebnis eines Laufs (expected/<datei>.txt, von Hand erstellt):
  NEW <elem>                 GUI_Edit_SetUsedBits (Beginn eines Elements)
  SET <elem> <attr>=<wert>   GUI_Edit_SetItem
  SEND <elem>                GUI_new_or_update_entry_Core0 (IPC an Core1)
  --
  ERR <text>                 Meldung "XML <text>" an den I2C-Master
  OUT <text>                 sonstiger Text, die Versionszeile als OUT <version>

Das tatsächliche Ergebnis steht nach jedem Lauf in out/<datei>.txt.
GUI_Edit_SetItem ist ein Mock und nimmt jeden Wert an, die Prüfung der Werte
selbst (Zahlen, Farben, Fonts) ist nicht Teil dieser Tests.

Bauen und ausführen
-------------------
Ein normaler 64-Bit-gcc genügt. Gebraucht wird der LVGL-Baum in ../../lvgl
(nur die Header, wegen gui_def.h).

  Linux:    make                 (baut und startet, mit ASan und UBSan)
            make SAN=            ohne Sanitizer
            make run T=PAR_1     nur Tests, deren ID "PAR_1" enthält
            make CFLAGS_EXTRA=-DDEBUG_PARSER=3   mit Debugausgaben übersetzen

Der Exit-Code ist 0, wenn alle Tests bestanden sind.
