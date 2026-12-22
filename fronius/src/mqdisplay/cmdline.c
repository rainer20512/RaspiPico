/*******************************************************************************
 * @file    cmdline.c
 * @brief   Auswertung der Kommandozeilenargumente (tabellengesteuert).
*******************************************************************************/
#include "cmdline.h"

#include <stdio.h>
#include <string.h>
#include <getopt.h>

/** Handler fuer eine Option; arg ist NULL bei Optionen ohne Argument. */
typedef int (*OptionHandler)(Options *opt, const char *arg);

/*******************************************************************************
 * @brief   -c datei: Konfigurationsdatei setzen.
 * @param   opt  Optionen
 * @param   arg  Dateiname
 * @return  0
*******************************************************************************/
static int opt_config(Options *opt, const char *arg)
{
    opt->config_file = arg;
    opt->config_given = 1;
    return 0;
}

/*******************************************************************************
 * @brief   -1: nur einmal ausgeben und beenden.
 * @param   opt  Optionen
 * @param   arg  unbenutzt
 * @return  0
*******************************************************************************/
static int opt_once(Options *opt, const char *arg)
{
    (void)arg;
    opt->once = 1;
    return 0;
}

/*******************************************************************************
 * @brief   -n ID,ID,...: nur diese IDs ausgeben.
 * @param   opt  Optionen
 * @param   arg  Komma-Liste, auch in der Form "=1,2"
 * @return  0 bei Erfolg, -1 bei ungueltiger ID
*******************************************************************************/
static int opt_ids(Options *opt, const char *arg)
{
    return selection_add_ids(&opt->wanted, arg);
}

/*******************************************************************************
 * @brief   -m DisplayName,...: nur diese DisplayNames ausgeben.
 * @param   opt  Optionen
 * @param   arg  Komma-Liste
 * @return  0 bei Erfolg, -1 bei Fehler
*******************************************************************************/
static int opt_names(Options *opt, const char *arg)
{
    return selection_add_names(&opt->wanted, arg);
}

/*******************************************************************************
 * @brief   -v0, -v1, -v2: Umfang der Werteausgabe auf stdout.
 * @param   opt  Optionen
 * @param   arg  "0", "1" oder "2"
 * @return  0 bei Erfolg, -1 bei ungueltigem Wert
*******************************************************************************/
static int opt_show(Options *opt, const char *arg)
{
    if (arg[0] < '0' || arg[0] > '2' || arg[1]) {
        fprintf(stderr, "Ungueltiger Wert fuer -v: '%s' (erlaubt: 0, 1, 2)\n", arg);
        return -1;
    }
    opt->show = (ShowLevel)(arg[0] - '0');
    return 0;
}

/*******************************************************************************
 * @brief   -h: Hilfe anzeigen.
 * @param   opt  Optionen
 * @param   arg  unbenutzt
 * @return  0
*******************************************************************************/
static int opt_help(Options *opt, const char *arg)
{
    (void)arg;
    opt->show_help = 1;
    return 0;
}

/** Tabelle aller Optionen. */
static const struct {
    char          short_name;   /**< Kurzform, z.B. 'c'                    */
    const char   *long_name;    /**< Langform, z.B. "config"               */
    const char   *arg_name;     /**< Name des Arguments, NULL = keines     */
    const char   *help;         /**< Hilfetext                             */
    OptionHandler handler;      /**< Funktion zum Uebernehmen              */
} options[] = {
    { 'c', "config", "datei",          "Konfigurationsdatei (Standard: " DEFAULT_CONFIG_FILE ")", opt_config },
    { 'n', "ids",    "ID,ID,...",      "nur diese IDs ausgeben (auch -n=1,2)",                    opt_ids    },
    { 'm', "names",  "Name,Name,...",  "nur diese DisplayNames ausgeben",                         opt_names  },
    { 'v', "verbose", "0|1|2",         "Werte auf stdout: 0 keine (Standard), 1 nur Werte, die\n"
      "                                   einem Datenpunkt zugeordnet sind, 2 alle", opt_show },
    { '1', "once",   NULL,             "nur einmal ausgeben, senden und beenden",                         opt_once   },
    { 'h', "help",   NULL,             "diese Hilfe anzeigen",                                    opt_help   },
    /* neue Optionen hier eintragen */
};

#define OPTION_COUNT (sizeof options / sizeof options[0])   /**< Anzahl Optionen */

/*******************************************************************************
 * @brief   Gibt die Hilfe auf stdout aus.
 * @see     cmdline.h
*******************************************************************************/
void cmdline_usage(const char *prog)
{
    printf("Aufruf: %s [Optionen]\n\nOptionen:\n", prog);
    for (size_t i = 0; i < OPTION_COUNT; i++) {
        char left[64];
        if (options[i].arg_name)
            snprintf(left, sizeof left, "-%c, --%s <%s>", options[i].short_name,
                     options[i].long_name, options[i].arg_name);
        else
            snprintf(left, sizeof left, "-%c, --%s", options[i].short_name, options[i].long_name);
        printf("  %-32s %s\n", left, options[i].help);
    }
    printf("\n-n/-m und WantedIDs/WantedDisplayNames aus der cfg werden vereinigt und\n"
           "schraenken die Ausgabe mit -v1 und -v2 weiter ein.\n"
           "Ausgabe beim Start und danach bei jeder Aenderung eines angezeigten\n"
           "Wertes.\n"
           "Den Abschnitt [Identifiers] erzeugt/aktualisiert: frpoll -w <cfg-datei>\n");
}

/*******************************************************************************
 * @brief   Wertet die Kommandozeile aus.
 * @see     cmdline.h
*******************************************************************************/
int cmdline_parse(int argc, char **argv, Options *opt)
{
    char shortopts[2 * OPTION_COUNT + 2];
    struct option longopts[OPTION_COUNT + 1];
    size_t s = 0;

    opt->config_file = DEFAULT_CONFIG_FILE;
    opt->config_given = 0;
    opt->once = 0;
    opt->show = SHOW_NONE;
    opt->show_help = 0;
    selection_init(&opt->wanted);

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
