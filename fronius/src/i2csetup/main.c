/*******************************************************************************
 * @file    main.c
 * @brief   i2csetup: laedt ein Layout (XML-Datei) per I2C oder USB auf ein
 *          Pico-Display.
 *
 * Nachfolger des i2crunner. Die Werte der Datenpunkte setzt mqdisplay, i2csetup
 * fragt sie nicht ab. Beide Programme duerfen gleichzeitig laufen: Waehrend des
 * Ladens ist der I2C-Bus bzw. die USB-Verbindung gesperrt, danach bekommt
 * mqdisplay eine Nachricht und sendet alle Werte neu (siehe pico_notify.h).
 *
 * Ablauf:
 *  -# Kommandozeile auswerten, XML-Datei ganz einlesen
 *  -# Verbindung oeffnen und sperren, Version der Firmware pruefen
 *  -# Parser zuruecksetzen, XML-Text senden, Meldungen des Pico ausgeben
 *  -# mqdisplay benachrichtigen
*******************************************************************************/
#include "devcfg.h"
#include "pico_i2c.h"
#include "pico_notify.h"
#include "pico_usb.h"
#include "xmlsend.h"

#include <errno.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define DEFAULT_BUS   1         /**< /dev/i2c-1                              */
#define DEFAULT_CFG   "mqdisplay.cfg"   /**< fuer DeviceName                 */
#define LOCK_WAIT_S   15        /**< so lange auf einen belegten Bus warten  */
#define LOCK_POLL_MS  50        /**< Abstand der Versuche                    */
#define IDLE_MS       2000      /**< so lange auf den Pico warten            */

/** Das Display, auf das geladen wird. */
typedef struct {
    int  bus;                   /**< Nummer des I2C-Busses                   */
    int  addr;                  /**< 7-Bit-Adresse                           */
    char id[PICO_ID_LEN];       /**< ID, leer = I2C                          */
    char text[PICO_ID_LEN];     /**< Adresse oder ID fuer Meldungen          */
} Target;

/*******************************************************************************
 * @brief   Gibt die Hilfe aus.
 * @param   prog  Programmname
*******************************************************************************/
static void usage(const char *prog)
{
    printf("Aufruf: %s [-b bus] [-c cfg] <display> [xml-datei]\n\n"
           "Laedt ein Layout auf ein Pico-Display. Ohne Datei wird nur die Version der\n"
           "Firmware angezeigt.\n\n"
           "  display    I2C-Adresse des Pico, z.B. 0x77 oder 119,\n"
           "             oder die ID eines Pico am USB (16 Hexziffern, zeigt picoload -s),\n"
           "             oder ein DeviceName aus der cfg-Datei\n"
           "  -b bus     Nummer des I2C-Busses (Standard: %d, bei DeviceName aus der cfg)\n"
           "  -c cfg     cfg-Datei von mqdisplay fuer DeviceName (Standard: %s)\n"
           "  -h         diese Hilfe anzeigen\n", prog, DEFAULT_BUS, DEFAULT_CFG);
}

/*******************************************************************************
 * @brief   Liest eine Zahl, dezimal oder hexadezimal mit 0x.
 * @param   text  Text
 * @param   min   kleinster erlaubter Wert
 * @param   max   groesster erlaubter Wert
 * @param   out   Ergebnis
 * @return  0 bei Erfolg, -1 bei ungueltigem Wert
*******************************************************************************/
static int parse_number(const char *text, int min, int max, int *out)
{
    char *end;
    int hex = text[0] == '0' && (text[1] == 'x' || text[1] == 'X');
    long v = strtol(text, &end, hex ? 16 : 10);
    if (end == text || *end || v < min || v > max) return -1;
    *out = (int)v;
    return 0;
}

/*******************************************************************************
 * @brief   Liest eine Datei ganz ein.
 * @param   path  Dateiname
 * @param   len   Ergebnis: Laenge
 * @return  Inhalt (mit free() freigeben) oder NULL, Fehler ist gemeldet
*******************************************************************************/
static char *read_file(const char *path, size_t *len)
{
    char *buf = NULL;
    size_t size = 0, n = 0, got = 1;
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "%s: %s\n", path, strerror(errno));
        return NULL;
    }
    while (got > 0) {
        if (n == size) {
            char *p = realloc(buf, size += 4096);
            if (!p) { fprintf(stderr, "%s: zu gross\n", path); break; }
            buf = p;
        }
        got = fread(buf + n, 1, size - n, f);
        n += got;
    }
    int bad = got > 0;                  /* realloc fehlgeschlagen */
    if (!bad && ferror(f)) {
        fprintf(stderr, "%s: %s\n", path, strerror(errno));
        bad = 1;
    }
    fclose(f);
    if (bad) { free(buf); return NULL; }
    *len = n;
    return buf;
}

