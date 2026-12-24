/*******************************************************************************
 * @file    sim_pico.h
 * @brief   Nachgebauter Pico an einem Pseudoterminal, fuer test_usb.c und
 *          test_flash.c. Als erste Datei einbinden.
 *
 * Er beantwortet die Rahmen wie DualCore/XML/link_usb.c und erscheint im Ordner
 * dir/by-id unter dem Namen, den udev einem echten gibt (PICO_USB_DIR).
*******************************************************************************/
#ifndef SIM_PICO_H
#define SIM_PICO_H

#define _GNU_SOURCE                     /* posix_openpt, ptsname_r */
#include "pico_usb.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

static int failed;              /**< Anzahl Fehler */
static char dir[200];           /**< Arbeitsordner */

/** Prueft eine Bedingung und meldet einen Fehler. */
#define CHECK(c) do { if (!(c)) { failed++; printf("FEHLER Zeile %d: %s\n", __LINE__, #c); } } while (0)

/** Was der nachgebaute Pico beim naechsten passenden Kommando falsch macht. */
typedef enum {
    FINE,
    VANISH,                     /**< verschwindet, ohne zu antworten       */
    BAD_CRC,                    /**< eine Antwort mit falscher CRC         */
    NOISE,                      /**< Muell vor der Antwort                 */
    SILENT                      /**< antwortet nicht mehr, liest aber      */
} Fault;

/** Ein nachgebauter Pico. Gemeinsames nur unter mutex. */
typedef struct {
    char     id[PICO_ID_LEN];   /**< ID                                    */
    pthread_mutex_t mutex;      /**< schuetzt alles Folgende               */
    int      count;             /**< Anzahl Datenpunkte                    */
    PicoDp   dps[8];            /**< Datenpunkte                           */
    char     value[8][20];      /**< gesetzte Werte als Text               */
    int      busy;              /**< so viele Statusabfragen BUSY          */
    int      seen[256];         /**< Anzahl je Kommando                    */
    char     text[64];          /**< wartende Meldung                      */
    char     xml[4096];         /**< empfangener XML-Text                  */
    size_t   xml_len;           /**< Laenge                                */
    int      late;              /**< so oft ist Core1 noch nicht bereit    */
    int      violations;        /**< Kommandos, waehrend BUSY war          */
    int      closed_busy;       /**< Port geschlossen, waehrend BUSY war   */
    Fault    fault;             /**< Fehler ...                            */
    int      fault_cmd;         /**< ... bei diesem Kommando               */
    int      quit;              /**< 1 = Thread soll enden                 */
    int      fd;                /**< Pseudoterminal, -1 = nicht da         */
    pthread_t thread;           /**< Thread                                */
    uint8_t  out[2 + PICO_FRAME_MAX_DATA];  /**< Antwort ueber I2C         */
    int      head_read;         /**< I2C: Laenge und Flags sind gelesen    */
} Pico;

