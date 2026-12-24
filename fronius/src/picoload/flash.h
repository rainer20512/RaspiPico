/*******************************************************************************
 * @file    flash.h
 * @brief   Schreibt Bilder und Cores so in den Flash, dass ein Abbruch an jeder
 *          Stelle mit einem zweiten Aufruf zu beheben ist.
 *
 * Bilder: Zuerst wird das Verzeichnis geloescht und ganz zuletzt geschrieben.
 * Bricht es dazwischen ab, startet der Pico mit den eingebauten Bildern.
 *
 * Cores: Zuerst wird der erste Sektor des Flash mit Boot2 geloescht und ganz
 * zuletzt geschrieben. Ohne ihn startet der RP2040 von selbst im BOOTSEL-Modus,
 * eine halb geschriebene Firmware laeuft also nie an. Einzige Luecke: Faellt der
 * Strom in den wenigen Millisekunden aus, in denen dieser Sektor geschrieben
 * wird, kann Boot2 schon gueltig sein. Dann hilft die BOOTSEL-Taste.
 *
 * Wird nur Core1 geladen, kommt der erste Sektor aus dem Pico selbst. Damit er
 * nach einem Abbruch nicht fehlt, liegt Core0 solange in einer Datei unter
 * ~/.picoload (Umgebungsvariable PICOLOAD_DIR nennt einen anderen Ordner).
*******************************************************************************/
#ifndef FLASH_H
#define FLASH_H

#include "imgarea.h"
#include "uf2.h"

/** Ergebnis von flash_cores(). */
enum {
    FLASH_OK        =  0,       /**< alles geschrieben und geprueft            */
    FLASH_BROKEN    = -1,       /**< abgebrochen, der Pico braucht einen zweiten Aufruf */
    FLASH_UNCHANGED = -2        /**< Fehler, bevor etwas geaendert wurde       */
};

/*******************************************************************************
 * @brief   Schreibt den Bildbereich.
 * @param   tool  Programm picotool
 * @param   id    ID des Pico, im BOOTSEL-Modus
 * @param   area  Bildbereich
 * @return  0 bei Erfolg, -1 bei Fehler (gemeldet)
*******************************************************************************/
int flash_images(const char *tool, const char *id, const ImgArea *area);

/*******************************************************************************
 * @brief   Schreibt einen oder beide Cores.
 * @param   tool   Programm picotool
 * @param   id     ID des Pico, im BOOTSEL-Modus
 * @param   core0  Core0, used = 0: bleibt
 * @param   core1  Core1, used = 0: bleibt
 * @return  FLASH_OK, FLASH_BROKEN oder FLASH_UNCHANGED (Fehler sind gemeldet)
*******************************************************************************/
int flash_cores(const char *tool, const char *id, const CoreImage *core0, const CoreImage *core1);

#endif /* FLASH_H */
