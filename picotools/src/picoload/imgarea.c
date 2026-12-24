/*******************************************************************************
 * @file    imgarea.c
 * @brief   Baut den Bildbereich fuer den Pico aus einem Ordner mit
 *          LVGL-Bilddateien (*.bin).
*******************************************************************************/
#include "imgarea.h"

#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define BIN_HEADER  12u         /**< Laenge des Kopfs einer LVGL-Bilddatei */

/** Name eines Farbformats fuer die Ausgabe. */
static const struct { uint8_t cf; const char *name; } cf_names[] = {
    { 0x06, "L8" },     { 0x07, "I1" },       { 0x08, "I2" },       { 0x09, "I4" },
    { 0x0A, "I8" },     { 0x0E, "A8" },       { 0x0F, "RGB888" },   { 0x10, "ARGB8888" },
    { 0x11, "XRGB8888" }, { 0x12, "RGB565" }, { 0x14, "RGB565A8" }, { 0x15, "AL88" },
    { 0x1A, "ARGB8888_PM" }, { 0x1B, "RGB565_SWAPPED" },
};

/*******************************************************************************
 * @brief   Name eines Farbformats.
 * @param   cf  Farbformat
 * @return  Name oder "?"
*******************************************************************************/
static const char *cf_name(uint8_t cf)
{
    for (size_t i = 0; i < sizeof cf_names / sizeof cf_names[0]; i++)
        if (cf_names[i].cf == cf) return cf_names[i].name;
    return "?";
}

/*******************************************************************************
 * @brief   Auswahl fuer scandir(): Dateien mit der Endung .bin.
 * @param   e  Verzeichniseintrag
 * @return  1 fuer Bilddateien
*******************************************************************************/
static int is_bin(const struct dirent *e)
{
    const char *dot = strrchr(e->d_name, '.');
    return e->d_name[0] != '.' && dot && strcasecmp(dot, ".bin") == 0;
}

/*******************************************************************************
 * @brief   Sortiert nach Bytes, unabhaengig von der Spracheinstellung.
*******************************************************************************/
static int by_name(const struct dirent **a, const struct dirent **b)
{
    return strcmp((*a)->d_name, (*b)->d_name);
}

/*******************************************************************************
 * @brief   Liest eine Bilddatei hinter die schon vorhandenen Bilder und
 *          fuellt den Eintrag im Verzeichnis.
 * @param   dir   Ordner
 * @param   file  Dateiname
 * @param   area  Bildbereich
 * @param   idx   Nummer des Eintrags
 * @return  0 bei Erfolg, -1 bei Fehler (gemeldet)
*******************************************************************************/
static int add_file(const char *dir, const char *file, ImgArea *area, uint32_t idx)
{
    char path[4096];
    uint8_t hdr[BIN_HEADER];
    size_t base_len = (size_t)(strrchr(file, '.') - file);
    PimgEntry e = { .name = "" };

    if (base_len < sizeof e.name) memcpy(e.name, file, base_len);
    if (base_len >= sizeof e.name || !pimg_name_ok(e.name, sizeof e.name)) {
        fprintf(stderr, "%s: Name nicht erlaubt. Moeglich sind 1 bis %d Zeichen aus A-Z a-z 0-9 _ - . , "
                        "das erste ein Buchstabe oder _\n", file, PIMG_NAME_LEN - 1);
        return -1;
    }
    if (snprintf(path, sizeof path, "%s/%s", dir, file) >= (int)sizeof path) {
        fprintf(stderr, "%s: Pfad zu lang\n", file);
        return -1;
    }

    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "%s: %s\n", path, strerror(errno)); return -1; }

    int rc = -1;
    struct stat st;
    if (fstat(fileno(f), &st) != 0 || !S_ISREG(st.st_mode)) {
        fprintf(stderr, "%s: keine Datei\n", path);
    } else if (fread(hdr, 1, sizeof hdr, f) != sizeof hdr || hdr[0] != PIMG_LV_MAGIC) {
        fprintf(stderr, "%s: keine Bilddatei von LVGL 9\n", file);
    } else {
        PimgDsc *d = &e.dsc;
        memcpy(d, hdr, sizeof hdr);
        d->reserved_2 = 0;
        if (d->stride == 0) d->stride = (uint16_t)pimg_min_stride(d->cf, d->w);
        d->data_size = pimg_data_size(d->cf, d->w, d->h, d->stride);
        long long body = (long long)st.st_size - (long long)BIN_HEADER;

        if (d->flags & ~1u) {
            fprintf(stderr, "%s: komprimierte Bilder kann das Display nicht zeigen "
                            "(LVGLImage.py ohne --compress aufrufen)\n", file);
        } else if (pimg_min_stride(d->cf, d->w) == 0) {
            fprintf(stderr, "%s: Farbformat %s (0x%02x) mit %u Pixel Breite geht nicht. Fuer Fotos passt "
                            "RGB565, mit Transparenz RGB565A8\n", file, cf_name(d->cf), d->cf, d->w);
        } else if (d->data_size == 0) {
            fprintf(stderr, "%s: %u x %u Pixel mit %u Byte je Zeile sind nicht moeglich\n",
                    file, d->w, d->h, d->stride);
        } else if (body != (long long)d->data_size) {
            fprintf(stderr, "%s: Datei hat %lld Byte Bilddaten, erwartet sind %u\n",
                    file, body, (unsigned)d->data_size);
        } else if (d->data_size > PIMG_SIZE - area->used) {
            fprintf(stderr, "%s: kein Platz mehr, es fehlen %u KB\n", file,
                    (unsigned)((d->data_size - (PIMG_SIZE - area->used) + 1023) / 1024));
        } else if (fread(area->data + area->used, 1, d->data_size, f) != d->data_size) {
            fprintf(stderr, "%s: Lesefehler\n", path);
        } else {
            uint32_t entry_pos = (uint32_t)(sizeof(PimgHeader) + idx * sizeof(PimgEntry));
            d->data = PIMG_BASE + area->used;
            e.image = PIMG_BASE + entry_pos + (uint32_t)offsetof(PimgEntry, dsc);
            e.crc   = pimg_crc32(0, area->data + area->used, d->data_size);
            memcpy(area->data + entry_pos, &e, sizeof e);
            area->used += (d->data_size + PIMG_SECTOR - 1) / PIMG_SECTOR * PIMG_SECTOR;
            rc = 0;
        }
    }
    fclose(f);
    return rc;
}

