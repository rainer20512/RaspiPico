/*******************************************************************************
 * @file    display.c
 * @brief   Schickt Werte als Datenpunkte an die Pico-Displays.
*******************************************************************************/
#include "display.h"
#include "convert.h"
#include "valfmt.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define DISP_IDLE_MS      2000  /**< so lange auf einen beschaeftigten Pico warten */
#define DISP_BACKOFF_MIN  5     /**< erste Pause nach einem Fehler in s            */
#define DISP_BACKOFF_MAX  60    /**< laengste Pause nach einem Fehler in s         */
#define DISP_LAYOUT_WAIT  5     /**< Abstand der Nachfragen ohne Layout in s       */
#define DISP_TICK_MS      100   /**< so oft sehen die Threads nach                 */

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
 * @brief   Sperrt die Werte und die Displays gegen andere Threads.
 * @see     display.h
*******************************************************************************/
void displays_lock(const Displays *d)
{
    pthread_mutex_lock((pthread_mutex_t *)&d->mutex);
}

/*******************************************************************************
 * @brief   Hebt displays_lock() auf.
 * @see     display.h
*******************************************************************************/
void displays_unlock(const Displays *d)
{
    pthread_mutex_unlock((pthread_mutex_t *)&d->mutex);
}

/*******************************************************************************
 * @brief   Beschreibt fuer Meldungen, wo ein Display angeschlossen ist.
 * @param   cfg  Display
 * @param   out  Puffer
 * @param   size Groesse
 * @return  out
*******************************************************************************/
static const char *place(const DisplayCfg *cfg, char *out, size_t size)
{
    if (cfg->serial[0]) snprintf(out, size, "USB %s", cfg->serial);
    else                snprintf(out, size, "0x%02x", cfg->address);
    return out;
}

/*******************************************************************************
 * @brief   Gibt eine Meldung des Pico auf stderr aus.
 * @param   user  Display
 * @param   text  Meldung
*******************************************************************************/
static void on_pico_text(void *user, const char *text)
{
    const Display *dp = user;
    size_t n = strlen(text);
    while (n > 0 && (text[n - 1] == '\n' || text[n - 1] == '\r')) n--;
    if (n) fprintf(stderr, "Display %s meldet: %.*s\n", dp->cfg->name, (int)n, text);
}

/*******************************************************************************
 * @brief   Setzt den Zustand und meldet einen Wechsel einmal auf stderr.
 * @param   dp     Display
 * @param   state  neuer Zustand
 * @param   text   Meldung beim Wechsel
*******************************************************************************/
static void set_state(Display *dp, DisplayState state, const char *text)
{
    char where[32];
    if (dp->state == state) return;
    dp->state = state;
    fprintf(stderr, "Display %s (%s): %s\n", dp->cfg->name, place(dp->cfg, where, sizeof where), text);
}

/*******************************************************************************
 * @brief   Verschiebt den naechsten Versuch, die Pause waechst bis
 *          DISP_BACKOFF_MAX.
 * @param   dp  Display
*******************************************************************************/
static void back_off(Display *dp)
{
    dp->next_try = now_ms() + dp->backoff * 1000LL;
    dp->backoff = dp->backoff * 2 > DISP_BACKOFF_MAX ? DISP_BACKOFF_MAX : dp->backoff * 2;
}

/*******************************************************************************
 * @brief   Behandelt einen Uebertragungsfehler.
 * @param   dp  Display
 * @param   rc  PICO_ERR_...
*******************************************************************************/
static void handle_error(Display *dp, int rc)
{
    set_state(dp, DISP_OFFLINE,
              rc == PICO_ERR_BUSY  ? "wird nicht fertig, versuche es weiter" :
              rc == PICO_ERR_PROTO ? "unverstaendliche Antwort, versuche es weiter" :
                                     "antwortet nicht, versuche es weiter");
    dp->count = 0;                      /* Liste und Werte spaeter neu */
    back_off(dp);
}

