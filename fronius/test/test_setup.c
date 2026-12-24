/*******************************************************************************
 * @file    test_setup.c
 * @brief   Test von xmlsend.c und pico_notify.c mit einem simulierten Pico.
 *          Start: make test
*******************************************************************************/
#include "pico_notify.h"
#include "xmlsend.h"

#include <stdio.h>
#include <string.h>

static int failed;              /**< Anzahl Fehler */

/** Prueft eine Bedingung und meldet einen Fehler. */
#define CHECK(c) do { if (!(c)) { failed++; printf("FEHLER Zeile %d: %s\n", __LINE__, #c); } } while (0)

/** Simulierter Pico. */
static struct {
    char    text[4096];         /**< empfangener XML-Text                 */
    size_t  len;                /**< Laenge                               */
    int     resets;             /**< Anzahl PARSER_RESET                  */
    int     busy;               /**< so viele Statusabfragen BUSY         */
    int     violations;         /**< Pakete, waehrend BUSY war            */
    int     dead_after;         /**< antwortet nach so vielen Paketen nicht */
    int     packets;            /**< Anzahl Pakete                        */
    const char *msg;            /**< wartende Meldung                     */
    uint8_t out[130];           /**< Antwort                              */
    int     header_read;        /**< 1 = Laenge/Flags sind gelesen        */
} sim;

static char messages[256];      /**< Meldungen des Pico */

static int sim_write(void *ctx, int addr, const uint8_t *d, size_t n)
{
    (void)ctx;
    if (addr != 0x24 || (sim.dead_after && sim.packets >= sim.dead_after)) return -1;
    CHECK(n >= 2 && d[0] == n - 2);
    sim.header_read = 0;
    sim.out[0] = sim.out[1] = 0;
    switch (d[1]) {
    case PICO_CMD_QRY_STATUS:
        if (sim.busy) { sim.busy--; sim.out[1] |= PICO_FLAG_BUSY; }
        if (sim.msg) {
            sim.out[0] = (uint8_t)strlen(sim.msg);
            sim.out[1] |= PICO_FLAG_HASDATA;
            memcpy(sim.out + 2, sim.msg, sim.out[0]);
            sim.msg = NULL;
        }
        break;
    case PICO_CMD_PARSER_RESET:
        sim.resets++;
        sim.len = 0;
        sim.busy = 1;
        sim.msg = "XML-Parser\n";
        break;
    case PICO_CMD_RAW_DATA:
        if (sim.busy) sim.violations++;
        CHECK(n > 2 && n <= 2 + 64);
        CHECK(!memchr(d + 2, 4, n - 2));        /* 0x04 beendet das Paket */
        memcpy(sim.text + sim.len, d + 2, n - 2);
        sim.len += n - 2;
        sim.packets++;
        sim.busy = 3;
        break;
    default: CHECK(!"unbekanntes Kommando");
    }
    return 0;
}

static int sim_read(void *ctx, int addr, uint8_t *d, size_t n)
{
    (void)ctx; (void)addr;
    memcpy(d, sim.header_read ? sim.out + 2 : sim.out, n);
    sim.header_read = 1;
    return 0;
}

static void on_text(void *user, const char *text)
{
    strcat(user, text);
}

/** 1 wenn xml_squeeze aus in den Text want macht. */
static int squeezes(const char *in, const char *want)
{
    char buf[128];
    size_t n = strlen(in);
    memcpy(buf, in, n);
    n = xml_squeeze(buf, n);
    return n == strlen(want) && memcmp(buf, want, n) == 0;
}

int main(void)
{
    static const PicoIo io = { .write = sim_write, .read = sim_read };
    PicoBus bus = { -1, &io, NULL };
    int packets;

    CHECK(squeezes("<a  b=\"x  y\"\r\n\t c = \"\t\"  />\n\n", "<a b=\"x  y\" c = \"\t\" /> "));
    CHECK(squeezes("", "") && squeezes(" \n ", " "));
    CHECK(squeezes("a\x04 b\"\x04\"", "a b\" \""));

    /* 100 Zeichen: 4 Pakete, vollstaendig, nie waehrend BUSY */
    char text[101];
    for (int i = 0; i < 100; i++) text[i] = (char)('A' + i % 26);
    CHECK(xml_send(&bus, 0x24, text, 100, on_text, messages, &packets) == PICO_OK);
    CHECK(packets == 4 && sim.resets == 1 && sim.violations == 0);
    CHECK(sim.len == 100 && memcmp(sim.text, text, 100) == 0);
    CHECK(strcmp(messages, "XML-Parser\n") == 0);

    /* genau ein volles Paket */
    CHECK(xml_send(&bus, 0x24, text, 32, on_text, messages, &packets) == PICO_OK && packets == 1);
    CHECK(sim.len == 32);

    /* Pico faellt mittendrin aus, bleibt BUSY oder fehlt */
    sim.packets = 0;
    sim.dead_after = 2;
    CHECK(xml_send(&bus, 0x24, text, 100, on_text, messages, &packets) == PICO_ERR_IO && packets == 2);
    sim.dead_after = 0;
    sim.busy = 1000000;
    CHECK(xml_send(&bus, 0x24, text, 100, on_text, messages, &packets) == PICO_ERR_BUSY);
    CHECK(packets == 0);
    sim.busy = 0;
    CHECK(xml_send(&bus, 0x25, text, 100, on_text, messages, &packets) == PICO_ERR_IO);

    CHECK(pico_version_ok(PICO_VERSION(1, 2, 0)) && pico_version_ok(PICO_VERSION(1, 3, 1)));
    CHECK(!pico_version_ok(PICO_VERSION(1, 1, 2)) && !pico_version_ok(PICO_VERSION(2, 0, 0)));

    /* Nachricht an mqdisplay */
    PicoNotify m;
    CHECK(pico_notify_send(1, 0x24) == 0);              /* niemand da */
    CHECK(pico_notify_send_usb("E6611C08CB918622") == 0);
    CHECK(pico_notify_receive(-1, &m) == 0);
    int fd = pico_notify_open();
    CHECK(fd >= 0 && pico_notify_receive(fd, &m) == 0);
    CHECK(pico_notify_send(1, 0x24) && pico_notify_send_usb("E6611C08CB918622") && pico_notify_send(3, 0x25));
    CHECK(pico_notify_receive(fd, &m) && m.bus == 1 && m.addr == 0x24 && !m.id[0]);
    CHECK(pico_notify_receive(fd, &m) && m.bus == -1 && m.addr == 0x77 && !strcmp(m.id, "E6611C08CB918622"));
    CHECK(pico_notify_receive(fd, &m) && m.bus == 3 && m.addr == 0x25 && !m.id[0]);
    CHECK(pico_notify_receive(fd, &m) == 0);

    printf(failed ? "i2csetup: %d Fehler\n" : "i2csetup: alle Tests bestanden\n", failed);
    return failed != 0;
}