/*******************************************************************************
 * @brief   Baut den Bildbereich.
 * @see     imgarea.h
*******************************************************************************/
int imgarea_build(const char *dir, ImgArea *area)
{
    struct dirent **list;
    int n = scandir(dir, &list, is_bin, by_name);
    if (n < 0) { fprintf(stderr, "%s: %s\n", dir, strerror(errno)); return -1; }

    memset(area->data, 0xFF, sizeof area->data);
    area->used = PIMG_SECTOR;

    uint32_t count = 0;
    int bad = 0;
    if (n > (int)PIMG_MAX_IMAGES) {
        fprintf(stderr, "%s: %d Bilder, moeglich sind %u\n", dir, n, PIMG_MAX_IMAGES);
        bad = 1;
    }
    for (int i = 0; i < n; i++) {
        if (count < PIMG_MAX_IMAGES) {
            if (add_file(dir, list[i]->d_name, area, count) == 0) count++;
            else bad = 1;
        }
        free(list[i]);
    }
    free(list);
    if (bad) return -1;

    PimgHeader h = { .magic = PIMG_MAGIC, .version = PIMG_VERSION, .lvgl_major = PIMG_LVGL_MAJOR,
                     .lvgl_minor = PIMG_LVGL_MINOR, .count = count };
    h.crc = pimg_crc32(0, &h, offsetof(PimgHeader, crc));
    h.crc = pimg_crc32(h.crc, area->data + sizeof h, count * sizeof(PimgEntry));
    memcpy(area->data, &h, sizeof h);
    return (int)count;
}

/*******************************************************************************
 * @brief   Prueft den fertigen Bereich so wie der Pico.
 * @see     imgarea.h
*******************************************************************************/
int imgarea_verify(const ImgArea *area)
{
    PimgResult r = pimg_check_dir(area->data);
    uint32_t count = r == PIMG_OK ? ((const PimgHeader *)area->data)->count : 0;
    for (uint32_t i = 0; r == PIMG_OK && i < count; i++)
        r = pimg_check_entry(area->data, PIMG_BASE, PIMG_SIZE, i);
    if (r != PIMG_OK) fprintf(stderr, "Bildbereich ist ungueltig: %s\n", pimg_result_text(r));
    return r == PIMG_OK ? 0 : -1;
}

/*******************************************************************************
 * @brief   Gibt alle Bilder aus.
 * @see     imgarea.h
*******************************************************************************/
void imgarea_list(const ImgArea *area, FILE *out)
{
    uint32_t count = ((const PimgHeader *)area->data)->count;
    for (uint32_t i = 0; i < count; i++) {
        const PimgEntry *e = pimg_entry(area->data, i);
        fprintf(out, "  %-15s %4u x %-4u %-14s %4u KB\n", e->name, e->dsc.w, e->dsc.h,
                cf_name(e->dsc.cf), (unsigned)((e->dsc.data_size + 1023) / 1024));
    }
    fprintf(out, "%u Bilder, %u von %u KB belegt\n", (unsigned)count,
            (unsigned)((area->used - PIMG_SECTOR) / 1024), (unsigned)((PIMG_SIZE - PIMG_SECTOR) / 1024));
}
