/*******************************************************************************
 * @file    test_cfg.c
 * @brief   Test der Geraetezeilen in [I2C] der mqdisplay.cfg.
 *          Start: make test
*******************************************************************************/
#include "mqd_cfg.h"

#include <stdio.h>
#include <string.h>

static int failed;              /**< Anzahl Fehler */
static MqdConfig cfg;           /**< zuletzt gelesene Konfiguration */

/** Prueft eine Bedingung und meldet einen Fehler. */
#define CHECK(c) do { if (!(c)) { failed++; printf("FEHLER Zeile %d: %s\n", __LINE__, #c); } } while (0)

/** Schreibt [I2C] mit diesen Zeilen in eine Datei und liest sie. */
static int load(const char *path, const char *lines)
{
    FILE *f = fopen(path, "w");
    if (!f) { perror(path); return -2; }
    fprintf(f, "[I2C]\nBus = 1\n%s\n[Identifiers]\n1, Current_AC_Phase_1, , I1\n", lines);
    fclose(f);
    mqd_cfg_defaults(&cfg);
    int rc = mqd_cfg_load(path, &cfg, 1);
    remove(path);
    return rc;
}

int main(int argc, char **argv)
{
    if (argc != 2) { fprintf(stderr, "Aufruf: %s <temporaere Datei>\n", argv[0]); return 2; }
    const char *p = argv[1];

    /* Format aus der cfg des Nutzers, mit Leerzeichen am Ende */
    CHECK(load(p, "DeviceID=1, DeviceName=ObenLinks,  DeviceAddr=0x77\n"
                  "DeviceID=2, DeviceName=ObenRechts, DeviceAddr=0x20 \n") == 0);
    CHECK(cfg.display_count == 2 && cfg.i2c_bus == 1 && cfg.ids.count == 1);
    CHECK(strcmp(cfg.displays[0].name, "ObenLinks") == 0 && cfg.displays[0].address == 0x77);
    CHECK(strcmp(cfg.displays[1].name, "ObenRechts") == 0 && cfg.displays[1].address == 0x20);

    /* wichtig ist nur die Adresse; Reihenfolge und Schreibweise sind egal */
    CHECK(load(p, "deviceaddr = 32 , devicename = Unten Mitte\nDeviceAddr=0x21\n"
                  "DeviceID=7, DeviceAddr=0x22\nDeviceID=7, DeviceAddr=0x23") == 0);
    CHECK(cfg.display_count == 4 && cfg.displays[0].address == 32);
    CHECK(strcmp(cfg.displays[0].name, "Unten Mitte") == 0);
    CHECK(strcmp(cfg.displays[1].name, "ohne Namen") == 0);

    CHECK(load(p, "; DeviceID=1, DeviceAddr=0x77") == 0 && cfg.display_count == 0);

    /* Fehler */
    CHECK(load(p, "DeviceID=1, DeviceName=A") == -1);
    CHECK(load(p, "DeviceID=1, DeviceAddr=0x78") == -1);
    CHECK(load(p, "DeviceID=1, DeviceAddr=0x2g") == -1);
    CHECK(load(p, "DeviceID=1, DeviceAddr=") == -1);
    CHECK(load(p, "DeviceID=1, DeviceAdr=0x20") == -1);
    CHECK(load(p, "DeviceID=1, DeviceName, DeviceAddr=0x20") == -1);
    CHECK(load(p, "DeviceAddr=0x20, DeviceAddr=0x21") == -1);
    CHECK(load(p, "DeviceName=A, DeviceAddr=0x20\nDeviceName=B, DeviceAddr=32") == -1);

    /* DeviceSerial: genau 16 Hexziffern, Schreibweise egal, nur einmal */
    #define SER "DeviceSerial=E66058388354B60C"         /* Adresse 0x77 */
    CHECK(load(p, "DeviceID=1, DeviceName=L, DeviceSerial=e66058388354b60C \nDeviceName=R, DeviceAddr=0x20") == 0);
    CHECK(cfg.display_count == 2 && strcmp(cfg.displays[0].serial, "E66058388354B60C") == 0);
    CHECK(cfg.displays[0].address == 0x77 && !cfg.displays[1].serial[0] && cfg.displays[1].address == 0x20);
    CHECK(load(p, "DeviceSerial=E66058388354B60") == -1);
    CHECK(load(p, "DeviceSerial=E66058388354B60C0") == -1);
    CHECK(load(p, "DeviceSerial=0xE66058388354B6") == -1);
    CHECK(load(p, "DeviceSerial=0xE66058388354B60C") == -1);
    CHECK(load(p, "DeviceSerial=E66058388354B60G") == -1);
    CHECK(load(p, "DeviceSerial=") == -1);
    CHECK(load(p, SER ", " SER) == -1);
    CHECK(load(p, SER ", DeviceAddr=0x77") == -1);
    CHECK(load(p, SER "\nDeviceName=B, DeviceSerial=e66058388354b60c") == -1);

    /* derselbe Pico auch mit seiner Adresse: USB gilt, egal in welcher Reihenfolge */
    CHECK(load(p, "DeviceName=Alt, DeviceAddr=0x77\nDeviceName=Neu, " SER "\nDeviceName=R, DeviceAddr=0x20") == 0);
    CHECK(cfg.display_count == 2 && !strcmp(cfg.displays[0].name, "Neu") && !strcmp(cfg.displays[1].name, "R"));
    CHECK(load(p, "DeviceName=Neu, " SER "\nDeviceName=Alt, DeviceAddr=0x77") == 0);
    CHECK(cfg.display_count == 1 && !strcmp(cfg.displays[0].name, "Neu"));
    /* zwei Picos am USB mit derselben Adresse sind erlaubt */
    CHECK(load(p, SER "\nDeviceSerial=E660583883540CB6") == 0 && cfg.display_count == 2);

    /* so viele Geraete, wie es Adressen gibt */
    static char many[8192];
    size_t n = 0;
    for (int a = 0x03; a <= 0x77; a++)
        n += (size_t)snprintf(many + n, sizeof many - n, "DeviceID=%d, DeviceName=D%d, DeviceAddr=%d\n", a, a, a);
    CHECK(load(p, many) == 0 && cfg.display_count == 0x77 - 0x03 + 1);
    n = 0;
    for (int i = 0; i <= PICO_USB_MAX; i++)
        n += (size_t)snprintf(many + n, sizeof many - n, "DeviceSerial=00000000000000%02X\n", i);
    CHECK(load(p, many) == -1);

    printf(failed ? "cfg: %d Fehler\n" : "cfg: alle Tests bestanden\n", failed);
    return failed != 0;
}
