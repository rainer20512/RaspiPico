/*******************************************************************************
 * @file    selection.h
 * @brief   Auswahl der auszugebenden Werte ueber IDs und DisplayNames.
 *
 * Eine Auswahl wird aus Komma-Listen aufgebaut, z.B. "1,17,36" oder
 * "Netzleistung,Bezug". Quellen sind die Kommandozeile (-n, -m) und die
 * cfg-Datei (WantedIDs, WantedDisplayNames). Alle Angaben werden zu einer
 * Vereinigungsmenge zusammengefasst.
*******************************************************************************/
#ifndef MQD_SELECTION_H
#define MQD_SELECTION_H

#include "meter.h"

#define SEL_MAX_IDS     MAX_VALUES  /**< Maximale Anzahl gewuenschter IDs          */
#define SEL_MAX_NAMES   MAX_VALUES  /**< Maximale Anzahl gewuenschter DisplayNames */
#define SEL_MAX_DISPLAY 64          /**< Maximale Laenge eines DisplayNames        */

/** Menge der gewuenschten IDs und DisplayNames. */
typedef struct {
    int  ids[SEL_MAX_IDS];                      /**< gewuenschte IDs          */
    int  id_count;                              /**< Anzahl Eintraege in ids  */
    char names[SEL_MAX_NAMES][SEL_MAX_DISPLAY]; /**< gewuenschte DisplayNames */
    int  name_count;                            /**< Anzahl Eintraege in names */
} Selection;

/*******************************************************************************
 * @brief   Leert eine Auswahl.
 * @param   sel  Auswahl
*******************************************************************************/
void selection_init(Selection *sel);

/*******************************************************************************
 * @brief   Fuegt eine Komma-Liste von IDs hinzu, z.B. "1,17, 36".
 *
 * Ein fuehrendes '=' wird ignoriert, damit auch "-n=1,2" funktioniert.
 * Doppelte IDs werden nur einmal gespeichert.
 *
 * @param   sel   Auswahl
 * @param   list  Komma-Liste
 * @return  0 bei Erfolg, -1 bei ungueltiger ID (Meldung auf stderr)
*******************************************************************************/
int selection_add_ids(Selection *sel, const char *list);

/*******************************************************************************
 * @brief   Fuegt eine Komma-Liste von DisplayNames hinzu.
 *
 * Ein fuehrendes '=' wird ignoriert. Leerzeichen um die Namen werden
 * entfernt, Leerzeichen innerhalb eines Namens bleiben erhalten.
 *
 * @param   sel   Auswahl
 * @param   list  Komma-Liste
 * @return  0 bei Erfolg, -1 bei Fehler (Meldung auf stderr)
*******************************************************************************/
int selection_add_names(Selection *sel, const char *list);

/*******************************************************************************
 * @brief   Bildet die Vereinigungsmenge: uebernimmt alle Eintraege von src
 *          nach dst.
 * @param   dst  Ziel-Auswahl
 * @param   src  Quell-Auswahl
*******************************************************************************/
void selection_merge(Selection *dst, const Selection *src);

/*******************************************************************************
 * @brief   Prueft, ob die Auswahl leer ist.
 * @param   sel  Auswahl
 * @return  1 wenn weder IDs noch DisplayNames gewuenscht sind, sonst 0
*******************************************************************************/
int selection_is_empty(const Selection *sel);

/*******************************************************************************
 * @brief   Prueft, ob ein Wert mit dieser ID bzw. diesem DisplayName
 *          ausgewaehlt ist.
 * @param   sel           Auswahl
 * @param   id            ID aus der cfg
 * @param   display_name  DisplayName aus der cfg (darf leer sein)
 * @return  1 wenn ausgewaehlt, sonst 0
*******************************************************************************/
int selection_matches(const Selection *sel, int id, const char *display_name);

#endif /* MQD_SELECTION_H */
