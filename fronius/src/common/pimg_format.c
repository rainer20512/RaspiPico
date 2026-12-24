/*******************************************************************************
 * @file    pimg_format.c
 * @brief   Aufbau des Bildbereichs im Flash des Pico: Pruefungen, die Raspi
 *          und Core1 gemeinsam benutzen.
*******************************************************************************/
#include "pimg_format.h"

#include <string.h>

/**
 * Farbformate aus lv_color_format_t, die LVGL direkt aus dem Flash zeichnet.
 * Formate mit Palette (I1 bis I8) fehlen mit Absicht: LVGL 9.4 packt sie
 * zeilenweise aus und stuerzt ab, sobald das Bild gedreht oder skaliert wird.
 */
static const struct {
    uint8_t cf;                 /**< Wert aus lv_color_format_t              */
    uint8_t bpp;                /**< Bit je Pixel in einer Zeile             */
    uint8_t alpha_plane;        /**< 1 = Alphawerte folgen als eigene Ebene  */
} formats[] = {
    { 0x06,  8, 0 },        /* L8                     */
    { 0x0E,  8, 0 },        /* A8                     */
    { 0x0F, 24, 0 },        /* RGB888                 */
    { 0x10, 32, 0 },        /* ARGB8888               */
    { 0x11, 32, 0 },        /* XRGB8888               */
    { 0x12, 16, 0 },        /* RGB565                 */
    { 0x14, 16, 1 },        /* RGB565A8               */
    { 0x1A, 32, 0 },        /* ARGB8888_PREMULTIPLIED */
    { 0x1B, 16, 0 },        /* RGB565_SWAPPED         */
};

#define FORMAT_COUNT    (sizeof formats / sizeof formats[0])

/*******************************************************************************
 * @brief   Sucht ein Farbformat.
 * @param   cf  Farbformat
 * @return  Index in formats[] oder FORMAT_COUNT
*******************************************************************************/
static size_t find_format(uint8_t cf)
{
    size_t i = 0;
    while (i < FORMAT_COUNT && formats[i].cf != cf) i++;
    return i;
}

/*******************************************************************************
 * @brief   CRC32 wie zlib.
 * @see     pimg_format.h
*******************************************************************************/
uint32_t pimg_crc32(uint32_t crc, const void *data, size_t len)
{
    static const uint32_t table[16] = {
        0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
        0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C
    };
    const uint8_t *p = data;
    crc = ~crc;
    while (len--) {
        crc ^= *p++;
        crc = (crc >> 4) ^ table[crc & 15];
        crc = (crc >> 4) ^ table[crc & 15];
    }
    return ~crc;
}

/*******************************************************************************
 * @brief   Prueft einen Bildnamen.
 * @see     pimg_format.h
*******************************************************************************/
int pimg_name_ok(const char *name, size_t size)
{
    size_t n = 0;
    for (; n < size && name[n]; n++) {
        char c = name[n];
        int letter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
        int other  = (c >= '0' && c <= '9') || c == '-' || c == '.';
        if (!letter && !(other && n > 0)) return 0;
    }
    return n > 0 && n < size && n < PIMG_NAME_LEN && strcmp(name, "NULL") != 0;
}

/*******************************************************************************
 * @brief   Kleinster zulaessiger Wert fuer stride.
 * @see     pimg_format.h
*******************************************************************************/
uint32_t pimg_min_stride(uint8_t cf, uint16_t w)
{
    size_t f = find_format(cf);
    return f == FORMAT_COUNT ? 0 : ((uint32_t)w * formats[f].bpp + 7) / 8;
}

/*******************************************************************************
 * @brief   Berechnet die Groesse der Bilddaten.
 * @see     pimg_format.h
*******************************************************************************/
uint32_t pimg_data_size(uint8_t cf, uint16_t w, uint16_t h, uint16_t stride)
{
    size_t f = find_format(cf);
    if (f == FORMAT_COUNT || w == 0 || h == 0 || stride < pimg_min_stride(cf, w)) return 0;

    uint64_t size = (uint64_t)stride * h;
    if (formats[f].alpha_plane) size += (uint64_t)(stride / 2) * h;
    return size > PIMG_SIZE ? 0 : (uint32_t)size;
}

