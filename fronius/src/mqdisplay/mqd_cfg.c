/*******************************************************************************
 * @file    mqd_cfg.c
 * @brief   Konfiguration von mqdisplay (mqdisplay.cfg).
*******************************************************************************/
#include "mqd_cfg.h"
#include "convert.h"
#include "ini.h"
#include "valfmt.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/*******************************************************************************
 * @brief   Kopiert einen nicht leeren String in ein Feld fester Groesse.
 * @param   dst    Ziel
 * @param   size   Groesse von dst
 * @param   value  Wert
 * @return  0 bei Erfolg, -1 wenn value leer ist
*******************************************************************************/
static int set_string(char *dst, size_t size, const char *value)
{
    if (!*value) return -1;
    snprintf(dst, size, "%s", value);
    return 0;
}

/*******************************************************************************
 * @brief   Liest eine ganze Zahl in einem Bereich.
 * @param   value  Wert
 * @param   min    kleinster erlaubter Wert
 * @param   max    groesster erlaubter Wert
 * @param   out    Ergebnis
 * @return  0 bei Erfolg, -1 bei ungueltigem Wert
*******************************************************************************/
static int set_int(const char *value, int min, int max, int *out)
{
    int v;
    if (ini_parse_int(value, &v) != 0 || v < min || v > max) return -1;
    *out = v;
    return 0;
}

/*******************************************************************************
 * @brief   [Settings] WantedIDs: Komma-Liste der auszugebenden IDs.
 * @param   t      MqdConfig
 * @param   value  Komma-Liste (leer = keine)
 * @return  0 bei Erfolg, -1 bei ungueltiger ID
*******************************************************************************/
static int set_wanted_ids(void *t, const char *value)
{
    MqdConfig *c = t;
    return selection_add_ids(&c->wanted, value);
}

/*******************************************************************************
 * @brief   [Settings] WantedDisplayNames: Komma-Liste der auszugebenden
 *          DisplayNames.
 * @param   t      MqdConfig
 * @param   value  Komma-Liste (leer = keine)
 * @return  0 bei Erfolg, -1 bei Fehler
*******************************************************************************/
static int set_wanted_names(void *t, const char *value)
{
    MqdConfig *c = t;
    return selection_add_names(&c->wanted, value);
}

/*******************************************************************************
 * @brief   [MQTT] Host: Adresse des Brokers.
 * @param   t      MqdConfig
 * @param   value  Wert
 * @return  0 bei Erfolg, -1 bei ungueltigem Wert
*******************************************************************************/
static int set_mqtt_host(void *t, const char *value)
{
    MqdConfig *c = t;
    return set_string(c->mqtt_host, sizeof c->mqtt_host, value);
}

/*******************************************************************************
 * @brief   [MQTT] Port: Port des Brokers (1..65535).
 * @param   t      MqdConfig
 * @param   value  Wert
 * @return  0 bei Erfolg, -1 bei ungueltigem Wert
*******************************************************************************/
static int set_mqtt_port(void *t, const char *value)
{
    MqdConfig *c = t;
    return set_int(value, 1, 65535, &c->mqtt_port);
}

/*******************************************************************************
 * @brief   [MQTT] TopicPrefix: gemeinsamer Anfang aller Topics, ein
 *          abschliessendes '/' wird entfernt.
 * @param   t      MqdConfig
 * @param   value  Wert
 * @return  0 bei Erfolg, -1 bei ungueltigem Wert
*******************************************************************************/
static int set_topic_prefix(void *t, const char *value)
{
    MqdConfig *c = t;
    if (set_string(c->topic_prefix, sizeof c->topic_prefix, value) != 0) return -1;
    size_t n = strlen(c->topic_prefix);
    while (n > 1 && c->topic_prefix[n - 1] == '/') c->topic_prefix[--n] = '\0';
    return 0;
}

/*******************************************************************************
 * @brief   [MQTT] ClientId: Client-Kennung beim Broker.
 * @param   t      MqdConfig
 * @param   value  Wert
 * @return  0 bei Erfolg, -1 bei ungueltigem Wert
*******************************************************************************/
static int set_client_id(void *t, const char *value)
{
    MqdConfig *c = t;
    return set_string(c->client_id, sizeof c->client_id, value);
}

/*******************************************************************************
 * @brief   [MQTT] Keepalive: Keepalive-Intervall in Sekunden (>= 5).
 * @param   t      MqdConfig
 * @param   value  Wert
 * @return  0 bei Erfolg, -1 bei ungueltigem Wert
*******************************************************************************/
static int set_keepalive(void *t, const char *value)
{
    MqdConfig *c = t;
    return set_int(value, 5, 3600, &c->keepalive);
}

/*******************************************************************************
 * @brief   [I2C] Bus: Nummer des I2C-Busses (/dev/i2c-n).
 * @param   t      MqdConfig
 * @param   value  Wert
 * @return  0 bei Erfolg, -1 bei ungueltigem Wert
*******************************************************************************/
static int set_i2c_bus(void *t, const char *value)
{
    MqdConfig *c = t;
    return set_int(value, 0, 22, &c->i2c_bus);
}

