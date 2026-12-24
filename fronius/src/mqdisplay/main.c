/*******************************************************************************
 * @file    main.c
 * @brief   mqdisplay: liest die Werte, die frpoll in MQTT schreibt, gibt
 *          sie formatiert aus und schickt sie an die Pico-Displays.
 *
 * Ablauf:
 *  -# Kommandozeile auswerten, cfg-Datei mit [Identifiers] einlesen
 *  -# Auswahl bilden: Vereinigung aus -n/-m und WantedIDs/WantedDisplayNames
 *  -# TopicPrefix/# abonnieren und die vorgehaltenen (retained) Werte
 *     abwarten; FroniusNamen, die in [Identifiers] fehlen, auf stderr melden
 *  -# die Displays zum ersten Mal bedienen, danach sind ihre Datenpunkte bekannt
 *  -# mit -v1 oder -v2 einmal ausgeben: die ausgewaehlten Werte, ohne Auswahl
 *     alle; -v1 zeigt davon nur Werte, die einem Datenpunkt zugeordnet sind.
 *     Mit -v0 (Standard) erscheinen keine Werte
 *  -# danach ereignisgesteuert: aendert sich ein relevanter Wert (einer
 *     der ausgewaehlten, ohne Auswahl irgendeiner), wird die Ausgabe
 *     wiederholt, sobald der Schwung Nachrichten eines frpoll-Zyklus
 *     vorbei ist (MQD_QUIET_MS ohne neue Nachricht). Unveraenderte Werte
 *     loesen nichts aus.
 *  -# parallel dazu bekommen die Displays aus [I2C] ihre Werte, mit
 *     DeviceSerial ueber USB, mit DeviceAddr ueber I2C. Das machen eigene
 *     Threads (siehe display.h) und haengt nicht von der Auswahl fuer die
 *     Ausgabe ab. Ohne DeviceAddr bleibt I2C unbenutzt.
 *  -# $UNIXTIME und $IDLETIME (siehe sysname.h) liefert mqdisplay selbst.
 *     Sie gehen bei jeder Aenderung an die Displays, loesen aber keine
 *     Ausgabe auf stdout aus
 *  -# meldet i2csetup ein geladenes Layout, bekommt dieses Display alle
 *     Werte neu (siehe pico_notify.h)
 *  -# kommt WATCH_STALL_S lang kein neuer Wert, Meldung auf stderr und im
 *     Kernel-Log, danach regelmaessig wieder (siehe watch.h)
 *  -# bis SIGINT/SIGTERM; mit -1 nur eine Ausgabe
 *
 * Werte mit einer Umrechnung in [Identifiers] werden zuerst umgerechnet
 * (siehe convert.h), danach gilt das Ergebnis ueberall als der Wert.
 * Werte werden mit dem FormatStr aus [Identifiers] formatiert (siehe
 * valfmt.h); ohne FormatStr erscheint der Rohwert. Auskommentierte
 * Eintraege werden nicht ausgegeben. Ist der DisplayName ein Datenpunkt auf
 * einem Pico, erscheint der Wert so, wie er gesendet wird, Farben als 0x%06x.
 * Bei Zahlen und Farben ist ein FormatStr nicht erlaubt (siehe display.h).
*******************************************************************************/
#include "cmdline.h"
#include "convert.h"
#include "display.h"
#include "instance.h"
#include "mqd_cfg.h"
#include "mqtt.h"
#include "pico_notify.h"
#include "sysname.h"
#include "valfmt.h"
#include "watch.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define EXIT_CONFIG       2     /**< Aufruf oder cfg-Datei fehlerhaft, der
                                     Dienst startet dann nicht neu        */
#define MQD_MAX_RAW       64    /**< Maximale Laenge eines Rohwerts      */
#define MQD_CONNECT_WAIT  5000  /**< Wartezeit auf den Broker in ms      */
#define MQD_RETAINED_WAIT 1500  /**< Wartezeit auf retained Werte in ms  */
#define MQD_QUIET_MS      300   /**< Ruhezeit nach der letzten Nachricht,
                                     bevor eine Aenderung ausgegeben wird */
#define MQD_FIRST_WAIT    3000  /**< so lange vor der ersten Ausgabe auf die
                                     Displays warten, in ms               */
