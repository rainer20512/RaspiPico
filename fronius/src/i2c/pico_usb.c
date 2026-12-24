/*******************************************************************************
 * @file    pico_usb.c
 * @brief   Verbindung zu einem Pico-Display ueber USB statt I2C.
*******************************************************************************/
#define _DEFAULT_SOURCE                 /* cfmakeraw, cfsetspeed, flock */
#include "pico_usb.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define NAME_START  "usb-Raspberry_Pi_Pico_"    /**< Name unter by-id: das, die ID ... */
#define NAME_END    "-if00"                     /**< ... und das                      */
#define ANSWER_MS   2000        /**< so lange auf eine Antwort warten             */
#define WRITE_MS    2000        /**< so lange darf der Pico das Senden aufhalten  */
#define SETTLE_MS   2000        /**< so lange vor dem Schliessen warten           */
#define LOCK_POLL_MS 50         /**< Abstand der Versuche in pico_usb_open_locked() */
#define ACCESS_MS   1000        /**< so lange duerfen die Zugriffsrechte fehlen   */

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
 * @brief   Ordner mit den seriellen Schnittstellen.
 * @return  Pfad
*******************************************************************************/
static const char *usb_dir(void)
{
    const char *dir = getenv("PICO_USB_DIR");
    return dir && *dir ? dir : PICO_USB_DIR;
}

/*******************************************************************************
 * @brief   Vergleicht zwei IDs fuer qsort().
*******************************************************************************/
static int compare_ids(const void *a, const void *b)
{
    return strcmp(a, b);
}

/*******************************************************************************
 * @brief   Sucht alle Picos am USB.
 * @see     pico_usb.h
*******************************************************************************/
int pico_usb_scan(char id[][PICO_ID_LEN], int max)
{
    const size_t start = sizeof NAME_START - 1, digits = PICO_ID_LEN - 1;
    int n = 0;
    DIR *d = opendir(usb_dir());        /* fehlt, wenn nichts angesteckt ist */
    if (!d) return 0;
    for (struct dirent *e; n < max && (e = readdir(d)) != NULL; ) {
        char text[PICO_ID_LEN];
        if (strlen(e->d_name) != start + digits + sizeof NAME_END - 1 ||
            strncmp(e->d_name, NAME_START, start) != 0 ||
            strcmp(e->d_name + start + digits, NAME_END) != 0) continue;
        memcpy(text, e->d_name + start, digits);
        text[digits] = '\0';
        if (pico_id_parse_exact(text, id[n]) == 0) n++;
    }
    closedir(d);
    qsort(id, (size_t)n, sizeof id[0], compare_ids);
    return n;
}

/*******************************************************************************
 * @brief   Beschreibt die Picos am USB fuer eine Meldung.
 * @see     pico_usb.h
*******************************************************************************/
void pico_usb_found_text(char *out, size_t size)
{
    char id[PICO_USB_MAX][PICO_ID_LEN];
    int n = pico_usb_scan(id, PICO_USB_MAX);
    size_t len = (size_t)snprintf(out, size, "%s", n ? "gefunden:" : "gefunden wurde keiner");
    for (int i = 0; i < n && len < size; i++)
        len += (size_t)snprintf(out + len, size - len, "%s %s", i ? "," : "", id[i]);
}

/*******************************************************************************
 * @brief   Wartet, bis der Port bereit ist.
 * @param   u       Verbindung
 * @param   events  POLLIN oder POLLOUT
 * @param   end     Ende der Wartezeit in ms
 * @return  0 wenn bereit, -1 bei Zeitablauf oder verschwundenem Geraet
*******************************************************************************/
static int wait_ready(PicoUsb *u, short events, long long end)
{
    for (;;) {
        long long left = end - now_ms();
        if (left <= 0) return -1;
        struct pollfd p = { u->bus.fd, events, 0 };
        int rc = poll(&p, 1, (int)left);
        if (rc < 0 && errno != EINTR) return -1;
        if (rc <= 0) continue;
        return p.revents & events ? 0 : -1;     /* nur POLLHUP oder POLLERR: weg */
    }
}

/*******************************************************************************
 * @brief   Schickt einen Rahmen.
 * @param   u     Verbindung
 * @param   cmd   Kommando
 * @param   data  Daten
 * @param   len   Laenge
 * @return  0 bei Erfolg, sonst -1
*******************************************************************************/
static int send_frame(PicoUsb *u, uint8_t cmd, const uint8_t *data, size_t len)
{
    uint8_t frame[PICO_FRAME_SIZE];
    size_t n = pico_frame_build(frame, sizeof frame, cmd, data, len), done = 0;
    long long end = now_ms() + WRITE_MS;
    if (n == 0) return -1;
    while (done < n) {
        if (wait_ready(u, POLLOUT, end) != 0) return -1;
        ssize_t k = write(u->bus.fd, frame + done, n - done);
        if (k > 0) done += (size_t)k;
        else if (k == 0 || (errno != EAGAIN && errno != EINTR)) return -1;
    }
    return 0;
}

