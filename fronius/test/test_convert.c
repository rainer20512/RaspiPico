/*******************************************************************************
 * @file    test_convert.c
 * @brief   Test des Feldes "Umrechnung": convert.c und idfile.c.
 *
 * E(x) laesst dieselbe Formel vom C-Compiler und von convert.c rechnen und
 * vergleicht. Start: make test
*******************************************************************************/
#include "convert.h"
#include "idfile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int failed;              /**< Anzahl Fehler */

/** Prueft eine Bedingung und meldet einen Fehler. */
#define CHECK(c) do { if (!(c)) { failed++; printf("FEHLER Zeile %d: %s\n", __LINE__, #c); } } while (0)

/** Vergleicht eine Formel mit dem Ergebnis des Compilers. */
#define E(x) formula(#x, (int32_t)(x), inval, __LINE__)

static void formula(const char *text, int32_t want, int32_t inval, int line)
{
    char def[ID_MAX_CONV], raw[16];
    const char *err = "";
    int32_t got = 0;
    snprintf(def, sizeof def, "outval=%s", text);
    snprintf(raw, sizeof raw, "%d", inval);
    if (convert_check(def, &err) != 0 || convert_apply(def, raw, &got, &err) != 0 || got != want) {
        failed++;
        printf("FEHLER Zeile %d: %s mit inval=%d: %d statt %d %s\n", line, text, inval, got, want, err);
    }
}

/** 1 wenn die Umrechnung genau diesen Wert liefert. */
static int gives(const char *def, const char *raw, int32_t want)
{
    const char *err = "";
    int32_t v = 0;
    if (convert_check(def, &err) == 0 && convert_apply(def, raw, &v, &err) == 0 && v == want) return 1;
    printf("  '%s' mit '%s': %d %s\n", def, raw, v, err);
    return 0;
}

/** 1 wenn die Schreibweise stimmt, das Rechnen aber einen Fehler meldet. */
static int no_value(const char *def, const char *raw)
{
    const char *err = NULL;
    int32_t v;
    return convert_check(def, &err) == 0 && convert_apply(def, raw, &v, &err) != 0 && err;
}

/** 1 wenn die Schreibweise abgelehnt wird. */
static int invalid(const char *def)
{
    const char *err = NULL;
    return convert_check(def, &err) != 0 && err;
}

static void test_formulas(void)
{
    static const int32_t in[] = { 0, 1, -1, 7, -7, 16, 17, 34, 1600, 1601, -40, 100000 };
    for (size_t i = 0; i < sizeof in / sizeof in[0]; i++) {
        int32_t inval = in[i];
        E((inval > 16 ? 0xff0000 : 0x00ff00));
        E((inval+40) << 8);
        E(inval > 16 ? 34 : 55);
        E(inval - 3 - 2);
        E(100 / 7 / 2 * inval % 5);
        E(1 + 2 * inval - 3);
        E(inval & 3 == 3);
        E(inval | 1 ^ 7 & inval);
        E(inval << 1 + 2);
        E(inval >> 2);
        E(inval / 3 + inval % 3);
        E(!inval + ~inval - -inval);
        E(inval < 5 == 1);
        E(inval <= 7 != inval >= 7);
        E(inval > 5 && inval < 50 || inval == -1);
        E(inval == 0 ? 0 : 1000 / inval);
        E(inval != 0 && 1000 / inval > 10);
        E(inval == 0 || 1000 / inval > 10);
        E(inval < 0 ? 1 : inval < 10 ? 2 : inval < 100 ? 3 : 4);
        E(inval < 0 ? inval < -5 ? 1 : 2 : 3);
        E(inval ? 1 : 0 ? 2 : 3);
        E(0xFFFFFFFF ^ inval);
        E(((((inval)))) * (2 + 3));
        E(+inval - +3);
    }
}

