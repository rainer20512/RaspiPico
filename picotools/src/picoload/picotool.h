/*******************************************************************************
 * @file    picotool.h
 * @brief   Spricht Picos im BOOTSEL-Modus ueber das Programm picotool an.
 *
 * Im BOOTSEL-Modus melden alle RP2040 dieselbe USB-Seriennummer. picotool ab
 * 2.1.1 vergleicht mit --ser deshalb die ID des Flash. Das ist dieselbe ID,
 * aus der die Firmware ihre I2C-Adresse berechnet.
*******************************************************************************/
#ifndef PICOTOOL_H
#define PICOTOOL_H

#include "pico_id.h"

#include <stddef.h>
#include <stdint.h>

#define PICOTOOL_MAX    16      /**< so viele Picos werden hoechstens gelesen */

/** Ein Pico am USB. */
typedef struct {
    char id[PICO_ID_LEN];       /**< ID, 16 grosse Hexziffern               */
    int  flash_kb;              /**< Groesse des Flash, 0 = unbekannt       */
    int  bootsel;               /**< 1 = BOOTSEL-Modus, 0 = Firmware laeuft */
} PicoDevice;

/*******************************************************************************
 * @brief   Liest die Ausgabe von "picotool info -d".
 * @param   text  Ausgabe
 * @param   dev   Ergebnis
 * @param   max   Groesse von dev
 * @return  Anzahl gefundener Picos
*******************************************************************************/
int picotool_parse_info(const char *text, PicoDevice *dev, int max);

/*******************************************************************************
 * @brief   Sucht alle Picos im BOOTSEL-Modus.
 * @param   tool  Programm, z.B. "picotool"
 * @param   dev   Ergebnis
 * @param   max   Groesse von dev
 * @param   show  1: Ausgabe von picotool zeigen, wenn es keinen findet, dort
 *                steht z.B., dass Rechte fehlen
 * @return  Anzahl, -1 wenn picotool nicht gestartet werden kann (gemeldet)
*******************************************************************************/
int picotool_scan(const char *tool, PicoDevice *dev, int max, int show);

/*******************************************************************************
 * @brief   Prueft, ob ein bestimmter Pico im BOOTSEL-Modus ist. picotool_scan()
 *          findet ihn nicht, wenn sein erster Sektor leer ist: picotool zeigt
 *          die ID dann nicht an, vergleicht sie aber richtig.
 * @param   tool  Programm
 * @param   id    ID des Pico
 * @return  1 wenn ja, sonst 0
*******************************************************************************/
int picotool_present(const char *tool, const char *id);

/*******************************************************************************
 * @brief   Loescht einen Teil des Flash.
 * @param   tool  Programm
 * @param   id    ID des Pico
 * @param   from  Anfang, Vielfaches von 4 KB
 * @param   to    Ende, gehoert nicht mehr dazu, Vielfaches von 4 KB
 * @return  0 bei Erfolg, -1 bei Fehler (gemeldet)
*******************************************************************************/
int picotool_erase(const char *tool, const char *id, uint32_t from, uint32_t to);

/*******************************************************************************
 * @brief   Schreibt einen Teil des Flash und liest ihn zur Kontrolle zurueck.
 *          Unveraenderte Sektoren werden uebersprungen.
 * @param   tool  Programm
 * @param   id    ID des Pico
 * @param   addr  Adresse, Vielfaches von 4 KB
 * @param   data  Daten
 * @param   len   Laenge, Vielfaches von 4 KB: angefangene Sektoren wuerde
 *                picotool mit Nullen auffuellen
 * @return  0 bei Erfolg, -1 bei Fehler (gemeldet)
*******************************************************************************/
int picotool_load(const char *tool, const char *id, uint32_t addr, const uint8_t *data, size_t len);

/*******************************************************************************
 * @brief   Liest einen Teil des Flash.
 * @param   tool  Programm
 * @param   id    ID des Pico
 * @param   from  Anfang
 * @param   to    Ende, gehoert nicht mehr dazu
 * @param   data  Ergebnis, to - from Byte
 * @return  0 bei Erfolg, -1 bei Fehler (gemeldet)
*******************************************************************************/
int picotool_save(const char *tool, const char *id, uint32_t from, uint32_t to, uint8_t *data);

/*******************************************************************************
 * @brief   Schaltet einen Pico mit laufender Firmware in den BOOTSEL-Modus.
 *          Die Firmware braucht dafuer die Reset-Schnittstelle des SDK. Das
 *          Laufwerk RPI-RP2 erscheint nicht, der Kernel wuerde sonst beim
 *          Anmelden den Anschluss zuruecksetzen (bei "reboot -u" beobachtet).
 * @param   tool  Programm
 * @param   id    ID des Pico, ist auch seine USB-Seriennummer
 * @return  0 bei Erfolg, -1 bei Fehler (gemeldet). Umgeschaltet kann er auch
 *          dann sein
*******************************************************************************/
int picotool_reboot_bootsel(const char *tool, const char *id);

/*******************************************************************************
 * @brief   Startet die Firmware des Pico.
 * @param   tool  Programm
 * @param   id    ID des Pico
 * @return  0 bei Erfolg, -1 bei Fehler (gemeldet)
*******************************************************************************/
int picotool_reboot(const char *tool, const char *id);

#endif /* PICOTOOL_H */
