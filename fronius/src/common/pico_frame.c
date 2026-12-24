/*******************************************************************************
 * @file    pico_frame.c
 * @brief   Paketrahmen fuer die serielle USB-Verbindung zwischen Raspi und Pico.
*******************************************************************************/
#include "pico_frame.h"

#include <string.h>

#define HEADER_LEN  3u              /* Start, Laenge, Kommando */

/*******************************************************************************
 * @brief   CRC16-CCITT, bitweise ohne Tabelle.
 * @see     pico_frame.h
*******************************************************************************/
uint16_t pico_frame_crc(uint16_t crc, const uint8_t *data, size_t len)
{
    while (len--) {
        crc ^= (uint16_t)(*data++ << 8);
        for (int bit = 0; bit < 8; bit++)
            crc = (uint16_t)((crc << 1) ^ (crc & 0x8000 ? 0x1021 : 0));
    }
    return crc;
}

/*******************************************************************************
 * @brief   Baut einen Rahmen.
 * @see     pico_frame.h
*******************************************************************************/
size_t pico_frame_build(uint8_t *out, size_t size, uint8_t cmd, const void *data, size_t len)
{
    if (len > PICO_FRAME_MAX_DATA || size < len + PICO_FRAME_OVERHEAD) return 0;
    out[0] = PICO_FRAME_START;
    out[1] = (uint8_t)len;
    out[2] = cmd;
    if (len) memcpy(out + HEADER_LEN, data, len);
    uint16_t crc = pico_frame_crc(0xFFFFu, out + 1, len + 2);
    out[HEADER_LEN + len]     = (uint8_t)crc;
    out[HEADER_LEN + len + 1] = (uint8_t)(crc >> 8);
    return len + PICO_FRAME_OVERHEAD;
}

/*******************************************************************************
 * @brief   Entfernt n Bytes am Anfang des Puffers.
*******************************************************************************/
static void remove_bytes(PicoFrameParser *p, uint32_t n)
{
    p->count -= n;
    memmove(p->buf, p->buf + n, p->count);
}

/*******************************************************************************
 * @brief   Leert den Empfaenger.
 * @see     pico_frame.h
*******************************************************************************/
void pico_frame_init(PicoFrameParser *p)
{
    p->count = p->errors = 0;
}

/*******************************************************************************
 * @brief   Freier Platz.
 * @see     pico_frame.h
*******************************************************************************/
size_t pico_frame_space(const PicoFrameParser *p)
{
    return sizeof p->buf - p->count;
}

/*******************************************************************************
 * @brief   Uebernimmt empfangene Bytes.
 * @see     pico_frame.h
*******************************************************************************/
size_t pico_frame_put(PicoFrameParser *p, const uint8_t *data, size_t len)
{
    if (len > pico_frame_space(p)) len = pico_frame_space(p);
    memcpy(p->buf + p->count, data, len);
    p->count += (uint32_t)len;
    return len;
}

/*******************************************************************************
 * @brief   Liefert den naechsten Rahmen.
 * @see     pico_frame.h
*******************************************************************************/
int pico_frame_get(PicoFrameParser *p, PicoFrame *f)
{
    for (;;) {
        uint32_t skip = 0;
        while (skip < p->count && p->buf[skip] != PICO_FRAME_START) skip++;
        if (skip) remove_bytes(p, skip);
        if (p->count < 2) return 0;

        uint32_t len = p->buf[1];
        if (len <= PICO_FRAME_MAX_DATA) {
            if (p->count < len + PICO_FRAME_OVERHEAD) return 0;
            uint16_t crc = (uint16_t)(p->buf[HEADER_LEN + len] | p->buf[HEADER_LEN + len + 1] << 8);
            if (crc == pico_frame_crc(0xFFFFu, p->buf + 1, len + 2)) {
                f->cmd  = p->buf[2];
                f->len  = (uint8_t)len;
                f->data = p->buf + HEADER_LEN;
                return 1;
            }
        }
        pico_frame_skip(p);
    }
}

/*******************************************************************************
 * @brief   Entfernt den gelieferten Rahmen.
 * @see     pico_frame.h
*******************************************************************************/
void pico_frame_drop(PicoFrameParser *p)
{
    remove_bytes(p, p->buf[1] + PICO_FRAME_OVERHEAD);
}

/*******************************************************************************
 * @brief   Verwirft einen Rahmenanfang.
 * @see     pico_frame.h
*******************************************************************************/
void pico_frame_skip(PicoFrameParser *p)
{
    if (p->count == 0) return;
    remove_bytes(p, 1);
    p->errors++;
}
