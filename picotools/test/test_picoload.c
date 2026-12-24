/*******************************************************************************
 * @file    test_picoload.c
 * @brief   Test von picoload ohne Pico: Bau und Pruefung des Bildbereichs,
 *          Schreiben ueber ein nachgebautes picotool.
 *          Start: make test
 *          Aufruf: test_picoload <arbeitsordner> <programm picoload>
*******************************************************************************/
#include "devcfg.h"
#include "imgarea.h"
#include "picotool.h"
#include "uf2.h"

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define ID1 "E66058388354B60C"  /* ergibt I2C 0x77 */
#define ID2 "E66058388354402B"  /* ergibt I2C 0x20 */

static int failed;              /**< Anzahl Fehler */
static ImgArea a;               /**< Bildbereich   */
static ImgArea b;               /**< Kopie         */
static char dir[256];           /**< Bilderordner  */

/** Prueft eine Bedingung und meldet einen Fehler. */
#define CHECK(c) do { if (!(c)) { failed++; printf("FEHLER Zeile %d: %s\n", __LINE__, #c); } } while (0)

/** Fuehrt eine Zeile in der Shell aus. */
static int sh(const char *cmd)
{
    int st = system(cmd);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/** Leert den Bilderordner. */
static void clear(void)
{
    char cmd[600];
    snprintf(cmd, sizeof cmd, "rm -rf '%s' && mkdir -p '%s'", dir, dir);
    CHECK(sh(cmd) == 0);
}

/** Schreibt eine Bilddatei, extra Byte zu viel oder zu wenig. */
static void image(const char *file, int cf, int w, int h, int stride, int flags, int extra)
{
    char path[600];
    uint8_t hdr[12] = { 0x19, (uint8_t)cf, (uint8_t)flags, 0, (uint8_t)w, (uint8_t)(w >> 8),
                        (uint8_t)h, (uint8_t)(h >> 8), (uint8_t)stride, (uint8_t)(stride >> 8), 0, 0 };
    int s = stride ? stride : (int)pimg_min_stride((uint8_t)cf, (uint16_t)w);
    int n = (int)pimg_data_size((uint8_t)cf, (uint16_t)w, (uint16_t)h, (uint16_t)s) + extra;
    snprintf(path, sizeof path, "%s/%s", dir, file);
    FILE *f = fopen(path, "wb");
    CHECK(f != NULL);
    if (!f) return;
    fwrite(hdr, 1, sizeof hdr, f);
    for (int i = 0; i < n; i++) fputc((i * 7 + w) & 0xFF, f);
    fclose(f);
}

/** Berechnet die CRC des Verzeichnisses nach einer Aenderung neu. */
static void fix_crc(ImgArea *x)
{
    PimgHeader *h = (PimgHeader *)x->data;
    h->crc = pimg_crc32(0, h, offsetof(PimgHeader, crc));
    h->crc = pimg_crc32(h->crc, x->data + sizeof *h, h->count * sizeof(PimgEntry));
}

/** Prueft Eintrag i. */
static PimgResult entry(const ImgArea *x, uint32_t i)
{
    return pimg_check_entry(x->data, PIMG_BASE, PIMG_SIZE, i);
}

/** Grundlagen: CRC, Namen, Groessen. */
static void test_format(void)
{
    CHECK(pimg_crc32(0, "123456789", 9) == 0xCBF43926u);
    CHECK(pimg_crc32(pimg_crc32(0, "1234", 4), "56789", 5) == 0xCBF43926u);

    CHECK(pimg_name_ok("Haus", 16) && pimg_name_ok("_a", 16) && pimg_name_ok("a-b.c_9", 16));
    CHECK(pimg_name_ok("abcdefghijklmno", 16));
    CHECK(!pimg_name_ok("abcdefghijklmnop", 17) && !pimg_name_ok("abcdefghijklmnop", 16));
    CHECK(!pimg_name_ok("", 16) && !pimg_name_ok("12", 16) && !pimg_name_ok("1a", 16));
    CHECK(!pimg_name_ok("NULL", 16) && !pimg_name_ok("a b", 16) && !pimg_name_ok("H\xc3\xa4us", 16));

    CHECK(pimg_data_size(0x12, 240, 240, 480) == 115200);
    CHECK(pimg_data_size(0x14, 240, 240, 480) == 172800);           /* RGB565A8 */
    CHECK(pimg_data_size(0x10, 80, 70, 320) == 22400);
    CHECK(pimg_data_size(0x0A, 240, 240, 240) == 0);                /* I8: LVGL stuerzt beim Drehen ab */
    CHECK(pimg_data_size(0x12, 240, 240, 479) == 0);                /* stride zu klein */
    CHECK(pimg_data_size(0x13, 10, 10, 20) == 0);                   /* ARGB8565 kann LVGL nicht */
    CHECK(pimg_data_size(0x10, 65535, 65535, 65535) == 0);
    CHECK(pimg_data_size(0x12, 0, 10, 20) == 0 && pimg_data_size(0x12, 10, 0, 20) == 0);
}

/** Bau aus einem Ordner. */
static void test_build(void)
{
    char cmd[600];
    clear();
    CHECK(imgarea_build(dir, &a) == 0 && a.used == PIMG_SECTOR && imgarea_verify(&a) == 0);

    image("Haus.bin", 0x12, 240, 240, 480, 0, 0);
    image("Auto.BIN", 0x10, 80, 70, 0, 0, 0);           /* stride 0 wird ergaenzt */
    image(".versteckt.bin", 0x12, 1, 1, 2, 0, 0);
    snprintf(cmd, sizeof cmd, "echo x > '%s/liesmich.txt'", dir);
    CHECK(sh(cmd) == 0);
    CHECK(imgarea_build(dir, &a) == 2 && imgarea_verify(&a) == 0);

    const PimgEntry *e = pimg_entry(a.data, 0);
    CHECK(strcmp(e[0].name, "Auto") == 0 && strcmp(e[1].name, "Haus") == 0);
    CHECK(e[0].dsc.stride == 320 && e[0].dsc.data_size == 22400);
    CHECK(e[0].dsc.data == PIMG_BASE + 0x1000 && e[1].dsc.data == PIMG_BASE + 0x1000 + 0x6000);
    CHECK(e[0].image == PIMG_BASE + 64 + 20 && e[1].image == PIMG_BASE + 128 + 20);
    CHECK(a.used == 0x1000 + 0x6000 + 0x1D000);
    CHECK(a.data[e[1].dsc.data - PIMG_BASE + 3] == ((3 * 7 + 240) & 0xFF));

    /* gleiche Eingabe, gleiches Ergebnis: load -u kann Sektoren ueberspringen */
    CHECK(imgarea_build(dir, &b) == 2 && memcmp(a.data, b.data, sizeof a.data) == 0);
}

/** Dateien, die abgelehnt werden. */
static void test_bad_files(void)
{
    static const struct { const char *file; int cf, w, h, stride, flags, extra; } bad[] = {
        { "abcdefghijklmnop.bin", 0x12, 8, 8, 16, 0, 0 },       /* 16 Zeichen          */
        { "12.bin",               0x12, 8, 8, 16, 0, 0 },
        { "NULL.bin",             0x12, 8, 8, 16, 0, 0 },
        { "mit leer.bin",         0x12, 8, 8, 16, 0, 0 },
        { "a.bin",                0x12, 8, 8, 16, 0, 1 },       /* Datei zu lang       */
        { "a.bin",                0x12, 8, 8, 16, 0, -1 },      /* Datei zu kurz       */
        { "a.bin",                0x12, 8, 8, 16, 8, 0 },       /* komprimiert         */
        { "a.bin",                0x13, 8, 8, 24, 0, 0 },       /* ARGB8565            */
        { "a.bin",                0x0A, 8, 8, 8, 0, 0 },        /* I8, Palette         */
        { "a.bin",                0x12, 8, 8, 15, 0, 0 },       /* stride zu klein     */
        { "a.bin",                0x12, 0, 8, 16, 0, 0 },
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        clear();
        image("gut.bin", 0x12, 8, 8, 16, 0, 0);
        image(bad[i].file, bad[i].cf, bad[i].w, bad[i].h, bad[i].stride, bad[i].flags, bad[i].extra);
        if (imgarea_build(dir, &a) != -1) { failed++; printf("FEHLER Datei %d angenommen\n", (int)i); }
    }
    clear();
    char cmd[600];
    snprintf(cmd, sizeof cmd, "echo kurz > '%s/a.bin'", dir);
    CHECK(sh(cmd) == 0 && imgarea_build(dir, &a) == -1);
    snprintf(cmd, sizeof cmd, "rm '%s/a.bin'; mkdir '%s/a.bin'", dir, dir);
    CHECK(sh(cmd) == 0 && imgarea_build(dir, &a) == -1);
    CHECK(imgarea_build("/gibt/es/nicht", &a) == -1);

    /* 6 Vollbilder passen, 7 nicht. Platz genau ausgenutzt: 191 Sektoren */
    clear();
    for (int i = 0; i < 7; i++) {
        char name[16];
        snprintf(name, sizeof name, "voll%d.bin", i);
        image(name, 0x12, 240, 240, 480, 0, 0);
        CHECK(imgarea_build(dir, &a) == (i < 6 ? i + 1 : -1));
    }
    clear();
    image("genau.bin", 0x0E, 1024, 764, 1024, 0, 0);
    CHECK(imgarea_build(dir, &a) == 1 && a.used == PIMG_SIZE && imgarea_verify(&a) == 0);
    image("mehr.bin", 0x0E, 1, 1, 1, 0, 0);
    CHECK(imgarea_build(dir, &a) == -1);

    /* 63 Bilder passen, 64 nicht */
    clear();
    for (int i = 0; i < 64; i++) {
        char name[16];
        snprintf(name, sizeof name, "b%02d.bin", i);
        if (i == 63) CHECK(imgarea_build(dir, &a) == 63 && imgarea_verify(&a) == 0);
        image(name, 0x12, 8, 8, 16, 0, 0);
    }
    CHECK(imgarea_build(dir, &a) == -1);
}

/** Beschaedigte Bereiche, wie sie der Pico sehen kann. */
static void test_damaged(void)
{
    clear();
    image("a.bin", 0x12, 40, 40, 80, 0, 0);
    image("b.bin", 0x12, 40, 40, 80, 0, 0);
    CHECK(imgarea_build(dir, &a) == 2);
    PimgHeader *h = (PimgHeader *)b.data;
    PimgEntry  *e = (PimgEntry *)(b.data + sizeof *h);

    memset(b.data, 0xFF, sizeof b.data);     CHECK(pimg_check_dir(b.data) == PIMG_ERR_EMPTY);
    memset(b.data, 0x00, sizeof b.data);     CHECK(pimg_check_dir(b.data) == PIMG_ERR_MAGIC);
    b = a; memset(b.data + 256, 0xFF, PIMG_SECTOR - 256);           /* nur ohne Folgen, wenn unbenutzt */
                                             CHECK(pimg_check_dir(b.data) == PIMG_OK);
    b = a; memset(b.data + 100, 0xFF, 100);  CHECK(pimg_check_dir(b.data) == PIMG_ERR_CRC);
    b = a; h->count = 3;                     CHECK(pimg_check_dir(b.data) == PIMG_ERR_CRC);
    b = a; h->count = 0xFFFFFFFF;            CHECK(pimg_check_dir(b.data) == PIMG_ERR_COUNT);
    b = a; h->version = 2;                   CHECK(pimg_check_dir(b.data) == PIMG_ERR_VERSION);
    b = a; h->lvgl_minor = 5; fix_crc(&b);   CHECK(pimg_check_dir(b.data) == PIMG_ERR_LVGL);

    b = a; b.data[PIMG_SECTOR + 5] ^= 1;     CHECK(entry(&b, 0) == PIMG_ERR_DATA && entry(&b, 1) == PIMG_OK);
    b = a; e->name[0] = '1';                 CHECK(entry(&b, 0) == PIMG_ERR_NAME);
    b = a; memset(e->name, 'x', 16);         CHECK(entry(&b, 0) == PIMG_ERR_NAME);
    b = a; e->dsc.data_size--;               CHECK(entry(&b, 0) == PIMG_ERR_FORMAT);
    b = a; e->dsc.flags = 0x20;              CHECK(entry(&b, 0) == PIMG_ERR_FORMAT);
    b = a; e->image += 4;                    CHECK(entry(&b, 0) == PIMG_ERR_RANGE);
    b = a; e->dsc.data = PIMG_BASE;          CHECK(entry(&b, 0) == PIMG_ERR_RANGE);
    b = a; e->dsc.data += 4;                 CHECK(entry(&b, 0) == PIMG_ERR_RANGE);
    b = a; e->dsc.data = 0x10100000;         CHECK(entry(&b, 0) == PIMG_ERR_RANGE);
    b = a; e->dsc.data = 0;                  CHECK(entry(&b, 0) == PIMG_ERR_RANGE);
    b = a; e->dsc.data = 0xFFFFF000;         CHECK(entry(&b, 0) == PIMG_ERR_RANGE);
}

/** Ausgabe von picotool, IDs und cfg. */
static void test_devices(const char *tmp)
{
    PicoDevice d[4];
    char id[PICO_ID_LEN];
    CHECK(pico_id_parse("0xe66058388354b60c", id) == 0 && strcmp(id, ID1) == 0);
    CHECK(pico_id_parse("E66058388354B60", id) == -1 && pico_id_parse(ID1 "0", id) == -1);
    CHECK(pico_id_parse("", id) == -1 && pico_id_parse("ObenLinksObenLin", id) == -1);
    CHECK(pico_id_address(ID1) == 0x77 && pico_id_address(ID2) == 0x20);

    CHECK(picotool_parse_info("Device Information\n type:          RP2040\n flash size:    2048K\n"
                              " flash id:      0x" ID1 "\n", d, 4) == 1);
    CHECK(d[0].flash_kb == 2048 && strcmp(d[0].id, ID1) == 0);
    CHECK(picotool_parse_info("Multiple RP-series devices in BOOTSEL mode found:\n\nDevice at bus 1, address 5:\n---\n"
                              "Device Information\n flash size:  2048K\n flash id:  0x" ID1 "\n\n"
                              "Device at bus 1, address 6:\n---\nDevice Information\n flash size:  4096K\n"
                              " flash id:  0x" ID2, d, 4) == 2);
    CHECK(d[1].flash_kb == 4096 && strcmp(d[1].id, ID2) == 0);
    CHECK(picotool_parse_info("No accessible RP-series devices in BOOTSEL mode were found.\n", d, 4) == 0);
    CHECK(picotool_parse_info("", d, 4) == 0);

    char path[300];
    DevCfg c[4];
    snprintf(path, sizeof path, "%s/dev.cfg", tmp);
    FILE *f = fopen(path, "w");
    CHECK(f != NULL);
    if (!f) return;
    fputs("[Settings]\nDeviceID=9, DeviceName=Falsch, DeviceAddr=0x30\n[I2C]\nBus = 1\n"
          "DeviceID=1, DeviceName=ObenLinks,  DeviceAddr=0x77 ; Kommentar\n; DeviceID=3, DeviceName=Aus, DeviceAddr=0x21\n"
          "DeviceAddr=32, DeviceName=ObenRechts\nDeviceID=4, DeviceAddr=0x22\n[Identifiers]\n1, X, , Y\n", f);
    fclose(f);
    CHECK(devcfg_load(path, c, 4) == 3 && devcfg_bus(path) == 1);
    CHECK(devcfg_by_name(c, 3, "obenrechts") == 1 && c[1].address == 0x20);
    CHECK(devcfg_by_address(c, 3, 0x77) == 0 && devcfg_by_address(c, 3, 0x30) == -1);
    CHECK(c[2].address == 0x22 && !c[2].name[0] && !strcmp(c[2].number, "4"));
    CHECK(devcfg_load("/gibt/es/nicht.cfg", c, 4) == -1);
}

/**
 * Nachgebautes picotool. Der Flash liegt in $D/<ID>.flash, jeder Aufruf steht
 * in $D/log. Der Aufruf Nummer $FAIL scheitert.
 */
static const char fake[] =
    "#!/bin/sh\n"
    "D=\"$(dirname \"$0\")\"\n"
    "echo \"$@\" >> \"$D/log\"\n"
    "[ \"$(wc -l < \"$D/log\")\" = \"$FAIL\" ] && exit 3\n"
    "eval \"id=\\${$#}\"\n"
    "off() { echo $(( 0x$1 - 0x10000000 )); }\n"
    "case \"$1\" in\n"
    "info) [ -n \"$NODEV\" ] && { echo 'No accessible RP-series devices in BOOTSEL mode were found.'; exit 249; }\n"
    "      for f in \"$D\"/*.flash; do echo 'Device Information'; echo \" flash size:  ${KB:-2048}K\"\n"
    "      echo \" flash id:    0x$(basename \"$f\" .flash)\"; done ;;\n"
    "erase) [ \"$2 $5\" = '-r --ser' ] || exit 9\n"
    "      n=$(( $(off $4) - $(off $3) )); tr '\\0' '\\377' < /dev/zero | head -c $n |\n"
    "      dd of=\"$D/$id.flash\" bs=4096 seek=$(( $(off $3) / 4096 )) conv=notrunc 2>/dev/null ;;\n"
    "load) [ \"$2 $3 $5 $6 $7 $9\" = '-u -v -t bin -o --ser' ] || exit 9\n"
    "      dd if=\"$4\" of=\"$D/$id.flash\" bs=4096 seek=$(( $(off $8) / 4096 )) conv=notrunc 2>/dev/null ;;\n"
    "reboot) [ \"$2\" = '--ser' ] || exit 9 ;;\n"
    "*) exit 9 ;;\n"
    "esac\n";

/** Liest den Bildbereich eines nachgebauten Pico. */
static void read_flash(const char *tmp, const char *id, ImgArea *x)
{
    char path[300];
    snprintf(path, sizeof path, "%s/sim/%s.flash", tmp, id);
    FILE *f = fopen(path, "rb");
    CHECK(f != NULL);
    if (!f) return;
    CHECK(fseek(f, PIMG_BASE - 0x10000000, SEEK_SET) == 0 && fread(x->data, 1, PIMG_SIZE, f) == PIMG_SIZE);
    fclose(f);
}

/** Ganzer Ablauf mit dem Programm picoload und dem nachgebauten picotool. */
static void test_program(const char *tmp, const char *prog)
{
    char cmd[2000], base[1200];
    snprintf(cmd, sizeof cmd, "rm -rf '%s/sim' && mkdir -p '%s/sim' && head -c 2097152 /dev/urandom > '%s/sim/" ID1 ".flash' && "
             "cp '%s/sim/" ID1 ".flash' '%s/sim/" ID2 ".flash' && cp '%s/sim/" ID1 ".flash' '%s/vorher'",
             tmp, tmp, tmp, tmp, tmp, tmp, tmp);
    CHECK(sh(cmd) == 0);
    snprintf(cmd, sizeof cmd, "%s/sim/picotool", tmp);
    FILE *f = fopen(cmd, "w");
    CHECK(f != NULL);
    if (!f) return;
    fputs(fake, f);
    fclose(f);
    CHECK(chmod(cmd, 0755) == 0);

    clear();
    image("Haus.bin", 0x12, 240, 240, 480, 0, 0);
    image("Auto.bin", 0x14, 60, 50, 120, 0, 0);
    CHECK(imgarea_build(dir, &a) == 2);
    snprintf(base, sizeof base, "'%s' -c '%s/dev.cfg' -p '%s/sim/picotool'", prog, tmp, tmp);
    #define RUN(env, args) (snprintf(cmd, sizeof cmd, "rm -f '%s/sim/log'; " env " %s " args " > '%s/out' 2>&1", tmp, base, tmp), sh(cmd))
    #define RUN_DIR(env, args) (snprintf(cmd, sizeof cmd, "rm -f '%s/sim/log'; " env " %s -i '%s' " args " > '%s/out' 2>&1", tmp, base, dir, tmp), sh(cmd))
    #define GREP(what, file) (snprintf(cmd, sizeof cmd, "grep -q -- '%s' '%s/%s'", what, tmp, file), sh(cmd) == 0)

    /* laden ueber den Namen, der andere Pico und die Cores bleiben gleich */
    CHECK(RUN_DIR("", "obenlinks") == 0);
    read_flash(tmp, ID1, &b);
    CHECK(memcmp(a.data, b.data, a.used) == 0 && imgarea_verify(&b) == 0);
    CHECK(GREP("i2csetup 0x77", "out") && GREP("reboot --ser " ID1, "sim/log"));
    snprintf(cmd, sizeof cmd, "cd '%s' && cmp sim/" ID2 ".flash vorher && cmp -n 262144 sim/" ID1 ".flash vorher && "
             "cmp -i 1048576 sim/" ID1 ".flash vorher", tmp);
    CHECK(sh(cmd) == 0);

    /* laden ueber die ID, auch ohne cfg */
    CHECK(RUN_DIR("", ID2) == 0);
    read_flash(tmp, ID2, &b);
    CHECK(memcmp(a.data, b.data, a.used) == 0);
    CHECK(RUN_DIR("", "-c /gibt/es/nicht " ID2) == 0);
    CHECK(RUN_DIR("", "-c /gibt/es/nicht ObenLinks") == 1);

    /* Abbruch an jeder Stelle. Aufrufe: 1 info, 2 erase, 3 Daten, 4 Verzeichnis, 5 reboot */
    image("Neu.bin", 0x12, 100, 100, 200, 0, 0);
    CHECK(RUN_DIR("FAIL=2", "ObenLinks") == 1);
    read_flash(tmp, ID1, &b);
    CHECK(memcmp(a.data, b.data, a.used) == 0);                         /* noch alter Stand */
    CHECK(RUN_DIR("FAIL=3", "ObenLinks") == 1);
    read_flash(tmp, ID1, &b);
    CHECK(pimg_check_dir(b.data) == PIMG_ERR_EMPTY);
    CHECK(RUN_DIR("FAIL=4", "ObenLinks") == 1);
    read_flash(tmp, ID1, &b);
    CHECK(pimg_check_dir(b.data) == PIMG_ERR_EMPTY);
    CHECK(RUN_DIR("FAIL=5", "ObenLinks") == 1 && GREP("RESET", "out"));
    read_flash(tmp, ID1, &b);
    CHECK(imgarea_verify(&b) == 0 && ((PimgHeader *)b.data)->count == 3);

    /* fehlerhaftes Bild, zu kleiner Flash, falsches Display: nichts wird geschrieben */
    image("12.bin", 0x12, 8, 8, 16, 0, 0);
    CHECK(RUN_DIR("", "ObenLinks") == 1 && GREP("nicht veraendert", "out") && !GREP("erase", "sim/log"));
    snprintf(cmd, sizeof cmd, "rm '%s/12.bin'", dir);
    CHECK(sh(cmd) == 0);
    CHECK(RUN_DIR("KB=1024", "ObenLinks") == 1 && !GREP("erase", "sim/log"));
    CHECK(RUN_DIR("", "Unbekannt") == 1 && !GREP("erase", "sim/log"));
    CHECK(RUN_DIR("NODEV=1", "ObenLinks") == 1 && GREP("nicht am USB", "out") && !GREP("erase", "sim/log"));

    /* zwei Picos mit derselben Adresse: nicht raten (B60C und 0CB6 haben die gleiche Summe) */
    snprintf(cmd, sizeof cmd, "cp '%s/vorher' '%s/sim/E660583883540CB6.flash'", tmp, tmp);
    CHECK(sh(cmd) == 0);
    CHECK(RUN_DIR("", "ObenLinks") == 1 && GREP("2 Picos", "out") && !GREP("erase", "sim/log"));
    CHECK(RUN_DIR("", ID1) == 0);

    /* Anzeige, Ausgabe in eine Datei, falsche Aufrufe */
    CHECK(RUN("", "-s") == 0 && GREP(ID2 ".*0x20.*ObenRechts", "out"));
    CHECK(RUN("NODEV=1", "-s") == 1);
    snprintf(cmd, sizeof cmd, "'%s' -i '%s' -o '%s/area.bin' > '%s/out' 2>&1", prog, dir, tmp, tmp);
    CHECK(sh(cmd) == 0);
    CHECK(RUN_DIR("", "") == 0);
    CHECK(RUN("", "") == 2 && RUN("", "ObenLinks") == 2 && RUN("", "-s ObenLinks") == 2 && RUN("", "-x") == 2);
    snprintf(cmd, sizeof cmd, "'%s' -s -p /gibt/es/nicht > '%s/out' 2>&1", prog, tmp);
    CHECK(sh(cmd) == 1 && GREP("nicht starten", "out"));
}

/** Liest Start und Groesse eines Segments aus einer Memory-Map. */
static int map_segment(const char *path, const char *name, unsigned *start, unsigned *size)
{
    char line[512], key[64];
    int found = 0;
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    snprintf(key, sizeof key, "name=\"%s\"", name);
    while (fgets(line, sizeof line, f)) {
        char *s = strstr(line, " start=\""), *z = strstr(line, " size=\"");
        if (strstr(line, "<MemorySegment") && strstr(line, key) && s && z) {
            *start = (unsigned)strtoul(s + 8, NULL, 16);
            *size  = (unsigned)strtoul(z + 7, NULL, 16);
            found++;
        }
    }
    fclose(f);
    return found == 1 ? 0 : 1;
}

/** Vergleicht pimg_format.h mit den Memory-Maps, wenn DualCore daneben liegt. */
static void test_maps(void)
{
    static const char *map0 = "../DualCore/Core0/RP2040_M0_0_MemoryMap.xml";
    static const char *map1 = "../DualCore/Core1/RP2040_M1_1_MemoryMap.xml";
    unsigned s = 0, z = 0;
    if (access(map0, R_OK) != 0) {
        printf("DualCore liegt nicht neben fronius, Vergleich mit den Memory-Maps entfaellt\n");
        return;
    }
    CHECK(map_segment(map0, "IMAGES", &s, &z) == 0 && s == PIMG_BASE && z == PIMG_SIZE);
    CHECK(map_segment(map1, "IMAGES", &s, &z) == 0 && s == PIMG_BASE && z == PIMG_SIZE);
    CHECK(map_segment(map0, "FLASHCORE0", &s, &z) == 0 && s == CORE0_BASE && z == CORE0_SIZE);
    CHECK(map_segment(map0, "FLASHCORE1", &s, &z) == 0 && s == CORE1_BASE && z == CORE1_SIZE);
    CHECK(map_segment(map1, "FLASH", &s, &z) == 0 && s == CORE1_BASE && z == CORE1_SIZE);
}

int main(int argc, char **argv)
{
    if (argc != 3) { fprintf(stderr, "Aufruf: %s <arbeitsordner> <picoload>\n", argv[0]); return 2; }
    char cmd[600];
    snprintf(cmd, sizeof cmd, "mkdir -p '%s'", argv[1]);
    CHECK(sh(cmd) == 0);
    snprintf(dir, sizeof dir, "%s/bilder", argv[1]);
    setenv("PICO_USB_DIR", "/gibt/es/nicht", 1);        /* echte Picos am USB zaehlen nicht */

    /* Fehlermeldungen der Programmteile gehoeren hier zum Test */
    snprintf(cmd, sizeof cmd, "%s/stderr.txt", argv[1]);
    if (!freopen(cmd, "w", stderr)) return 2;

    test_format();
    test_build();
    test_bad_files();
    test_damaged();
    test_devices(argv[1]);
    test_program(argv[1], argv[2]);
    test_maps();
    printf("test_picoload: %s\n", failed ? "FEHLER" : "ok");
    return failed ? 1 : 0;
}