/*******************************************************************************
 * @brief   Liefert den Wertebereich eines Zahlentyps. Farben zaehlen dazu,
 *          sie werden wie die anderen als int32 gesendet.
 * @param   type  Datentyp
 * @param   min   Ergebnis: kleinster Wert
 * @param   max   Ergebnis: groesster Wert
 * @return  1 wenn type eine Zahl ist, sonst 0
*******************************************************************************/
static int number_range(int type, int32_t *min, int32_t *max)
{
    switch (type) {
    case PICO_T_UINT8:  *min = 0;              *max = UINT8_MAX;  return 1;
    case PICO_T_UINT16: *min = 0;              *max = UINT16_MAX; return 1;
    case PICO_T_RGB888: *min = 0;              *max = 0xFFFFFF;   return 1;   /* 0xRRGGBB */
    case PICO_T_UINT32: *min = 0;              *max = INT32_MAX;  return 1;
    case PICO_T_INT8:   *min = INT8_MIN;       *max = INT8_MAX;   return 1;
    case PICO_T_INT16:  *min = INT16_MIN;      *max = INT16_MAX;  return 1;
    case PICO_T_INT32:  *min = INT32_MIN;      *max = INT32_MAX;  return 1;
    default:            return 0;
    }
}

/*******************************************************************************
 * @brief   Liefert die Zahl fuer einen Datenpunkt.
 * @see     display.h
*******************************************************************************/
const char *display_number(int type, const char *format, const char *raw, int32_t *out)
{
    const char *err = NULL;
    int32_t min, max, v;
    if (!number_range(type, &min, &max)) return "Datentyp wird nicht unterstuetzt";
    if (*format)
        return "FormatStr geht nur bei Text-Datenpunkten, bei Zahlen und Farben scalefactor/outval benutzen";
    if (convert_apply("", raw, &v, &err) != 0) return err;
    if (v < min || v > max) return "Wert passt nicht in den Datentyp des Datenpunkts";
    *out = v;
    return NULL;
}

/*******************************************************************************
 * @brief   Meldet die neu gelesenen Datenpunkte und solche, zu denen es
 *          keinen passenden DisplayName gibt.
 * @param   d   Displays
 * @param   dp  Display
*******************************************************************************/
static void report_datapoints(const Displays *d, const Display *dp)
{
    const char *format, *raw;
    char where[32];
    flockfile(stderr);                  /* Zeilen nicht mit anderen Threads mischen */
    fprintf(stderr, "Display %s (%s): %d Datenpunkt(e):", dp->cfg->name,
            place(dp->cfg, where, sizeof where), dp->count);
    for (int i = 0; i < dp->count; i++) fprintf(stderr, " %s", dp->dps[i].name);
    fprintf(stderr, "\n");
    for (int i = 0; i < dp->count; i++) {
        const PicoDp *p = &dp->dps[i];
        if (!d->lookup(d->user, p->name, &format, &raw))
            fprintf(stderr, "  %s: kein Wert mit diesem DisplayName\n", p->name);
    }
    funlockfile(stderr);
}

/*******************************************************************************
 * @brief   Bildet den Wert, der an einen Datenpunkt gesendet wird.
 * @param   type       Datentyp PICO_T_...
 * @param   format     FormatStr
 * @param   raw        Wert als Text
 * @param   out        Ergebnis
 * @return  NULL bei Erfolg, sonst der Grund als Text
*******************************************************************************/
static const char *make_value(int type, const char *format, const char *raw, SentValue *out)
{
    memset(out, 0, sizeof *out);
    out->valid = 1;
    if (type == PICO_T_STRING) {
        char text[160];
        valfmt_format(format, raw, text, sizeof text);
        size_t n = strlen(text);
        if (n > PICO_TEXT_MAX) {
            n = PICO_TEXT_MAX;                  /* UTF-8-Zeichen nicht zerteilen */
            while (n > 0 && ((unsigned char)text[n] & 0xC0) == 0x80) n--;
        }
        memcpy(out->text, text, n);
        return NULL;
    }
    return display_number(type, format, raw, &out->number);
}

