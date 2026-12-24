/*******************************************************************************
 * @file    cmdline.h
 * @brief   Auswertung der Kommandozeilenargumente.
 *
 * Erweitern: Feld in Options ergaenzen, dann in cmdline.c einen Eintrag
 * in options[] mit Handler anlegen. Hilfe und getopt-Tabellen werden
 * daraus automatisch erzeugt.
*******************************************************************************/
#ifndef CMDLINE_H
#define CMDLINE_H

#include "selection.h"

#define DEFAULT_CONFIG_FILE "fronius.cfg"   /**< cfg-Datei ohne -c */

/** Ergebnis der Kommandozeilenauswertung. */
typedef struct {
    const char *config_file;   /**< -c: Konfigurationsdatei             */
    int         once;          /**< -1: nur einmal abfragen              */
    int         show_help;     /**< -h: Hilfe anzeigen                   */
    Selection   wanted;        /**< -n und -m: gewuenschte IDs/Namen     */
} Options;

/*******************************************************************************
 * @brief   Wertet die Kommandozeile aus.
 * @param   argc  Anzahl Argumente (wie main)
 * @param   argv  Argumente (wie main)
 * @param   opt   Ergebnis
 * @return  0 bei Erfolg, -1 bei ungueltigen Argumenten (Meldung auf stderr)
*******************************************************************************/
int cmdline_parse(int argc, char **argv, Options *opt);

/*******************************************************************************
 * @brief   Gibt die Hilfe auf stdout aus.
 * @param   prog  Programmname (argv[0])
*******************************************************************************/
void cmdline_usage(const char *prog);

#endif /* CMDLINE_H */