#define MQD_ONCE_WAIT     30000 /**< dasselbe mit -1                      */

/** Ergebnis der Umrechnung eines Werts. */
typedef enum {
    CONV_NONE,                  /**< keine Umrechnung, es gilt raw   */
    CONV_OK,                    /**< umgerechnet, es gilt text       */
    CONV_FAILED                 /**< kein Wert                       */
} ConvState;

/** Letzter empfangener Wert eines FroniusNamens. */
typedef struct {
    char name[MAX_NAME];        /**< FroniusName (Topic ohne Prefix) */
    char raw[MQD_MAX_RAW];      /**< Rohwert wie empfangen           */
} Item;

/** Umgerechneter Wert eines Eintrags aus [Identifiers]. */
typedef struct {
    ConvState state;            /**< Ergebnis der Umrechnung         */
    char text[64];              /**< outval oder formatierte Zeit    */
} Converted;

/** Alle empfangenen Werte und der Status von frpoll. Nur der Hauptthread aendert
    sie, die Threads der Displays lesen sie ueber lookup_value(). items, count,
    sys und conv deshalb nur unter displays_lock() aendern. */
typedef struct {
    const char *prefix;         /**< TopicPrefix                     */
    const MqdConfig *cfg;       /**< Konfiguration ([Identifiers])   */
    const Selection *sel;       /**< Auswahl, NULL = alle            */
    ShowLevel show;             /**< Umfang der Ausgabe (-v)         */
    Displays   *displays;       /**< Datenpunkte der Picos           */
    int   dirty;                /**< relevanter Wert hat sich geaendert */
    int   changed;              /**< irgendein Wert hat sich geaendert  */
    struct timespec last_msg;   /**< Zeitpunkt der letzten Nachricht */
    Item  items[MAX_VALUES];    /**< Werte in Empfangsreihenfolge    */
    int   count;                /**< Anzahl Werte                    */
    Item  sys[SYS_COUNT];       /**< Werte der Systemnamen           */
    Converted conv[ID_MAX_ENTRIES]; /**< je Eintrag in cfg->ids      */
    int   received;             /**< Nachrichten seit Programmstart  */
    char  status[16];           /**< online/offline von frpoll       */
    Watch watch;                /**< Ueberwachung der Aktualisierung */
} Store;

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
 * @brief   Sucht einen Wert ueber den FroniusNamen.
 * @param   st    Werte
 * @param   name  FroniusName
 * @return  Wert oder NULL
*******************************************************************************/
static const Item *store_find(const Store *st, const char *name)
{
    SysName sys = sysname_find(name);
    if (sys < SYS_COUNT) return st->sys[sys].name[0] ? &st->sys[sys] : NULL;
    for (int i = 0; i < st->count; i++)
        if (strcmp(st->items[i].name, name) == 0) return &st->items[i];
    return NULL;
}

/*******************************************************************************
 * @brief   Prueft, ob ein Eintrag nach -v und der Auswahl ausgegeben wird.
 * @param   st  Werte (mit Umfang, Auswahl und Displays)
 * @param   e   Eintrag aus [Identifiers]
 * @return  1 wenn ja, sonst 0
*******************************************************************************/
static int is_shown(const Store *st, const IdEntry *e)
{
    if (e->kind != IDE_ENTRY || st->show == SHOW_NONE) return 0;
    if (st->show == SHOW_ASSIGNED &&
        (!e->display[0] || !displays_has(st->displays, e->display))) return 0;
    return !st->sel || (e->id != ID_NONE && selection_matches(st->sel, e->id, e->display));
}

/*******************************************************************************
 * @brief   Prueft, ob ein FroniusName fuer die Ausgabe relevant ist. Dafuer
 *          genuegt einer seiner Eintraege.
 * @param   st    Werte (mit Konfiguration und Auswahl)
 * @param   name  FroniusName
 * @return  1 wenn eine Aenderung eine neue Ausgabe ausloesen soll
*******************************************************************************/
static int is_relevant(const Store *st, const char *name)
{
    const IdList *ids = &st->cfg->ids;
    for (int i = 0; i < ids->count; i++) {
        const IdEntry *e = &ids->entries[i];
        if (strcmp(e->name, name) == 0 && is_shown(st, e)) return 1;
    }
    return st->show == SHOW_ALL && !st->sel && !idlist_find_name(ids, name);    /* unbekannt */
}