/*******************************************************************************
 * @brief   Prueft den Kopf und die CRC des Verzeichnisses.
 * @see     pimg_format.h
*******************************************************************************/
PimgResult pimg_check_dir(const uint8_t *area)
{
    const PimgHeader *h = (const PimgHeader *)area;
    if (h->magic == PIMG_EMPTY)           return PIMG_ERR_EMPTY;
    if (h->magic != PIMG_MAGIC)           return PIMG_ERR_MAGIC;
    if (h->version != PIMG_VERSION)       return PIMG_ERR_VERSION;
    if (h->count > PIMG_MAX_IMAGES)       return PIMG_ERR_COUNT;
    uint32_t crc = pimg_crc32(0, h, offsetof(PimgHeader, crc));
    crc = pimg_crc32(crc, area + sizeof *h, h->count * sizeof(PimgEntry));
    if (crc != h->crc)                    return PIMG_ERR_CRC;
    if (h->lvgl_major != PIMG_LVGL_MAJOR || h->lvgl_minor != PIMG_LVGL_MINOR)
                                          return PIMG_ERR_LVGL;
    return PIMG_OK;
}

/*******************************************************************************
 * @brief   Liefert einen Eintrag des Verzeichnisses.
 * @see     pimg_format.h
*******************************************************************************/
const PimgEntry *pimg_entry(const uint8_t *area, uint32_t idx)
{
    return (const PimgEntry *)(area + sizeof(PimgHeader)) + idx;
}

/*******************************************************************************
 * @brief   Prueft einen Eintrag und seine Bilddaten.
 * @see     pimg_format.h
*******************************************************************************/
PimgResult pimg_check_entry(const uint8_t *area, uint32_t base, uint32_t size, uint32_t idx)
{
    const PimgEntry *e = pimg_entry(area, idx);
    const PimgDsc   *d = &e->dsc;

    if (!pimg_name_ok(e->name, sizeof e->name)) return PIMG_ERR_NAME;

    /* nur unkomprimierte Bilder, einziges erlaubtes Flag ist PREMULTIPLIED */
    if (d->magic != PIMG_LV_MAGIC || (d->flags & ~1u) || d->data_size == 0 ||
        d->data_size != pimg_data_size(d->cf, d->w, d->h, d->stride))
        return PIMG_ERR_FORMAT;

    uint32_t dsc_addr = base + (uint32_t)((const uint8_t *)d - area);
    if (e->image != dsc_addr || d->data % PIMG_SECTOR || d->data < base + PIMG_SECTOR ||
        d->data - base > size || d->data_size > size - (d->data - base))
        return PIMG_ERR_RANGE;

    if (pimg_crc32(0, area + (d->data - base), d->data_size) != e->crc) return PIMG_ERR_DATA;
    return PIMG_OK;
}

/*******************************************************************************
 * @brief   Kurzer Text zu einem Ergebnis.
 * @see     pimg_format.h
*******************************************************************************/
const char *pimg_result_text(PimgResult r)
{
    switch (r) {
    case PIMG_OK:          return "ok";
    case PIMG_ERR_EMPTY:   return "empty";
    case PIMG_ERR_MAGIC:   return "no image directory";
    case PIMG_ERR_VERSION: return "wrong format version";
    case PIMG_ERR_LVGL:    return "wrong LVGL version";
    case PIMG_ERR_COUNT:   return "too many entries";
    case PIMG_ERR_CRC:     return "directory damaged";
    case PIMG_ERR_NAME:    return "invalid name";
    case PIMG_ERR_FORMAT:  return "unsupported format";
    case PIMG_ERR_RANGE:   return "address out of range";
    case PIMG_ERR_DATA:    return "image data damaged";
    }
    return "?";
}
