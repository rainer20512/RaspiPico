/*******************************************************************************
 * @file    test_block.c
 * @brief   Setzt die Ausgabe von picoload -s in eine cfg ein und liest sie mit
 *          den Funktionen von mqdisplay. Start: make test
*******************************************************************************/
#include "mqd_cfg.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* A1 und A2 haben dieselbe I2C-Adresse 0x77 */
#define ID_A1 "E66058388354B60C"
#define ID_A2 "E660583883540CB6"

static int failed;              /**< Anzahl Fehler                       */
static MqdConfig cfg;           /**< zuletzt gelesene Konfiguration      */
static char dir[200];           /**< Arbeitsordner                       */
static const char *prog;        /**< picoload                            */
static char block[8192];        /**< letzte Ausgabe von picoload -s      */

/** Prueft eine Bedingung und meldet einen Fehler. */
#define CHECK(c) do { if (!(c)) { failed++; printf("FEHLER Zeile %d: %s\n", __LINE__, #c); } } while (0)

/**
 * Schreibt eine cfg mit diesen Geraetezeilen, laesst picoload -s mit diesen
 * Picos am USB laufen, ersetzt alle Zeilen mit Device durch die Ausgabe und
 * liest das Ergebnis. ids: durch Leerzeichen getrennt.
 */
static int run(const char *devices, const char *ids)
{
    char cmd[1500], path[300], line[1024];
    snprintf(path, sizeof path, "%s/alt.cfg", dir);
    FILE *f = fopen(path, "w");
    CHECK(f != NULL);
    if (!f) return -2;
    fprintf(f, "; Kopf\n[MQTT]\nHost = broker\n[I2C]\nBus = 1\n%s\n[Identifiers]\n1, X, , I1\n", devices);
    fclose(f);
    snprintf(cmd, sizeof cmd, "cd '%s' && rm -rf by-id && mkdir by-id && cp alt.cfg vorher.cfg && "
             "for i in %s; do : > by-id/usb-Raspberry_Pi_Pico_$i-if00; done", dir, ids);
    CHECK(system(cmd) == 0);
    snprintf(cmd, sizeof cmd, "PICO_USB_DIR='%s/by-id' %s -s -p true -c '%s/alt.cfg' > '%s/block' 2> '%s/err'",
             dir, prog, dir, dir, dir);
    int rc = system(cmd);
    CHECK((rc == 0) == (ids[0] != '\0'));
    snprintf(cmd, sizeof cmd, "cmp -s '%s/alt.cfg' '%s/vorher.cfg'", dir, dir);
    CHECK(system(cmd) == 0);                            /* die cfg wird nur gelesen */

    snprintf(path, sizeof path, "%s/block", dir);
    f = fopen(path, "r");
    CHECK(f != NULL);
    if (!f) return -2;
    block[fread(block, 1, sizeof block - 1, f)] = '\0';
    fclose(f);

    /* einsetzen: die erste Zeile mit Device wird zum Block, die anderen fallen weg */
    snprintf(path, sizeof path, "%s/neu.cfg", dir);
    char old[300];
    snprintf(old, sizeof old, "%s/alt.cfg", dir);
    FILE *in = fopen(old, "r"), *out = fopen(path, "w");
    CHECK(in && out);
    if (!in || !out) return -2;
    int done = 0;
    while (fgets(line, sizeof line, in)) {
        int device = strncasecmp(line, "Device", 6) == 0;
        if (!done && (device || strncmp(line, "[Identifiers]", 13) == 0)) { fputs(block, out); done = 1; }
        if (!device) fputs(line, out);
    }
    fclose(in);
    fclose(out);
    mqd_cfg_defaults(&cfg);
    return mqd_cfg_load(path, &cfg, 1);
}

/** 1 wenn Display i so in der gelesenen cfg steht. */
static int is(int i, const char *name, int addr, const char *serial)
{
    const DisplayCfg *d = &cfg.displays[i];
    return i < cfg.display_count && !strcmp(d->name, name) && !strcmp(d->serial, serial) &&
           (addr == 0 || d->address == addr);
}