/*******************************************************************************
 * @brief   Millisekunden seit einem Zeitpunkt (CLOCK_MONOTONIC).
 * @param   t  Zeitpunkt
 * @return  vergangene Millisekunden
*******************************************************************************/
static long ms_since(const struct timespec *t)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (now.tv_sec - t->tv_sec) * 1000L + (now.tv_nsec - t->tv_nsec) / 1000000L;
}

/*******************************************************************************
 * @brief   Liefert den geltenden Wert eines Eintrags als Text.
 * @param   it  Wert
 * @param   cv  Umrechnung des Eintrags, NULL = keine
 * @return  umgerechneter Wert oder Rohwert, NULL wenn die Umrechnung nicht moeglich war
*******************************************************************************/
static const char *value_text(const Item *it, const Converted *cv)
{
    if (!cv || cv->state == CONV_NONE) return it->raw;
    return cv->state == CONV_OK ? cv->text : NULL;
}

/*******************************************************************************
 * @brief   Prueft, ob der FormatStr eines Eintrags ein Zeitformat ist.
 * @param   e  Eintrag aus [Identifiers]
 * @return  1 wenn ja, sonst 0
*******************************************************************************/
static int has_time_format(const IdEntry *e)
{
    return e->format[0] && sysname_find(e->name) == SYS_UNIXTIME;
}

/*******************************************************************************
 * @brief   Liefert den FormatStr, der auf den geltenden Wert noch anzuwenden
 *          ist. Ein Zeitformat steckt schon im Wert.
 * @param   e  Eintrag aus [Identifiers]
 * @return  FormatStr, "" = keiner
*******************************************************************************/
static const char *value_format(const IdEntry *e)
{
    return has_time_format(e) ? "" : e->format;
}

/*******************************************************************************
 * @brief   Rechnet einen neuen Rohwert fuer alle Eintraege mit Umrechnung oder
 *          Zeitformat um. Ein Fehler wird gemeldet, wenn der vorige Wert noch
 *          in Ordnung war.
 * @param   st  Werte (mit Konfiguration)
 * @param   it  Wert
*******************************************************************************/
static void convert_item(Store *st, const Item *it)
{
    const IdList *ids = &st->cfg->ids;
    for (int i = 0; i < ids->count; i++) {
        const IdEntry *e = &ids->entries[i];
        Converted *cv = &st->conv[i];
        if (e->kind != IDE_ENTRY || (!e->conv[0] && !has_time_format(e)) ||
            strcmp(e->name, it->name) != 0) continue;

        int32_t v;
        const char *err = "";
        if (convert_apply(e->conv, it->raw, &v, &err) == 0) {
            if (has_time_format(e)) sysname_time_format(e->format, v, cv->text, sizeof cv->text);
            else                    snprintf(cv->text, sizeof cv->text, "%ld", (long)v);
            cv->state = CONV_OK;
            continue;
        }
        if (cv->state != CONV_FAILED)
            fprintf(stderr, "%s (%s): Umrechnung von '%s' nicht moeglich: %s\n",
                    it->name, e->display, it->raw, err);
        cv->state = CONV_FAILED;
    }
}

/*******************************************************************************
 * @brief   Aktuelle Zeit in Millisekunden (CLOCK_MONOTONIC).
 * @return  Zeit in ms
*******************************************************************************/
static long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000LL + t.tv_nsec / 1000000LL;
}

