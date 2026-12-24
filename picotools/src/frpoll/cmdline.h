/*******************************************************************************
 * @file    cmdline.h
 * @brief   Kommandozeile von frpoll.
 *
 * Erweitern: Feld in FrpollOptions ergaenzen, dann in cmdline.c einen
 * Eintrag in options[] mit Handler anlegen. Hilfe und getopt-Tabellen
 * werden daraus automatisch erzeugt.
*******************************************************************************/
#ifndef FRPOLL_CMDLINE_H
#define FRPOLL_CMDLINE_H

#define FRPOLL_DEFAULT_CONFIG   "frpoll.cfg"    /**< cfg-Datei ohne -c       */
#define FRPOLL_INTERVAL_UNSET   0               /**< -d nicht angegeben */

/** Ergebnis der Kommandozeilenauswertung. */
typedef struct {
    const char *config_file;    /**< -c: Konfigurationsdatei                 */
    int         config_given;   /**< 1 wenn -c angegeben wurde               */
    int         interval;       /**< -d: Abfrageintervall in s, 0 = nicht angegeben */
    const char *write_file;     /**< -w: Identifiers-Datei erzeugen, sonst NULL */
    int         once;           /**< -1: nur ein Zyklus                      */
    int         verbose;        /**< -v: jeden Zyklus protokollieren         */
    int         show_help;      /**< -h: Hilfe anzeigen                      */
} FrpollOptions;

/*******************************************************************************
 * @brief   Wertet die Kommandozeile aus.
 * @param   argc  Anzahl Argumente (wie main)
 * @param   argv  Argumente (wie main)
 * @param   opt   Ergebnis
 * @return  0 bei Erfolg, -1 bei ungueltigen Argumenten (Meldung auf stderr)
*******************************************************************************/
int cmdline_parse(int argc, char **argv, FrpollOptions *opt);

/*******************************************************************************
 * @brief   Gibt die Hilfe auf stdout aus.
 * @param   prog  Programmname (argv[0])
*******************************************************************************/
void cmdline_usage(const char *prog);

#endif /* FRPOLL_CMDLINE_H */
