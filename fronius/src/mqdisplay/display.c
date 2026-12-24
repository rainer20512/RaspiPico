/*******************************************************************************
 * @file    display.c
 * @brief   Schickt Werte als Datenpunkte an die Pico-Displays.
*******************************************************************************/
#include "display.h"
#include "convert.h"
#include "valfmt.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#define DISP_IDLE_MS      2000  /**< so lange auf einen beschaeftigten Pico warten */
#define DISP_BACKOFF_MIN  5     /**< erste Pause nach einem Fehler in s            */
#define DISP_BACKOFF_MAX  60    /**< laengste Pause nach einem Fehler in s         */
#define DISP_LAYOUT_WAIT  5     /**< Abstand der Nachfragen ohne Layout in s       */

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
    if (dp->state == state) return;
    dp->state = state;
    fprintf(stderr, "Display %s (0x%02x): %s\n", dp->cfg->name, dp->cfg->address, text);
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
    fprintf(stderr, "Display %s (0x%02x): %d Datenpunkt(e):", dp->cfg->name,
            dp->cfg->address, dp->count);
    for (int i = 0; i < dp->count; i++) fprintf(stderr, " %s", dp->dps[i].name);
    fprintf(stderr, "\n");
    for (int i = 0; i < dp->count; i++) {
        const PicoDp *p = &dp->dps[i];
        if (!d->lookup(d->user, p->name, &format, &raw))
            fprintf(stderr, "  %s: kein Wert mit diesem DisplayName\n", p->name);
    }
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
 * @param   d   Displays
 * @param   dp  Display
 * @return  Anzahl Datenpunkte oder PICO_ERR_...
*******************************************************************************/
static int read_datapoints(Displays *d, Display *dp)
{
    PicoDp dps[PICO_MAX_DPS];
    memset(dps, 0, sizeof dps);
    int n = pico_get_dps(&d->bus, dp->cfg->address, dps, PICO_MAX_DPS);
    if (n < 0) return n;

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
    return n;
}

/*******************************************************************************
 * @brief   Sendet die geaenderten oder alle Werte. Ein Wert, der nicht zum
 *          Datenpunkt passt, wird einmal gemeldet und nicht gesendet.
 * @param   d     Displays
 * @param   dp    Display
 * @param   full  1 = alle Werte
 * @return  PICO_OK oder PICO_ERR_...
*******************************************************************************/
static int send_values(Displays *d, Display *dp, int full)
{
    int addr = dp->cfg->address;
    for (int i = 0; i < dp->count; i++) {
        const PicoDp *p = &dp->dps[i];
        SentValue v, *old = &dp->sent[i];
        const char *format, *raw;
        if (!d->lookup(d->user, p->name, &format, &raw)) continue;
        const char *err = make_value(p->type, format, raw, &v);
        if (err && err != dp->error[i])
            fprintf(stderr, "Display %s (0x%02x): %s wird nicht gesendet: %s (Wert %s)\n",
                    dp->cfg->name, addr, p->name, err, raw);
        dp->error[i] = err;
        if (err) continue;
        if (!full && old->valid && old->number == v.number && strcmp(old->text, v.text) == 0)
            continue;
        int rc = p->type == PICO_T_STRING ? pico_set_text(&d->bus, addr, p->id, v.text)
                                          : pico_set_int(&d->bus, addr, p->id, v.number);
        /* wartet, bis der Wert uebernommen ist, und holt Fehlermeldungen ab */
        if (rc == PICO_OK) rc = pico_wait_idle(&d->bus, addr, DISP_IDLE_MS, on_pico_text, dp);
        if (rc != PICO_OK) return rc;
        *old = v;
    }
    return PICO_OK;
}