/*******************************************************************************
 * @brief   Setzt die Werte der Systemnamen. Aendert sich dadurch der Wert eines
 *          Datenpunkts, wird sein Display vorgemerkt.
 * @param   st  Werte (mit Konfiguration und Ueberwachung)
 * @param   d   Displays
*******************************************************************************/
static void update_system(Store *st, Displays *d)
{
    static Converted old[ID_MAX_ENTRIES];
    const IdList *ids = &st->cfg->ids;

    for (int s = 0; s < SYS_COUNT; s++) {
        if (!idlist_find_name(ids, sysname_text((SysName)s))) continue;     /* nicht benutzt */
        Item *it = &st->sys[s];
        char raw[sizeof it->raw];
        snprintf(raw, sizeof raw, "%lld", s == SYS_UNIXTIME ? (long long)time(NULL)
                                                            : (long long)watch_idle(&st->watch, now_ms()));
        if (strcmp(raw, it->raw) == 0) continue;

        displays_lock(d);
        memcpy(old, st->conv, sizeof old);
        snprintf(it->name, sizeof it->name, "%s", sysname_text((SysName)s));
        snprintf(it->raw, sizeof it->raw, "%s", raw);
        convert_item(st, it);
        for (int i = 0; i < ids->count; i++) {
            const IdEntry *e = &ids->entries[i];
            if (e->kind != IDE_ENTRY || strcmp(e->name, it->name) != 0) continue;
            if (st->conv[i].state == CONV_NONE || strcmp(old[i].text, st->conv[i].text) != 0)
                displays_notify_name(d, e->display);
        }
        displays_unlock(d);
    }
}

/*******************************************************************************
 * @brief   MQTT-Callback: speichert den Wert unter seinem FroniusNamen.
 *          Topics ausserhalb von TopicPrefix werden ignoriert, das Topic
 *          TopicPrefix/status wird als Status von frpoll gemerkt.
 * @param   user     Store
 * @param   topic    Topic, z.B. "fronius/meter/PowerReal_P_Sum"
 * @param   payload  Rohwert
 * @param   retained 1 = vorgehaltener Wert, zaehlt nicht als Aktualisierung
*******************************************************************************/
static void on_message(void *user, const char *topic, const char *payload, int retained)
{
    Store *st = user;
    size_t pl = strlen(st->prefix);
    if (strncmp(topic, st->prefix, pl) != 0 || topic[pl] != '/') return;
    const char *name = topic + pl + 1;
    if (!*name || strchr(name, '/') || *name == '$') return;     /* $: Systemnamen */
    st->received++;
    clock_gettime(CLOCK_MONOTONIC, &st->last_msg);

    if (strcmp(name, "status") == 0) {
        if (st->status[0] && strcmp(st->status, payload) != 0)
            fprintf(stderr, "frpoll ist jetzt %s\n", payload);
        snprintf(st->status, sizeof st->status, "%s", payload);
        return;
    }
    if (!retained) watch_value(&st->watch, now_ms());
    Item *it = (Item *)store_find(st, name);
    if (it ? strcmp(it->raw, payload) == 0 : st->count >= MAX_VALUES)
        return;                                 /* unveraendert oder kein Platz */
    displays_lock(st->displays);
    if (!it) {
        it = &st->items[st->count++];
        snprintf(it->name, sizeof it->name, "%s", name);
    }
    snprintf(it->raw, sizeof it->raw, "%s", payload);
    convert_item(st, it);
    displays_unlock(st->displays);
    st->changed = 1;
    if (is_relevant(st, name)) st->dirty = 1;
}

/*******************************************************************************
 * @brief   Liefert FormatStr und Wert zu einem DisplayName (Callback fuer
 *          die Displays). Auskommentierte Eintraege zaehlen nicht.
 * @param   user          Store
 * @param   display_name  DisplayName
 * @param   format        Ergebnis: FormatStr
 * @param   raw           Ergebnis: Rohwert oder umgerechneter Wert
 * @return  1 wenn es einen Wert gibt, sonst 0
*******************************************************************************/
static int lookup_value(void *user, const char *display_name, const char **format,
                        const char **raw)
{
    const Store *st = user;
    const IdList *ids = &st->cfg->ids;
    if (!*display_name) return 0;
    for (int i = 0; i < ids->count; i++) {
        const IdEntry *e = &ids->entries[i];
        if (e->kind != IDE_ENTRY || strcmp(e->display, display_name) != 0) continue;
        const Item *it = store_find(st, e->name);
        const char *text = it ? value_text(it, &st->conv[i]) : NULL;
        if (!text) continue;
        *format = value_format(e);
        *raw = text;
        return 1;
    }
    return 0;
}