int main(int argc, char **argv)
{
    char cmd[300];
    if (argc != 3) { fprintf(stderr, "Aufruf: %s <arbeitsordner> <picoload>\n", argv[0]); return 2; }
    snprintf(dir, sizeof dir, "%s", argv[1]);
    prog = argv[2];
    snprintf(cmd, sizeof cmd, "mkdir -p '%s'", dir);
    CHECK(system(cmd) == 0);
    snprintf(cmd, sizeof cmd, "%s/stderr.txt", dir);
    if (!freopen(cmd, "w", stderr)) return 2;

    static const char two[] = "DeviceID=1, DeviceName=ObenLinks,  DeviceAddr=0x77\n"
                              "DeviceID=2, DeviceName=ObenRechts, DeviceAddr=0x20 ; rechts";

    /* der Aufbau des Nutzers: links am USB, rechts am I2C-Bus */
    CHECK(run(two, "E6611C08CB918622") == 0 && cfg.display_count == 2);
    CHECK(is(0, "ObenLinks", 0x77, "E6611C08CB918622") && is(1, "ObenRechts", 0x20, ""));
    CHECK(strstr(block, "\nDeviceID=1, DeviceName=ObenLinks, DeviceSerial=E6611C08CB918622\n"));
    CHECK(strstr(block, "\nDeviceID=2, DeviceName=ObenRechts, DeviceAddr=0x20\n"));
    CHECK(!strcmp(cfg.mqtt_host, "broker") && cfg.ids.count == 1);

    /* noch einmal mit dem Ergebnis: nichts aendert sich */
    CHECK(run("DeviceID=1, DeviceName=ObenLinks, DeviceSerial=e6611c08cb918622\n"
              "DeviceID=2, DeviceName=ObenRechts, DeviceAddr=0x20", "E6611C08CB918622") == 0);
    CHECK(cfg.display_count == 2 && is(0, "ObenLinks", 0x77, "E6611C08CB918622") && is(1, "ObenRechts", 0x20, ""));

    /* kein Pico am USB: alles bleibt; ein fehlender Pico behaelt seine ID */
    CHECK(run(two, "") == 0 && is(0, "ObenLinks", 0x77, "") && is(1, "ObenRechts", 0x20, ""));
    CHECK(run("DeviceName=L, DeviceSerial=" ID_A1, "E66058388354B60D") == 0 && cfg.display_count == 2);
    CHECK(is(0, "L", 0x77, ID_A1) && is(1, "Pico_B60D", 0, "E66058388354B60D"));

    /* unbekannter Pico: naechste freie DeviceID, neuer Name; andere Zeilen ohne ID oder Namen */
    CHECK(run("DeviceID=1, DeviceAddr=0x21\nDeviceName=Ohne ID, DeviceAddr=0x22\nDeviceID=3, DeviceName=Drei, DeviceAddr=0x23",
              ID_A1) == 0);
    CHECK(cfg.display_count == 4 && is(0, "ohne Namen", 0x21, "") && is(1, "Ohne ID", 0x22, "") && is(3, "Pico_B60C", 0x77, ID_A1));
    CHECK(strstr(block, "\nDeviceID=2, DeviceName=Pico_B60C, DeviceSerial=" ID_A1 "\n"));

    /* Name schon vergeben */
    CHECK(run("DeviceID=1, DeviceName=Pico_B60C, DeviceAddr=0x21", ID_A1) == 0 && is(1, "Pico_4B60C", 0, ID_A1));

    /* zwei Picos mit derselben Adresse: nicht raten */
    CHECK(run(two, ID_A1 " " ID_A2) == 0 && cfg.display_count == 3);
    CHECK(is(0, "ObenRechts", 0x20, "") && is(1, "Pico_0CB6", 0x77, ID_A2) && is(2, "Pico_B60C", 0x77, ID_A1));
    CHECK(strstr(block, "mehrere Picos") && strstr(block, "\n; DeviceID=1, DeviceName=ObenLinks, DeviceAddr=0x77\n"));

    /* einer davon ist schon bekannt */
    CHECK(run("DeviceID=1, DeviceName=L, DeviceSerial=" ID_A1, ID_A1 " " ID_A2) == 0 && cfg.display_count == 2);
    CHECK(is(0, "L", 0x77, ID_A1) && is(1, "Pico_0CB6", 0x77, ID_A2));

    /* derselbe Pico doppelt in der cfg */
    CHECK(run("DeviceID=1, DeviceName=L, DeviceSerial=" ID_A1 "\nDeviceID=2, DeviceName=Alt, DeviceAddr=0x77", ID_A1) == 0);
    CHECK(cfg.display_count == 1 && is(0, "L", 0x77, ID_A1) && strstr(block, "\n; DeviceID=2, DeviceName=Alt"));

    /* cfg ohne Geraete */
    CHECK(run("", ID_A1) == 0 && cfg.display_count == 1 && is(0, "Pico_B60C", 0x77, ID_A1));

    /* ausser Geraetezeilen nur Kommentare */
    CHECK(run(two, ID_A1 " " ID_A2 " E66058388354B60D") == 0);
    for (char *l = strtok(block, "\n"); l; l = strtok(NULL, "\n"))
        CHECK(l[0] == ';' || strncmp(l, "Device", 6) == 0);

    printf(failed ? "picoload -s: %d Fehler\n" : "picoload -s: alle Tests bestanden\n", failed);
    return failed != 0;
}
