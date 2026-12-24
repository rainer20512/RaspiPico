/*******************************************************************************
 * @file    layout.h
 * @brief   Liest ein Layout (XML-Datei) und laedt es auf ein Pico-Display. Von
 *          i2csetup und picoload benutzt.
*******************************************************************************/
#ifndef LAYOUT_H
#define LAYOUT_H

#include "pico_i2c.h"

#define LAYOUT_LOCK_MS  15000   /**< so lange auf eine belegte Verbindung warten */
#define LAYOUT_BAD_VERSION  1   /**< layout_check(): Firmware passt nicht        */

/*******************************************************************************
 * @brief   Liest eine XML-Datei ganz ein und kuerzt den Leerraum.
 * @param   path  Dateiname
 * @param   len   Ergebnis: Laenge, nie 0
 * @return  Inhalt (mit free() freigeben) oder NULL, Fehler ist gemeldet
*******************************************************************************/
char *layout_read(const char *path, size_t *len);

/*******************************************************************************
 * @brief   Prueft und zeigt die Version der Firmware.
 * @param   bus   Verbindung, gesperrt
 * @param   addr  7-Bit-Adresse
 * @param   name  Adresse oder ID fuer Meldungen
 * @return  PICO_OK, PICO_ERR_... oder LAYOUT_BAD_VERSION, Fehler sind gemeldet
*******************************************************************************/
int layout_check(PicoBus *bus, int addr, const char *name);

/*******************************************************************************
 * @brief   Wartet nach einem Neustart, bis Core1 sich bei Core0 gemeldet hat.
 *          Vorher kennt der Parser weder Bilder noch Schriften. Zu erkennen ist
 *          das nur an der Startmeldung des Parsers, solange steht dort "LVGL V?".
 * @param   bus   Verbindung, gesperrt
 * @param   addr  7-Bit-Adresse
 * @param   name  Adresse oder ID fuer Meldungen
 * @return  0 bei Erfolg, -1 bei Fehler (gemeldet)
*******************************************************************************/
int layout_wait_core1(PicoBus *bus, int addr, const char *name);

/*******************************************************************************
 * @brief   Laedt das Layout. Meldungen des Pico erscheinen auf stderr.
 * @param   bus   Verbindung, gesperrt
 * @param   addr  7-Bit-Adresse
 * @param   name  Adresse oder ID fuer Meldungen
 * @param   path  Dateiname fuer Meldungen
 * @param   text  Inhalt von layout_read()
 * @param   len   Laenge
 * @return  0 bei Erfolg, -1 bei Fehler (gemeldet), auch dann kann das alte
 *          Layout schon weg sein
*******************************************************************************/
int layout_send(PicoBus *bus, int addr, const char *name, const char *path, const char *text, size_t len);

#endif /* LAYOUT_H */
