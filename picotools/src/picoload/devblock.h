/*******************************************************************************
 * @file    devblock.h
 * @brief   Bildet die Geraetezeilen fuer [I2C] in mqdisplay.cfg aus der
 *          vorhandenen cfg und den Picos am USB.
 *
 * Die Ausgabe ersetzt ohne Aenderung alle Zeilen, die mit "Device" beginnen:
 *
 * - Steht die ID eines Pico schon als DeviceSerial in der cfg, bleibt die Zeile.
 * - Passt genau ein Pico am USB zu einer Zeile mit DeviceAddr, bekommt sie
 *   stattdessen DeviceSerial. Name und DeviceID bleiben.
 * - Displays, die nicht am USB sind, bleiben, wie sie sind.
 * - Ein unbekannter Pico bekommt die naechste freie DeviceID und den Namen
 *   Pico_ mit den letzten 4 Ziffern seiner ID.
 * - Haben mehrere Picos die Adresse einer Zeile, wird nicht geraten: Alle
 *   bekommen neue Namen, die alte Zeile bleibt als Kommentar stehen.
 *
 * Alles andere in der Ausgabe ist ein Kommentar mit ';'.
*******************************************************************************/
#ifndef DEVBLOCK_H
#define DEVBLOCK_H

#include "devcfg.h"

#include <stdio.h>

/*******************************************************************************
 * @brief   Gibt den Block aus.
 * @param   out   Ausgabe
 * @param   path  Name der cfg-Datei fuer den Kommentar
 * @param   cfg   Geraetezeilen der cfg
 * @param   ncfg  Anzahl
 * @param   usb   IDs der Picos am USB
 * @param   nusb  Anzahl
*******************************************************************************/
void devblock_print(FILE *out, const char *path, const DevCfg *cfg, int ncfg,
                    char usb[][PICO_ID_LEN], int nusb);

#endif /* DEVBLOCK_H */
