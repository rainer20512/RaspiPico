/*******************************************************************************
 * @file    frpoll_cfg.c
 * @brief   Konfiguration von frpoll (frpoll.cfg).
*******************************************************************************/
#include "frpoll_cfg.h"
#include "ini.h"
#include "idfile.h"

#include <stdio.h>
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
 * @brief   [Settings] Host: Adresse des Wechselrichters.
 * @param   t      FrpollConfig
 * @param   value  Wert
 * @return  0 bei Erfolg, -1 bei ungueltigem Wert
*******************************************************************************/
static int set_inverter_host(void *t, const char *value)
{
    FrpollConfig *c = t;
    return set_string(c->inverter_host, sizeof c->inverter_host, value);
}

/*******************************************************************************
 * @brief   [MQTT] Host: Adresse des Brokers.
 * @param   t      FrpollConfig
 * @param   value  Wert
 * @return  0 bei Erfolg, -1 bei ungueltigem Wert
*******************************************************************************/
static int set_mqtt_host(void *t, const char *value)
{
    FrpollConfig *c = t;
    return set_string(c->mqtt_host, sizeof c->mqtt_host, value);
}

/*******************************************************************************
 * @brief   [MQTT] Port: Port des Brokers (1..65535).
 * @param   t      FrpollConfig
 * @param   value  Wert
 * @return  0 bei Erfolg, -1 bei ungueltigem Wert
*******************************************************************************/
static int set_mqtt_port(void *t, const char *value)
{
    FrpollConfig *c = t;
    int v;
    if (ini_parse_int(value, &v) != 0 || v < 1 || v > 65535) return -1;
    c->mqtt_port = v;
    return 0;
}

/*******************************************************************************
 * @brief   [MQTT] TopicPrefix: Praefix aller Topics (ohne '/' am Ende).
 * @param   t      FrpollConfig
 * @param   value  Wert
 * @return  0 bei Erfolg, -1 bei ungueltigem Wert
*******************************************************************************/
static int set_topic_prefix(void *t, const char *value)
{
    FrpollConfig *c = t;
    if (set_string(c->topic_prefix, sizeof c->topic_prefix, value) != 0) return -1;
    size_t n = strlen(c->topic_prefix);
    while (n > 0 && c->topic_prefix[n - 1] == '/') c->topic_prefix[--n] = '\0';
    return n ? 0 : -1;
}

/*******************************************************************************
 * @brief   [MQTT] ClientId: Client-Kennung beim Broker.
 * @param   t      FrpollConfig
 * @param   value  Wert
 * @return  0 bei Erfolg, -1 bei ungueltigem Wert
*******************************************************************************/
static int set_client_id(void *t, const char *value)
{
    FrpollConfig *c = t;
    return set_string(c->client_id, sizeof c->client_id, value);
}

/*******************************************************************************
 * @brief   [Settings] Interval: Abfrageintervall in Sekunden (>= 1).
 * @param   t      FrpollConfig
 * @param   value  Wert
 * @return  0 bei Erfolg, -1 bei ungueltigem Wert
*******************************************************************************/
static int set_interval(void *t, const char *value)
{
    FrpollConfig *c = t;
    int v;
    if (ini_parse_int(value, &v) != 0 || v < 1) return -1;
    c->interval = v;
    return 0;
}

/*******************************************************************************
 * @brief   [MQTT] Retain: 1 = Broker haelt den letzten Wert vor.
 * @param   t      FrpollConfig
 * @param   value  Wert
 * @return  0 bei Erfolg, -1 bei ungueltigem Wert
*******************************************************************************/
static int set_retain(void *t, const char *value)
{
    FrpollConfig *c = t;
    int v;
    if (ini_parse_int(value, &v) != 0 || (v != 0 && v != 1)) return -1;
    c->retain = v;
    return 0;
}

/*******************************************************************************
 * @brief   [MQTT] Keepalive: Keepalive-Intervall in Sekunden (>= 5).
 * @param   t      FrpollConfig
 * @param   value  Wert
 * @return  0 bei Erfolg, -1 bei ungueltigem Wert
*******************************************************************************/
static int set_keepalive(void *t, const char *value)
{
    FrpollConfig *c = t;
    int v;
    if (ini_parse_int(value, &v) != 0 || v < 5) return -1;
    c->keepalive = v;
    return 0;
}

/** Tabelle aller bekannten Schluessel. */
static const IniKey keys[] = {
    { "Settings", "Host",        set_inverter_host },
    { "Settings", "Interval",    set_interval      },
    { "MQTT",     "Host",        set_mqtt_host     },
    { "MQTT",     "Port",        set_mqtt_port     },
    { "MQTT",     "TopicPrefix", set_topic_prefix  },
    { "MQTT",     "ClientId",    set_client_id     },
    { "MQTT",     "Retain",      set_retain        },
    { "MQTT",     "Keepalive",   set_keepalive     },
    /* neue Einstellungen hier eintragen */
};

/*******************************************************************************
 * @brief   Zeilen-Handler: [Settings] und [MQTT] auswerten, [Identifiers]
 *          ueberspringen, andere Abschnitte einmal melden.
 * @param   user     FrpollConfig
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
    if (strcasecmp(section, "Settings") == 0 || strcasecmp(section, "MQTT") == 0)
        return ini_apply_key(keys, sizeof keys / sizeof keys[0], user, section, line, path, lineno);

    if (strcmp(warned, section) != 0) {
        fprintf(stderr, "%s:%d: Abschnitt [%s] wird von frpoll ignoriert\n", path, lineno, section);
        snprintf(warned, sizeof warned, "%s", section);
    }
    return 0;
}

/*******************************************************************************
 * @brief   Setzt die Standardwerte.
 * @see     frpoll_cfg.h
*******************************************************************************/
void frpoll_cfg_defaults(FrpollConfig *cfg)
{
    memset(cfg, 0, sizeof *cfg);
    snprintf(cfg->inverter_host, sizeof cfg->inverter_host, "192.168.1.30");
    snprintf(cfg->mqtt_host, sizeof cfg->mqtt_host, "localhost");
    cfg->mqtt_port = 1883;
    snprintf(cfg->topic_prefix, sizeof cfg->topic_prefix, "fronius/meter");
    snprintf(cfg->client_id, sizeof cfg->client_id, "frpoll");
    cfg->retain = 1;
    cfg->keepalive = 60;
    cfg->interval = FRPOLL_DEFAULT_CFG_INTERVAL;
}

/*******************************************************************************
 * @brief   Liest die Konfigurationsdatei.
 * @see     frpoll_cfg.h
*******************************************************************************/
int frpoll_cfg_load(const char *path, FrpollConfig *cfg, int required)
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
    return rc;
}