/*******************************************************************************
 * @brief   Gibt eine Zeile (ID, FroniusName, DisplayName, Wert) aus. Weicht
 *          der Wert vom Rohwert ab, folgt der Rohwert in Klammern.
 * @param   d    Displays, bestimmen den gesendeten Wert
 * @param   e    Eintrag aus [Identifiers], NULL wenn unbekannt
 * @param   name FroniusName
 * @param   it   Wert, NULL wenn noch keiner empfangen wurde
 * @param   cv   Umrechnung des Eintrags, NULL = keine
*******************************************************************************/
static void print_line(const Displays *d, const IdEntry *e, const char *name, const Item *it,
                       const Converted *cv)
{
    const char *text = it ? value_text(it, cv) : NULL;
    char id[12] = "-";
    char value[160];
    const char *format = e ? value_format(e) : "";
    if (e && e->id != ID_NONE) snprintf(id, sizeof id, "%d", e->id);
    if (!it)        snprintf(value, sizeof value, "(kein Wert)");
    else if (!text) snprintf(value, sizeof value, "(Umrechnung nicht moeglich)");
    else if (!e || !e->display[0] ||
             !displays_sent_text(d, e->display, format, text, value, sizeof value))
        valfmt_format(format, text, value, sizeof value);
    printf("%4s  %-36s  %-20s  %s", id, name, e ? e->display : "", value);
    if (text && strcmp(value, it->raw) != 0) printf(" (%s)", it->raw);
    printf("\n");
}

/*******************************************************************************
 * @brief   Gibt die Werte in der Reihenfolge von [Identifiers] aus,
 *          mit -v2 ohne Auswahl danach auch die unbekannten FroniusNamen.
 *          Mit -v0 geschieht nichts.
 * @param   cfg  Konfiguration
 * @param   st   empfangene Werte
 * @param   sel  Auswahl; NULL gibt alle Werte aus
 * @param   connected  1 wenn die Verbindung zum Broker steht
*******************************************************************************/
static void print_values(const MqdConfig *cfg, const Store *st, const Selection *sel,
                         int connected)
{
    if (st->show == SHOW_NONE) return;

    int lines = 0;
    char ts[32];
    time_t now = time(NULL);
    strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", localtime(&now));

    if (connected)
        printf("=== %s  (%s:%d, frpoll %s) ===\n", ts, cfg->mqtt_host, cfg->mqtt_port,
               st->status[0] ? st->status : "unbekannt");
    else
        printf("=== %s  (%s:%d nicht verbunden, letzte Werte) ===\n", ts,
               cfg->mqtt_host, cfg->mqtt_port);
    printf("%-4s  %-36s  %-20s  %s\n", "ID", "MQTT-Topic", "DisplayName", "Sendewert (Rohwert)");

    for (int i = 0; i < cfg->ids.count; i++) {
        const IdEntry *e = &cfg->ids.entries[i];
        if (!is_shown(st, e)) continue;
        const Item *it = store_find(st, e->name);
        if (!it && !sel && st->show == SHOW_ALL) continue;
        print_line(st->displays, e, e->name, it, &st->conv[i]);
        lines++;
    }
    if (st->show == SHOW_ASSIGNED && !lines) printf("(keinem Datenpunkt ist ein Wert zugeordnet)\n");
    if (!sel && st->show == SHOW_ALL)
        for (int i = 0; i < st->count; i++)
            if (!idlist_find_name(&cfg->ids, st->items[i].name))
                print_line(st->displays, NULL, st->items[i].name, &st->items[i], NULL);

    printf("\n");
    fflush(stdout);
}

/*******************************************************************************
 * @brief   Meldet auf stderr alle empfangenen FroniusNamen, die in
 *          [Identifiers] fehlen.
 * @param   cfg       Konfiguration
 * @param   st        empfangene Werte
 * @param   cfg_file  Name der cfg-Datei fuer die Meldung
 * @return  Anzahl der unbekannten Namen
*******************************************************************************/
static int report_unknown_names(const MqdConfig *cfg, const Store *st, const char *cfg_file)
{
    int unknown = 0;
    for (int i = 0; i < st->count; i++) {
        if (idlist_find_name(&cfg->ids, st->items[i].name)) continue;
        if (unknown++ == 0)
            fprintf(stderr, "Neue/unbekannte FroniusNamen (nicht in %s):\n", cfg_file);
        fprintf(stderr, "  %s\n", st->items[i].name);
    }
    if (unknown)
        fprintf(stderr, "%d unbekannte(r) FroniusName(n), aufnehmen mit: frpoll -w %s\n\n",
                unknown, cfg_file);
    return unknown;
}