/*******************************************************************************
 * @brief   Wartet auf die Antwort zu einem Kommando. Andere Rahmen und Rahmen
 *          mit falscher CRC werden uebergangen.
 * @param   u    Verbindung
 * @param   cmd  Kommando
 * @param   f    Ergebnis, gueltig bis pico_frame_drop()
 * @return  0 bei Erfolg, sonst -1
*******************************************************************************/
static int receive_frame(PicoUsb *u, uint8_t cmd, PicoFrame *f)
{
    long long end = now_ms() + ANSWER_MS;
    for (;;) {
        while (pico_frame_get(&u->rx, f)) {
            if (f->cmd == (cmd | PICO_FRAME_ANSWER)) return 0;
            pico_frame_drop(&u->rx);
        }
        uint8_t buf[PICO_FRAME_SIZE];
        if (wait_ready(u, POLLIN, end) != 0) return -1;
        ssize_t k = read(u->bus.fd, buf, pico_frame_space(&u->rx));
        if (k > 0) pico_frame_put(&u->rx, buf, (size_t)k);
        else if (k == 0 || (errno != EAGAIN && errno != EINTR)) return -1;
    }
}

/*******************************************************************************
 * @brief   Schickt ein I2C-Paket als Rahmen. Erwartet das Kommando eine Antwort,
 *          wird sie gleich gelesen und fuer usb_read() bereitgelegt.
 * @param   ctx   PicoUsb
 * @param   addr  unbenutzt
 * @param   data  Laenge, Kommando, Nutzdaten
 * @param   len   Laenge des Pakets
 * @return  0 bei Erfolg, -1 bei Fehler
*******************************************************************************/
static int usb_write(void *ctx, int addr, const uint8_t *data, size_t len)
{
    (void)addr;
    PicoUsb *u = ctx;
    if (u->bus.fd < 0 || u->failed || len < 2) return -1;

    /* der Status kommt zusammen mit dem Text, das spart eine Abfrage */
    uint8_t cmd = data[1] == PICO_CMD_QRY_STATUS ? PICO_FRAME_CMD_READ : data[1];
    int answered = cmd == PICO_FRAME_CMD_READ || cmd == PICO_CMD_QRY_VERSION ||
                   cmd == PICO_CMD_QRY_DPINFO || cmd == PICO_CMD_GET_DP;
    PicoFrame f;

    memset(u->answer, 0, 2);
    u->head_read = 0;
    if (!answered) u->unsettled = 1;
    if (send_frame(u, cmd, data + 2, len - 2) != 0) goto fail;
    if (!answered) return 0;
    if (receive_frame(u, cmd, &f) != 0) goto fail;

    if (cmd == PICO_FRAME_CMD_READ) {           /* Flags, Text */
        if (f.len < 1) goto fail;
        u->answer[0] = (uint8_t)(f.len - 1);
        u->answer[1] = f.data[0];
        if (f.len > 1) u->answer[1] |= PICO_FLAG_HASDATA;
        memcpy(u->answer + 2, f.data + 1, f.len - 1u);
        u->unsettled = f.data[0] & PICO_FLAG_BUSY;
    } else {
        u->answer[0] = f.len;
        u->answer[1] = PICO_FLAG_HASDATA;
        memcpy(u->answer + 2, f.data, f.len);
    }
    pico_frame_drop(&u->rx);
    return 0;

fail:
    u->failed = 1;
    return -1;
}

/*******************************************************************************
 * @brief   Liefert die Antwort in zwei Teilen wie bei I2C: erst Laenge und
 *          Flags, dann die Daten.
 * @param   ctx   PicoUsb
 * @param   addr  unbenutzt
 * @param   data  Ergebnis
 * @param   len   Laenge
 * @return  0 bei Erfolg, -1 bei Fehler
*******************************************************************************/
static int usb_read(void *ctx, int addr, uint8_t *data, size_t len)
{
    (void)addr;
    PicoUsb *u = ctx;
    if (u->bus.fd < 0 || u->failed) return -1;
    if (len > (u->head_read ? u->answer[0] : 2u)) return -1;
    memcpy(data, u->answer + (u->head_read ? 2 : 0), len);
    u->head_read = 1;
    return 0;
}

