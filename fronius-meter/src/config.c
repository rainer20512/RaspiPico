/*******************************************************************************
 * @file    config.c
 * @brief   Einlesen der Konfigurationsdatei (INI-Format).
 *
 * Kommentare beginnen mit ';' oder '#'. Leerzeichen um Schluessel und
 * Werte werden ignoriert. Abschnitts- und Schluesselnamen sind nicht
 * case-sensitiv.
*******************************************************************************/
#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>

#define LINE_MAX_LEN 1024   /**< Maximale Zeilenlaenge der cfg-Datei */

/*******************************************************************************
 * @brief   Entfernt Leerzeichen am Anfang und Ende.
 * @param   s  String, wird am Ende veraendert
 * @return  Zeiger auf den ersten Nicht-Leerraum
*******************************************************************************/
static char *trim(char *s)
{
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = '\0';
    return s;
}

/*******************************************************************************
 * @brief   Schneidet einen Kommentar (';' oder '#') ab.
 * @param   s  Zeile
*******************************************************************************/
static void strip_comment(char *s)
{
    for (char *p = s; *p; p++)
        if (*p == ';' || *p == '#') { *p = '\0'; return; }
}

/*******************************************************************************
 * @brief   Wandelt einen String vollstaendig in eine Ganzzahl.
 * @param   s    String
 * @param   out  Ergebnis
 * @return  0 bei Erfolg, -1 wenn s keine Ganzzahl ist
*******************************************************************************/
static int parse_int(const char *s, int *out)
{
    char *end;
    long v = strtol(s, &end, 10);
    while (isspace((unsigned char)*end)) end++;
    if (end == s || *end != '\0') return -1;
    *out = (int)v;
    return 0;
}

/** Handler fuer einen Schluessel in [Settings]. */
typedef int (*SettingHandler)(Config *cfg, const char *value);

/*******************************************************************************
 * @brief   [Settings] Scanrate: Abfrageintervall in Sekunden (>= 1).
 * @param   cfg    Konfiguration
 * @param   value  Wert aus der Datei
 * @return  0 bei Erfolg, -1 bei ungueltigem Wert
*******************************************************************************/
static int set_scanrate(Config *cfg, const char *value)
{
    int v;
    if (parse_int(value, &v) != 0 || v < 1) return -1;
    cfg->scanrate = v;
    return 0;
}

/*******************************************************************************
 * @brief   [Settings] Host: IP-Adresse oder Name des Wechselrichters.
 * @param   cfg    Konfiguration
 * @param   value  Wert aus der Datei
 * @return  0 bei Erfolg, -1 wenn leer
*******************************************************************************/
static int set_host(Config *cfg, const char *value)
{
    if (!*value) return -1;
    snprintf(cfg->host, sizeof cfg->host, "%s", value);
    return 0;
}

/*******************************************************************************
 * @brief   [Settings] WantedIDs: Komma-Liste der auszugebenden IDs.
 * @param   cfg    Konfiguration
 * @param   value  Wert aus der Datei
 * @return  0 bei Erfolg, -1 bei ungueltiger ID
*******************************************************************************/
static int set_wanted_ids(Config *cfg, const char *value)
{
    return selection_add_ids(&cfg->wanted, value);
}

/*******************************************************************************
 * @brief   [Settings] WantedDisplayNames: Komma-Liste der auszugebenden
 *          DisplayNames.
 * @param   cfg    Konfiguration
 * @param   value  Wert aus der Datei
 * @return  0 bei Erfolg, -1 bei Fehler
*******************************************************************************/
static int set_wanted_names(Config *cfg, const char *value)
{
    return selection_add_names(&cfg->wanted, value);
}

/** Tabelle der bekannten Schluessel in [Settings]. */
static const struct {
    const char    *key;       /**< Schluesselname          */
    SettingHandler handler;   /**< Funktion zum Uebernehmen */
} settings_keys[] = {
    { "Scanrate",           set_scanrate     },
    { "Host",               set_host         },
    { "WantedIDs",          set_wanted_ids   },
    { "WantedDisplayNames", set_wanted_names },
    /* neue Einstellungen hier eintragen */
};

/*******************************************************************************
 * @brief   Verarbeitet eine Zeile "Schluessel = Wert" in [Settings].
 * @param   cfg     Konfiguration
 * @param   line    Zeile ohne Kommentar
 * @param   path    Dateiname fuer Fehlermeldungen
 * @param   lineno  Zeilennummer fuer Fehlermeldungen
 * @return  0 bei Erfolg, -1 bei Fehler
*******************************************************************************/
static int section_settings(Config *cfg, char *line, const char *path, int lineno)
{
    char *eq = strchr(line, '=');
    if (!eq) {
        fprintf(stderr, "%s:%d: '=' erwartet\n", path, lineno);
        return -1;
    }
    *eq = '\0';
    char *key = trim(line), *value = trim(eq + 1);

    for (size_t i = 0; i < sizeof settings_keys / sizeof settings_keys[0]; i++) {
        if (strcasecmp(key, settings_keys[i].key) == 0) {
            if (settings_keys[i].handler(cfg, value) != 0) {
                fprintf(stderr, "%s:%d: ungueltiger Wert fuer %s: '%s'\n",
                        path, lineno, key, value);
                return -1;
            }
            return 0;
        }
    }
    fprintf(stderr, "%s:%d: unbekannte Einstellung '%s' (ignoriert)\n", path, lineno, key);
    return 0;
}