/*******************************************************************************
 * @brief   Liest die Datenpunkte neu. Hat sich die Liste geaendert, gelten
 *          alle Werte als noch nicht gesendet.
 * @param   d    Displays
 * @param   dp   Display
 * @param   bus  Verbindung
 * @return  Anzahl Datenpunkte oder PICO_ERR_...
*******************************************************************************/
static int read_datapoints(Displays *d, Display *dp, PicoBus *bus)
{
    PicoDp dps[PICO_MAX_DPS];
    memset(dps, 0, sizeof dps);
    int n = pico_get_dps(bus, dp->cfg->address, dps, PICO_MAX_DPS);
    if (n < 0) return n;

    displays_lock(d);
    int same = n == dp->count;
    for (int i = 0; same && i < n; i++)
        same = dps[i].id == dp->dps[i].id && dps[i].type == dp->dps[i].type &&
               strcmp(dps[i].name, dp->dps[i].name) == 0;
    if (!same) {
        memcpy(dp->dps, dps, sizeof dps);
        memset(dp->sent, 0, sizeof dp->sent);
        memset(dp->error, 0, sizeof dp->error);
        dp->count = n;
        if (n > 0) {
            memcpy(dp->known, dps, sizeof dps);
            dp->known_count = n;
            report_datapoints(d, dp);
        }
    }
    displays_unlock(d);
    return n;
}

/*******************************************************************************
 * @brief   Sendet die geaenderten oder alle Werte. Ein Wert, der nicht zum
 *          Datenpunkt passt, wird einmal gemeldet und nicht gesendet.
 * @param   d     Displays
 * @param   dp    Display
 * @param   bus   Verbindung
 * @param   full  1 = alle Werte
 * @return  PICO_OK oder PICO_ERR_...
*******************************************************************************/
static int send_values(Displays *d, Display *dp, PicoBus *bus, int full)
{
    int addr = dp->cfg->address;
    char where[32];
    for (int i = 0; i < dp->count; i++) {
        const PicoDp *p = &dp->dps[i];
        SentValue v, *old = &dp->sent[i];
        const char *format, *raw;
        displays_lock(d);
        int have = d->lookup(d->user, p->name, &format, &raw);
        const char *err = have ? make_value(p->type, format, raw, &v) : NULL;
        if (err && err != dp->error[i])
            fprintf(stderr, "Display %s (%s): %s wird nicht gesendet: %s (Wert %s)\n",
                    dp->cfg->name, place(dp->cfg, where, sizeof where), p->name, err, raw);
        displays_unlock(d);
        if (!have) continue;
        dp->error[i] = err;
        if (err) continue;
        if (!full && old->valid && old->number == v.number && strcmp(old->text, v.text) == 0)
            continue;
        int rc = p->type == PICO_T_STRING ? pico_set_text(bus, addr, p->id, v.text)
                                          : pico_set_int(bus, addr, p->id, v.number);
        /* wartet, bis der Wert uebernommen ist, und holt Fehlermeldungen ab */
        if (rc == PICO_OK) rc = pico_wait_idle(bus, addr, DISP_IDLE_MS, on_pico_text, dp);
        if (rc != PICO_OK) return rc;
        *old = v;
    }
    return PICO_OK;
}

/*******************************************************************************
 * @brief   Spricht mit einem Display: Version und Datenpunkte lesen, Werte
 *          senden.
 * @param   d        Displays
 * @param   dp       Display
 * @param   bus      Verbindung, gesperrt
 * @param   version  Ergebnis: Version, 0 wenn sie schon geprueft ist
 * @return  Anzahl Datenpunkte oder PICO_ERR_...
*******************************************************************************/
static int talk(Displays *d, Display *dp, PicoBus *bus, int *version)
{
    int addr = dp->cfg->address, full = dp->state != DISP_READY;
    *version = 0;

    int rc = pico_wait_idle(bus, addr, DISP_IDLE_MS, on_pico_text, dp);
    if (rc == PICO_OK && full) rc = pico_get_version(bus, addr, version);
    if (rc != PICO_OK) return rc;
    int n = read_datapoints(d, dp, bus);
    if (n <= 0 || (full && !pico_version_ok(*version))) return n;
    rc = send_values(d, dp, bus, full);
    return rc == PICO_OK ? n : rc;
}

