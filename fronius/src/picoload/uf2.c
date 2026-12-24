/*******************************************************************************
 * @file    uf2.c
 * @brief   Liest und prueft die uf2-Datei eines Cores.
*******************************************************************************/
#include "uf2.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#define BLOCK_LEN       512u            /**< Laenge eines Blocks                  */
#define PAGE_LEN        256u            /**< Nutzdaten eines Blocks               */
#define UF2_MAGIC0      0x0A324655u     /**< erste Kennung                        */
#define UF2_MAGIC1      0x9E5D5157u     /**< zweite Kennung                       */
#define UF2_MAGIC_END   0x0AB16F30u     /**< Kennung am Ende                      */
#define UF2_FLAG_FAMILY 0x00002000u     /**< Familie ist angegeben, sonst nichts  */
#define UF2_RP2040      0xE48BFF56u     /**< Familie RP2040                       */
#define BOOT2_LEN       252u            /**< Boot2 ohne CRC                       */
#define VECTORS         0x100u          /**< Startwerte von Core0, hinter Boot2   */
#define RAM_START       0x20000000u     /**< Anfang des RAM                       */
#define RAM_END         0x20042000u     /**< Ende des RAM                         */

/*******************************************************************************
 * @brief   Liest eine 32-Bit-Zahl (Little Endian).
 * @param   p  Daten
 * @return  Zahl
*******************************************************************************/
static uint32_t get_u32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/*******************************************************************************
 * @brief   Prueft die Startwerte eines Programms: Stack im RAM, Einsprung im
 *          Bereich des Cores.
 * @param   p     Startwerte
 * @param   base  Anfang des Cores
 * @param   size  Platz fuer den Core
 * @return  1 wenn gueltig, sonst 0
*******************************************************************************/
static int vectors_ok(const uint8_t *p, uint32_t base, uint32_t size)
{
    uint32_t stack = get_u32(p), entry = get_u32(p + 4);
    return stack > RAM_START && stack <= RAM_END && stack % 4 == 0 &&
           entry % 2 == 1 && entry >= base && entry - base < size;
}

/*******************************************************************************
 * @brief   Prueft Boot2 und die Startwerte von Core0.
 * @see     uf2.h
*******************************************************************************/
int core0_start_ok(const uint8_t *data)
{
    uint32_t crc = 0xFFFFFFFFu;         /* CRC-32/MPEG-2 wie im Bootrom */
    for (uint32_t i = 0; i < BOOT2_LEN; i++) {
        crc ^= (uint32_t)data[i] << 24;
        for (int bit = 0; bit < 8; bit++) crc = crc << 1 ^ (crc & 0x80000000u ? 0x04C11DB7u : 0);
    }
    return crc == get_u32(data + BOOT2_LEN) && vectors_ok(data + VECTORS, CORE0_BASE, CORE0_SIZE);
}

/*******************************************************************************
 * @brief   Prueft einen Block und uebernimmt ihn.
 * @param   b     Block
 * @param   no    erwartete Nummer
 * @param   of    erwartete Anzahl
 * @param   core  0 oder 1
 * @param   img   Ergebnis
 * @param   seen  schon belegte Seiten
 * @return  NULL bei Erfolg, sonst der Fehler
*******************************************************************************/
static const char *take_block(const uint8_t *b, uint32_t no, uint32_t of, int core, CoreImage *img, uint8_t *seen)
{
    const uint32_t base = core ? CORE1_BASE : CORE0_BASE, size = core ? CORE1_SIZE : CORE0_SIZE;
    const uint32_t other = core ? CORE0_BASE : CORE1_BASE, other_size = core ? CORE0_SIZE : CORE1_SIZE;
    uint32_t addr = get_u32(b + 12);

    if (get_u32(b) != UF2_MAGIC0 || get_u32(b + 4) != UF2_MAGIC1 || get_u32(b + BLOCK_LEN - 4) != UF2_MAGIC_END)
        return "ist keine uf2-Datei oder beschaedigt";
    if (get_u32(b + 8) != UF2_FLAG_FAMILY || get_u32(b + 28) != UF2_RP2040)
        return "ist nicht fuer den RP2040";
    if (get_u32(b + 16) != PAGE_LEN || addr % PAGE_LEN != 0 || get_u32(b + 20) != no || get_u32(b + 24) != of)
        return "ist unvollstaendig oder beschaedigt";
    if (addr >= other && addr - other < other_size)
        return core ? "gehoert zu Core0, bitte mit -0 angeben" : "gehoert zu Core1, bitte mit -1 angeben";
    if (addr < base || addr - base >= size)
        return core ? "ist zu gross oder liegt nicht im Bereich von Core1 (0x10100000 bis 0x101fffff)"
                    : "ist zu gross oder liegt nicht im Bereich von Core0 (0x10000000 bis 0x1003ffff)";
    addr -= base;
    if (seen[addr / PAGE_LEN]) return "enthaelt eine Adresse doppelt";
    seen[addr / PAGE_LEN] = 1;
    memcpy(img->data + addr, b + 32, PAGE_LEN);
    if (addr + PAGE_LEN > img->used) img->used = addr + PAGE_LEN;
    return NULL;
}

/*******************************************************************************
 * @brief   Liest und prueft eine uf2-Datei.
 * @see     uf2.h
*******************************************************************************/
int uf2_load(const char *path, int core, CoreImage *img)
{
    static uint8_t seen[CORE1_SIZE / PAGE_LEN];
    uint8_t b[BLOCK_LEN];
    const char *err = NULL;
    long len = -1;

    memset(seen, 0, sizeof seen);
    memset(img->data, 0xFF, sizeof img->data);
    img->used = 0;

    FILE *f = fopen(path, "rb");
    if (!f || fseek(f, 0, SEEK_END) != 0 || (len = ftell(f)) < 0 || fseek(f, 0, SEEK_SET) != 0) {
        fprintf(stderr, "%s: %s\n", path, strerror(errno));
        if (f) fclose(f);
        return -1;
    }
    if (len == 0 || len % (long)BLOCK_LEN != 0) err = "ist keine uf2-Datei oder unvollstaendig";
    uint32_t blocks = (uint32_t)(len / (long)BLOCK_LEN);
    for (uint32_t i = 0; !err && i < blocks; i++)
        err = fread(b, 1, sizeof b, f) == sizeof b ? take_block(b, i, blocks, core, img, seen) : "ist nicht lesbar";
    fclose(f);

    if (!err && !(core ? vectors_ok(img->data, CORE1_BASE, CORE1_SIZE) : core0_start_ok(img->data)))
        err = core ? "hat keinen gueltigen Programmanfang" : "hat kein gueltiges Boot2 oder keinen Programmanfang";
    if (err) {
        fprintf(stderr, "%s %s\n", path, err);
        img->used = 0;
        return -1;
    }
    printf("Core%d: %s, %u KB\n", core, path, (unsigned)(img->used + 1023) / 1024);
    img->used = (img->used + PIMG_SECTOR - 1) / PIMG_SECTOR * PIMG_SECTOR;
    return 0;
}