/*******************************************************************************
 * @brief   [I2C] Refresh: entfallen. Der Schluessel bleibt erlaubt, damit
 *          vorhandene cfg-Dateien weiter gelesen werden, und bewirkt nichts.
 * @param   t      unbenutzt
 * @param   value  unbenutzt
 * @return  0
*******************************************************************************/
static int ignore_refresh(void *t, const char *value)
{
    (void)t;
    (void)value;
    return 0;
}

/*******************************************************************************
 * @brief   [Display ...] Address: I2C-Adresse, dezimal oder hexadezimal mit
 *          0x (0x03..0x77).
 * @param   t      DisplayCfg
 * @param   value  Wert
 * @return  0 bei Erfolg, -1 bei ungueltigem Wert
*******************************************************************************/
static int set_address(void *t, const char *value)
{
    DisplayCfg *d = t;
    char *end;
    int hex = value[0] == '0' && (value[1] == 'x' || value[1] == 'X');
    long v = strtol(value, &end, hex ? 16 : 10);
    if (end == value || *end != '\0' || v < 0x03 || v > 0x77) return -1;
    d->address = (int)v;
    return 0;
}

/** Alle bekannten Schluessel. */
static const IniKey keys[] = {
    { "Settings", "WantedIDs",          set_wanted_ids   },
    { "Settings", "WantedDisplayNames", set_wanted_names },
    { "MQTT",     "Host",               set_mqtt_host    },
    { "MQTT",     "Port",               set_mqtt_port    },
    { "MQTT",     "TopicPrefix",        set_topic_prefix },
    { "MQTT",     "ClientId",           set_client_id    },
    { "MQTT",     "Keepalive",          set_keepalive    },
    { "I2C",      "Bus",                set_i2c_bus      },
    { "I2C",      "Refresh",            ignore_refresh   },
    /* neue Einstellungen hier eintragen */
};

/** Schluessel in [Display ...]. */
static const IniKey display_keys[] = {
    { "Display", "Address", set_address },
};

/*******************************************************************************
 * @brief   Liefert den Displaynamen aus einer Ueberschrift "Display <Name>".
 * @param   section  Abschnitt
 * @return  Name oder NULL, wenn es kein Display-Abschnitt ist
*******************************************************************************/
static const char *display_name(const char *section)
{
    if (strncasecmp(section, "Display", 7) != 0) return NULL;
    const char *p = section + 7;
    if (!isspace((unsigned char)*p)) return NULL;
    while (isspace((unsigned char)*p)) p++;
    return *p ? p : NULL;
}

/*******************************************************************************
 * @brief   Sucht ein Display oder legt es an.
 * @param   c       Konfiguration
 * @param   name    Name
 * @param   path    Dateiname fuer Fehlermeldungen
 * @param   lineno  Zeilennummer fuer Fehlermeldungen
 * @return  Display oder NULL, wenn es zu viele sind
*******************************************************************************/
static DisplayCfg *get_display(MqdConfig *c, const char *name, const char *path, int lineno)
{
    char key[DISP_MAX_NAME];
    snprintf(key, sizeof key, "%s", name);
    for (int i = 0; i < c->display_count; i++)
        if (strcmp(c->displays[i].name, key) == 0) return &c->displays[i];
    if (c->display_count >= DISP_MAX) {
        fprintf(stderr, "%s:%d: zu viele Displays (max. %d)\n", path, lineno, DISP_MAX);
        return NULL;
    }
    DisplayCfg *d = &c->displays[c->display_count++];
    snprintf(d->name, sizeof d->name, "%s", key);
    return d;
}

/*******************************************************************************
 * @brief   Zeilen-Handler: bekannte Abschnitte auswerten, [Identifiers]
 *          ueberspringen (liest idfile_load), andere Abschnitte einmal
 *          melden.
 * @param   user     MqdConfig
 * @param   section  aktueller Abschnitt
 * @param   line     Zeile
 * @param   path     Dateiname fuer Fehlermeldungen
 * @param   lineno   Zeilennummer fuer Fehlermeldungen
 * @return  0 bei Erfolg, -1 bei Fehler
*******************************************************************************/
static int handle_line(void *user, const char *section, char *line, const char *path, int lineno)
{
    static char warned[64] = "";

    if (strcasecmp(section, ID_SECTION) == 0) return 0;
    if (strcasecmp(section, "Settings") == 0 || strcasecmp(section, "MQTT") == 0 ||
        strcasecmp(section, "I2C") == 0)
        return ini_apply_key(keys, sizeof keys / sizeof keys[0], user, section, line, path, lineno);

    const char *name = display_name(section);
    if (name) {
        DisplayCfg *d = get_display(user, name, path, lineno);
        if (!d) return -1;
        return ini_apply_key(display_keys, sizeof display_keys / sizeof display_keys[0], d,
                             "Display", line, path, lineno);
    }

    if (strcmp(warned, section) != 0) {
        fprintf(stderr, "%s:%d: Abschnitt [%s] wird von mqdisplay ignoriert\n", path, lineno, section);
        snprintf(warned, sizeof warned, "%s", section);
    }
    return 0;
}

