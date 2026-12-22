/*******************************************************************************
 * @file    cmdline.c
 * @brief   Kommandozeile von frpoll (tabellengesteuert).
*******************************************************************************/
#include "cmdline.h"
#include "ini.h"

#include <stdio.h>
#include <string.h>
#include <getopt.h>

/** Handler fuer eine Option; arg ist NULL bei Optionen ohne Argument. */
typedef int (*OptionHandler)(FrpollOptions *opt, const char *arg);

/*******************************************************************************
 * @brief   -c datei: Konfigurationsdatei setzen.
 * @param   opt  Optionen
 * @param   arg  Dateiname
 * @return  0
*******************************************************************************/
static int opt_config(FrpollOptions *opt, const char *arg)
{
    opt->config_file = arg;
    opt->config_given = 1;
    return 0;
}

/*******************************************************************************
 * @brief   -d sekunden: Abfrageintervall setzen (>= 1).
 * @param   opt  Optionen
 * @param   arg  Sekunden
 * @return  0 bei Erfolg, -1 bei ungueltigem Wert
*******************************************************************************/
static int opt_interval(FrpollOptions *opt, const char *arg)
{
    int v;
    if (ini_parse_int(arg, &v) != 0 || v < 1) {
        fprintf(stderr, "Ungueltiges Abfrageintervall: '%s'\n", arg);
        return -1;
    }
    opt->interval = v;
    return 0;
}

/*******************************************************************************
 * @brief   -w datei: Identifiers-Datei erzeugen bzw. aktualisieren.
 * @param   opt  Optionen
 * @param   arg  Dateiname
 * @return  0
*******************************************************************************/
static int opt_write(FrpollOptions *opt, const char *arg)
{
    opt->write_file = arg;
    return 0;
}

/*******************************************************************************
 * @brief   -1: nur einen Zyklus ausfuehren.
 * @param   opt  Optionen
 * @param   arg  unbenutzt
 * @return  0
*******************************************************************************/
static int opt_once(FrpollOptions *opt, const char *arg)
{
    (void)arg;
    opt->once = 1;
    return 0;
}

/*******************************************************************************
 * @brief   -v: jeden Zyklus auf stdout protokollieren.
 * @param   opt  Optionen
 * @param   arg  unbenutzt
 * @return  0
*******************************************************************************/
static int opt_verbose(FrpollOptions *opt, const char *arg)
{
    (void)arg;
    opt->verbose = 1;
    return 0;
}

/*******************************************************************************
 * @brief   -h: Hilfe anzeigen.
 * @param   opt  Optionen
 * @param   arg  unbenutzt
 * @return  0
*******************************************************************************/
static int opt_help(FrpollOptions *opt, const char *arg)
{
    (void)arg;
    opt->show_help = 1;
    return 0;
}

/** Tabelle aller Optionen. */
static const struct {
    char          short_name;   /**< Kurzform, z.B. 'c'                */
    const char   *long_name;    /**< Langform, z.B. "config"           */
    const char   *arg_name;     /**< Name des Arguments, NULL = keines */
    const char   *help;         /**< Hilfetext                         */
    OptionHandler handler;      /**< Funktion zum Uebernehmen          */
} options[] = {
    { 'c', "config",   "datei",    "Konfigurationsdatei (Standard: " FRPOLL_DEFAULT_CONFIG ")", opt_config   },
    { 'd', "interval", "sekunden", "Abfrageintervall (Standard: Interval aus cfg, sonst 10)",   opt_interval },
    { 'w', "write",    "datei",    "[Identifiers]-Datei erzeugen/aktualisieren und beenden",   opt_write    },
    { '1', "once",     NULL,       "nur einmal abfragen und beenden",                          opt_once     },
    { 'v', "verbose",  NULL,       "jeden Zyklus protokollieren",                              opt_verbose  },
    { 'h', "help",     NULL,       "diese Hilfe anzeigen",                                     opt_help     },
    /* neue Optionen hier eintragen */
};

#define OPTION_COUNT (sizeof options / sizeof options[0])   /**< Anzahl Optionen */

/*******************************************************************************
 * @brief   Gibt die Hilfe auf stdout aus.
 * @see     cmdline.h
*******************************************************************************/
void cmdline_usage(const char *prog)
{
    printf("Aufruf: %s [Optionen]\n\n"
           "Fragt den Wechselrichter zyklisch ab und veroeffentlicht alle Werte per MQTT.\n\n"
           "Optionen:\n", prog);
    for (size_t i = 0; i < OPTION_COUNT; i++) {
        char left[64];
        if (options[i].arg_name)
            snprintf(left, sizeof left, "-%c, --%s <%s>", options[i].short_name,
                     options[i].long_name, options[i].arg_name);
        else
            snprintf(left, sizeof left, "-%c, --%s", options[i].short_name, options[i].long_name);
        printf("  %-30s %s\n", left, options[i].help);
    }
}

/*******************************************************************************
 * @brief   Wertet die Kommandozeile aus.
 * @see     cmdline.h
*******************************************************************************/
int cmdline_parse(int argc, char **argv, FrpollOptions *opt)
{
    char shortopts[2 * OPTION_COUNT + 2];
    struct option longopts[OPTION_COUNT + 1];
    size_t s = 0;

    memset(opt, 0, sizeof *opt);
    opt->config_file = FRPOLL_DEFAULT_CONFIG;
    opt->interval = FRPOLL_INTERVAL_UNSET;

    shortopts[s++] = ':';   /* fehlendes Argument als ':' melden */
    for (size_t i = 0; i < OPTION_COUNT; i++) {
        shortopts[s++] = options[i].short_name;
        if (options[i].arg_name) shortopts[s++] = ':';
        longopts[i].name    = options[i].long_name;
        longopts[i].has_arg = options[i].arg_name ? required_argument : no_argument;
        longopts[i].flag    = NULL;
        longopts[i].val     = options[i].short_name;
    }
    shortopts[s] = '\0';
    memset(&longopts[OPTION_COUNT], 0, sizeof longopts[0]);

    int c;
    opterr = 0;
    while ((c = getopt_long(argc, argv, shortopts, longopts, NULL)) != -1) {
        if (c == '?') {
            fprintf(stderr, "Unbekannte Option: %s\n", argv[optind - 1]);
            return -1;
        }
        if (c == ':') {
            fprintf(stderr, "Option %s braucht ein Argument\n", argv[optind - 1]);
            return -1;
        }
        for (size_t i = 0; i < OPTION_COUNT; i++)
            if (options[i].short_name == c && options[i].handler(opt, optarg) != 0)
                return -1;
    }
    if (optind < argc) {
        fprintf(stderr, "Unerwartetes Argument: %s\n", argv[optind]);
        return -1;
    }
    return 0;
}
