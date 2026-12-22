/*******************************************************************************
 * @file    main.c
 * @brief   frpoll: fragt den Wechselrichter zyklisch ab und veroeffentlicht
 *          alle gelesenen Werte per MQTT.
 *
 * Betriebsarten:
 *  - normal: alle -d Sekunden abfragen, jeden Wert unter
 *    TopicPrefix/FroniusName veroeffentlichen (Zahlen mit bis zu
 *    15 signifikanten Stellen, Texte unveraendert)
 *  - -w datei: einmal abfragen, [Identifiers] in der Datei erzeugen bzw.
 *    abgleichen, danach beenden (kein MQTT)
*******************************************************************************/
#include "cmdline.h"
#include "frpoll_cfg.h"
#include "idfile.h"
#include "meter.h"
#include "mqtt.h"

#include <stdio.h>
#include <signal.h>
#include <time.h>

/** Wird bei SIGINT/SIGTERM auf 0 gesetzt und beendet die Hauptschleife. */
static volatile sig_atomic_t running = 1;

/*******************************************************************************
 * @brief   Signal-Handler fuer SIGINT und SIGTERM.
 * @param   sig  Signalnummer (unbenutzt)
*******************************************************************************/
static void on_signal(int sig)
{
    (void)sig;
    running = 0;
}

/*******************************************************************************
 * @brief   Betriebsart -w: Identifiers-Datei erzeugen bzw. abgleichen.
 * @param   cfg   Konfiguration (Adresse des Wechselrichters)
 * @param   path  Zieldatei
 * @return  0 bei Erfolg, 1 bei Fehler
*******************************************************************************/
static int write_identifiers(const FrpollConfig *cfg, const char *path)
{
    static MeterData md;
    static IdList list;

    if (meter_read(cfg->inverter_host, &md) != 0) return 1;

    int rc = idfile_load(path, &list);
    if (rc < 0) return 1;
    int existed = (rc == 0);

    int added = 0, dropped = 0;
    if (idfile_merge(&list, &md, &added, &dropped) != 0) return 1;
    if (idfile_write(path, &list) != 0) return 1;

    int entries = 0, disabled = 0, without_id = 0;
    for (int i = 0; i < list.count; i++) {
        const IdEntry *e = &list.entries[i];
        if (e->kind == IDE_DISABLED) disabled++;
        if (e->kind != IDE_ENTRY) continue;
        entries++;
        if (e->id == ID_NONE) without_id++;
    }

    printf("%s %s: %d Eintraege, %d auskommentiert, %d neue ID(s), "
           "%d ohne ID (davon %d jetzt entfallen)\n",
           path, existed ? "aktualisiert" : "erzeugt", entries, disabled,
           added, without_id, dropped);
    return 0;
}

/*******************************************************************************
 * @brief   Veroeffentlicht alle Werte eines Abrufs.
 * @param   mq   MQTT-Kontext
 * @param   cfg  Konfiguration (TopicPrefix, Retain)
 * @param   md   Messwerte
 * @return  Anzahl erfolgreich veroeffentlichter Werte
*******************************************************************************/
static int publish_values(MqttClient *mq, const FrpollConfig *cfg, const MeterData *md)
{
    int ok = 0;
    for (int i = 0; i < md->count; i++) {
        const MeterValue *v = &md->values[i];
        char topic[FRPOLL_MAX_TOPIC + MAX_NAME + 2];
        char payload[MAX_TEXT + 32];

        snprintf(topic, sizeof topic, "%s/%s", cfg->topic_prefix, v->name);
        if (v->type == VAL_NUMBER) snprintf(payload, sizeof payload, "%.15g", v->number);
        else                       snprintf(payload, sizeof payload, "%s", v->text);

        if (mqtt_publish(mq, topic, payload, cfg->retain) == 0) ok++;
    }
    return ok;
}

/*******************************************************************************
 * @brief   Programmeinstieg.
 * @param   argc  Anzahl Argumente
 * @param   argv  Argumente, siehe cmdline_usage()
 * @return  0 bei normalem Ende, 1 bei Fehler
*******************************************************************************/
int main(int argc, char **argv)
{
    static FrpollOptions opt;
    static FrpollConfig  cfg;
    static MeterData     md;

    if (cmdline_parse(argc, argv, &opt) != 0) {
        cmdline_usage(argv[0]);
        return 1;
    }
    if (opt.show_help) {
        cmdline_usage(argv[0]);
        return 0;
    }

    frpoll_cfg_defaults(&cfg);
    if (frpoll_cfg_load(opt.config_file, &cfg, opt.config_given) != 0) return 1;
    /* -d auf der Kommandozeile hat Vorrang vor [Settings] Interval */
    int interval = (opt.interval != FRPOLL_INTERVAL_UNSET) ? opt.interval : cfg.interval;

    if (opt.write_file) return write_identifiers(&cfg, opt.write_file);

    char status_topic[FRPOLL_MAX_TOPIC + 16];
    snprintf(status_topic, sizeof status_topic, "%s/status", cfg.topic_prefix);
    MqttClient *mq = mqtt_open(cfg.mqtt_host, cfg.mqtt_port, cfg.client_id,
                               cfg.keepalive, status_topic);
    if (!mq) return 1;

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    /* beim Start kurz auf die Verbindung warten (max. 3 s) */
    for (int i = 0; i < 30 && running && !mqtt_is_connected(mq); i++) mqtt_service(mq, 100);

    int last_ok = 1;   /* nur Zustandswechsel melden, nicht jeden Zyklus */
    while (running) {
        int ok = 0;
        if (meter_read(cfg.inverter_host, &md) == 0) {
            int sent = publish_values(mq, &cfg, &md);
            ok = (sent == md.count);
            if (!mqtt_is_connected(mq) && last_ok)
                fprintf(stderr, "MQTT nicht verbunden, Werte werden verworfen\n");
            if (opt.verbose) {
                char ts[16];
                time_t now = time(NULL);
                strftime(ts, sizeof ts, "%H:%M:%S", localtime(&now));
                printf("%s  %d/%d Werte veroeffentlicht\n", ts, sent, md.count);
                fflush(stdout);
            }
        }
        if (ok && !last_ok) fprintf(stderr, "Abruf und Veroeffentlichung laufen wieder\n");
        last_ok = ok;

        if (opt.once) break;
        for (int s = 0; s < interval && running; s++) mqtt_service(mq, 1000);
    }

    mqtt_close(mq);
    return 0;
}