/*******************************************************************************
 * @brief   Verarbeitet eine Zeile "<ID>, <FroniusName>, <DisplayName>" in
 *          [Identifier].
 * @param   cfg     Konfiguration
 * @param   line    Zeile ohne Kommentar
 * @param   path    Dateiname fuer Fehlermeldungen
 * @param   lineno  Zeilennummer fuer Fehlermeldungen
 * @return  0 bei Erfolg, -1 bei Fehler
*******************************************************************************/
static int section_identifier(Config *cfg, char *line, const char *path, int lineno)
{
    char *fields[3] = { line, NULL, NULL };
    char *c1 = strchr(line, ',');
    if (c1) {
        *c1 = '\0';
        fields[1] = c1 + 1;
        char *c2 = strchr(fields[1], ',');
        if (c2) { *c2 = '\0'; fields[2] = c2 + 1; }
    }
    if (!fields[1]) {
        fprintf(stderr, "%s:%d: erwartet '<ID>, <FroniusName>, <DisplayName>'\n", path, lineno);
        return -1;
    }

    int id;
    char *name = trim(fields[1]);
    if (parse_int(trim(fields[0]), &id) != 0 || !*name) {
        fprintf(stderr, "%s:%d: ungueltige ID oder leerer FroniusName\n", path, lineno);
        return -1;
    }
    if (cfg->identifier_count >= CFG_MAX_IDENTIFIERS) {
        fprintf(stderr, "%s:%d: zu viele Identifier (max. %d)\n", path, lineno, CFG_MAX_IDENTIFIERS);
        return -1;
    }
    if (config_find_identifier_by_id(cfg, id)) {
        fprintf(stderr, "%s:%d: ID %d doppelt vergeben\n", path, lineno, id);
        return -1;
    }

    Identifier *ident = &cfg->identifiers[cfg->identifier_count++];
    ident->id = id;
    snprintf(ident->fronius_name, sizeof ident->fronius_name, "%s", name);
    snprintf(ident->display_name, sizeof ident->display_name, "%s",
             fields[2] ? trim(fields[2]) : "");
    return 0;
}

/** Handler fuer eine Zeile innerhalb eines Abschnitts. */
typedef int (*SectionHandler)(Config *cfg, char *line, const char *path, int lineno);

/** Tabelle der bekannten Abschnitte. */
static const struct {
    const char    *name;      /**< Abschnittsname ohne Klammern */
    SectionHandler handler;   /**< Funktion fuer jede Zeile      */
} sections[] = {
    { "Settings",   section_settings   },
    { "Identifier", section_identifier },
    /* neue Abschnitte hier eintragen */
};

/*******************************************************************************
 * @brief   Setzt die Standardwerte.
 * @see     config.h
*******************************************************************************/
void config_defaults(Config *cfg)
{
    memset(cfg, 0, sizeof *cfg);
    cfg->scanrate = 10;
    snprintf(cfg->host, sizeof cfg->host, "%s", "192.168.1.30");
    selection_init(&cfg->wanted);
}

/*******************************************************************************
 * @brief   Liest eine Konfigurationsdatei ein.
 * @see     config.h
*******************************************************************************/
int config_load(const char *path, Config *cfg)
{
    FILE *f = fopen(path, "r");
    if (!f) {
        perror(path);
        return -1;
    }

    char buf[LINE_MAX_LEN];
    SectionHandler current = NULL;
    int lineno = 0, rc = 0;

    while (fgets(buf, sizeof buf, f)) {
        lineno++;
        strip_comment(buf);
        char *line = trim(buf);
        if (!*line) continue;

        if (*line == '[') {
            char *end = strchr(line, ']');
            if (!end) {
                fprintf(stderr, "%s:%d: ']' fehlt\n", path, lineno);
                rc = -1;
                break;
            }
            *end = '\0';
            char *name = trim(line + 1);
            current = NULL;
            for (size_t i = 0; i < sizeof sections / sizeof sections[0]; i++)
                if (strcasecmp(name, sections[i].name) == 0) current = sections[i].handler;
            if (!current)
                fprintf(stderr, "%s:%d: unbekannter Abschnitt [%s] (ignoriert)\n", path, lineno, name);
            continue;
        }

        if (current && current(cfg, line, path, lineno) != 0) {
            rc = -1;
            break;
        }
    }
    fclose(f);
    return rc;
}

/*******************************************************************************
 * @brief   Sucht den Identifier zu einem FroniusNamen.
 * @see     config.h
*******************************************************************************/
const Identifier *config_find_identifier(const Config *cfg, const char *fronius_name)
{
    for (int i = 0; i < cfg->identifier_count; i++)
        if (strcmp(cfg->identifiers[i].fronius_name, fronius_name) == 0)
            return &cfg->identifiers[i];
    return NULL;
}

/*******************************************************************************
 * @brief   Sucht den Identifier zu einer ID.
 * @see     config.h
*******************************************************************************/
const Identifier *config_find_identifier_by_id(const Config *cfg, int id)
{
    for (int i = 0; i < cfg->identifier_count; i++)
        if (cfg->identifiers[i].id == id)
            return &cfg->identifiers[i];
    return NULL;
}

/*******************************************************************************
 * @brief   Prueft, ob es zu einem DisplayName einen Identifier gibt.
 * @see     config.h
*******************************************************************************/
int config_has_display_name(const Config *cfg, const char *display_name)
{
    for (int i = 0; i < cfg->identifier_count; i++)
        if (strcmp(cfg->identifiers[i].display_name, display_name) == 0)
            return 1;
    return 0;
}
