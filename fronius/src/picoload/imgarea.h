/*******************************************************************************
 * @file    imgarea.h
 * @brief   Baut den Bildbereich fuer den Pico aus einem Ordner mit
 *          LVGL-Bilddateien (*.bin). Aufbau siehe pimg_format.h.
*******************************************************************************/
#ifndef IMGAREA_H
#define IMGAREA_H

#include "pimg_format.h"

#include <stdio.h>

/** Fertiger Bildbereich. */
typedef struct {
    uint8_t  data[PIMG_SIZE] __attribute__((aligned(8)));   /**< Verzeichnis und Bilddaten */
    uint32_t used;              /**< belegte Bytes, Vielfaches von PIMG_SECTOR */
} ImgArea;

/*******************************************************************************
 * @brief   Baut den Bildbereich aus allen *.bin eines Ordners.
 *
 * Der Dateiname ohne Endung ist der Name des Bildes. Die Reihenfolge ist
 * alphabetisch. Andere Dateien und Unterordner werden uebergangen, Dateien
 * mit einem Punkt am Anfang ohne Meldung. Fehler werden auf stderr gemeldet,
 * dabei werden alle Dateien geprueft und nicht nur die erste fehlerhafte.
 *
 * @param   dir   Ordner
 * @param   area  Ergebnis
 * @return  Anzahl Bilder (auch 0), -1 bei Fehler
*******************************************************************************/
int imgarea_build(const char *dir, ImgArea *area);

/*******************************************************************************
 * @brief   Prueft den fertigen Bereich so wie der Pico.
 * @param   area  Bildbereich
 * @return  0 wenn alles gueltig ist, sonst -1 (gemeldet)
*******************************************************************************/
int imgarea_verify(const ImgArea *area);

/*******************************************************************************
 * @brief   Gibt Namen, Groesse und Farbformat aller Bilder aus.
 * @param   area  Bildbereich
 * @param   out   Ausgabe
*******************************************************************************/
void imgarea_list(const ImgArea *area, FILE *out);

#endif /* IMGAREA_H */