/*******************************************************************************
 * @brief   Bedient ein Display. Der Bus ist gesperrt.
 * @param   d   Displays
 * @param   dp  Display
*******************************************************************************/
static void service_display(Displays *d, Display *dp)
{
    int addr = dp->cfg->address;
    int full = dp->state != DISP_READY;

    int rc = pico_wait_idle(&d->bus, addr, DISP_IDLE_MS, on_pico_text, dp);
    if (rc != PICO_OK) { handle_error(dp, rc); return; }

    int version = 0;
    if (dp->state != DISP_READY) {
        rc = pico_get_version(&d->bus, addr, &version);
        if (rc != PICO_OK) { handle_error(dp, rc); return; }
    }
    int n = read_datapoints(d, dp);
    if (n < 0) { handle_error(dp, n); return; }

    if (dp->state != DISP_READY && !pico_version_ok(version)) {
        char text[128];
        snprintf(text, sizeof text, "Firmware %d.%d.%d passt nicht, noetig ist %d.%d",
                 PICO_VER_MAJOR(version), PICO_VER_MINOR(version), PICO_VER_BUILD(version),
                 PICO_VER_MAJOR(PICO_MIN_VERSION), PICO_VER_MINOR(PICO_MIN_VERSION));
        set_state(dp, DISP_OLD_FIRMWARE, text);
        back_off(dp);
        return;
    }
    if (n == 0) {
        set_state(dp, DISP_NO_LAYOUT, "keine Datenpunkte, Layout fehlt (XML-Datei laden)");
        dp->backoff = DISP_BACKOFF_MIN;
        dp->next_try = now_ms() + DISP_LAYOUT_WAIT * 1000LL;
        return;
    }
    rc = send_values(d, dp, full);
    if (rc != PICO_OK) { handle_error(dp, rc); return; }

    set_state(dp, DISP_READY, "bereit, Werte gesendet");
    dp->backoff = DISP_BACKOFF_MIN;
    dp->pending = 0;
    dp->last_check = now_ms();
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
    }
}

/*******************************************************************************
 * @brief   Merkt vor, dass sich Werte geaendert haben.
 * @see     display.h
*******************************************************************************/
void displays_notify(Displays *d)
{
    for (int i = 0; i < d->count; i++) d->items[i].pending = 1;
}

/*******************************************************************************
 * @brief   Merkt vor, dass sich ein Wert geaendert hat.
 * @see     display.h
*******************************************************************************/
void displays_notify_name(Displays *d, const char *name)
{
    for (int i = 0; i < d->count; i++)
        for (int k = 0; k < d->items[i].count; k++)
            if (strcmp(d->items[i].dps[k].name, name) == 0) d->items[i].pending = 1;
}

/*******************************************************************************
 * @brief   Behandelt ein Display wie beim Programmstart.
 * @see     display.h
*******************************************************************************/
void displays_reload(Displays *d, int addr)
{
    for (int i = 0; i < d->count; i++) {
        Display *dp = &d->items[i];
        if (dp->cfg->address != addr) continue;
        dp->state = DISP_NEW;
        dp->count = 0;                  /* Liste und Werte neu */
        dp->next_try = 0;
        dp->backoff = DISP_BACKOFF_MIN;
    }
}

/*******************************************************************************
 * @brief   Sendet faellige Werte.
 * @see     display.h
*******************************************************************************/
void displays_service(Displays *d)
{
    for (int i = 0; i < d->count; i++) {
        Display *dp = &d->items[i];
        long long now = now_ms();
        int due = dp->state == DISP_READY
                      ? dp->pending || now - dp->last_check >= DISP_CHECK_S * 1000LL
                      : now >= dp->next_try;
        if (!due) continue;

        if (pico_lock(&d->bus) != 0) {          /* spaeter noch einmal */
            if (!d->bus_reported) fprintf(stderr, "I2C-Bus ist belegt, warte\n");
            d->bus_reported = 1;
            return;
        }
        d->bus_reported = 0;
        service_display(d, dp);
        pico_unlock(&d->bus);
    }
}

/*******************************************************************************
 * @brief   Sagt, ob ein DisplayName auf den Displays vorkommt.
 * @see     display.h
*******************************************************************************/
int displays_has(const Displays *d, const char *name)
{
    for (int i = 0; i < d->count; i++)
        for (int k = 0; k < d->items[i].known_count; k++)
            if (strcmp(d->items[i].known[k].name, name) == 0) return 1;
    return 0;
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
    return types != 0;
}
