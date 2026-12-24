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

#include "imgarea.h"

#define PICO_ID_LEN     17      /**< 16 Hexziffern und '\0'                 */
#define PICOTOOL_MAX    16      /**< so viele Picos werden hoechstens gelesen */

/** Ein Pico im BOOTSEL-Modus. */
typedef struct {
    char id[PICO_ID_LEN];       /**< ID, 16 grosse Hexziffern               */
    int  flash_kb;              /**< Groesse des Flash, 0 = unbekannt       */
} PicoDevice;

/*******************************************************************************
 * @brief   Normiert eine ID: 16 Hexziffern, auch mit 0x davor.
 * @param   text  Eingabe
 * @param   id    Ergebnis, grosse Hexziffern
 * @return  0 bei Erfolg, sonst -1
*******************************************************************************/
int pico_id_parse(const char *text, char id[PICO_ID_LEN]);

/*******************************************************************************
 * @brief   I2C-Adresse, die sich die Firmware aus der ID berechnet
 *          (Changes 034, Core0 main.c): Summe der 8 Byte in 8 Bit, also mit
 *          Ueberlauf bei 256, davon modulo 0x70, plus 8.
 * @param   id  gueltige ID
 * @return  Adresse 0x08 bis 0x77
*******************************************************************************/
int pico_id_address(const char *id);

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
 * @return  Anzahl, -1 wenn picotool nicht gestartet werden kann (gemeldet)
*******************************************************************************/
int picotool_scan(const char *tool, PicoDevice *dev, int max);

/*******************************************************************************
 * @brief   Schreibt den Bildbereich. Zuerst wird das Verzeichnis geloescht und
 *          ganz zuletzt geschrieben: Bricht es ab, startet der Pico mit den
 *          eingebauten Bildern.
 * @param   tool  Programm
 * @param   id    ID des Pico
 * @param   area  Bildbereich
 * @return  0 bei Erfolg, -1 bei Fehler (gemeldet)
*******************************************************************************/
int picotool_write_images(const char *tool, const char *id, const ImgArea *area);

/*******************************************************************************
 * @brief   Startet die Firmware des Pico.
 * @param   tool  Programm
 * @param   id    ID des Pico
 * @return  0 bei Erfolg, -1 bei Fehler (gemeldet)
*******************************************************************************/
int picotool_reboot(const char *tool, const char *id);

#endif /* PICOTOOL_H */
