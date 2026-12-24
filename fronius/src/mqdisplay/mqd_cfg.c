/*******************************************************************************
 * @file    mqd_cfg.c
 * @brief   Konfiguration von mqdisplay (mqdisplay.cfg).
*******************************************************************************/
#include "mqd_cfg.h"
#include "convert.h"
#include "ini.h"
#include "sysname.h"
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
 * @brief   DeviceAddr: I2C-Adresse, dezimal oder hexadezimal mit 0x
 *          (0x03..0x77).
 * @param   value  Wert
 * @param   out    Ergebnis
 * @return  0 bei Erfolg, -1 bei ungueltigem Wert
*******************************************************************************/
static int parse_address(const char *value, int *out)
{
    char *end;
    int hex = value[0] == '0' && (value[1] == 'x' || value[1] == 'X');
    long v = strtol(value, &end, hex ? 16 : 10);
    if (end == value || *end != '\0' || v < 0x03 || v > 0x77) return -1;
    *out = (int)v;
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

/*******************************************************************************
 * @brief   Liest eine Geraetezeile in [I2C]:
 *          DeviceID=<ID>, DeviceName=<Name>, DeviceAddr=<Adresse> oder
 *          DeviceID=<ID>, DeviceName=<Name>, DeviceSerial=<ID des Pico>
 *          Die Reihenfolge ist egal, nur DeviceAddr oder DeviceSerial muss
 *          vorhanden sein.
 * @param   c       Konfiguration
 * @param   line    Zeile, wird veraendert
 * @param   path    Dateiname fuer Fehlermeldungen
 * @param   lineno  Zeilennummer fuer Fehlermeldungen
 * @return  0 bei Erfolg, -1 bei Fehler
*******************************************************************************/
static int add_device(MqdConfig *c, char *line, const char *path, int lineno)
{
    DisplayCfg d = { "ohne Namen", 0, "" };
    char *save;
    for (char *part = strtok_r(line, ",", &save); part; part = strtok_r(NULL, ",", &save)) {
        char *eq = strchr(part, '=');
        if (eq) *eq = '\0';
        const char *key = ini_trim(part), *value = eq ? ini_trim(eq + 1) : "";
        if (!eq) {
            fprintf(stderr, "%s:%d: '=' erwartet nach '%s'\n", path, lineno, key);
            return -1;
        }
        if (strcasecmp(key, "DeviceAddr") == 0) {
            if (d.address || parse_address(value, &d.address) != 0) {
                fprintf(stderr, "%s:%d: DeviceAddr '%s' ist ungueltig oder doppelt (erlaubt: 0x03 bis 0x77)\n",
                        path, lineno, value);
                return -1;
            }
        } else if (strcasecmp(key, "DeviceSerial") == 0) {
            if (d.serial[0] || pico_id_parse_exact(value, d.serial) != 0) {
                fprintf(stderr, "%s:%d: DeviceSerial '%s' ist ungueltig oder doppelt (genau 16 Hexziffern, siehe picoload -s)\n",
                        path, lineno, value);
                return -1;
            }
        } else if (strcasecmp(key, "DeviceName") == 0) {
            if (*value) snprintf(d.name, sizeof d.name, "%s", value);
        } else if (strcasecmp(key, "DeviceID") != 0) {      /* DeviceID ist nur Information */
            fprintf(stderr, "%s:%d: unbekannte Angabe '%s', erlaubt: DeviceID, DeviceName, DeviceAddr, DeviceSerial\n",
                    path, lineno, key);
            return -1;
        }
    }
    if ((d.address != 0) == (d.serial[0] != '\0')) {
        fprintf(stderr, d.address ? "%s:%d: nur DeviceAddr oder DeviceSerial angeben, nicht beides\n"
                                  : "%s:%d: DeviceAddr oder DeviceSerial fehlt\n", path, lineno);
        return -1;
    }
    int usb = 0;
    for (int i = 0; i < c->display_count; i++) {
        const DisplayCfg *o = &c->displays[i];
        usb += o->serial[0] != '\0';
        if (strcmp(o->serial, d.serial) != 0 || (!d.serial[0] && o->address != d.address)) continue;
        if (d.serial[0])
            fprintf(stderr, "%s:%d: DeviceSerial %s gibt es schon (%s)\n", path, lineno, d.serial, o->name);
        else
            fprintf(stderr, "%s:%d: DeviceAddr 0x%02x gibt es schon (%s)\n", path, lineno, d.address, o->name);
        return -1;
    }
    if (d.serial[0]) {
        if (usb >= PICO_USB_MAX) {
            fprintf(stderr, "%s:%d: mehr als %d Displays am USB\n", path, lineno, PICO_USB_MAX);
            return -1;
        }
        d.address = pico_id_address(d.serial);
    }
    c->displays[c->display_count++] = d;    /* Platz reicht fuer jede Adresse und USB */
    return 0;
}

/*******************************************************************************
 * @brief   Entfernt Displays mit DeviceAddr, die auch mit DeviceSerial in der
 *          cfg stehen, und meldet sie. Am USB antwortet der Pico nicht auf I2C.
 * @param   c     Konfiguration
 * @param   path  Dateiname fuer die Meldung
*******************************************************************************/
static void drop_duplicates(MqdConfig *c, const char *path)
{
    int n = 0;
    for (int i = 0; i < c->display_count; i++) {
        const DisplayCfg *d = &c->displays[i], *usb = NULL;
        for (int k = 0; !d->serial[0] && !usb && k < c->display_count; k++)
            if (c->displays[k].serial[0] && c->displays[k].address == d->address) usb = &c->displays[k];
        if (usb) {
            fprintf(stderr, "%s: DeviceAddr 0x%02x (%s) gehoert zum Pico %s (%s). Es gilt USB, "
                            "die Zeile mit DeviceAddr wird ignoriert\n",
                    path, d->address, d->name, usb->serial, usb->name);
            continue;
        }
        c->displays[n++] = *d;
    }
    c->display_count = n;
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
    if (strcasecmp(section, "I2C") == 0 && strncasecmp(line, "Device", 6) == 0)
        return add_device(user, line, path, lineno);
    if (strcasecmp(section, "Settings") == 0 || strcasecmp(section, "MQTT") == 0 ||
        strcasecmp(section, "I2C") == 0)
        return ini_apply_key(keys, sizeof keys / sizeof keys[0], user, section, line, path, lineno);

    if (strcmp(warned, section) != 0) {
        fprintf(stderr, "%s:%d: Abschnitt [%s] wird von mqdisplay ignoriert\n", path, lineno, section);
        snprintf(warned, sizeof warned, "%s", section);
    }
    return 0;
}

/*******************************************************************************
 * @brief   Prueft alle Systemnamen und FormatStr in [Identifiers]. Unbekannte
 *          Systemnamen werden gemeldet und haben keinen Wert. Ungueltige
 *          FormatStr werden gemeldet und geleert, der Wert erscheint dann
 *          unformatiert.
 * @param   path  Dateiname fuer die Meldung
 * @param   ids   Eintraege
 * @return  Anzahl Fehler
*******************************************************************************/
static int check_formats(const char *path, IdList *ids)
{
    int bad = 0;
    for (int i = 0; i < ids->count; i++) {
        IdEntry *e = &ids->entries[i];
        if (e->kind == IDE_COMMENT) continue;
        SysName sys = sysname_find(e->name);
        if (sys == SYS_UNKNOWN && e->kind == IDE_ENTRY) {
            fprintf(stderr, "%s: unbekannter Systemname %s, erlaubt: %s, %s\n", path, e->name,
                    sysname_text(SYS_UNIXTIME), sysname_text(SYS_IDLETIME));
            bad++;
        }
        if (!e->format[0]) continue;
        if ((sys == SYS_UNIXTIME ? sysname_time_check(e->format) : valfmt_check(e->format)) != 0) {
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
    drop_duplicates(cfg, path);

    if (idfile_load(path, &cfg->ids) < 0) return -1;
    if (cfg->ids.count == 0)
        fprintf(stderr, "%s: [Identifiers] fehlt oder ist leer (anlegen mit: frpoll -w %s)\n",
                path, path);
    check_formats(path, &cfg->ids);
    return check_conversions(path, &cfg->ids);
}
