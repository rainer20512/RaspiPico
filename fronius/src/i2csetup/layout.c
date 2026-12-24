/*******************************************************************************
 * @file    layout.c
 * @brief   Liest ein Layout (XML-Datei) und laedt es auf ein Pico-Display.
*******************************************************************************/
#include "layout.h"
#include "xmlsend.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define IDLE_MS       2000      /**< so lange auf den Pico warten            */
#define CORE1_TRIES   50        /**< so oft nach Core1 fragen                */
#define CORE1_MS      200       /**< Abstand dafuer                          */
#define CORE1_LISTS_MS 500      /**< danach holt Core0 noch die Listen       */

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
 * @brief   Liest eine XML-Datei ganz ein.
 * @see     layout.h
*******************************************************************************/
char *layout_read(const char *path, size_t *len)
{
    char *text = read_file(path, len);
    if (!text) return NULL;
    *len = xml_squeeze(text, *len);
    if (*len > 0) return text;
    fprintf(stderr, "%s ist leer\n", path);
    free(text);
    return NULL;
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
 * @brief   Prueft und zeigt die Version der Firmware.
 * @see     layout.h
*******************************************************************************/
int layout_check(PicoBus *bus, int addr, const char *name)
{
    int version = 0;
    int rc = pico_wait_idle(bus, addr, IDLE_MS, on_text, NULL);
    if (rc == PICO_OK) rc = pico_get_version(bus, addr, &version);
    if (rc != PICO_OK) {
        fprintf(stderr, "Pico %s: %s\n", name, error_text(rc));
        return rc;
    }
    printf("Pico %s: Firmware %d.%d.%d\n", name, PICO_VER_MAJOR(version),
           PICO_VER_MINOR(version), PICO_VER_BUILD(version));
    fflush(stdout);
    if (pico_version_ok(version)) return PICO_OK;
    fprintf(stderr, "Diese Firmware passt nicht, noetig ist %d.%d oder eine neuere %d.x\n",
            PICO_VER_MAJOR(PICO_MIN_VERSION), PICO_VER_MINOR(PICO_MIN_VERSION),
            PICO_VER_MAJOR(PICO_MIN_VERSION));
    return LAYOUT_BAD_VERSION;
}

/*******************************************************************************
 * @brief   Sammelt Meldungen des Pico.
 * @param   user  Text, 256 Byte
 * @param   text  Meldung
*******************************************************************************/
static void collect_text(void *user, const char *text)
{
    strncat(user, text, 255 - strlen(user));
}

/*******************************************************************************
 * @brief   Wartet, bis Core1 sich bei Core0 gemeldet hat.
 * @see     layout.h
*******************************************************************************/
int layout_wait_core1(PicoBus *bus, int addr, const char *name)
{
    for (int i = 0; i < CORE1_TRIES; i++) {
        char text[256] = "";
        int rc = pico_reset_parser(bus, addr);
        if (rc == PICO_OK) rc = pico_wait_idle(bus, addr, IDLE_MS, collect_text, text);
        if (rc != PICO_OK) {
            fprintf(stderr, "Pico %s: %s\n", name, error_text(rc));
            return -1;
        }
        if (!strstr(text, "LVGL V?")) {
            if (i > 0) usleep(CORE1_LISTS_MS * 1000);
            return 0;
        }
        usleep(CORE1_MS * 1000);
    }
    fprintf(stderr, "Pico %s: Core1 meldet sich nicht\n", name);
    return -1;
}

/*******************************************************************************
 * @brief   Laedt das Layout.
 * @see     layout.h
*******************************************************************************/
int layout_send(PicoBus *bus, int addr, const char *name, const char *path, const char *text, size_t len)
{
    int packets;
    int rc = xml_send(bus, addr, text, len, on_text, NULL, &packets);
    if (rc != PICO_OK) {
        fprintf(stderr, "Pico %s: %s, Abbruch nach %d Paketen\n", name, error_text(rc), packets);
        return -1;
    }
    printf("%s: %zu Zeichen in %d Paketen gesendet\n", path, len, packets);
    fflush(stdout);
    return 0;
}
