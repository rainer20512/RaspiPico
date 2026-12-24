/*******************************************************************************
 * @file    flash.c
 * @brief   Schreibt Bilder und Cores in einer Reihenfolge, die jeden Abbruch
 *          uebersteht.
*******************************************************************************/
#include "flash.h"
#include "picotool.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/*******************************************************************************
 * @brief   Schreibt den Bildbereich.
 * @see     flash.h
*******************************************************************************/
int flash_images(const char *tool, const char *id, const ImgArea *area)
{
    if (picotool_erase(tool, id, PIMG_BASE, PIMG_BASE + PIMG_SECTOR) != 0) return -1;
    if (area->used > PIMG_SECTOR &&
        picotool_load(tool, id, PIMG_BASE + PIMG_SECTOR, area->data + PIMG_SECTOR, area->used - PIMG_SECTOR) != 0)
        return -1;
    return picotool_load(tool, id, PIMG_BASE, area->data, PIMG_SECTOR);
}

/*******************************************************************************
 * @brief   Name der Datei, in der Core0 waehrend des Ladens von Core1 liegt.
 *          Legt den Ordner an.
 * @param   id    ID des Pico
 * @param   out   Ergebnis
 * @param   size  Groesse von out
 * @return  0 bei Erfolg, -1 ohne brauchbaren Ordner
*******************************************************************************/
static int keep_path(const char *id, char *out, size_t size)
{
    const char *dir = getenv("PICOLOAD_DIR"), *home = getenv("HOME");
    int n = dir && *dir ? snprintf(out, size, "%s", dir) : snprintf(out, size, "%s/.picoload", home ? home : "");
    if (n < 0 || (size_t)n + 32 > size) return -1;
    if (mkdir(out, 0755) != 0 && errno != EEXIST) return -1;
    snprintf(out + n, size - (size_t)n, "/%s.core0", id);
    return 0;
}

/*******************************************************************************
 * @brief   Schreibt Core0 in die Datei, erst vollstaendig unter anderem Namen.
 * @param   path  Dateiname
 * @param   data  CORE0_SIZE Byte
 * @return  0 bei Erfolg, -1 bei Fehler
*******************************************************************************/
static int keep_write(const char *path, const uint8_t *data)
{
    char tmp[600];
    snprintf(tmp, sizeof tmp, "%s.neu", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return -1;
    int ok = fwrite(data, 1, CORE0_SIZE, f) == CORE0_SIZE && fflush(f) == 0 && fsync(fileno(f)) == 0;
    ok = fclose(f) == 0 && ok;
    return ok && rename(tmp, path) == 0 ? 0 : -1;
}

/*******************************************************************************
 * @brief   Liest Core0 aus der Datei.
 * @param   path  Dateiname
 * @param   data  Ergebnis, CORE0_SIZE Byte
 * @return  0 bei Erfolg, -1 wenn sie fehlt oder unvollstaendig ist
*******************************************************************************/
static int keep_read(const char *path, uint8_t *data)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    size_t n = fread(data, 1, CORE0_SIZE, f);
    fclose(f);
    return n == CORE0_SIZE ? 0 : -1;
}

/*******************************************************************************
 * @brief   Prueft, ob der erste Sektor im Pico nur ein Teil des gemerkten ist,
 *          weil das Schreiben dort abgebrochen wurde.
 * @param   data  Core0 im Pico
 * @param   kept  gemerktes Core0
 * @return  1 wenn mindestens eine Seite fehlt und alle anderen gleich sind
*******************************************************************************/
static int start_is_partial(const uint8_t *data, const uint8_t *kept)
{
    int missing = 0;
    for (uint32_t page = 0; page < PIMG_SECTOR; page += 256) {
        if (memcmp(data + page, kept + page, 256) == 0) continue;
        for (int i = 0; i < 256; i++)
            if (data[page + i] != 0xFF) return 0;
        missing = 1;
    }
    return missing;
}

/*******************************************************************************
 * @brief   Besorgt den ersten Sektor, wenn nur Core1 geladen wird: aus dem Pico
 *          oder nach einem Abbruch aus der Datei. Die Datei gilt nur, wenn der
 *          Rest von Core0 im Pico noch derselbe ist.
 * @param   tool  Programm picotool
 * @param   id    ID des Pico
 * @param   path  Datei fuer Core0
 * @param   data  Ergebnis: Core0, CORE0_SIZE Byte
 * @return  0 bei Erfolg, -1 bei Fehler (gemeldet)
*******************************************************************************/
static int keep_core0(const char *tool, const char *id, const char *path, uint8_t *data)
{
    static uint8_t kept[CORE0_SIZE];
    if (picotool_save(tool, id, CORE0_BASE, CORE0_BASE + CORE0_SIZE, data) != 0) return -1;
    if (keep_read(path, kept) == 0 && core0_start_ok(kept) && start_is_partial(data, kept) &&
        memcmp(kept + PIMG_SECTOR, data + PIMG_SECTOR, CORE0_SIZE - PIMG_SECTOR) == 0) {
        printf("Setze das abgebrochene Laden fort, Anfang von Core0 aus %s\n", path);
        memcpy(data, kept, PIMG_SECTOR);
        return 0;
    }
    if (core0_start_ok(data)) {
        if (keep_write(path, data) == 0) return 0;
        fprintf(stderr, "%s: %s\n", path, strerror(errno));
        return -1;
    }
    fprintf(stderr, "Core0 im Pico ist unvollstaendig, bitte beide Cores laden (-0 und -1)\n");
    return -1;
}

/*******************************************************************************
 * @brief   Schreibt einen oder beide Cores.
 * @see     flash.h
*******************************************************************************/
int flash_cores(const char *tool, const char *id, const CoreImage *core0, const CoreImage *core1)
{
    static uint8_t old[CORE0_SIZE];
    const uint8_t *start = core0->data;
    char path[512];
    int have_path = keep_path(id, path, sizeof path) == 0;

    if (core0->used) {
        /* ab jetzt passt eine Datei aus einem frueheren Abbruch nicht mehr */
        if (have_path) unlink(path);
    } else {
        if (!have_path) {
            fprintf(stderr, "Der Ordner fuer die Kopie von Core0 laesst sich nicht anlegen: %s\n", strerror(errno));
            return FLASH_UNCHANGED;
        }
        if (keep_core0(tool, id, path, old) != 0) return FLASH_UNCHANGED;
        start = old;
    }

    if (picotool_erase(tool, id, FLASH_BASE, FLASH_BASE + PIMG_SECTOR) != 0) return FLASH_BROKEN;
    if (core1->used && picotool_load(tool, id, CORE1_BASE, core1->data, core1->used) != 0) return FLASH_BROKEN;
    if (core0->used > PIMG_SECTOR &&
        picotool_load(tool, id, CORE0_BASE + PIMG_SECTOR, core0->data + PIMG_SECTOR, core0->used - PIMG_SECTOR) != 0)
        return FLASH_BROKEN;
    if (picotool_load(tool, id, FLASH_BASE, start, PIMG_SECTOR) != 0) return FLASH_BROKEN;
    if (!core0->used) unlink(path);
    return FLASH_OK;
}
