/*******************************************************************************
 * @file    config.h
 * @brief   Einlesen der Konfigurationsdatei (INI-Format).
 *
 * Aufbau der Datei:
 * @code
 * [Settings]
 * Scanrate           = 10              ; Abfrageintervall in Sekunden
 * Host               = 192.168.1.30    ; IP des Wechselrichters
 * WantedIDs          = 17,18,36        ; nur diese IDs ausgeben
 * WantedDisplayNames = Netzleistung    ; nur diese DisplayNames ausgeben
 *
 * [Identifier]
 * ; <ID>, <FroniusName>, <DisplayName>
 * 1, Current_AC_Phase_1,
 * @endcode
 *
 * Erweitern: neue Einstellung = Feld in Config und Eintrag in
 * settings_keys[] (config.c). Neuer Abschnitt = Eintrag in sections[].
*******************************************************************************/
#ifndef CONFIG_H
#define CONFIG_H

#include "meter.h"
#include "selection.h"

#define CFG_MAX_IDENTIFIERS MAX_VALUES      /**< Maximale Anzahl [Identifier]-Zeilen */
#define CFG_MAX_DISPLAY     SEL_MAX_DISPLAY /**< Maximale Laenge eines DisplayNames  */
#define CFG_MAX_HOST        128             /**< Maximale Laenge von Host            */

/** Eine Zeile aus [Identifier]. */
typedef struct {
    int  id;                              /**< frei vergebene ID            */
    char fronius_name[MAX_NAME];          /**< Feldname der Solar API       */
    char display_name[CFG_MAX_DISPLAY];   /**< Anzeigename, leer = keiner   */
} Identifier;

/** Gesamte Konfiguration. */
typedef struct {
    int       scanrate;                   /**< [Settings] Scanrate in Sekunden      */
    char      host[CFG_MAX_HOST];         /**< [Settings] Host des Wechselrichters  */
    Selection wanted;                     /**< [Settings] WantedIDs und
                                               WantedDisplayNames                   */
    Identifier identifiers[CFG_MAX_IDENTIFIERS]; /**< [Identifier]-Eintraege        */
    int        identifier_count;          /**< Anzahl gueltiger identifiers         */
} Config;

/*******************************************************************************
 * @brief   Setzt die Standardwerte (Scanrate 10 s, Host 192.168.1.30,
 *          keine Auswahl, keine Identifier).
 * @param   cfg  Konfiguration
*******************************************************************************/
void config_defaults(Config *cfg);

/*******************************************************************************
 * @brief   Liest eine Konfigurationsdatei ein.
 * @param   path  Pfad der Datei
 * @param   cfg   Konfiguration, vorher mit config_defaults() vorbelegen
 * @return  0 bei Erfolg, -1 bei Fehler (Meldung auf stderr)
*******************************************************************************/
int config_load(const char *path, Config *cfg);

/*******************************************************************************
 * @brief   Sucht den Identifier zu einem FroniusNamen.
 * @param   cfg           Konfiguration
 * @param   fronius_name  FroniusName, z.B. "PowerReal_P_Sum"
 * @return  Zeiger auf den Identifier oder NULL, wenn unbekannt
*******************************************************************************/
const Identifier *config_find_identifier(const Config *cfg, const char *fronius_name);

/*******************************************************************************
 * @brief   Sucht den Identifier zu einer ID.
 * @param   cfg  Konfiguration
 * @param   id   ID
 * @return  Zeiger auf den Identifier oder NULL, wenn unbekannt
*******************************************************************************/
const Identifier *config_find_identifier_by_id(const Config *cfg, int id);

/*******************************************************************************
 * @brief   Prueft, ob es zu einem DisplayName einen Identifier gibt.
 * @param   cfg           Konfiguration
 * @param   display_name  DisplayName
 * @return  1 wenn vorhanden, sonst 0
*******************************************************************************/
int config_has_display_name(const Config *cfg, const char *display_name);

#endif /* CONFIG_H */
