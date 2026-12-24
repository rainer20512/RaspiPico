/*******************************************************************************
 * @file    test_sysname.c
 * @brief   Test der Systemnamen: sysname.c und ihre Zeilen in [Identifiers].
 *          Start: make test
*******************************************************************************/
#include "mqd_cfg.h"
#include "sysname.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int failed;              /**< Anzahl Fehler */
static MqdConfig cfg;           /**< gelesene Konfiguration */

/** Prueft eine Bedingung und meldet einen Fehler. */
#define CHECK(c) do { if (!(c)) { failed++; printf("FEHLER Zeile %d: %s\n", __LINE__, #c); } } while (0)

/** Prueft die Ausgabe eines Zeitformats. */
static int shows(const char *fmt, long long t, const char *expected)
{
    char out[64];
    sysname_time_format(fmt, t, out, sizeof out);
    if (strcmp(out, expected) == 0) return 1;
    printf("  '%s' liefert '%s' statt '%s'\n", fmt, out, expected);
    return 0;
}

static void test_time(void)
{
    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
    tzset();
    CHECK(shows("%H:%M:%S", 1798122309, "15:25:09"));        /* 24.12.2026, Winterzeit */
    CHECK(shows("%d.%m.%Y %H:%M:%S", 1782864000, "01.07.2026 02:00:00"));   /* Sommerzeit */
    CHECK(shows("%-H", 1782864000, "2"));
    CHECK(shows("%s", 1782864000, "1782864000"));

    CHECK(sysname_time_check("%H") == 0 && sysname_time_check("%H:%M Uhr") == 0);
    CHECK(sysname_time_check("%-H") == 0 && sysname_time_check("100%% %S") == 0);
    CHECK(sysname_time_check("%") == -1 && sysname_time_check("%-") == -1);
    CHECK(sysname_time_check("%.1f") == -1 && sysname_time_check("Uhr") == -1);
    CHECK(sysname_time_check("%%") == -1 && sysname_time_check("%H%") == -1);
}

/** Zeilen aus der cfg des Nutzers, mit Tabulatoren und Komma am Ende. */
static void test_cfg_lines(const char *path)
{
    FILE *f = fopen(path, "w");
    CHECK(f != NULL);
    if (!f) return;
    fprintf(f, "[Identifiers]\n"
               "48, $UNIXTIME\t\t\t, %%H, HOUR,\n"
               "49, $UNIXTIME\t\t\t, %%M, MIN,\n"
               "51, $IDLETIME\t\t\t, \t, MQTTDEAD, outval=(inval >=300 ? 1:0 )\n"
               "52, $UNIXTIME, %%.1f, X\n"
               "53, $QUATSCH, , Y\n");
    fclose(f);
    mqd_cfg_defaults(&cfg);
    CHECK(mqd_cfg_load(path, &cfg, 1) == 0 && cfg.ids.count == 5);
    const IdEntry *e = cfg.ids.entries;
    CHECK(strcmp(e[0].name, "$UNIXTIME") == 0 && strcmp(e[0].format, "%H") == 0);
    CHECK(strcmp(e[0].display, "HOUR") == 0 && !e[0].conv[0]);
    CHECK(strcmp(e[1].display, "MIN") == 0);
    CHECK(strcmp(e[2].display, "MQTTDEAD") == 0 && !e[2].format[0] &&
          strcmp(e[2].conv, "outval=(inval >=300 ? 1:0 )") == 0);
    CHECK(!e[3].format[0]);                             /* kein Zeitformat, geleert */

    /* frpoll -w: Systemnamen behalten ihre ID, alte FroniusNamen nicht */
    static MeterData md;
    int added, dropped;
    CHECK(idfile_merge(&cfg.ids, &md, &added, &dropped) == 0 && added == 0 && dropped == 0);
    CHECK(cfg.ids.entries[0].id == 48 && cfg.ids.entries[2].id == 51);
    remove(path);
}

int main(int argc, char **argv)
{
    if (argc != 2) { fprintf(stderr, "Aufruf: %s <temporaere Datei>\n", argv[0]); return 2; }
    CHECK(sysname_find("$UNIXTIME") == SYS_UNIXTIME && sysname_find("$IDLETIME") == SYS_IDLETIME);
    CHECK(sysname_find("$unixtime") == SYS_UNKNOWN && sysname_find("$") == SYS_UNKNOWN);
    CHECK(sysname_find("Current_AC_Phase_1") == SYS_NONE && sysname_find("") == SYS_NONE);
    test_time();
    test_cfg_lines(argv[1]);
    printf(failed ? "Systemnamen: %d Fehler\n" : "Systemnamen: alle Tests bestanden\n", failed);
    return failed != 0;
}