/*******************************************************************************
 * @brief   Prueft, ob ein DisplayName in [Identifiers] vorkommt.
 * @param   ids   Eintraege
 * @param   name  DisplayName
 * @return  Eintrag oder NULL
*******************************************************************************/
static const IdEntry *find_display(const IdList *ids, const char *name)
{
    for (int i = 0; i < ids->count; i++)
        if (ids->entries[i].kind != IDE_COMMENT && strcmp(ids->entries[i].display, name) == 0)
            return &ids->entries[i];
    return NULL;
}

/*******************************************************************************
 * @brief   Meldet auf stderr gewuenschte IDs und DisplayNames, die in
 *          [Identifiers] fehlen oder auskommentiert sind.
 * @param   cfg  Konfiguration
 * @param   sel  Auswahl
*******************************************************************************/
static void report_unknown_selection(const MqdConfig *cfg, const Selection *sel)
{
    for (int i = 0; i < sel->id_count; i++) {
        const IdEntry *e = idlist_find_id(&cfg->ids, sel->ids[i]);
        if (!e)
            fprintf(stderr, "Gewuenschte ID %d steht nicht in [Identifiers]\n", sel->ids[i]);
        else if (e->kind == IDE_DISABLED)
            fprintf(stderr, "Gewuenschte ID %d (%s) ist auskommentiert\n", sel->ids[i], e->name);
    }
    for (int i = 0; i < sel->name_count; i++) {
        const IdEntry *e = find_display(&cfg->ids, sel->names[i]);
        if (!e)
            fprintf(stderr, "Gewuenschter DisplayName '%s' steht nicht in [Identifiers]\n",
                    sel->names[i]);
        else if (e->kind == IDE_DISABLED)
            fprintf(stderr, "Gewuenschter DisplayName '%s' ist auskommentiert\n", sel->names[i]);
    }
}

/*******************************************************************************
 * @brief   Meldet, dass keine neuen Werte mehr kommen, sobald es faellig ist.
 * @param   st         Werte (mit Ueberwachung)
 * @param   connected  1 wenn die Verbindung zum Broker steht
 * @param   klog       Kernel-Log, -1 = keines
*******************************************************************************/
static void check_stall(Store *st, int connected, int klog)
{
    long s = watch_due(&st->watch, now_ms());
    if (!s) return;
    char text[160];
    snprintf(text, sizeof text, "seit %ld min keine neuen Werte per MQTT (Broker %s, frpoll %s)",
             s / 60, connected ? "verbunden" : "nicht verbunden",
             st->status[0] ? st->status : "unbekannt");
    watch_report(klog, text);
}