/*******************************************************************************
 * @brief   Bedient ein Display und merkt sich das Ergebnis.
 * @param   d    Displays
 * @param   dp   Display
 * @param   bus  Verbindung, gesperrt
*******************************************************************************/
static void service_display(Displays *d, Display *dp, PicoBus *bus)
{
    int version;
    displays_lock(d);
    if (dp->reload) {                   /* wie beim Programmstart */
        dp->reload = 0;
        dp->state = DISP_NEW;
        dp->count = 0;
    }
    dp->pending = 0;                    /* was jetzt noch kommt, gilt beim naechsten Mal */
    displays_unlock(d);

    int n = talk(d, dp, bus, &version);

    displays_lock(d);
    if (n < 0) { handle_error(dp, n); goto out; }

    if (dp->state != DISP_READY && !pico_version_ok(version)) {
        char text[128];
        snprintf(text, sizeof text, "Firmware %d.%d.%d passt nicht, noetig ist %d.%d",
                 PICO_VER_MAJOR(version), PICO_VER_MINOR(version), PICO_VER_BUILD(version),
                 PICO_VER_MAJOR(PICO_MIN_VERSION), PICO_VER_MINOR(PICO_MIN_VERSION));
        set_state(dp, DISP_OLD_FIRMWARE, text);
        back_off(dp);
        goto out;
    }
    if (n == 0) {
        set_state(dp, DISP_NO_LAYOUT, "keine Datenpunkte, Layout fehlt (XML-Datei laden)");
        dp->backoff = DISP_BACKOFF_MIN;
        dp->next_try = now_ms() + DISP_LAYOUT_WAIT * 1000LL;
        goto out;
    }
    set_state(dp, DISP_READY, "bereit, Werte gesendet");
    dp->backoff = DISP_BACKOFF_MIN;
    dp->last_check = now_ms();
out:
    displays_unlock(d);
    /* Nur ein beschaeftigter Pico ist noch richtig verbunden. Das Schliessen kann
       auf den Treiber warten, deshalb nicht unter displays_lock(). */
    if (n < 0 && n != PICO_ERR_BUSY && dp->cfg->serial[0]) pico_usb_drop(&dp->usb);
}

/*******************************************************************************
 * @brief   Oeffnet die USB-Verbindung eines Displays, wenn sie nicht offen ist.
 * @param   d   Displays
 * @param   dp  Display
 * @return  1 wenn sie offen ist, 0 wenn ein anderes Programm sie benutzt,
 *          -1 bei einem Fehler (gemeldet)
*******************************************************************************/
static int connect_usb(Displays *d, Display *dp)
{
    char text[64 + (PICO_ID_LEN + 1) * PICO_USB_MAX], found[sizeof text - 64];
    if (dp->usb.bus.fd >= 0) return 1;
    int rc = pico_usb_open(&dp->usb, dp->cfg->serial);
    if (rc == PICO_USB_OK) return 1;
    if (rc == PICO_USB_LOCKED) return 0;

    int err = errno;
    if (rc == PICO_USB_MISSING) {
        pico_usb_found_text(found, sizeof found);
        snprintf(text, sizeof text, "ist nicht am USB, versuche es weiter (%s)", found);
    } else {
        snprintf(text, sizeof text, "%s, versuche es weiter", strerror(err));
    }
    displays_lock(d);
    dp->reload = 0;                     /* es wird ohnehin alles neu gesendet */
    set_state(dp, rc == PICO_USB_MISSING ? DISP_MISSING : DISP_OFFLINE, text);
    dp->count = 0;
    back_off(dp);
    displays_unlock(d);
    return -1;
}