static void test_scale(void)
{
    CHECK(gives("scalefactor=2", "1.6", 160));
    CHECK(gives("scalefactor=-3", "4500", 5));
    CHECK(gives("scalefactor=2", "1.36", 136));
    CHECK(gives("scalefactor=2", "0.29", 29));
    CHECK(gives("scalefactor=2", "1.35825526714325", 136));
    CHECK(gives("ScaleFactor = +2 ;", "-0.514687478542328", -51));
    CHECK(gives("scalefactor=2", "0.576093733310699", 58));
    CHECK(gives("scalefactor=2", "0.004", 0) && gives("scalefactor=2", "0.005", 1));
    CHECK(gives("scalefactor=2", "-0.005", -1) && gives("scalefactor=2", "0.0049999", 0));
    CHECK(gives("scalefactor=2", "9.995", 1000) && gives("scalefactor=2", "-9.995", -1000));
    CHECK(gives("scalefactor=-3", "4499", 4) && gives("scalefactor=-3", "-4500", -5));
    CHECK(gives("scalefactor=-3", "500", 1) && gives("scalefactor=-3", "499", 0));
    CHECK(gives("scalefactor=-3", "95", 0));
    CHECK(gives("scalefactor=2", "5.76e-01", 58) && gives("scalefactor=0", "0005.5", 6));
    CHECK(gives("scalefactor=0", "-0.9", -1) && gives("scalefactor=0", "0.4", 0));
    CHECK(gives("scalefactor=0", "2147483647.4", INT32_MAX));
    CHECK(no_value("scalefactor=0", "2147483647.5"));
    CHECK(gives("scalefactor=0", "-2147483648.4", INT32_MIN));
    CHECK(no_value("scalefactor=0", "-2147483648.5"));
    /* ohne scalefactor: ganzzahliger Teil */
    CHECK(gives("", "0.9", 0) && gives("", "-0.9", 0) && gives("", "2147483647.9", INT32_MAX));
    CHECK(gives("outval=inval", "296.9", 296));
    CHECK(gives("scalefactor=6", "1.5e-05", 15));
    CHECK(gives("scalefactor=-2", "1.5E+3", 15));
    CHECK(gives("scalefactor=-20", "4500", 0));
    CHECK(gives("scalefactor=20", "0.000", 0));
    CHECK(gives("scalefactor=0", "2147483647", 2147483647));
    CHECK(gives("scalefactor=0", "-2147483648", INT32_MIN));
    CHECK(gives("scalefactor=3; Outval=(inval > 1600 ? 0xff0000 : 0x00ff00)", "1.6", 0x00ff00));
    CHECK(gives("scalefactor=3; Outval=(inval > 1600 ? 0xff0000 : 0x00ff00)", "1.601", 0xff0000));
    CHECK(gives("outval=INVAL+1;scalefactor=1", "2.5", 26));
    CHECK(no_value("scalefactor=0", "2147483648"));
    CHECK(no_value("scalefactor=9", "3.0"));
    CHECK(no_value("scalefactor=0", "Smartmeter IP"));
    CHECK(no_value("scalefactor=0", "1.2.3"));
    CHECK(no_value("scalefactor=0", "1e"));
    CHECK(no_value("scalefactor=0", ""));
}

static void test_errors(void)
{
    CHECK(no_value("outval=1/inval", "0"));
    CHECK(no_value("outval=1%inval", "0"));
    CHECK(no_value("outval=inval*inval", "50000"));
    CHECK(no_value("outval=inval+1", "2147483647"));
    CHECK(no_value("outval=-inval", "-2147483648"));
    CHECK(no_value("outval=inval/-1", "-2147483648"));
    CHECK(no_value("outval=1<<inval", "32"));
    CHECK(no_value("outval=1>>inval", "-1"));
    CHECK(gives("outval=1<<inval", "31", INT32_MIN));

    static const char *bad[] = {
        "outval=", "outval=(inval", "outval=inval)", "outval=inval+", "outval=inval 3",
        "outval=inval ? 1", "outval=inval ? 1 :", "outval=inval = 3", "outval=inval--",
        "outval=--inval", "outval=inval++1", "outval=x+1", "outval=invalid", "outval=1.5*inval",
        "outval=010", "outval=0x", "outval=12u", "outval=2147483648", "outval=0x100000000",
        "outval=inval += 1", "outval=sin(inval)", "outval=1; outval=2", "scalefactor=1; scalefactor=2",
        "scalefactor=1.5", "scalefactor=21", "scalefactor=", "scalfactor=2", "inval+1", "outval=()",
        "outval=0 && (1", "outval=1 ? 2 : x",
        "outval=HOUR", "outval=HOUR inval", "outval=HOUR()", "outval=HOUR(inval", "outval=HOURS(inval)",
        "outval=HOUR(inval) 3", "outval=MIN(inval)", "outval=inval(3)", "outval=0 && DAY(",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
        if (!invalid(bad[i])) { failed++; printf("FEHLER: '%s' wurde angenommen\n", bad[i]); }
}

/** Datumsfunktionen, deutsche Zeitzone. */
static void test_date(void)
{
    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
    tzset();
    static const struct { const char *raw; int h, mi, s, d, mo, y, wd; } t[] = {
        { "1798122309", 15, 25, 9, 24, 12, 2026, 4 },   /* Donnerstag, Winterzeit      */
        { "1782864000", 2, 0, 0, 1, 7, 2026, 3 },       /* Mittwoch, Sommerzeit        */
        { "1798412400", 0, 0, 0, 28, 12, 2026, 1 },     /* Montag, UTC ist noch Sonntag */
        { "1798326000", 0, 0, 0, 27, 12, 2026, 0 },     /* Sonntag                     */
        { "1774745999", 1, 59, 59, 29, 3, 2026, 0 },    /* letzte Sekunde Winterzeit   */
        { "1774746000", 3, 0, 0, 29, 3, 2026, 0 },      /* erste Sekunde Sommerzeit    */
        { "0", 1, 0, 0, 1, 1, 1970, 4 },
    };
    for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) {
        CHECK(gives("outval=HOUR(inval)", t[i].raw, t[i].h));
        CHECK(gives("outval=MINUTE(inval)", t[i].raw, t[i].mi));
        CHECK(gives("outval=SECOND(inval)", t[i].raw, t[i].s));
        CHECK(gives("outval=DAY(inval)", t[i].raw, t[i].d));
        CHECK(gives("outval=MONTH(inval)", t[i].raw, t[i].mo));
        CHECK(gives("outval=YEAR(inval)", t[i].raw, t[i].y));
        CHECK(gives("outval=WDAY(inval)", t[i].raw, t[i].wd));
    }
    CHECK(gives("outval=HOUR(inval)*60+MINUTE(inval)", "1798122309", 925));
    CHECK(gives("outval=-hour ( inval + 3600 ) % 12", "1798122309", -4));
    CHECK(gives("outval=(WDAY(inval) == 0 || WDAY(inval) == 6 ? 0xff0000 : 0xffffff)", "1798326000", 0xff0000));
    CHECK(gives("outval=inval < 0 ? HOUR(1/0) : DAY(inval)", "1798122309", 24));
    CHECK(no_value("outval=HOUR(1/inval)", "0"));
}