static void put16(uint8_t *p, int v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

/** Fuehrt ein Kommando aus. Laenge der Antwort wie im USB-Rahmen, -1 = keine. */
static int execute(Pico *p, uint8_t cmd, const uint8_t *d, size_t len, uint8_t *out)
{
    p->seen[cmd]++;
    switch (cmd) {
    case PICO_FRAME_CMD_READ: {
        size_t n = strlen(p->text);
        out[0] = (uint8_t)((p->busy ? PICO_FLAG_BUSY : 0) | (n ? PICO_FLAG_HASDATA : 0));
        if (p->busy) p->busy--;
        memcpy(out + 1, p->text, n);
        p->text[0] = '\0';
        return (int)n + 1;
    }
    case PICO_CMD_QRY_VERSION:
        put16(out, PICO_VERSION(1, 2, 0));
        return 2;
    case PICO_CMD_QRY_DPINFO:
        put16(out, p->count); put16(out + 2, 5); put16(out + 4, 22);
        return 6;
    case PICO_CMD_GET_DP: {
        int first = d[0] | d[1] << 8, n = d[2] | d[3] << 8, k = 0;
        for (; first + k < p->count && k < n && k < 5; k++) {
            uint8_t *r = out + k * 22;
            put16(r, first + k); put16(r + 2, p->dps[first + k].id);
            memcpy(r + 4, p->dps[first + k].name, 16);
            put16(r + 20, p->dps[first + k].type);
        }
        return k * 22;
    }
    case PICO_CMD_SET_DP:
        if (p->busy) p->violations++;
        for (int i = 0; i < p->count; i++) {
            if (p->dps[i].id != (d[0] | d[1] << 8)) continue;
            if (d[2] == PICO_T_STRING) snprintf(p->value[i], sizeof p->value[i], "%.*s", d[3], (const char *)d + 4);
            else snprintf(p->value[i], sizeof p->value[i], "%d",
                          (int32_t)(d[4] | d[5] << 8 | d[6] << 16 | (uint32_t)d[7] << 24));
        }
        p->busy = 1;
        return -1;
    case PICO_CMD_PARSER_RESET:
        p->xml_len = 0;
        p->busy = 1;
        snprintf(p->text, sizeof p->text, "XML-Parser V1.2.0 on LVGL V%s\n", p->late > 0 ? "?" : "9.4.0");
        if (p->late > 0) p->late--;
        return -1;
    case PICO_CMD_RAW_DATA:
        if (p->busy) p->violations++;
        if (p->xml_len + len < sizeof p->xml) memcpy(p->xml + p->xml_len, d, len);
        p->xml_len += len;
        p->busy = 1;
        return -1;
    default:
        return -1;
    }
}

static void link_path(const char *id, char *out, size_t size)
{
    snprintf(out, size, "%s/by-id/usb-Raspberry_Pi_Pico_%s-if00", dir, id);
}

/** Beantwortet einen Rahmen. 0 = Pico ist verschwunden. */
static int answer(Pico *p, const PicoFrame *f)
{
    uint8_t data[PICO_FRAME_MAX_DATA], frame[PICO_FRAME_SIZE];
    pthread_mutex_lock(&p->mutex);
    Fault fault = p->fault != FINE && (p->fault_cmd == f->cmd || p->fault == SILENT) ? p->fault : FINE;
    if (fault != FINE && fault != SILENT) p->fault = FINE;
    int n = fault == VANISH || fault == SILENT ? -1 : execute(p, f->cmd, f->data, f->len, data);
    pthread_mutex_unlock(&p->mutex);
    if (fault == VANISH) return 0;
    if (n < 0) return 1;
    size_t len = pico_frame_build(frame, sizeof frame, f->cmd | PICO_FRAME_ANSWER, data, (size_t)n);
    if (fault == BAD_CRC) frame[len - 1] ^= 1;
    if (fault == NOISE) CHECK(write(p->fd, "\xA5\x05\x92x\xA5", 5) == 5);
    CHECK(write(p->fd, frame, len) == (ssize_t)len);
    return 1;
}

/** Thread eines nachgebauten Pico. */
static void *pico_main(void *arg)
{
    Pico *p = arg;
    PicoFrameParser rx;
    PicoFrame f;
    int alive = 1, open_before = 0;
    pico_frame_init(&rx);
    while (alive) {
        struct pollfd pf = { p->fd, POLLIN, 0 };
        poll(&pf, 1, 5);
        pthread_mutex_lock(&p->mutex);
        alive = !p->quit;
        int is_open = !(pf.revents & POLLHUP);
        if (open_before && !is_open && !(pf.revents & POLLIN)) {    /* DTR faellt */
            if (p->busy) p->closed_busy++;
            pico_frame_init(&rx);
        }
        open_before = is_open;
        pthread_mutex_unlock(&p->mutex);
        if (!(pf.revents & POLLIN)) {
            if (!is_open) usleep(1000);
            continue;
        }
        uint8_t buf[PICO_FRAME_SIZE];
        ssize_t k = read(p->fd, buf, pico_frame_space(&rx));
        if (k > 0) pico_frame_put(&rx, buf, (size_t)k);
        while (alive && pico_frame_get(&rx, &f)) {
            alive = answer(p, &f);
            pico_frame_drop(&rx);
        }
    }
    char path[300];
    link_path(p->id, path, sizeof path);
    unlink(path);
    close(p->fd);
    return NULL;
}

/** Steckt einen Pico an. */
static void plug(Pico *p)
{
    char pts[64], path[300];
    struct termios t;
    p->fd = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
    CHECK(p->fd >= 0 && grantpt(p->fd) == 0 && unlockpt(p->fd) == 0 && ptsname_r(p->fd, pts, sizeof pts) == 0);
    int slave = open(pts, O_RDWR | O_NOCTTY | O_CLOEXEC);   /* kein Echo, bevor der Test oeffnet */
    CHECK(slave >= 0 && tcgetattr(slave, &t) == 0);
    cfmakeraw(&t);
    CHECK(tcsetattr(slave, TCSANOW, &t) == 0);
    close(slave);
    link_path(p->id, path, sizeof path);
    unlink(path);
    p->quit = 0;
    CHECK(symlink(pts, path) == 0);
    CHECK(pthread_create(&p->thread, NULL, pico_main, p) == 0);
}

/** Wartet, bis der Pico verschwunden ist; ask = 1 zieht ihn ab. */
static void unplug(Pico *p, int ask)
{
    pthread_mutex_lock(&p->mutex);
    if (ask) p->quit = 1;
    pthread_mutex_unlock(&p->mutex);
    pthread_join(p->thread, NULL);
}

static void init_pico(Pico *p, const char *id)
{
    memset(p, 0, sizeof *p);
    snprintf(p->id, sizeof p->id, "%s", id);
    pthread_mutex_init(&p->mutex, NULL);
}

#endif /* SIM_PICO_H */
