/*******************************************************************************
 * @file    test_watch.c
 * @brief   Test der Ueberwachung aus watch.c mit vorgegebener Zeit.
 *          Start: make test
*******************************************************************************/
#include "watch.h"

#include <stdio.h>

static int failed;              /**< Anzahl Fehler */

/** Prueft eine Bedingung und meldet einen Fehler. */
#define CHECK(c) do { if (!(c)) { failed++; printf("FEHLER Zeile %d: %s\n", __LINE__, #c); } } while (0)

int main(void)
{
    const long long s = 1000, t = WATCH_STALL_S * s, start = 5000000;
    Watch w;

    /* nie ein Wert: nach 15 min, danach alle weiteren 15 min genau einmal */
    CHECK(WATCH_STALL_S == 900);
    watch_value(&w, start);
    CHECK(watch_due(&w, start) == 0);
    CHECK(watch_due(&w, start + t - 1) == 0);
    CHECK(watch_due(&w, start + t) == 900);
    CHECK(watch_due(&w, start + t + 100) == 0);
    CHECK(watch_due(&w, start + 2 * t - 1) == 0);
    CHECK(watch_due(&w, start + 2 * t + 100) == 1800);
    CHECK(watch_due(&w, start + 3 * t) == 2700);    /* verschiebt sich nicht */

    /* ein Wert setzt die Zeit zurueck */
    watch_value(&w, start + 3 * t + 10 * s);
    CHECK(watch_due(&w, start + 4 * t) == 0);
    CHECK(watch_due(&w, start + 4 * t + 10 * s) == 900);

    /* lange nicht geprueft: eine Meldung, nicht mehrere nachgeholt */
    CHECK(watch_due(&w, start + 10 * t) > 900);
    CHECK(watch_due(&w, start + 10 * t + 100) == 0);

    printf(failed ? "%d Fehler\n" : "alle Tests bestanden\n", failed);
    return failed != 0;
}
