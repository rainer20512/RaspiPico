/*******************************************************************************
 * @file    main.c
 * @brief   i2csetup: laedt ein Layout (XML-Datei) per I2C auf ein Pico-Display.
 *
 * Nachfolger des i2crunner. Die Werte der Datenpunkte setzt mqdisplay, i2csetup
 * fragt sie nicht ab. Beide Programme duerfen gleichzeitig laufen: Waehrend des
 * Ladens ist der I2C-Bus gesperrt, danach bekommt mqdisplay eine Nachricht und
 * sendet alle Werte neu (siehe pico_notify.h).
 *
 * Ablauf:
 *  -# Kommandozeile auswerten, XML-Datei ganz einlesen
 *  -# Bus sperren, Version der Firmware pruefen
 *  -# Parser zuruecksetzen, XML-Text senden, Meldungen des Pico ausgeben
 *  -# mqdisplay benachrichtigen
*******************************************************************************/
#include "pico_i2c.h"
#include "pico_notify.h"
#include "xmlsend.h"

#include <errno.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define DEFAULT_BUS   1         /**< /dev/i2c-1                              */
#define LOCK_WAIT_S   15        /**< so lange auf einen belegten Bus warten  */
#define LOCK_POLL_MS  50        /**< Abstand der Versuche                    */
#define IDLE_MS       2000      /**< so lange auf den Pico warten            */

/*******************************************************************************
 * @brief   Gibt die Hilfe aus.
 * @param   prog  Programmname
*******************************************************************************/
static void usage(const char *prog)
{
    printf("Aufruf: %s [-b bus] <adresse> [xml-datei]\n\n"
           "Laedt ein Layout auf ein Pico-Display. Ohne Datei wird nur die Version der\n"
           "Firmware angezeigt.\n\n"
           "  adresse    I2C-Adresse des Pico, z.B. 0x77 oder 119\n"
           "  -b bus     Nummer des I2C-Busses (Standard: %d)\n"
           "  -h         diese Hilfe anzeigen\n", prog, DEFAULT_BUS);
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
 * @brief   Sperrt den Bus und wartet dabei auf mqdisplay.
 * @param   bus  Bus
 * @return  0 bei Erfolg, -1 wenn der Bus belegt bleibt
*******************************************************************************/
static int lock_bus(PicoBus *bus)
{
    for (int ms = 0; ms < LOCK_WAIT_S * 1000; ms += LOCK_POLL_MS) {
        if (pico_lock(bus) == 0) return 0;
        usleep(LOCK_POLL_MS * 1000);
    }
    return -1;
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
    int bus_nr = DEFAULT_BUS, addr = 0, c;
    while ((c = getopt(argc, argv, "b:h")) != -1) {
        if (c == 'h') { usage(argv[0]); return 0; }
        if (c != 'b') { usage(argv[0]); return 1; }
        if (parse_number(optarg, 0, 22, &bus_nr) != 0) {
            fprintf(stderr, "Ungueltiger Bus: %s\n", optarg);
            return 1;
        }
    }
    if (argc - optind < 1 || argc - optind > 2) { usage(argv[0]); return 1; }
    if (parse_number(argv[optind], 0x03, 0x77, &addr) != 0) {
        fprintf(stderr, "Ungueltige I2C-Adresse: %s (erlaubt: 0x03 bis 0x77)\n", argv[optind]);
        return 1;
    }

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

    PicoBus bus;
    if (pico_open(&bus, bus_nr) != 0) {
        fprintf(stderr, "/dev/i2c-%d: %s\n", bus_nr, strerror(errno));
        return 1;
    }
    if (lock_bus(&bus) != 0) {
        fprintf(stderr, "Der I2C-Bus ist seit %d s belegt, Abbruch\n", LOCK_WAIT_S);
        return 1;
    }

    int version = 0;
    int rc = pico_wait_idle(&bus, addr, IDLE_MS, on_text, NULL);
    if (rc == PICO_OK) rc = pico_get_version(&bus, addr, &version);
    if (rc != PICO_OK) {
        fprintf(stderr, "Pico 0x%02x: %s\n", addr, error_text(rc));
        return 1;
    }
    printf("Pico 0x%02x: Firmware %d.%d.%d\n", addr, PICO_VER_MAJOR(version),
           PICO_VER_MINOR(version), PICO_VER_BUILD(version));
    fflush(stdout);
    if (!pico_version_ok(version)) {
        fprintf(stderr, "Diese Firmware passt nicht, noetig ist %d.%d oder eine neuere %d.x\n",
                PICO_VER_MAJOR(PICO_MIN_VERSION), PICO_VER_MINOR(PICO_MIN_VERSION),
                PICO_VER_MAJOR(PICO_MIN_VERSION));
        return 1;
    }
    if (!path) return 0;

    int packets;
    rc = xml_send(&bus, addr, text, len, on_text, NULL, &packets);
    pico_unlock(&bus);
    /* auch nach einem Abbruch: das alte Layout kann schon weg sein */
    int told = pico_notify_send(bus_nr, addr);
    pico_close(&bus);
    free(text);
    if (rc != PICO_OK) {
        fprintf(stderr, "Pico 0x%02x: %s, Abbruch nach %d Paketen\n", addr, error_text(rc), packets);
        return 1;
    }
    printf("%s: %zu Zeichen in %d Paketen gesendet\n", path, len, packets);
    printf(told ? "mqdisplay sendet jetzt alle Werte neu\n" : "mqdisplay laeuft nicht\n");
    return 0;
}