/*******************************************************************************
 * @brief   Prueft alle FormatStr in [Identifiers]. Ungueltige werden
 *          gemeldet und geleert, der Wert erscheint dann unformatiert.
 * @param   path  Dateiname fuer die Meldung
 * @param   ids   Eintraege
 * @return  Anzahl ungueltiger FormatStr
*******************************************************************************/
static int check_formats(const char *path, IdList *ids)
{
    int bad = 0;
    for (int i = 0; i < ids->count; i++) {
        IdEntry *e = &ids->entries[i];
        if (e->kind == IDE_COMMENT || !e->format[0]) continue;
        if (valfmt_check(e->format) != 0) {
            fprintf(stderr, "%s: ungueltiger FormatStr '%s' bei %s, Wert wird unformatiert ausgegeben\n",
                    path, e->format, e->name);
            e->format[0] = '\0';
            bad++;
        }
    }
    return bad;
}

/*******************************************************************************
 * @brief   Prueft alle Umrechnungen in [Identifiers]. Anders als beim
 *          FormatStr gibt es keinen brauchbaren Ersatzwert, ein Fehler
 *          beendet deshalb den Start.
 * @param   path  Dateiname fuer die Meldung
 * @param   ids   Eintraege
 * @return  0 bei Erfolg, -1 bei Fehler
*******************************************************************************/
static int check_conversions(const char *path, const IdList *ids)
{
    int rc = 0;
    for (int i = 0; i < ids->count; i++) {
        const IdEntry *e = &ids->entries[i];
        const char *err = "";
        if (e->kind != IDE_ENTRY || !e->conv[0] || convert_check(e->conv, &err) == 0) continue;
        fprintf(stderr, "%s: ungueltige Umrechnung '%s' bei %s: %s\n", path, e->conv, e->name, err);
        rc = -1;
    }
    return rc;
}

/*******************************************************************************
 * @brief   Prueft, ob jede Displayadresse vorhanden und eindeutig ist.
 * @param   path  Dateiname fuer die Meldung
 * @param   cfg   Konfiguration
 * @return  0 bei Erfolg, -1 bei Fehler
*******************************************************************************/
static int check_displays(const char *path, const MqdConfig *cfg)
{
    for (int i = 0; i < cfg->display_count; i++) {
        const DisplayCfg *d = &cfg->displays[i];
        if (d->address == 0) {
            fprintf(stderr, "%s: [Display %s] hat keine Address\n", path, d->name);
            return -1;
        }
        for (int j = 0; j < i; j++)
            if (cfg->displays[j].address == d->address) {
                fprintf(stderr, "%s: [Display %s] und [Display %s] haben dieselbe Address\n",
                        path, cfg->displays[j].name, d->name);
                return -1;
            }
    }
    return 0;
}

/*******************************************************************************
 * @brief   Setzt die Standardwerte.
 * @see     mqd_cfg.h
*******************************************************************************/
void mqd_cfg_defaults(MqdConfig *cfg)
{
    memset(cfg, 0, sizeof *cfg);
    selection_init(&cfg->wanted);
    snprintf(cfg->mqtt_host, sizeof cfg->mqtt_host, "localhost");
    cfg->mqtt_port = 1883;
    snprintf(cfg->topic_prefix, sizeof cfg->topic_prefix, "fronius/meter");
    snprintf(cfg->client_id, sizeof cfg->client_id, "mqdisplay");
    cfg->keepalive = 60;
    cfg->i2c_bus = 1;
}

/*******************************************************************************
 * @brief   Liest die Konfigurationsdatei.
 * @see     mqd_cfg.h
*******************************************************************************/
int mqd_cfg_load(const char *path, MqdConfig *cfg, int required)
{
    int rc = ini_parse(path, handle_line, cfg);
    if (rc == INI_ERR_NOFILE) {
        if (required) {
            fprintf(stderr, "%s: Datei nicht gefunden\n", path);
            return -1;
        }
        fprintf(stderr, "%s nicht gefunden, verwende Standardwerte\n", path);
        return 0;
    }
    if (rc != 0) return -1;

    if (idfile_load(path, &cfg->ids) < 0) return -1;
    if (cfg->ids.count == 0)
        fprintf(stderr, "%s: [Identifiers] fehlt oder ist leer (anlegen mit: frpoll -w %s)\n",
                path, path);
    check_formats(path, &cfg->ids);
    if (check_conversions(path, &cfg->ids) != 0) return -1;
    return check_displays(path, cfg);
}