/*******************************************************************************
 * @brief   Sagt, ob ein Display angesprochen werden muss.
 * @param   d   Displays
 * @param   dp  Display
 * @return  1 wenn ja, sonst 0
*******************************************************************************/
static int is_due(Displays *d, const Display *dp)
{
    displays_lock(d);
    long long now = now_ms();
    int due = dp->reload ||
              (dp->state == DISP_READY ? dp->pending || now - dp->last_check >= DISP_CHECK_S * 1000LL
                                       : now >= dp->next_try);
    displays_unlock(d);
    return due;
}

/*******************************************************************************
 * @brief   Bedient ein Display am USB, wenn es faellig ist.
 * @param   d   Displays
 * @param   dp  Display
*******************************************************************************/
static void service_usb(Displays *d, Display *dp)
{
    if (!is_due(d, dp)) return;
    int rc = connect_usb(d, dp);
    if (rc < 0) return;
    if (rc == 0 || pico_lock(&dp->usb.bus) != 0) {      /* spaeter noch einmal */
        if (!dp->lock_reported)
            fprintf(stderr, "Display %s (USB %s): Verbindung ist belegt, warte\n",
                    dp->cfg->name, dp->cfg->serial);
        dp->lock_reported = 1;
        return;
    }
    dp->lock_reported = 0;
    service_display(d, dp, &dp->usb.bus);
    pico_unlock(&dp->usb.bus);
}

/*******************************************************************************
 * @brief   Bedient alle faelligen Displays am I2C-Bus.
 * @param   d  Displays
*******************************************************************************/
static void service_i2c(Displays *d)
{
    for (int i = 0; i < d->count; i++) {
        Display *dp = &d->items[i];
        if (dp->cfg->serial[0] || !is_due(d, dp)) continue;

        displays_lock(d);
        int stop = d->stop;
        displays_unlock(d);
        if (stop) return;

        if (pico_lock(&d->bus) != 0) {          /* spaeter noch einmal */
            if (!d->bus_reported) fprintf(stderr, "I2C-Bus ist belegt, warte\n");
            d->bus_reported = 1;
            return;
        }
        d->bus_reported = 0;
        service_display(d, dp, &d->bus);
        pico_unlock(&d->bus);
    }
}

/*******************************************************************************
 * @brief   Bereitet die Displays vor.
 * @see     display.h
*******************************************************************************/
void displays_init(Displays *d, const DisplayCfg *cfg, int count, DisplayLookup lookup,
                   void *user)
{
    memset(d, 0, sizeof *d);
    d->bus.fd = -1;
    d->lookup = lookup;
    d->user = user;
    d->count = count;
    for (int i = 0; i < count; i++) {
        d->items[i].cfg = &cfg[i];
        d->items[i].backoff = DISP_BACKOFF_MIN;
        d->items[i].usb.bus.fd = -1;
    }

    pthread_mutexattr_t ma;
    pthread_mutexattr_init(&ma);
    pthread_mutexattr_settype(&ma, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&d->mutex, &ma);
    pthread_mutexattr_destroy(&ma);
    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_cond_init(&d->wake, &ca);
    pthread_condattr_destroy(&ca);
}

/*******************************************************************************
 * @brief   Merkt vor, dass sich Werte geaendert haben.
 * @see     display.h
*******************************************************************************/
void displays_notify(Displays *d)
{
    displays_lock(d);
    for (int i = 0; i < d->count; i++) d->items[i].pending = 1;
    pthread_cond_broadcast(&d->wake);
    displays_unlock(d);
}