/*******************************************************************************
 * @brief   Gibt eine Meldung des Pico aus.
 * @param   user  unbenutzt
 * @param   text  Meldung
*******************************************************************************/
static void on_text(void *user, const char *text)
{
    (void)user;
    fputs(text, stderr);
}

/*******************************************************************************
 * @brief   Bestimmt das Display. 16 Hexziffern sind eine ID, eine Zahl ist eine
 *          I2C-Adresse, alles andere ein DeviceName.
 * @param   text  Angabe auf der Kommandozeile
 * @param   cfg   cfg-Datei fuer den DeviceName
 * @param   bus   Nummer des I2C-Busses, -1 = nicht angegeben
 * @param   t     Ergebnis
 * @return  0 bei Erfolg, -1 bei Fehler (gemeldet)
*******************************************************************************/
static int find_target(const char *text, const char *cfg, int bus, Target *t)
{
    static DevCfg dev[DEVCFG_MAX];
    memset(t, 0, sizeof *t);
    t->bus = bus >= 0 ? bus : DEFAULT_BUS;

    if (pico_id_parse_exact(text, t->id) != 0) {
        t->id[0] = '\0';
        if (parse_number(text, 0x03, 0x77, &t->addr) != 0) {
            int hex = text[0] == '0' && (text[1] == 'x' || text[1] == 'X');
            if (!text[strspn(text, "0123456789")] || (hex && !text[2 + strspn(text + 2, "0123456789abcdefABCDEF")])) {
                fprintf(stderr, "Ungueltige I2C-Adresse: %s (erlaubt: 0x03 bis 0x77)\n", text);
                return -1;
            }
            int n = devcfg_load(cfg, dev, DEVCFG_MAX);
            int i = n < 0 ? -1 : devcfg_by_name(dev, n, text);
            if (i < 0) {
                if (n >= 0) fprintf(stderr, "Display '%s' steht nicht in %s\n", text, cfg);
                return -1;
            }
            t->addr = dev[i].address;
            memcpy(t->id, dev[i].serial, sizeof t->id);
            if (bus < 0 && (n = devcfg_bus(cfg)) >= 0) t->bus = n;
        }
    }
    if (t->id[0]) memcpy(t->text, t->id, sizeof t->text);
    else          snprintf(t->text, sizeof t->text, "0x%02x", t->addr);
    return 0;
}

/*******************************************************************************
 * @brief   Oeffnet und sperrt die Verbindung, wartet dabei auf mqdisplay.
 * @param   t    Display
 * @param   i2c  Speicher fuer eine I2C-Verbindung
 * @param   usb  Speicher fuer eine USB-Verbindung
 * @return  Verbindung oder NULL (gemeldet)
*******************************************************************************/
static PicoBus *open_bus(const Target *t, PicoBus *i2c, PicoUsb *usb)
{
    PicoBus *bus = t->id[0] ? &usb->bus : i2c;
    bus->fd = -1;
    if (!t->id[0] && pico_open(i2c, t->bus) != 0) {
        fprintf(stderr, "/dev/i2c-%d: %s\n", t->bus, strerror(errno));
        return NULL;
    }
    for (int ms = 0; ms < LOCK_WAIT_S * 1000; ms += LOCK_POLL_MS) {
        int rc = bus->fd >= 0 ? PICO_USB_OK : pico_usb_open(usb, t->id);
        if (rc == PICO_USB_MISSING) {
            char found[(PICO_ID_LEN + 1) * PICO_USB_MAX + 32];
            pico_usb_found_text(found, sizeof found);
            fprintf(stderr, "Pico %s ist nicht am USB (%s)\n", t->id, found);
            return NULL;
        }
        if (rc == PICO_USB_ERROR) {
            fprintf(stderr, "Pico %s: %s\n", t->id, strerror(errno));
            return NULL;
        }
        if (rc == PICO_USB_OK && pico_lock(bus) == 0) return bus;
        usleep(LOCK_POLL_MS * 1000);
    }
    fprintf(stderr, t->id[0] ? "Die USB-Verbindung ist seit %d s belegt, Abbruch\n"
                             : "Der I2C-Bus ist seit %d s belegt, Abbruch\n", LOCK_WAIT_S);
    pico_close(bus);
    return NULL;
}

