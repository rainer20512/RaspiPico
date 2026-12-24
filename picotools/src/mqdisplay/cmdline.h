/*******************************************************************************
 * @file    cmdline.h
 * @brief   Auswertung der Kommandozeilenargumente von mqdisplay.
 *
 * Erweitern: Feld in Options ergaenzen, dann in cmdline.c einen Eintrag
 * in options[] mit Handler anlegen. Hilfe und getopt-Tabellen werden
 * daraus automatisch erzeugt.
*******************************************************************************/
#ifndef MQD_CMDLINE_H
#define MQD_CMDLINE_H

#include "selection.h"

#define DEFAULT_CONFIG_FILE "mqdisplay.cfg" /**< cfg-Datei ohne -c */

/** -v: welche Werte auf stdout erscheinen. Meldungen auf stderr sind davon
    nicht betroffen. */
typedef enum {
    SHOW_NONE,                 /**< -v0: keine (Standard)                 */
    SHOW_ASSIGNED,             /**< -v1: Werte, die ein Datenpunkt zeigt  */
    SHOW_ALL                   /**< -v2: alle                             */
} ShowLevel;

/** Ergebnis der Kommandozeilenauswertung. */
typedef struct {
    const char *config_file;   /**< -c: Konfigurationsdatei             */
    int         config_given;  /**< 1 wenn -c angegeben wurde           */
    int         once;          /**< -1: nur einmal ausgeben              */
    ShowLevel   show;          /**< -v: Werte auf stdout                 */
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

#endif /* MQD_CMDLINE_H */