/*******************************************************************************
 * @brief   Merkt vor, dass sich ein Wert geaendert hat.
 * @see     display.h
*******************************************************************************/
void displays_notify_name(Displays *d, const char *name)
{
    displays_lock(d);
    for (int i = 0; i < d->count; i++)
        for (int k = 0; k < d->items[i].count; k++)
            if (strcmp(d->items[i].dps[k].name, name) == 0) d->items[i].pending = 1;
    pthread_cond_broadcast(&d->wake);
    displays_unlock(d);
}

/*******************************************************************************
 * @brief   Merkt vor, dass das Layout eines Displays neu geladen wurde. Erst
 *          der Thread des Displays wertet das aus, er kann gerade senden.
 * @param   d   Displays
 * @param   dp  Display
*******************************************************************************/
static void mark_reload(Displays *d, Display *dp)
{
    displays_lock(d);
    dp->reload = 1;
    dp->next_try = 0;
    dp->backoff = DISP_BACKOFF_MIN;
    pthread_cond_broadcast(&d->wake);
    displays_unlock(d);
}

/*******************************************************************************
 * @brief   Behandelt ein Display wie beim Programmstart.
 * @see     display.h
*******************************************************************************/
void displays_reload(Displays *d, int addr)
{
    for (int i = 0; i < d->count; i++)
        if (d->items[i].cfg->address == addr) mark_reload(d, &d->items[i]);
}

/*******************************************************************************
 * @brief   Behandelt ein ueber USB geladenes Display wie beim Programmstart.
 * @see     display.h
*******************************************************************************/
void displays_reload_usb(Displays *d, const char *id)
{
    for (int i = 0; i < d->count; i++) {
        const DisplayCfg *cfg = d->items[i].cfg;
        if (cfg->serial[0] ? strcmp(cfg->serial, id) == 0 : cfg->address == pico_id_address(id))
            mark_reload(d, &d->items[i]);
    }
}

/*******************************************************************************
 * @brief   Sendet faellige Werte.
 * @see     display.h
*******************************************************************************/
void displays_service(Displays *d)
{
    service_i2c(d);
    for (int i = 0; i < d->count; i++)
        if (d->items[i].cfg->serial[0]) service_usb(d, &d->items[i]);
}

/*******************************************************************************
 * @brief   Wartet auf d->wake. Die Sperre muss gehalten werden, einfach.
 * @param   d   Displays
 * @param   ms  laengste Wartezeit
*******************************************************************************/
static void wait_wake(Displays *d, int ms)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    t.tv_nsec += (ms % 1000) * 1000000L;
    t.tv_sec += ms / 1000 + t.tv_nsec / 1000000000L;
    t.tv_nsec %= 1000000000L;
    pthread_cond_timedwait(&d->wake, &d->mutex, &t);
}

/*******************************************************************************
 * @brief   Thread fuer eine Verbindung.
 * @param   arg  DisplayWorker
 * @return  NULL
*******************************************************************************/
static void *worker_main(void *arg)
{
    const DisplayWorker *w = arg;
    Displays *d = w->d;
    int first = 1;

    displays_lock(d);
    while (!d->stop) {
        displays_unlock(d);
        if (w->usb < 0) service_i2c(d);
        else            service_usb(d, &d->items[w->usb]);
        displays_lock(d);
        if (first) {
            first = 0;
            d->passes++;
            pthread_cond_broadcast(&d->wake);
        }
        if (!d->stop) wait_wake(d, DISP_TICK_MS);
    }
    displays_unlock(d);
    return NULL;
}

/*******************************************************************************
 * @brief   Startet einen Thread.
 * @param   d    Displays
 * @param   usb  Index des Displays, -1 = I2C-Bus
 * @return  0 bei Erfolg, -1 bei Fehler (gemeldet)
*******************************************************************************/
static int start_worker(Displays *d, int usb)
{
    DisplayWorker *w = &d->worker[d->workers];
    w->d = d;
    w->usb = usb;
    int rc = pthread_create(&w->thread, NULL, worker_main, w);
    if (rc != 0) {
        fprintf(stderr, "Thread fuer ein Display: %s\n", strerror(rc));
        return -1;
    }
    displays_lock(d);
    d->workers++;
    displays_unlock(d);
    return 0;
}

