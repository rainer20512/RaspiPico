/*******************************************************************************
 * @file    test_frame.c
 * @brief   Test des Paketrahmens aus pico_frame.c: zerstueckelt, verstuemmelt,
 *          falsche CRC, Abbruch im Rahmen, groesste Laenge.
 *          Start: make test
*******************************************************************************/
#include "pico_frame.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failed;              /**< Anzahl Fehler */

/** Prueft eine Bedingung und meldet einen Fehler. */
#define CHECK(c) do { if (!(c)) { failed++; printf("FEHLER Zeile %d: %s\n", __LINE__, #c); } } while (0)

static PicoFrameParser p;       /**< der gepruefte Empfaenger */

/** Uebergibt Bytes in Stuecken von chunk und zaehlt die Rahmen mit cmd. */
static int feed(const uint8_t *data, size_t len, size_t chunk, uint8_t cmd)
{
    int n = 0;
    PicoFrame f;
    for (size_t i = 0; i < len; ) {
        size_t want = len - i < chunk ? len - i : chunk;
        size_t got  = pico_frame_put(&p, data + i, want);
        CHECK(got > 0);
        if (got == 0) return n;
        i += got;
        while (pico_frame_get(&p, &f)) {
            if (f.cmd == cmd) n++;
            pico_frame_drop(&p);
        }
    }
    return n;
}

/** Beendet unvollstaendige Rahmen wie nach einer Pause, zaehlt wie feed(). */
static int timeout(uint8_t cmd)
{
    int n = 0;
    PicoFrame f;
    while (p.count > 0) {
        if (pico_frame_get(&p, &f)) {
            if (f.cmd == cmd) n++;
            pico_frame_drop(&p);
        } else {
            pico_frame_skip(&p);
        }
    }
    return n;
}

static void test_build(void)
{
    uint8_t out[PICO_FRAME_SIZE], data[PICO_FRAME_MAX_DATA + 1] = { 0 };

    /* bekannter Wert der CRC16-CCITT, auch in Teilen */
    CHECK(pico_frame_crc(0xFFFF, (const uint8_t *)"123456789", 9) == 0x29B1);
    CHECK(pico_frame_crc(pico_frame_crc(0xFFFF, (const uint8_t *)"1234", 4), (const uint8_t *)"56789", 5) == 0x29B1);

    /* Aufbau: Laenge, Kommando und Daten gehen in die CRC ein */
    CHECK(pico_frame_build(out, sizeof out, 0x55, "AB", 2) == 7);
    uint16_t crc = pico_frame_crc(0xFFFF, (const uint8_t *)"\x02\x55" "AB", 4);
    CHECK(memcmp(out, "\xA5\x02\x55" "AB", 5) == 0 && out[5] == (crc & 0xFF) && out[6] == crc >> 8);

    CHECK(pico_frame_build(out, sizeof out, 0x11, NULL, 0) == 5);
    CHECK(pico_frame_build(out, sizeof out, 1, data, PICO_FRAME_MAX_DATA) == sizeof out);
    CHECK(pico_frame_build(out, sizeof out, 1, data, PICO_FRAME_MAX_DATA + 1) == 0);
    CHECK(pico_frame_build(out, 6, 0x55, "AB", 2) == 0);
}

static void test_chunks(void)
{
    uint8_t stream[2000], data[PICO_FRAME_MAX_DATA];
    size_t  len = 0;
    PicoFrame f;

    memset(data, PICO_FRAME_START, sizeof data);        /* Startbytes in den Daten */
    len += pico_frame_build(stream + len, sizeof stream - len, 7, NULL, 0);
    len += pico_frame_build(stream + len, sizeof stream - len, 7, "x", 1);
    len += pico_frame_build(stream + len, sizeof stream - len, 7, data, sizeof data);
    len += pico_frame_build(stream + len, sizeof stream - len, 7, data, sizeof data);
    len += pico_frame_build(stream + len, sizeof stream - len, 7, "abc", 3);
    for (size_t chunk = 1; chunk <= 200; chunk++) {
        pico_frame_init(&p);
        CHECK(feed(stream, len, chunk, 7) == 5);
        CHECK(p.count == 0 && p.errors == 0);
    }

    /* get liefert den Rahmen bis drop unveraendert, auch wenn Daten folgen */
    pico_frame_init(&p);
    len = pico_frame_build(stream, sizeof stream, 0x23, "abcd", 4);
    pico_frame_put(&p, stream, len);
    pico_frame_put(&p, stream, len);
    for (int i = 0; i < 3; i++)
        CHECK(pico_frame_get(&p, &f) && f.cmd == 0x23 && f.len == 4 && memcmp(f.data, "abcd", 4) == 0);
    pico_frame_drop(&p);
    CHECK(pico_frame_get(&p, &f) && f.len == 4);
    pico_frame_drop(&p);
    CHECK(!pico_frame_get(&p, &f) && p.count == 0);
}

