/*******************************************************************************
 * @file    convert.h
 * @brief   Feld "Umrechnung" aus [Identifiers]: Rohwert skalieren und mit
 *          einer Formel umrechnen.
 *
 * Die Umrechnung besteht aus zwei optionalen Teilen, getrennt durch ';':
 * @code
 * scalefactor=2                                      1.6  -> 160
 * scalefactor=-3                                     4500 -> 5
 * outval=(inval+40) << 8                             2.9  -> 10752
 * scalefactor=3; outval=(inval > 1600 ? 0xff0000 : 0x00ff00)
 * @endcode
 *
 * Ablauf:
 *  -# scalefactor ist ein Exponent zur Basis 10. Das Komma wird direkt im
 *     Text verschoben, es entstehen also keine Rundungsfehler.
 *  -# Mit scalefactor wird auf eine ganze Zahl gerundet, genau ,5 vom
 *     Nullpunkt weg (0.5 -> 1, -0.5 -> -1). Ohne scalefactor zaehlt nur der
 *     ganzzahlige Teil. Das Ergebnis ist inval.
 *  -# Die Formel rechnet mit int32_t und liefert outval. Ohne Formel ist
 *     outval = inval.
 *
 * Erlaubt sind inval, Dezimal- und Hexzahlen, Klammern und die Operatoren
 * + - * / % << >> < <= > >= == != & ^ | ~ ! && || ?: mit dem Vorrang von C.
 * Hexzahlen duerfen alle 32 Bit nutzen (0xffffffff ist -1). Namen sind
 * nicht case-sensitiv.
 *
 * Datumsfunktionen machen aus einer Unix-Zeit in Sekunden ($UNIXTIME) eine
 * Zahl in Ortszeit mit Sommerzeit:
 * @code
 * HOUR(x) 0..23   MINUTE(x) 0..59   SECOND(x) 0..59 (60 bei Schaltsekunden)
 * DAY(x)  1..31   MONTH(x)  1..12   YEAR(x)   z.B. 2026
 * WDAY(x) 0..6    0 = Sonntag, 1 = Montag, ... 6 = Samstag
 * outval=HOUR(inval)*60+MINUTE(inval)
 * @endcode
 *
 * Fehler beim Rechnen (Division durch 0, Ueberlauf, Schiebeweite ausserhalb
 * 0..31, Rohwert keine Zahl oder zu gross) liefern keinen Wert. << schiebt
 * wie bei uint32_t, herausgeschobene Bits sind kein Fehler. Bei && || ?:
 * wird wie in C nur der benoetigte Teil ausgewertet.
*******************************************************************************/
#ifndef MQD_CONVERT_H
#define MQD_CONVERT_H

#include <stdint.h>

/*******************************************************************************
 * @brief   Prueft die Schreibweise einer Umrechnung.
 * @param   def  Umrechnung
 * @param   err  Ergebnis: Fehlertext, nur bei Fehler gesetzt
 * @return  0 wenn gueltig, -1 wenn nicht
*******************************************************************************/
int convert_check(const char *def, const char **err);

/*******************************************************************************
 * @brief   Rechnet einen Rohwert um.
 * @param   def  Umrechnung, "" liefert den ganzzahligen Teil
 * @param   raw  Rohwert als Text, z.B. "1.35825526714325"
 * @param   out  Ergebnis: outval
 * @param   err  Ergebnis: Fehlertext, nur bei Fehler gesetzt
 * @return  0 bei Erfolg, -1 wenn es keinen Wert gibt
*******************************************************************************/
int convert_apply(const char *def, const char *raw, int32_t *out, const char **err);

#endif /* MQD_CONVERT_H */
