/*******************************************************************************
 * @file    uf2.h
 * @brief   Liest und prueft die uf2-Datei eines Cores.
 *
 * Aufteilung des Flash: Core0 ab 0x10000000 (256 KB), Bildbereich ab 0x10040000
 * (pimg_format.h), Core1 ab 0x10100000 (1 MB). test_picoload vergleicht die
 * Werte mit den Memory-Maps der Firmware.
*******************************************************************************/
#ifndef UF2_H
#define UF2_H

#include "pimg_format.h"

#define FLASH_BASE      0x10000000u     /**< Anfang des Flash, dort liegt Boot2 */
#define CORE0_BASE      FLASH_BASE      /**< Anfang von Core0                   */
#define CORE0_SIZE      0x40000u        /**< Platz fuer Core0                   */
#define CORE1_BASE      0x10100000u     /**< Anfang von Core1                   */
#define CORE1_SIZE      0x100000u       /**< Platz fuer Core1                   */

_Static_assert(CORE0_BASE + CORE0_SIZE == PIMG_BASE, "Core0 endet am Bildbereich");
_Static_assert(PIMG_BASE + PIMG_SIZE == CORE1_BASE, "Core1 beginnt nach dem Bildbereich");

/** Inhalt eines Cores. Unbenutztes ist 0xFF wie geloeschter Flash. */
typedef struct {
    uint8_t  data[CORE1_SIZE];  /**< Inhalt ab CORE0_BASE bzw. CORE1_BASE     */
    uint32_t used;              /**< Laenge, Vielfaches von PIMG_SECTOR, 0 = kein Core */
} CoreImage;

/*******************************************************************************
 * @brief   Liest eine uf2-Datei und prueft sie vollstaendig: Aufbau, Familie
 *          RP2040, Adressen, Anfang des Programms, bei Core0 auch Boot2.
 * @param   path  Dateiname
 * @param   core  0 oder 1
 * @param   img   Ergebnis
 * @return  0 bei Erfolg, -1 bei Fehler (gemeldet)
*******************************************************************************/
int uf2_load(const char *path, int core, CoreImage *img);

/*******************************************************************************
 * @brief   Prueft den Anfang von Core0: Boot2 mit gueltiger CRC und dahinter
 *          Startwerte, die in Core0 zeigen. Nur dann startet der RP2040 den
 *          Inhalt des Flash, sonst bleibt er im BOOTSEL-Modus.
 * @param   data  mindestens 0x200 Byte ab CORE0_BASE
 * @return  1 wenn gueltig, sonst 0
*******************************************************************************/
int core0_start_ok(const uint8_t *data);

#endif /* UF2_H */
