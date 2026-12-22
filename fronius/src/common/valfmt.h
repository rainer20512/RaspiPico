/*******************************************************************************
 * @file    valfmt.h
 * @brief   printf-artige Formatierung von Rohwerten (FormatStr).
 *
 * Ein FormatStr enthaelt genau eine Umwandlung, davor und dahinter
 * beliebigen Text; "%%" steht fuer ein Prozentzeichen. Beispiele:
 * @code
 * %.1f W        296.145843505859  ->  296.1 W
 * %6.2f A       0.586927          ->    0.59 A
 * %d Wh         109.4             ->  109 Wh        (gerundet)
 * %08.3f        3.14159           ->  0003.142
 * %x            255               ->  ff
 * Modell: %s    Smartmeter IP     ->  Modell: Smartmeter IP
 * %.0f %%       97.6              ->  98 %
 * @endcode
 * Erlaubte Umwandlungen: d i u x X o (ganzzahlig, der Wert wird
 * gerundet), f F e E g G a A (Gleitkomma) und s (Text). Erlaubt sind
 * Flags (- + Leerzeichen # 0), Breite und Genauigkeit als Zahl; Laengen
 * wie l oder ll werden ignoriert. Nicht erlaubt sind '*', n, p, c und
 * mehr als eine Umwandlung.
*******************************************************************************/
#ifndef VALFMT_H
#define VALFMT_H

#include <stddef.h>

/*******************************************************************************
 * @brief   Prueft einen FormatStr.
 * @param   fmt  FormatStr
 * @return  0 wenn gueltig, -1 wenn nicht
*******************************************************************************/
int valfmt_check(const char *fmt);

/*******************************************************************************
 * @brief   Formatiert einen Rohwert.
 *
 * Ist fmt leer oder ungueltig, oder ist der Wert fuer eine
 * Zahlen-Umwandlung keine Zahl, wird der Rohwert unveraendert kopiert.
 *
 * @param   fmt   FormatStr (darf leer sein)
 * @param   raw   Rohwert als Text, z.B. "296.145843505859"
 * @param   out   Ergebnis
 * @param   size  Groesse von out
 * @return  0 wenn formatiert, -1 wenn der Rohwert kopiert wurde
*******************************************************************************/
int valfmt_format(const char *fmt, const char *raw, char *out, size_t size);

#endif /* VALFMT_H */
