/*******************************************************************************
 * @file    pico_i2c.c
 * @brief   I2C-Protokoll zwischen Raspi (Master) und Pico-Display (Slave).
*******************************************************************************/
#include "pico_i2c.h"

#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#define HEADER_LEN      2       /**< Laenge und Kommando bzw. Flags         */
#define MASTER_MAX      64      /**< MASTER_TXSIZE auf dem Pico             */
#define SLAVE_MAX       128     /**< SLAVE_TXSIZE auf dem Pico              */
#define DP_REC_LEN      22      /**< sizeof(I2C_DP_Transfer_T) auf dem Pico */
#define KERNEL_TIMEOUT  50      /**< Timeout des I2C-Treibers in 10 ms      */
#define POLL_MS         10      /**< Abstand der Statusabfragen             */
#define POLL_USB_MS     20      /**< dasselbe ueber USB: dauerndes Abfragen macht
                                     das Laden eines Layouts dort dreimal so
                                     langsam                                */
#define RETRY_MS        50      /**< Pause vor einer Wiederholung           */
#define TRIES           4       /**< so oft wird eine Uebertragung versucht */
#define DATA_PAUSE_MS   1       /**< Pause zwischen Kopf und Daten: ohne sie kam
                                     am 22.12.2026 rund jedes 100. erste
                                     Datenbyte verfaelscht an, siehe PROJEKT.md */

