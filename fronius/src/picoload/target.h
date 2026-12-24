/*******************************************************************************
 * @file    target.h
 * @brief   Sucht den gewuenschten Pico und schaltet ihn um. Angesprochen wird
 *          immer nur der Pico mit genau dieser ID.
*******************************************************************************/
#ifndef TARGET_H
#define TARGET_H

#include "devcfg.h"
#include "pico_usb.h"
#include "picotool.h"

#include <stdio.h>

#define TARGET_MAX  (PICOTOOL_MAX + PICO_USB_MAX + 1)   /**< so viele Picos hoechstens */

/*******************************************************************************
 * @brief   Sucht alle Picos am USB, im BOOTSEL-Modus und mit laufender
 *          Firmware. Keiner wird umgeschaltet.
 * @param   tool  Programm picotool
 * @param   dev   Ergebnis, TARGET_MAX Eintraege
 * @return  Anzahl, -1 wenn picotool nicht startet (gemeldet)
*******************************************************************************/
int target_scan(const char *tool, PicoDevice *dev);

/*******************************************************************************
 * @brief   Sucht das gewuenschte Display unter den gefundenen Picos. Einer ohne
 *          Firmware ist nicht dabei (siehe picotool_present()), nach ihm wird
 *          gefragt, wenn die ID bekannt ist.
 * @param   tool    Programm picotool
 * @param   target  DeviceName, ID oder I2C-Adresse
 * @param   dev     Picos von target_scan(), einer kann dazukommen
 * @param   n       Anzahl
 * @param   cfg     Geraetezeilen
 * @param   ncfg    Anzahl
 * @return  Index in dev, -1 wenn es fehlt oder nicht eindeutig ist (gemeldet)
*******************************************************************************/
int target_find(const char *tool, const char *target, PicoDevice *dev, int n, const DevCfg *cfg, int ncfg);

/*******************************************************************************
 * @brief   Gibt Picos aus, einen je Zeile.
 * @param   dev     Picos
 * @param   n       Anzahl
 * @param   cfg     Geraetezeilen
 * @param   ncfg    Anzahl
 * @param   prefix  Anfang jeder Zeile
 * @param   out     Ausgabe
*******************************************************************************/
void target_print(const PicoDevice *dev, int n, const DevCfg *cfg, int ncfg, const char *prefix, FILE *out);

/*******************************************************************************
 * @brief   Schaltet einen Pico mit laufender Firmware in den BOOTSEL-Modus und
 *          wartet, bis er dort erscheint.
 * @param   tool  Programm picotool
 * @param   dev   Pico, bekommt die Groesse des Flash
 * @return  0 bei Erfolg, -1 bei Fehler (gemeldet)
*******************************************************************************/
int target_to_bootsel(const char *tool, PicoDevice *dev);

/*******************************************************************************
 * @brief   Wartet nach dem Neustart, bis der Pico wieder am USB ist.
 * @param   id  ID des Pico
 * @return  0 bei Erfolg, -1 nach Ablauf der Wartezeit
*******************************************************************************/
int target_wait_usb(const char *id);

#endif /* TARGET_H */