static const char *cfg_text =
    "[Settings]\n"
    "WantedIDs = ; alle\n"
    "\n"
    "[Identifiers]\n"
    "; <ID>, <FroniusName>, <FormatStr>, <DisplayName>\n"
    "1, A, %.2f, I1\n"
    "2, B, %d, I2, scalefactor=3; outval=(inval > 1600 ? 0xff0000 : 0x00ff00) ; Kommentar\n"
    "3, C, , , outval = inval+1\n"
    "4, D, x=%d, Name, mit Komma, scalefactor=2 # Kommentar\n"
    "5, E, , Name ; alt, outval=3\n"
    "; 6, F, , I6, scalefactor=1; outval=inval\n"
    "; freier Kommentar\n"
    "7, G, , Name, mit Komma\n";

static void check_list(const IdList *l)
{
    const IdEntry *e;
    CHECK((e = idlist_find_id(l, 1)) && !e->conv[0] && strcmp(e->display, "I1") == 0);
    CHECK((e = idlist_find_id(l, 2)) && strcmp(e->display, "I2") == 0 &&
          strcmp(e->conv, "scalefactor=3; outval=(inval > 1600 ? 0xff0000 : 0x00ff00)") == 0);
    CHECK((e = idlist_find_id(l, 3)) && !e->display[0] && strcmp(e->conv, "outval = inval+1") == 0);
    CHECK((e = idlist_find_id(l, 4)) && strcmp(e->format, "x=%d") == 0 &&
          strcmp(e->display, "Name, mit Komma") == 0 && strcmp(e->conv, "scalefactor=2") == 0);
    CHECK((e = idlist_find_id(l, 5)) && strcmp(e->display, "Name") == 0 && !e->conv[0]);
    CHECK((e = idlist_find_id(l, 6)) && e->kind == IDE_DISABLED && strcmp(e->display, "I6") == 0 &&
          strcmp(e->conv, "scalefactor=1; outval=inval") == 0);
    CHECK((e = idlist_find_id(l, 7)) && strcmp(e->display, "Name, mit Komma") == 0 && !e->conv[0]);
}

/** Liest eine Datei ganz ein. */
static void slurp(const char *path, char *buf, size_t size)
{
    FILE *f = fopen(path, "r");
    size_t n = f ? fread(buf, 1, size - 1, f) : 0;
    buf[n] = '\0';
    if (f) fclose(f);
}