/*******************************************************************************
 * @brief   Wartet eine Anzahl Millisekunden.
 * @param   ms  Wartezeit
*******************************************************************************/
static void sleep_ms(int ms)
{
    usleep((useconds_t)ms * 1000);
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
 * @brief   Schreibt ein Paket ueber /dev/i2c-n.
 * @param   ctx   PicoBus
 * @param   addr  7-Bit-Adresse
 * @param   data  Daten
 * @param   len   Laenge
 * @return  0 bei Erfolg, -1 bei Fehler
*******************************************************************************/
static int linux_write(void *ctx, int addr, const uint8_t *data, size_t len)
{
    PicoBus *bus = ctx;
    if (ioctl(bus->fd, I2C_SLAVE, (long)addr) < 0) return -1;
    return write(bus->fd, data, len) == (ssize_t)len ? 0 : -1;
}

/*******************************************************************************
 * @brief   Liest Daten ueber /dev/i2c-n.
 * @param   ctx   PicoBus
 * @param   addr  7-Bit-Adresse
 * @param   data  Ergebnis
 * @param   len   Laenge
 * @return  0 bei Erfolg, -1 bei Fehler
*******************************************************************************/
static int linux_read(void *ctx, int addr, uint8_t *data, size_t len)
{
    PicoBus *bus = ctx;
    if (ioctl(bus->fd, I2C_SLAVE, (long)addr) < 0) return -1;
    return read(bus->fd, data, len) == (ssize_t)len ? 0 : -1;
}

/** Uebertragung ueber den I2C-Treiber von Linux. */
static const PicoIo linux_io = { .write = linux_write, .read = linux_read };

/*******************************************************************************
 * @brief   Schickt ein Paket an den Pico.
 * @param   bus      Bus
 * @param   addr     7-Bit-Adresse
 * @param   cmd      Kommando
 * @param   payload  Nutzdaten, darf bei len 0 NULL sein
 * @param   len      Laenge der Nutzdaten
 * @return  PICO_OK oder PICO_ERR_IO
*******************************************************************************/
static int send_packet(PicoBus *bus, int addr, uint8_t cmd, const uint8_t *payload, size_t len)
{
    uint8_t buf[HEADER_LEN + MASTER_MAX];
    if (len > MASTER_MAX) return PICO_ERR_IO;
    buf[0] = (uint8_t)len;
    buf[1] = cmd;
    if (len) memcpy(buf + HEADER_LEN, payload, len);
    return bus->io->write(bus->ctx, addr, buf, HEADER_LEN + len) == 0 ? PICO_OK : PICO_ERR_IO;
}

/*******************************************************************************
 * @brief   Wie send_packet(), bei einem Fehler auf dem I2C-Bus bis zu TRIES Mal.
 * @param   bus      Bus
 * @param   addr     7-Bit-Adresse
 * @param   cmd      Kommando
 * @param   payload  Nutzdaten, darf bei len 0 NULL sein
 * @param   len      Laenge der Nutzdaten
 * @return  PICO_OK oder PICO_ERR_IO
*******************************************************************************/
static int send_retry(PicoBus *bus, int addr, uint8_t cmd, const uint8_t *payload, size_t len)
{
    int rc = send_packet(bus, addr, cmd, payload, len);
    for (int i = 1; rc != PICO_OK && i < TRIES && !bus->io->checked; i++) {
        sleep_ms(RETRY_MS);
        rc = send_packet(bus, addr, cmd, payload, len);
    }
    return rc;
}

/*******************************************************************************
 * @brief   Schickt ein Kommando und liest die binaere Antwort.
 * @param   bus      Bus
 * @param   addr     7-Bit-Adresse
 * @param   cmd      Kommando
 * @param   payload  Nutzdaten
 * @param   len      Laenge der Nutzdaten
 * @param   answer   Ergebnis, SLAVE_MAX Byte gross
 * @return  Laenge der Antwort oder PICO_ERR_...
*******************************************************************************/
static int query(PicoBus *bus, int addr, uint8_t cmd, const uint8_t *payload, size_t len,
                 uint8_t *answer)
{
    uint8_t head[HEADER_LEN];
    int rc = send_packet(bus, addr, cmd, payload, len);
    if (rc != PICO_OK) return rc;
    if (bus->io->read(bus->ctx, addr, head, sizeof head) != 0) return PICO_ERR_IO;
    if (!(head[1] & PICO_FLAG_HASDATA) || head[0] == 0 || head[0] > SLAVE_MAX)
        return PICO_ERR_PROTO;
    if (!bus->io->checked) sleep_ms(DATA_PAUSE_MS);
    if (bus->io->read(bus->ctx, addr, answer, head[0]) != 0) return PICO_ERR_IO;
    return head[0];
}

/*******************************************************************************
 * @brief   Wie query(), prueft die Laenge und fragt so lange, bis zwei
 *          Antworten hintereinander gleich sind. Auf dem I2C-Bus gibt es keine
 *          Pruefsumme, eine verfaelschte Antwort faellt nur so auf. Mit
 *          Pruefsumme genuegt eine Abfrage.
 * @param   bus      Bus
 * @param   addr     7-Bit-Adresse
 * @param   cmd      Kommando ohne Nutzdaten
 * @param   answer   Ergebnis, SLAVE_MAX Byte gross
 * @param   expect   erwartete Laenge der Antwort
 * @return  PICO_OK oder PICO_ERR_...
*******************************************************************************/
static int query_fixed(PicoBus *bus, int addr, uint8_t cmd, uint8_t *answer, int expect)
{
    uint8_t last[SLAVE_MAX];
    int rc = PICO_ERR_IO, have_last = 0, errors = 0;
    if (bus->io->checked) {
        rc = query(bus, addr, cmd, NULL, 0, answer);
        return rc == expect ? PICO_OK : rc < 0 ? rc : PICO_ERR_PROTO;
    }
    for (int i = 0; i < 2 * TRIES && errors < TRIES; i++) {
        rc = query(bus, addr, cmd, NULL, 0, answer);
        if (rc != expect) {
            if (rc >= 0) rc = PICO_ERR_PROTO;
            if (++errors < TRIES) sleep_ms(RETRY_MS);
            continue;
        }
        if (have_last && memcmp(last, answer, (size_t)expect) == 0) return PICO_OK;
        memcpy(last, answer, (size_t)expect);
        have_last = 1;
        rc = PICO_ERR_PROTO;
    }
    return rc;
}

/*******************************************************************************
 * @brief   Liest eine 16-Bit-Zahl (Little Endian).
 * @param   p  Daten
 * @return  Zahl
*******************************************************************************/
static uint16_t get_u16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

/*******************************************************************************
 * @brief   Oeffnet /dev/i2c-n.
 * @see     pico_i2c.h
*******************************************************************************/
int pico_open(PicoBus *bus, int n)
{
    char path[32];
    snprintf(path, sizeof path, "/dev/i2c-%d", n);
    bus->io = &linux_io;
    bus->ctx = bus;
    bus->fd = open(path, O_RDWR | O_CLOEXEC);
    if (bus->fd < 0) return -1;
    ioctl(bus->fd, I2C_TIMEOUT, (long)KERNEL_TIMEOUT);
    return 0;
}

/*******************************************************************************
 * @brief   Schliesst den Bus.
 * @see     pico_i2c.h
*******************************************************************************/
void pico_close(PicoBus *bus)
{
    if (bus->io && bus->io->close) { bus->io->close(bus->ctx); return; }
    if (bus->fd >= 0) close(bus->fd);
    bus->fd = -1;
}

/*******************************************************************************
 * @brief   Sperrt den Bus gegen andere Programme.
 * @see     pico_i2c.h
*******************************************************************************/
int pico_lock(PicoBus *bus)
{
    if (bus->io && bus->io->lock) return bus->io->lock(bus->ctx);
    return bus->fd < 0 ? 0 : flock(bus->fd, LOCK_EX | LOCK_NB);
}

/*******************************************************************************
 * @brief   Gibt den Bus wieder frei.
 * @see     pico_i2c.h
*******************************************************************************/
void pico_unlock(PicoBus *bus)
{
    if (bus->io && bus->io->unlock) bus->io->unlock(bus->ctx);
    else if (bus->fd >= 0) flock(bus->fd, LOCK_UN);
}

/*******************************************************************************
 * @brief   Fragt einmal den Status ab und holt eine Meldung ab.
 * @param   bus    Bus
 * @param   addr   7-Bit-Adresse
 * @param   flags  Ergebnis: Flags des Slaves
 * @param   cb     Empfaenger fuer Meldungen, darf NULL sein
 * @param   user   wird an cb uebergeben
 * @return  PICO_OK oder PICO_ERR_...
*******************************************************************************/
static int poll_status(PicoBus *bus, int addr, uint8_t *flags, PicoTextCb cb, void *user)
{
    uint8_t head[HEADER_LEN];
    if (send_packet(bus, addr, PICO_CMD_QRY_STATUS, NULL, 0) != PICO_OK) return PICO_ERR_IO;
    if (bus->io->read(bus->ctx, addr, head, sizeof head) != 0) return PICO_ERR_IO;
    if ((head[1] & ~(PICO_FLAG_BUSY | PICO_FLAG_HASDATA)) || head[0] > SLAVE_MAX)
        return PICO_ERR_PROTO;
    *flags = head[1];
    if ((head[1] & PICO_FLAG_HASDATA) && head[0]) {
        char text[SLAVE_MAX + 1];
        if (!bus->io->checked) sleep_ms(DATA_PAUSE_MS);
        if (bus->io->read(bus->ctx, addr, (uint8_t *)text, head[0]) != 0) return PICO_ERR_IO;
        text[head[0]] = '\0';
        if (cb) cb(user, text);
    }
    return PICO_OK;
}

/*******************************************************************************
 * @brief   Wartet, bis der Pico bereit ist.
 * @see     pico_i2c.h
*******************************************************************************/
int pico_wait_idle(PicoBus *bus, int addr, int timeout_ms, PicoTextCb cb, void *user)
{
    long long end = now_ms() + timeout_ms;
    int errors = 0;
    for (;;) {
        uint8_t flags = 0;
        int rc = poll_status(bus, addr, &flags, cb, user);
        if (rc != PICO_OK) {
            if (bus->io->checked || ++errors >= TRIES) return rc;
            sleep_ms(RETRY_MS);
            continue;
        }
        errors = 0;
        if (flags == 0) return PICO_OK;         /* bereit, keine Meldung mehr */
        if (now_ms() >= end) return (flags & PICO_FLAG_BUSY) ? PICO_ERR_BUSY : PICO_OK;
        if (flags & PICO_FLAG_BUSY) sleep_ms(bus->io->checked ? POLL_USB_MS : POLL_MS);
    }
}

/*******************************************************************************
 * @brief   Fragt die Version ab.
 * @see     pico_i2c.h
*******************************************************************************/
int pico_get_version(PicoBus *bus, int addr, int *version)
{
    uint8_t a[SLAVE_MAX];
    int rc = query_fixed(bus, addr, PICO_CMD_QRY_VERSION, a, 2);
    if (rc == PICO_OK) *version = get_u16(a);
    return rc;
}

/*******************************************************************************
 * @brief   Prueft, ob die Firmware passt.
 * @see     pico_i2c.h
*******************************************************************************/
int pico_version_ok(int version)
{
    return version >= PICO_MIN_VERSION &&
           PICO_VER_MAJOR(version) == PICO_VER_MAJOR(PICO_MIN_VERSION);
}

/*******************************************************************************
 * @brief   Setzt den XML-Parser zurueck.
 * @see     pico_i2c.h
*******************************************************************************/
int pico_reset_parser(PicoBus *bus, int addr)
{
    return send_retry(bus, addr, PICO_CMD_PARSER_RESET, NULL, 0);
}

/*******************************************************************************
 * @brief   Schickt ein Stueck Text an den XML-Parser.
 * @see     pico_i2c.h
*******************************************************************************/
int pico_send_xml(PicoBus *bus, int addr, const char *text, size_t len)
{
    return send_retry(bus, addr, PICO_CMD_RAW_DATA, (const uint8_t *)text, len);
}

/*******************************************************************************
 * @brief   Liest einen Block von Datenpunkten und prueft die Antwort.
 * @param   bus    Bus
 * @param   addr   7-Bit-Adresse
 * @param   first  laufende Nummer des ersten Datenpunkts
 * @param   count  Anzahl
 * @param   dps    Ergebnis
 * @return  PICO_OK oder PICO_ERR_...
*******************************************************************************/
static int get_block(PicoBus *bus, int addr, int first, int count, PicoDp *dps)
{
    uint8_t a[SLAVE_MAX];
    uint8_t q[4] = { (uint8_t)first, (uint8_t)(first >> 8), (uint8_t)count, (uint8_t)(count >> 8) };
    int len = query(bus, addr, PICO_CMD_GET_DP, q, sizeof q, a);
    if (len < 0) return len;
    if (len != count * DP_REC_LEN) return PICO_ERR_PROTO;
    for (int i = 0; i < count; i++) {
        const uint8_t *r = a + i * DP_REC_LEN;
        if (get_u16(r) != first + i) return PICO_ERR_PROTO;
        dps[i].id = get_u16(r + 2);
        memcpy(dps[i].name, r + 4, PICO_NAME_LEN);
        dps[i].name[PICO_NAME_LEN - 1] = '\0';
        dps[i].type = get_u16(r + 4 + PICO_NAME_LEN);
    }
    return PICO_OK;
}

/*******************************************************************************
 * @brief   Liest die Liste der Datenpunkte.
 * @see     pico_i2c.h
*******************************************************************************/
int pico_get_dps(PicoBus *bus, int addr, PicoDp *dps, int max)
{
    uint8_t a[SLAVE_MAX];
    int rc = query_fixed(bus, addr, PICO_CMD_QRY_DPINFO, a, 6);
    if (rc != PICO_OK) return rc;
    int total = get_u16(a), per_transfer = get_u16(a + 2);
    if (get_u16(a + 4) != DP_REC_LEN || per_transfer < 1 || per_transfer * DP_REC_LEN > SLAVE_MAX)
        return PICO_ERR_PROTO;
    if (total > max) total = max;

    for (int i = 0; i < total; i += per_transfer) {
        int n = total - i < per_transfer ? total - i : per_transfer;
        rc = get_block(bus, addr, i, n, dps + i);
        for (int k = 1; rc != PICO_OK && k < TRIES && !bus->io->checked; k++) {
            sleep_ms(RETRY_MS);
            rc = get_block(bus, addr, i, n, dps + i);
        }
        if (rc != PICO_OK) return rc;
    }
    return total;
}

/*******************************************************************************
 * @brief   Schickt PICO_CMD_SET_DP, bei einem Fehler noch einmal.
 * @param   bus   Bus
 * @param   addr  7-Bit-Adresse
 * @param   id    ID des Datenpunkts
 * @param   type  PICO_T_INT32 oder PICO_T_STRING
 * @param   data  Wert
 * @param   len   Laenge des Werts, max. PICO_TEXT_MAX
 * @return  PICO_OK oder PICO_ERR_IO
*******************************************************************************/
static int set_dp(PicoBus *bus, int addr, uint16_t id, uint8_t type, const void *data, size_t len)
{
    uint8_t p[4 + PICO_TEXT_MAX] = { (uint8_t)id, (uint8_t)(id >> 8), type, (uint8_t)len };
    memcpy(p + 4, data, len);
    return send_retry(bus, addr, PICO_CMD_SET_DP, p, 4 + len);
}

/*******************************************************************************
 * @brief   Setzt einen Datenpunkt auf eine Zahl.
 * @see     pico_i2c.h
*******************************************************************************/
int pico_set_int(PicoBus *bus, int addr, uint16_t id, int32_t value)
{
    uint32_t v = (uint32_t)value;
    uint8_t d[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };
    return set_dp(bus, addr, id, PICO_T_INT32, d, sizeof d);
}

/*******************************************************************************
 * @brief   Setzt einen Datenpunkt auf einen Text.
 * @see     pico_i2c.h
*******************************************************************************/
int pico_set_text(PicoBus *bus, int addr, uint16_t id, const char *text)
{
    size_t len = strlen(text);
    if (len > PICO_TEXT_MAX) len = PICO_TEXT_MAX;
    return set_dp(bus, addr, id, PICO_T_STRING, text, len);
}