/*******************************************************************************
 * @brief   Startet die Threads.
 * @see     display.h
*******************************************************************************/
int displays_start(Displays *d)
{
    sigset_t all, old;
    int rc = 0, i2c = 0;
    d->stop = d->workers = d->passes = 0;
    sigfillset(&all);                   /* Signale bekommt der Hauptthread */
    pthread_sigmask(SIG_SETMASK, &all, &old);
    for (int i = 0; i < d->count; i++) i2c |= !d->items[i].cfg->serial[0];
    if (i2c) rc = start_worker(d, -1);
    for (int i = 0; rc == 0 && i < d->count; i++)
        if (d->items[i].cfg->serial[0]) rc = start_worker(d, i);
    pthread_sigmask(SIG_SETMASK, &old, NULL);
    if (rc != 0) displays_stop(d);
    return rc;
}

/*******************************************************************************
 * @brief   Wartet, bis jedes Display einmal bedient ist.
 * @see     display.h
*******************************************************************************/
int displays_wait_first(Displays *d, int ms)
{
    long long end = now_ms() + ms;
    displays_lock(d);
    while (d->passes < d->workers && now_ms() < end)
        wait_wake(d, (int)(end - now_ms()) + 1);
    int done = d->passes >= d->workers;
    displays_unlock(d);
    return done;
}

/*******************************************************************************
 * @brief   Beendet die Threads und schliesst alle Verbindungen.
 * @see     display.h
*******************************************************************************/
void displays_stop(Displays *d)
{
    displays_lock(d);
    d->stop = 1;
    pthread_cond_broadcast(&d->wake);
    displays_unlock(d);
    for (int i = 0; i < d->workers; i++) pthread_join(d->worker[i].thread, NULL);
    d->workers = 0;
    d->stop = 0;
    for (int i = 0; i < d->count; i++)
        if (d->items[i].usb.bus.fd >= 0) pico_close(&d->items[i].usb.bus);
    pico_close(&d->bus);
}

/*******************************************************************************
 * @brief   Sagt, ob ein DisplayName auf den Displays vorkommt.
 * @see     display.h
*******************************************************************************/
int displays_has(const Displays *d, const char *name)
{
    int found = 0;
    displays_lock(d);
    for (int i = 0; !found && i < d->count; i++)
        for (int k = 0; !found && k < d->items[i].known_count; k++)
            found = strcmp(d->items[i].known[k].name, name) == 0;
    displays_unlock(d);
    return found;
}

/*******************************************************************************
 * @brief   Liefert den Wert so, wie ihn die Datenpunkte bekommen, als Text.
 * @see     display.h
*******************************************************************************/
int displays_sent_text(const Displays *d, const char *name, const char *format, const char *raw,
                       char *out, size_t size)
{
    size_t len = 0;
    int types = 0;                              /* schon ausgegebene Arten */
    out[0] = '\0';
    displays_lock(d);
    for (int i = 0; i < d->count; i++)
        for (int k = 0; k < d->items[i].known_count; k++) {
            const PicoDp *p = &d->items[i].known[k];
            SentValue v;
            if (strcmp(p->name, name) != 0 || (types & 1 << p->type)) continue;
            types |= 1 << p->type;
            char text[32];
            if (make_value(p->type, format, raw, &v))
                snprintf(text, sizeof text, "(wird nicht gesendet)");
            else if (p->type == PICO_T_STRING) snprintf(text, sizeof text, "%s", v.text);
            else if (p->type == PICO_T_RGB888) snprintf(text, sizeof text, "0x%06x", (unsigned)v.number);
            else                               snprintf(text, sizeof text, "%ld", (long)v.number);
            if (len < size)
                len += (size_t)snprintf(out + len, size - len, "%s%s", len ? " / " : "", text);
        }
    displays_unlock(d);
    return types != 0;
}
