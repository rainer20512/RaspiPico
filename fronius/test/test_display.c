/*******************************************************************************
 * @file    test_display.c
 * @brief   Test von display.c und pico_i2c.c mit simulierten Picos.
 *
 * Die Simulation bildet das Verhalten von xml_feeder.c nach und setzt dazu
 * das neue Kommando "Datenpunkt setzen" so um, wie es in pico_i2c.h
 * beschrieben ist. Start: make test
*******************************************************************************/
#include "display.h"

#include <stdio.h>
#include <string.h>

/** Ein simulierter Pico. */
typedef struct {
    int     addr;               /**< I2C-Adresse                     */
    int     present;            /**< 0 = antwortet nicht             */
    int     version;            /**< Version                         */
    int     count;              /**< Anzahl Datenpunkte              */
    PicoDp  dps[8];             /**< Datenpunkte                     */
    char    value[8][20];       /**< gesetzte Werte als Text         */
    int     busy;               /**< so viele Statusabfragen BUSY    */
    int     violations;         /**< Kommandos, waehrend BUSY war    */
    int     sets;               /**< Anzahl SET_DP                   */
    int     queries;            /**< Anzahl Abfragen der Datenpunkte */
    char    text[64];           /**< wartende Meldung                */
    uint8_t out[130];           /**< Antwort mit Laenge und Flags    */
    int     header_read;        /**< 1 = Laenge/Flags sind gelesen   */
} Sim;

static Sim sims[2];             /**< simulierte Picos */
static int failed;              /**< Anzahl Fehler    */
static int noise;               /**< 1 = Uebertragung ist gestoert */

/** Prueft eine Bedingung und meldet einen Fehler. */
#define CHECK(c) do { if (!(c)) { failed++; printf("FEHLER Zeile %d: %s\n", __LINE__, #c); } } while (0)

static Sim *find(int addr)
{
    for (int i = 0; i < 2; i++)
        if (sims[i].addr == addr && sims[i].present) return &sims[i];
    return NULL;
}