static void test_errors(void)
{
    uint8_t good[PICO_FRAME_SIZE], bad[PICO_FRAME_SIZE], stream[600], big[PICO_FRAME_MAX_DATA];
    size_t  glen = pico_frame_build(good, sizeof good, 7, "gut", 3);

    /* jedes Bit eines Rahmens einmal kippen: er zaehlt nie, der naechste immer */
    for (size_t bit = 0; bit < glen * 8; bit++) {
        memcpy(bad, good, glen);
        bad[bit / 8] ^= (uint8_t)(1u << (bit % 8));
        memcpy(stream, bad, glen);
        memcpy(stream + glen, good, glen);
        pico_frame_init(&p);
        int n = feed(stream, 2 * glen, 1 + bit % 9, 7);
        CHECK(n + timeout(7) == 1);
    }

    /* Abbruch nach jeder Anzahl Bytes, der gute Rahmen dahinter kommt an */
    for (size_t i = 0; i < sizeof big; i++) big[i] = (uint8_t)(i * 37);
    size_t blen = pico_frame_build(bad, sizeof bad, 9, big, sizeof big);
    for (size_t cut = 0; cut < blen; cut++) {
        memcpy(stream, bad, cut);
        memcpy(stream + cut, good, glen);
        pico_frame_init(&p);
        int n = feed(stream, cut + glen, 13, 7);
        CHECK(n + timeout(7) == 1);
    }

    /* Muell und Startbytes davor, unmoegliche Laenge */
    memset(stream, PICO_FRAME_START, 300);
    memcpy(stream + 300, good, glen);
    pico_frame_init(&p);
    CHECK(feed(stream, 300 + glen, 50, 7) == 1 && p.count == 0);
    pico_frame_init(&p);
    CHECK(feed((const uint8_t *)"\xA5\xFFhallo", 7, 7, 7) == 0 && p.count == 0 && p.errors == 1);

    /* ohne Startbyte bleibt nichts stehen */
    pico_frame_init(&p);
    CHECK(feed((const uint8_t *)"AT+CGMI\r\n", 9, 9, 7) == 0 && p.count == 0 && p.errors == 0);
    pico_frame_skip(&p);
    CHECK(p.count == 0 && p.errors == 0);
}

static void test_random(void)
{
    static uint8_t stream[400000];
    uint8_t data[PICO_FRAME_MAX_DATA];
    size_t  len = 0;
    int     sent = 0;

    srand(4711);
    for (int run = 0; run < 2000; run++) {
        if (rand() % 3 == 0) {                          /* Muell oder Rahmenrest */
            int n = rand() % 60;
            while (n--) stream[len++] = (uint8_t)(rand() % 4 ? rand() : (int)PICO_FRAME_START);
        }
        size_t n = (size_t)rand() % (sizeof data + 1);
        for (size_t i = 0; i < n; i++) data[i] = (uint8_t)rand();
        len += pico_frame_build(stream + len, sizeof stream - len, 7, data, n);
        sent++;
    }
    /* der Muell kann einen Rahmen vortaeuschen, aber keinen echten verdecken */
    pico_frame_init(&p);
    int n = 0;
    for (size_t i = 0; i < len; ) {
        size_t chunk = 1 + (size_t)rand() % 64;
        if (chunk > len - i) chunk = len - i;
        n += feed(stream + i, chunk, chunk, 7);
        i += chunk;
    }
    n += timeout(7);
    CHECK(n >= sent && n <= sent + 1);
}

int main(void)
{
    test_build();
    test_chunks();
    test_errors();
    test_random();
    printf(failed ? "%d Fehler\n" : "alle Tests bestanden\n", failed);
    return failed != 0;
}