/*******************************************************************************
 * @brief   Weist darauf hin, wenn ein Pico mit dieser I2C-Adresse am USB haengt.
 *          Benutzt mqdisplay ihn dort, antwortet er nicht auf I2C.
 * @param   addr  7-Bit-Adresse
*******************************************************************************/
static void hint_usb(int addr)
{
    char id[PICO_USB_MAX][PICO_ID_LEN];
    int n = pico_usb_scan(id, PICO_USB_MAX);
    for (int i = 0; i < n; i++)
        if (pico_id_address(id[i]) == addr)
            fprintf(stderr, "Am USB haengt ein Pico mit dieser Adresse, dort geht es mit: i2csetup %s\n", id[i]);
}

/*******************************************************************************
 * @brief   Beschreibt einen Uebertragungsfehler.
 * @param   rc  PICO_ERR_...
 * @return  Text
*******************************************************************************/
static const char *error_text(int rc)
{
    return rc == PICO_ERR_BUSY  ? "wird nicht fertig" :
           rc == PICO_ERR_PROTO ? "unverstaendliche Antwort" : "antwortet nicht";
}

/*******************************************************************************
 * @brief   Programmeinstieg.
 * @param   argc  Anzahl Argumente
 * @param   argv  Argumente, siehe usage()
 * @return  0 bei Erfolg, 1 bei Fehler
*******************************************************************************/
int main(int argc, char **argv)
{
    const char *cfg = DEFAULT_CFG;
    int bus_nr = -1, c;
    while ((c = getopt(argc, argv, "b:c:h")) != -1) {
        if (c == 'h') { usage(argv[0]); return 0; }
        if (c == 'c') { cfg = optarg; continue; }
        if (c != 'b') { usage(argv[0]); return 1; }
        if (parse_number(optarg, 0, 22, &bus_nr) != 0) {
            fprintf(stderr, "Ungueltiger Bus: %s\n", optarg);
            return 1;
        }
    }
    if (argc - optind < 1 || argc - optind > 2) { usage(argv[0]); return 1; }
    Target t;
    if (find_target(argv[optind], cfg, bus_nr, &t) != 0) return 1;

    /* zuerst die Datei: bei einem Fehler bleibt der Pico unveraendert */
    const char *path = optind + 1 < argc ? argv[optind + 1] : NULL;
    char *text = NULL;
    size_t len = 0;
    if (path) {
        text = read_file(path, &len);
        if (!text) return 1;
        len = xml_squeeze(text, len);
        if (len == 0) {
            fprintf(stderr, "%s ist leer\n", path);
            return 1;
        }
    }

    static PicoBus i2c;
    static PicoUsb usb;
    PicoBus *bus = open_bus(&t, &i2c, &usb);
    if (!bus) return 1;

    int version = 0;
    int rc = pico_wait_idle(bus, t.addr, IDLE_MS, on_text, NULL);
    if (rc == PICO_OK) rc = pico_get_version(bus, t.addr, &version);
    if (rc != PICO_OK) {
        fprintf(stderr, "Pico %s: %s\n", t.text, error_text(rc));
        if (!t.id[0]) hint_usb(t.addr);
        return 1;
    }
    printf("Pico %s: Firmware %d.%d.%d\n", t.text, PICO_VER_MAJOR(version),
           PICO_VER_MINOR(version), PICO_VER_BUILD(version));
    fflush(stdout);
    if (!pico_version_ok(version)) {
        fprintf(stderr, "Diese Firmware passt nicht, noetig ist %d.%d oder eine neuere %d.x\n",
                PICO_VER_MAJOR(PICO_MIN_VERSION), PICO_VER_MINOR(PICO_MIN_VERSION),
                PICO_VER_MAJOR(PICO_MIN_VERSION));
        return 1;
    }
    if (!path) { pico_close(bus); return 0; }

    int packets;
    rc = xml_send(bus, t.addr, text, len, on_text, NULL, &packets);
    pico_close(bus);                    /* hebt auch die Sperre auf */
    /* auch nach einem Abbruch: das alte Layout kann schon weg sein */
    int told = t.id[0] ? pico_notify_send_usb(t.id) : pico_notify_send(t.bus, t.addr);
    free(text);
    if (rc != PICO_OK) {
        fprintf(stderr, "Pico %s: %s, Abbruch nach %d Paketen\n", t.text, error_text(rc), packets);
        return 1;
    }
    printf("%s: %zu Zeichen in %d Paketen gesendet\n", path, len, packets);
    printf(told ? "mqdisplay sendet jetzt alle Werte neu\n" : "mqdisplay laeuft nicht\n");
    return 0;
}