static void put16(uint8_t *p, int v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

static void set_dp(Sim *s, const uint8_t *p, int len)
{
    int id = p[0] | p[1] << 8, type = p[2], n = p[3];
    s->sets++;
    if (s->busy) s->violations++;
    s->busy = 2;
    CHECK(len == 4 + n);
    for (int i = 0; i < s->count; i++) {
        if (s->dps[i].id != id) continue;
        CHECK((type == PICO_T_STRING) == (s->dps[i].type == PICO_T_STRING));
        if (type == PICO_T_STRING) {
            CHECK(n <= PICO_TEXT_MAX);
            snprintf(s->value[i], sizeof s->value[i], "%.*s", n, (const char *)p + 4);
        } else {
            CHECK(n == 4);
            uint32_t v = p[4] | p[5] << 8 | p[6] << 16 | (uint32_t)p[7] << 24;
            snprintf(s->value[i], sizeof s->value[i], "%d", (int32_t)v);
        }
        return;
    }
    snprintf(s->text, sizeof s->text, "DP %d unbekannt\n", id);
}

static int sim_write(void *ctx, int addr, const uint8_t *d, size_t len)
{
    (void)ctx;
    static int writes;
    Sim *s = find(addr);
    if (!s || (noise && ++writes % 7 == 0)) return -1;
    CHECK(len >= 2 && d[0] == len - 2);
    s->header_read = 0;
    s->out[0] = s->out[1] = 0;
    switch (d[1]) {
    case PICO_CMD_QRY_STATUS:
        if (s->busy) { s->busy--; s->out[1] |= PICO_FLAG_BUSY; }
        if (s->text[0]) {
            s->out[0] = (uint8_t)strlen(s->text);
            s->out[1] |= PICO_FLAG_HASDATA;
            memcpy(s->out + 2, s->text, s->out[0]);
            s->text[0] = '\0';
        }
        break;
    case PICO_CMD_QRY_VERSION:
        s->out[0] = 2; s->out[1] = PICO_FLAG_HASDATA;
        put16(s->out + 2, s->version);
        break;
    case PICO_CMD_QRY_DPINFO:
        s->queries++;
        s->out[0] = 6; s->out[1] = PICO_FLAG_HASDATA;
        put16(s->out + 2, s->count); put16(s->out + 4, 5); put16(s->out + 6, 22);
        break;
    case PICO_CMD_GET_DP: {
        int first = d[2] | d[3] << 8, n = d[4] | d[5] << 8, k = 0;
        for (int i = first; i < s->count && k < n && k < 5; i++, k++) {
            uint8_t *r = s->out + 2 + k * 22;
            put16(r, i); put16(r + 2, s->dps[i].id);
            memcpy(r + 4, s->dps[i].name, 16);
            put16(r + 20, s->dps[i].type);
        }
        s->out[0] = (uint8_t)(k * 22); s->out[1] = PICO_FLAG_HASDATA;
        break;
    }
    case PICO_CMD_SET_DP:
        set_dp(s, d + 2, (int)len - 2);
        break;
    default: CHECK(!"unbekanntes Kommando");
    }
    return 0;
}

static int sim_read(void *ctx, int addr, uint8_t *d, size_t len)
{
    (void)ctx;
    Sim *s = find(addr);
    if (!s) return -1;
    if (!s->header_read) { CHECK(len == 2); s->header_read = 1; memcpy(d, s->out, 2); }
    else {
        static int reads;
        CHECK(len == s->out[0]);
        memcpy(d, s->out + 2, len);
        /* die beiden am echten Bus beobachteten Fehler: Bit 7 gesetzt; ein Bit
           verschoben und danach nur noch 0xff */
        if (noise && ++reads % 3 == 0) {
            if (reads % 2) d[0] |= 0x80;
            else { d[0] = d[0] >> 1 | 0x80; memset(d + 1, 0xff, len - 1); }
        }
    }
    return 0;
}

static const PicoIo sim_io = { .write = sim_write, .read = sim_read };

/** Werte, wie sie aus MQTT kommen. */
static struct { const char *name, *format, *raw; } values[] = {
    { "I1", "%.2f", "1.35825526714325" },
    { "I2", "",     "-51" },
    { "I3", "",     "0.379531264305115" },
    { "P",  "%.1f W", "296.145843505859" },
    { "N",  "",     "160.9" },
    { "U",  "%.2f A", "160" },
    { "F",  "",     "16711680" },       /* 0xff0000 */
    { "G",  "",     "16777216" },       /* 0xffffff + 1 */
    { "H",  "",     "-1" },
};

static int lookup(void *user, const char *name, const char **format, const char **raw)
{
    (void)user;
    for (size_t i = 0; i < sizeof values / sizeof values[0]; i++)
        if (strcmp(values[i].name, name) == 0) {
            *format = values[i].format; *raw = values[i].raw;
            return 1;
        }
    return 0;
}

static void add_dp(Sim *s, int id, int type, const char *name)
{
    PicoDp *p = &s->dps[s->count++];
    p->id = (uint16_t)id; p->type = (uint16_t)type;
    snprintf(p->name, sizeof p->name, "%s", name);
}

int main(void)
{
    static Displays d;
    static const DisplayCfg cfg[2] = { { "A", 0x24, "" }, { "B", 0x25, "" } };

    /* A: alte Firmware, B: nicht vorhanden */
    sims[0].addr = 0x24; sims[0].present = 1; sims[0].version = PICO_VERSION(1, 1, 0);
    sims[1].addr = 0x25; sims[1].version = PICO_VERSION(1, 2, 0);
    add_dp(&sims[0], 1, PICO_T_STRING, "I1");
    displays_init(&d, cfg, 2, lookup, NULL);
    d.bus.io = &sim_io;
    displays_service(&d);
    CHECK(d.items[0].state == DISP_OLD_FIRMWARE && sims[0].sets == 0);
    CHECK(d.items[1].state == DISP_OFFLINE);

    /* A: neue Firmware ohne Layout; B haelt A nicht auf */
    sims[0].version = PICO_VERSION(1, 2, 0);
    sims[0].count = 0;
    d.items[0].next_try = 0;
    displays_service(&d);
    CHECK(d.items[0].state == DISP_NO_LAYOUT && sims[0].sets == 0);

    /* Layout mit sechs Datenpunkten (zwei Abfragen), einer ist unbekannt */
    add_dp(&sims[0], 1, PICO_T_STRING, "I1");
    add_dp(&sims[0], 2, PICO_T_INT32, "I2");
    add_dp(&sims[0], 3, PICO_T_STRING, "I3");
    add_dp(&sims[0], 4, PICO_T_INT16, "I1");
    add_dp(&sims[0], 5, PICO_T_STRING, "Nix");
    add_dp(&sims[0], 6, PICO_T_UINT8, "P");
    d.items[0].next_try = 0;
    displays_service(&d);
    CHECK(d.items[0].state == DISP_READY && sims[0].sets == 3);
    CHECK(strcmp(sims[0].value[0], "1.36") == 0);
    CHECK(strcmp(sims[0].value[1], "-51") == 0);
    CHECK(strcmp(sims[0].value[2], "0.3795312643051") == 0);    /* 15 Zeichen */
    CHECK(sims[0].value[3][0] == '\0' && d.items[0].error[3]); /* FormatStr bei Zahl */
    CHECK(sims[0].value[4][0] == '\0');
    CHECK(sims[0].value[5][0] == '\0' && d.items[0].error[5]);
    CHECK(!d.items[0].error[0] && !d.items[0].error[1] && !d.items[0].error[2]);
    char sent[64];                      /* I1 gibt es als Text und als Zahl */
    CHECK(displays_sent_text(&d, "I1", "%.2f", "1.358", sent, sizeof sent) &&
          strcmp(sent, "1.36 / (wird nicht gesendet)") == 0);
    CHECK(displays_sent_text(&d, "I2", "", "abc", sent, sizeof sent) &&
          strcmp(sent, "(wird nicht gesendet)") == 0);
    CHECK(displays_sent_text(&d, "I2", "", "58", sent, sizeof sent) && strcmp(sent, "58") == 0);

    /* nichts faellig: kein Verkehr; danach nur der geaenderte Wert */
    displays_service(&d);
    CHECK(sims[0].sets == 3);
    values[1].raw = "250";
    displays_notify(&d);
    displays_service(&d);
    CHECK(sims[0].sets == 4 && strcmp(sims[0].value[1], "250") == 0);

    /* Pruefung ohne Aenderung: der Pico wird gefragt, aber nichts gesendet */
    int queries = sims[0].queries;
    displays_service(&d);
    CHECK(sims[0].queries == queries);
    d.items[0].last_check -= DISP_CHECK_S * 1000 + 100;
    displays_service(&d);
    CHECK(sims[0].queries > queries && sims[0].sets == 4);

    /* Reset ohne neue Werte faellt bei der Pruefung auf; mit demselben
       Layout werden danach alle Werte einmal neu gesendet */
    int count = sims[0].count;
    sims[0].count = 0;
    d.items[0].last_check -= DISP_CHECK_S * 1000 + 100;
    displays_service(&d);
    CHECK(d.items[0].state == DISP_NO_LAYOUT && sims[0].sets == 4);
    sims[0].count = count;
    d.items[0].next_try = 0;
    displays_service(&d);
    CHECK(d.items[0].state == DISP_READY && sims[0].sets == 7);

    /* i2csetup hat dasselbe Layout neu geladen: sofort alle Werte senden */
    displays_reload(&d, 0x77);
    displays_service(&d);
    CHECK(sims[0].sets == 7);
    displays_reload(&d, 0x24);
    displays_service(&d);
    CHECK(d.items[0].state == DISP_READY && sims[0].sets == 10);
    sims[0].sets = 7;

    /* neues Layout mit anderen IDs, ohne dass es gemeldet wird */
    sims[0].count = 0;
    add_dp(&sims[0], 1, PICO_T_STRING, "I2");
    displays_notify(&d);
    displays_service(&d);
    CHECK(sims[0].sets == 8 && strcmp(sims[0].value[0], "250") == 0);

    /* Reset: 0 Datenpunkte, danach wieder Layout */
    sims[0].count = 0;
    displays_notify(&d);
    displays_service(&d);
    CHECK(d.items[0].state == DISP_NO_LAYOUT);
    add_dp(&sims[0], 1, PICO_T_STRING, "I2");
    d.items[0].next_try = 0;
    displays_service(&d);
    CHECK(d.items[0].state == DISP_READY && sims[0].sets == 9);

    /* Pico faellt aus und kommt wieder, B kommt dazu */
    sims[0].present = 0;
    displays_notify(&d);
    displays_service(&d);
    CHECK(d.items[0].state == DISP_OFFLINE);
    sims[0].present = sims[1].present = 1;
    add_dp(&sims[1], 9, PICO_T_STRING, "P");
    d.items[0].next_try = d.items[1].next_try = 0;
    displays_service(&d);
    CHECK(d.items[0].state == DISP_READY && sims[0].sets == 10);
    CHECK(d.items[1].state == DISP_READY && strcmp(sims[1].value[0], "296.1 W") == 0);

    /* Zahl: ganzzahliger Teil, Text: mit FormatStr */
    sims[0].count = 0;
    add_dp(&sims[0], 1, PICO_T_INT32, "N");
    add_dp(&sims[0], 2, PICO_T_STRING, "U");
    displays_notify(&d);
    displays_service(&d);
    CHECK(strcmp(sims[0].value[0], "160") == 0 && strcmp(sims[0].value[1], "160.00 A") == 0);

    /* Farben: als int32 0xRRGGBB, ausserhalb 0 bis 0xffffff nichts senden */
    memset(sims[0].value, 0, sizeof sims[0].value);
    sims[0].count = 0;
    add_dp(&sims[0], 1, PICO_T_RGB888, "F");
    add_dp(&sims[0], 2, PICO_T_RGB888, "G");
    add_dp(&sims[0], 3, PICO_T_RGB888, "H");
    displays_notify(&d);
    displays_service(&d);
    CHECK(strcmp(sims[0].value[0], "16711680") == 0);
    CHECK(sims[0].value[1][0] == '\0' && sims[0].value[2][0] == '\0');
    CHECK(!d.items[0].error[0] && d.items[0].error[1] && d.items[0].error[2]);
    values[8].raw = "5";                /* passt wieder: Fehler ist weg */
    displays_notify(&d);
    displays_service(&d);
    CHECK(strcmp(sims[0].value[2], "5") == 0 && !d.items[0].error[2]);
    CHECK(displays_has(&d, "F") && displays_has(&d, "P") && !displays_has(&d, "Nix"));
    char text[64];
    CHECK(displays_sent_text(&d, "F", "", "16711680", text, sizeof text) &&
          strcmp(text, "0xff0000") == 0);
    CHECK(displays_sent_text(&d, "P", "%.1f W", "296.145", text, sizeof text) &&
          strcmp(text, "296.1 W") == 0);
    CHECK(!displays_sent_text(&d, "Nix", "", "1", text, sizeof text));
    int32_t rgb;
    CHECK(!display_number(PICO_T_RGB888, "", "16711680", &rgb) && rgb == 0xff0000);
    CHECK(!display_number(PICO_T_UINT8, "", "255.9", &rgb) && rgb == 255);
    CHECK(!display_number(PICO_T_INT8, "", "-128", &rgb) && rgb == -128);
    CHECK(display_number(PICO_T_UINT8, "", "256", &rgb) != NULL);
    CHECK(display_number(PICO_T_RGB888, "%.2f", "16711680", &rgb) != NULL);
    CHECK(display_number(PICO_T_RGB888, "", "-1", &rgb) != NULL);
    CHECK(display_number(PICO_T_RGB888, "", "abc", &rgb) != NULL);
    CHECK(display_number(PICO_T_STRING, "", "1", &rgb) != NULL);

    /* Reset und Ausfall: die letzte Liste bleibt bekannt, eine neue ersetzt sie */
    sims[0].count = 0;
    displays_notify(&d);
    displays_service(&d);
    CHECK(d.items[0].state == DISP_NO_LAYOUT && displays_has(&d, "F"));
    sims[0].present = 0;
    d.items[0].next_try = 0;
    displays_service(&d);
    CHECK(d.items[0].state == DISP_OFFLINE && displays_has(&d, "F"));
    sims[0].present = 1;
    add_dp(&sims[0], 1, PICO_T_STRING, "I2");
    d.items[0].next_try = 0;
    displays_service(&d);
    CHECK(!displays_has(&d, "F") && displays_has(&d, "I2"));

    /* nur das Display mit dem Datenpunkt wird angesprochen */
    int q0 = sims[0].queries, q1 = sims[1].queries;
    values[1].raw = "77";
    displays_notify_name(&d, "Nix");
    displays_service(&d);
    CHECK(sims[0].queries == q0 && sims[1].queries == q1);
    displays_notify_name(&d, "I2");
    displays_service(&d);
    CHECK(sims[0].queries > q0 && sims[1].queries == q1 && strcmp(sims[0].value[0], "77") == 0);

    /* gestoerter Bus: jede dritte Antwort verfaelscht, jedes siebte Paket weg.
       Alle Werte kommen trotzdem an, kein Display faellt aus. */
    sims[0].count = 0;
    add_dp(&sims[0], 1, PICO_T_INT32, "I2");
    add_dp(&sims[0], 2, PICO_T_STRING, "P");
    noise = 1;
    for (int i = 0; i < 40; i++) {
        char raw[8];
        snprintf(raw, sizeof raw, "%d", 100 + i);
        values[1].raw = raw;
        if (i % 10 == 0) displays_reload(&d, 0x24);
        displays_notify(&d);
        displays_service(&d);
        CHECK(d.items[0].state == DISP_READY && d.items[1].state == DISP_READY);
        CHECK(d.items[0].count == 2 && strcmp(sims[0].value[0], raw) == 0);
    }
    noise = 0;

    /* dauerhaft BUSY */
    sims[1].busy = 1000000;
    d.items[1].pending = 1;
    displays_service(&d);
    CHECK(d.items[1].state == DISP_OFFLINE);

    CHECK(sims[0].violations == 0 && sims[1].violations == 0);
    printf(failed ? "%d Fehler\n" : "alle Tests bestanden\n", failed);
    return failed != 0;
}