static void test_idfile(const char *path)
{
    static IdList l, l2;
    static MeterData md;
    static char first[4096], second[4096];
    FILE *f = fopen(path, "w");
    CHECK(f != NULL);
    if (!f) return;
    fputs(cfg_text, f);
    fclose(f);

    CHECK(idfile_load(path, &l) == 0);
    check_list(&l);

    /* wie frpoll -w: abgleichen, schreiben, wieder lesen; H ist neu */
    static const char *names[] = { "A", "B", "C", "D", "E", "F", "G", "H" };
    for (int i = 0; i < 8; i++) snprintf(md.values[i].name, sizeof md.values[i].name, "%s", names[i]);
    md.count = 8;
    memset(&l.entries[l.count], 'x', sizeof l.entries[0]);      /* alter Speicherinhalt */
    CHECK(idfile_merge(&l, &md, NULL, NULL) == 0);
    CHECK(idfile_write(path, &l) == 0);
    slurp(path, first, sizeof first);
    CHECK(idfile_load(path, &l2) == 0 && l2.count == l.count);
    check_list(&l2);
    const IdEntry *e = idlist_find_name(&l2, "H");
    CHECK(e && e->id == 8 && !e->conv[0]);
    CHECK(strstr(first, "WantedIDs = ; alle\n") != NULL);

    /* zweiter Lauf aendert nichts */
    CHECK(idfile_merge(&l2, &md, NULL, NULL) == 0 && idfile_write(path, &l2) == 0);
    slurp(path, second, sizeof second);
    CHECK(strcmp(first, second) == 0);
    remove(path);
}

/** Schreibt text in die Datei und liest sie als [Identifiers]. */
static int load_text(const char *path, const char *text, IdList *l)
{
    FILE *f = fopen(path, "w");
    if (!f) return -2;
    fputs(text, f);
    fclose(f);
    return idfile_load(path, l);
}

/** Mehrere Eintraege je FroniusName. */
static void test_multi(const char *path)
{
    static IdList l;
    static MeterData md;
    static char first[4096], second[4096];
    int added, dropped;
    CHECK(load_text(path,
        "[Identifiers]\n"
        "3, A, %.2f, I3\n"
        "; 4, A, , I3, outval=1\n"
        "5, B, ,\n"
        ", A, , I3_Farbe, scalefactor=3; outval=(inval > 1600 ? 0xff0000 : 0x00ff00)\n"
        "9, A, , I3_mA, scalefactor=3\n"
        "10, X, , X1\n"
        "11, X, , X2\n", &l) == 0);
    CHECK(l.count == 7);

    /* wie frpoll -w: A und B geliefert, X nicht mehr, C ist neu */
    md.count = 3;
    strcpy(md.values[0].name, "A"); strcpy(md.values[1].name, "B"); strcpy(md.values[2].name, "C");
    CHECK(idfile_merge(&l, &md, &added, &dropped) == 0 && added == 2 && dropped == 2);
    CHECK(idfile_write(path, &l) == 0);
    slurp(path, first, sizeof first);
    CHECK(strstr(first, "\n3, A, %.2f, I3\n"
                        "; 4, A, , I3, outval=1\n"
                        "5, B, ,\n"
                        "12, A, , I3_Farbe, scalefactor=3; outval=(inval > 1600 ? 0xff0000 : 0x00ff00)\n"
                        "9, A, , I3_mA, scalefactor=3\n"
                        ", X, , X1\n"
                        ", X, , X2\n"
                        "13, C, ,\n") != NULL);
    CHECK(idfile_load(path, &l) == 0 && l.count == 8);
    CHECK(idfile_merge(&l, &md, &added, &dropped) == 0 && added == 0 && dropped == 0);
    CHECK(idfile_write(path, &l) == 0);
    slurp(path, second, sizeof second);
    CHECK(strcmp(first, second) == 0);

    /* gleicher DisplayName, zweimal keiner, gleiche ID (auch auskommentiert) */
    CHECK(load_text(path, "[Identifiers]\n1, A, , I1\n2, A, , I1, outval=1\n", &l) == -1);
    CHECK(load_text(path, "[Identifiers]\n1, A, ,\n2, A, ,\n", &l) == -1);
    CHECK(load_text(path, "[Identifiers]\n1, A, , I1\n1, A, , I2\n", &l) == -1);
    CHECK(load_text(path, "[Identifiers]\n; 1, A, , I1\n1, A, , I2\n", &l) == -1);
    remove(path);
}

int main(int argc, char **argv)
{
    test_formulas();
    test_scale();
    test_errors();
    test_date();
    test_idfile(argc > 1 ? argv[1] : "test_convert.tmp");
    test_multi(argc > 1 ? argv[1] : "test_convert.tmp");
    printf(failed ? "Umrechnung: %d Fehler\n" : "Umrechnung: alle Tests bestanden\n", failed);
    return failed != 0;
}