/*******************************************************************************
 * @brief   Sperrt die Verbindung gegen andere Programme, ohne zu warten.
 * @param   ctx   PicoUsb
 * @return  0 bei Erfolg, -1 wenn ein anderes Programm sie benutzt
*******************************************************************************/
static int usb_lock(void *ctx)
{
    PicoUsb *u = ctx;
    if (u->bus.fd < 0) return 0;
    if (flock(u->bus.fd, LOCK_EX | LOCK_NB) != 0) return -1;
    u->locked = 1;
    ioctl(u->bus.fd, TIOCEXCL);         /* auch gegen Programme ohne flock() */
    tcflush(u->bus.fd, TCIFLUSH);       /* Reste eines abgebrochenen Programms */
    pico_frame_init(&u->rx);
    return 0;
}

/*******************************************************************************
 * @brief   Gibt die Verbindung wieder frei. TIOCEXCL gilt fuer den Port und nicht
 *          fuer diese Verbindung, deshalb darf es nur der Inhaber aufheben.
 * @param   ctx   PicoUsb
*******************************************************************************/
static void usb_unlock(void *ctx)
{
    PicoUsb *u = ctx;
    if (u->bus.fd < 0 || !u->locked) return;
    ioctl(u->bus.fd, TIOCNXCL);
    flock(u->bus.fd, LOCK_UN);
    u->locked = 0;
}

/*******************************************************************************
 * @brief   Wartet, bis der Pico alles verarbeitet hat, und schliesst. Beim
 *          Schliessen verwirft er, was noch nicht fertig ist.
 * @param   ctx   PicoUsb
*******************************************************************************/
static void usb_close(void *ctx)
{
    PicoUsb *u = ctx;
    if (u->locked && !u->failed && u->unsettled)
        pico_wait_idle(&u->bus, 0, SETTLE_MS, NULL, NULL);
    pico_usb_drop(u);
}

/** Uebertragung ueber die serielle USB-Schnittstelle. */
static const PicoIo usb_io = {
    .write = usb_write, .read = usb_read, .checked = 1,
    .lock = usb_lock, .unlock = usb_unlock, .close = usb_close
};

/*******************************************************************************
 * @brief   Oeffnet die Verbindung.
 * @see     pico_usb.h
*******************************************************************************/
int pico_usb_open(PicoUsb *u, const char *id)
{
    char found[PICO_USB_MAX][PICO_ID_LEN], path[512];
    int n = pico_usb_scan(found, PICO_USB_MAX), i = 0;

    memset(u, 0, sizeof *u);
    u->bus.fd = -1;
    u->bus.io = &usb_io;
    u->bus.ctx = u;
    pico_frame_init(&u->rx);
    while (i < n && strcmp(found[i], id) != 0) i++;
    if (i == n) return PICO_USB_MISSING;

    snprintf(path, sizeof path, "%s/" NAME_START "%s" NAME_END, usb_dir(), id);
    int fd = open(path, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return errno == EBUSY ? PICO_USB_LOCKED :
               errno == ENOENT || errno == ENODEV || errno == ENXIO ? PICO_USB_MISSING : PICO_USB_ERROR;

    struct termios t;
    if (tcgetattr(fd, &t) == 0) {
        cfmakeraw(&t);
        t.c_cflag |= CLOCAL | CREAD | HUPCL;    /* HUPCL: DTR faellt beim Schliessen */
        t.c_cc[VMIN] = 1;
        t.c_cc[VTIME] = 0;
        cfsetspeed(&t, B115200);                /* ohne Bedeutung, nur nie 1200 */
        if (tcsetattr(fd, TCSANOW, &t) == 0) {
            u->bus.fd = fd;
            return PICO_USB_OK;
        }
    }
    int err = errno;
    close(fd);
    errno = err;
    return PICO_USB_ERROR;
}

/*******************************************************************************
 * @brief   Oeffnet und sperrt die Verbindung.
 * @see     pico_usb.h
*******************************************************************************/
int pico_usb_open_locked(PicoUsb *u, const char *id, int ms)
{
    long long start = now_ms();
    int rc = pico_usb_open(u, id);
    for (;;) {
        long long waited = now_ms() - start;
        if (rc == PICO_USB_OK && pico_lock(&u->bus) == 0) return PICO_USB_OK;
        if (rc == PICO_USB_MISSING || (rc == PICO_USB_ERROR && waited >= ACCESS_MS)) return rc;
        if (waited >= ms) break;
        usleep(LOCK_POLL_MS * 1000);
        if (rc != PICO_USB_OK) rc = pico_usb_open(u, id);
    }
    pico_usb_drop(u);
    return PICO_USB_LOCKED;
}

/*******************************************************************************
 * @brief   Schliesst die Verbindung sofort.
 * @see     pico_usb.h
*******************************************************************************/
void pico_usb_drop(PicoUsb *u)
{
    if (u->bus.fd < 0) return;
    if (u->locked) tcflush(u->bus.fd, TCIOFLUSH);   /* sonst wartet close() auf nicht Gesendetes */
    usb_unlock(u);
    close(u->bus.fd);
    u->bus.fd = -1;
}