/*******************************************************************************
 * @brief   Programmeinstieg.
 * @param   argc  Anzahl Argumente
 * @param   argv  Argumente, siehe cmdline_usage()
 * @return  0 bei normalem Ende, 1 bei Fehler, EXIT_CONFIG bei falschem
 *          Aufruf oder fehlerhafter cfg-Datei
*******************************************************************************/
int main(int argc, char **argv)
{
    static Options   opt;
    static MqdConfig cfg;
    static Store     st;
    static Selection wanted;
    static Displays  displays;

    if (cmdline_parse(argc, argv, &opt) != 0) {
        cmdline_usage(argv[0]);
        return EXIT_CONFIG;
    }
    if (opt.show_help) {
        cmdline_usage(argv[0]);
        return 0;
    }

    long pid;
    int busy = instance_lock(&pid);
    if (busy < 0) {
        fprintf(stderr, "Sperre gegen doppelten Start: %s\n", strerror(errno));
        return 1;
    }
    if (busy) {
        fprintf(stderr, "mqdisplay laeuft schon");
        if (pid) fprintf(stderr, " (PID %ld), beenden mit: kill %ld", pid, pid);
        fprintf(stderr, "\n");
        return 1;
    }

    mqd_cfg_defaults(&cfg);
    if (mqd_cfg_load(opt.config_file, &cfg, opt.config_given) != 0) return EXIT_CONFIG;

    /* Vereinigungsmenge aus cfg ([Settings]) und Kommandozeile (-n, -m) */
    selection_init(&wanted);
    selection_merge(&wanted, &cfg.wanted);
    selection_merge(&wanted, &opt.wanted);
    const Selection *sel = selection_is_empty(&wanted) ? NULL : &wanted;
    if (sel) report_unknown_selection(&cfg, sel);

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    char sub[MQD_MAX_TOPIC + 4];
    snprintf(sub, sizeof sub, "%s/#", cfg.topic_prefix);
    st.prefix = cfg.topic_prefix;
    st.cfg = &cfg;
    st.sel = sel;
    st.show = opt.show;
    st.displays = &displays;

    int klog = -1, notify = -1;
    if (!opt.once) {
        klog = watch_open_klog();
        if (klog < 0)
            fprintf(stderr, "Kernel-Log /dev/kmsg: %s, Meldungen nur auf stderr\n", strerror(errno));
    }
    watch_value(&st.watch, now_ms());       /* die Zeit laeuft ab dem Start */

    displays_init(&displays, cfg.displays, cfg.display_count, lookup_value, &st);
    int i2c = 0;
    for (int i = 0; i < cfg.display_count; i++) i2c |= !cfg.displays[i].serial[0];
    if (i2c && pico_open(&displays.bus, cfg.i2c_bus) != 0) {
        fprintf(stderr, "/dev/i2c-%d: %s\n", cfg.i2c_bus, strerror(errno));
        return 1;
    }

    if (cfg.display_count > 0 && !opt.once && (notify = pico_notify_open()) < 0)
        fprintf(stderr, "Nachrichten von i2csetup: %s\n", strerror(errno));

    MqttClient *mq = mqtt_open(cfg.mqtt_host, cfg.mqtt_port, cfg.client_id, cfg.keepalive, NULL);
    if (!mq) return 1;
    mqtt_set_message_cb(mq, on_message, &st);
    mqtt_subscribe(mq, sub);

    /* Auf den Broker und die vorgehaltenen Werte warten. */
    for (int w = 0; w < MQD_CONNECT_WAIT && running && !mqtt_is_connected(mq); w += 100)
        mqtt_service(mq, 100);
    if (mqtt_is_connected(mq)) {
        mqtt_service(mq, MQD_RETAINED_WAIT);
        if (st.count == 0)
            fprintf(stderr, "Keine Werte unter %s (laeuft frpoll?)\n", sub);
        report_unknown_names(&cfg, &st, opt.config_file);
    } else {
        fprintf(stderr, "MQTT: Broker nicht erreichbar, versuche es weiter\n");
    }

    /* zuerst die Displays: danach sind die Datenpunkte und ihr Typ bekannt */
    update_system(&st, &displays);
    if (displays_start(&displays) != 0) { mqtt_close(mq); return 1; }
    for (int w = opt.once ? MQD_ONCE_WAIT : MQD_FIRST_WAIT; w > 0 && running; w -= 100)
        if (displays_wait_first(&displays, 100)) break;
    if (running) print_values(&cfg, &st, sel, mqtt_is_connected(mq));
    st.dirty = st.changed = 0;

    /* Ereignisgesteuert: nach jeder Aenderung eines relevanten Werts neu
       ausgeben, sobald der Schwung Nachrichten vorbei ist. */
    int was_connected = mqtt_is_connected(mq);
    while (!opt.once && running) {
        mqtt_service(mq, 100);
        int connected = mqtt_is_connected(mq);
        if (connected != was_connected) {
            was_connected = connected;
            if (!connected) print_values(&cfg, &st, sel, 0);
        }
        if (st.dirty && ms_since(&st.last_msg) >= MQD_QUIET_MS) {
            st.dirty = 0;
            print_values(&cfg, &st, sel, connected);
        }
        if (st.changed && ms_since(&st.last_msg) >= MQD_QUIET_MS) {
            st.changed = 0;
            displays_notify(&displays);
        }
        for (PicoNotify msg; pico_notify_receive(notify, &msg); ) {
            if (msg.id[0])                   displays_reload_usb(&displays, msg.id);
            else if (msg.bus == cfg.i2c_bus) displays_reload(&displays, msg.addr);
        }
        update_system(&st, &displays);
        check_stall(&st, connected, klog);
    }

    mqtt_close(mq);
    displays_stop(&displays);
    return 0;
}
