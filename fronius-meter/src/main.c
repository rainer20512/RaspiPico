/*******************************************************************************
 * @file    main.c
 * @brief   fronius-meter: liest die Werte des Fronius Smart Meter IP ueber
 *          den Wechselrichter und gibt sie als Tripel aus.
 *
 * Ablauf:
 *  -# Kommandozeile auswerten, cfg-Datei einlesen
 *  -# Auswahl bilden: Vereinigung aus -n/-m und WantedIDs/WantedDisplayNames
 *  -# initialer Abruf: unbekannte FroniusNamen auf stderr melden
 *  -# ohne Auswahl: alle Tripel einmal ausgeben;
 *     mit Auswahl: in jedem Zyklus nur die ausgewaehlten Tripel ausgeben
 *  -# alle Scanrate Sekunden erneut abfragen, bis SIGINT/SIGTERM
*******************************************************************************/
#include "cmdline.h"
#include "config.h"
#include "meter.h"
#include "selection.h"

#include <stdio.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>

/** Wird bei SIGINT/SIGTERM auf 0 gesetzt und beendet die Hauptschleife. */
static volatile sig_atomic_t running = 1;

/*******************************************************************************
 * @brief   Signal-Handler fuer SIGINT und SIGTERM.
 * @param   sig  Signalnummer (unbenutzt)
*******************************************************************************/
static void on_signal(int sig)
{
    (void)sig;
    running = 0;
}

/*******************************************************************************
 * @brief   Gibt Tripel (ID, FroniusName, Wert) samt DisplayName aus.
 * @param   cfg  Konfiguration (fuer ID, DisplayName und Host)
 * @param   md   Messwerte
 * @param   sel  Auswahl; NULL gibt alle Werte aus
*******************************************************************************/
static void print_values(const Config *cfg, const MeterData *md, const Selection *sel)
{
    char ts[32];
    time_t now = time(NULL);
    strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", localtime(&now));

    printf("=== %s  (%s) ===\n", ts, cfg->host);
    printf("%-4s  %-36s  %-20s  %s\n", "ID", "FroniusName", "DisplayName", "Wert");
    for (int i = 0; i < md->count; i++) {
        const MeterValue *v = &md->values[i];
        const Identifier *ident = config_find_identifier(cfg, v->name);

        if (sel && (!ident || !selection_matches(sel, ident->id, ident->display_name)))
            continue;

        char id[8];
        if (ident) snprintf(id, sizeof id, "%d", ident->id);
        else       snprintf(id, sizeof id, "-");   /* nicht in der cfg */

        printf("%4s  %-36s  %-20s  ", id, v->name, ident ? ident->display_name : "");
        if (v->type == VAL_NUMBER) printf("%.3f\n", v->number);
        else                       printf("%s\n", v->text);
    }
    printf("\n");
    fflush(stdout);
}

/*******************************************************************************
 * @brief   Meldet auf stderr alle FroniusNamen der Antwort, die in
 *          [Identifier] fehlen.
 * @param   cfg       Konfiguration
 * @param   md        Messwerte des initialen Abrufs
 * @param   cfg_file  Name der cfg-Datei fuer die Meldung
 * @return  Anzahl der unbekannten Namen
*******************************************************************************/
static int report_unknown_names(const Config *cfg, const MeterData *md, const char *cfg_file)
{
    int unknown = 0;
    for (int i = 0; i < md->count; i++) {
        if (config_find_identifier(cfg, md->values[i].name)) continue;
        if (unknown++ == 0)
            fprintf(stderr, "Neue/unbekannte FroniusNamen (nicht in %s):\n", cfg_file);
        fprintf(stderr, "  %s\n", md->values[i].name);
    }
    if (unknown)
        fprintf(stderr, "%d unbekannte(r) FroniusName(n), Programm laeuft weiter.\n\n", unknown);
    return unknown;
}

/*******************************************************************************
 * @brief   Meldet auf stderr gewuenschte IDs und DisplayNames, die in
 *          [Identifier] nicht vorkommen.
 * @param   cfg  Konfiguration
 * @param   sel  Auswahl
*******************************************************************************/
static void report_unknown_selection(const Config *cfg, const Selection *sel)
{
    for (int i = 0; i < sel->id_count; i++)
        if (!config_find_identifier_by_id(cfg, sel->ids[i]))
            fprintf(stderr, "Gewuenschte ID %d steht nicht in [Identifier]\n", sel->ids[i]);
    for (int i = 0; i < sel->name_count; i++)
        if (!config_has_display_name(cfg, sel->names[i]))
            fprintf(stderr, "Gewuenschter DisplayName '%s' steht nicht in [Identifier]\n",
                    sel->names[i]);
}

/*******************************************************************************
 * @brief   Programmeinstieg.
 * @param   argc  Anzahl Argumente
 * @param   argv  Argumente, siehe cmdline_usage()
 * @return  0 bei normalem Ende, 1 bei Fehler in Kommandozeile oder cfg
*******************************************************************************/
int main(int argc, char **argv)
{
    static Options   opt;
    static Config    cfg;
    static MeterData md;
    static Selection wanted;

    if (cmdline_parse(argc, argv, &opt) != 0) {
        cmdline_usage(argv[0]);
        return 1;
    }
    if (opt.show_help) {
        cmdline_usage(argv[0]);
        return 0;
    }

    config_defaults(&cfg);
    if (config_load(opt.config_file, &cfg) != 0) return 1;

    /* Vereinigungsmenge aus cfg ([Settings]) und Kommandozeile (-n, -m) */
    selection_init(&wanted);
    selection_merge(&wanted, &cfg.wanted);
    selection_merge(&wanted, &opt.wanted);
    const Selection *sel = selection_is_empty(&wanted) ? NULL : &wanted;
    if (sel) report_unknown_selection(&cfg, sel);

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    /* Initialer Abruf: unbekannte Namen melden, Daten gleich ausgeben. */
    int have_data = (meter_read(cfg.host, &md) == 0);
    if (have_data) {
        report_unknown_names(&cfg, &md, opt.config_file);
        print_values(&cfg, &md, sel);      /* ohne Auswahl: einmal alle */
    } else {
        fprintf(stderr, "Initialer Abruf fehlgeschlagen, Pruefung auf unbekannte Namen entfaellt.\n");
    }

    while (!opt.once && running) {
        for (int s = 0; s < cfg.scanrate && running; s++) sleep(1);
        if (!running) break;
        have_data = (meter_read(cfg.host, &md) == 0);
        if (have_data && sel)               /* wiederholt nur die Auswahl */
            print_values(&cfg, &md, sel);
    }

    return 0;
}
