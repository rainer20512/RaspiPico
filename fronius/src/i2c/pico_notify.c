/*******************************************************************************
 * @file    pico_notify.c
 * @brief   Nachricht von i2csetup an mqdisplay: ein Layout wurde geladen.
*******************************************************************************/
#define _GNU_SOURCE                     /* SOCK_CLOEXEC, SOCK_NONBLOCK */
#include "pico_notify.h"

#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#define MSG_LEN     2                   /**< I2C: Bus und Adresse, je ein Byte */
#define MSG_USB_LEN (PICO_ID_LEN - 1)   /**< USB: ID ohne Nullbyte             */

/*******************************************************************************
 * @brief   Legt den Socket an und bildet seine Adresse.
 * @param   addr  Ergebnis: Adresse
 * @param   len   Ergebnis: Laenge der Adresse
 * @return  Dateideskriptor oder -1
*******************************************************************************/
static int make_socket(struct sockaddr_un *addr, socklen_t *len)
{
    memset(addr, 0, sizeof *addr);
    addr->sun_family = AF_UNIX;
    /* sun_path[0] = '\0' macht den Namen abstrakt */
    memcpy(addr->sun_path + 1, PICO_NOTIFY_NAME, sizeof PICO_NOTIFY_NAME - 1);
    *len = offsetof(struct sockaddr_un, sun_path) + sizeof PICO_NOTIFY_NAME;
    return socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
}

/*******************************************************************************
 * @brief   Oeffnet den Empfang.
 * @see     pico_notify.h
*******************************************************************************/
int pico_notify_open(void)
{
    struct sockaddr_un addr;
    socklen_t len;
    int fd = make_socket(&addr, &len);
    if (fd < 0) return -1;
    if (bind(fd, (const struct sockaddr *)&addr, len) != 0) {
        int err = errno;
        close(fd);
        errno = err;
        return -1;
    }
    return fd;
}

/*******************************************************************************
 * @brief   Holt eine Nachricht ab.
 * @see     pico_notify.h
*******************************************************************************/
int pico_notify_receive(int fd, PicoNotify *msg)
{
    char buf[MSG_USB_LEN + 1];
    if (fd < 0) return 0;
    while (1) {
        ssize_t n = recv(fd, buf, sizeof buf, 0);
        if (n < 0) return 0;
        memset(msg, 0, sizeof *msg);
        if (n == MSG_LEN) {
            msg->bus = (uint8_t)buf[0];
            msg->addr = (uint8_t)buf[1];
            return 1;
        }
        if (n != MSG_USB_LEN) continue;         /* nicht von i2csetup */
        buf[MSG_USB_LEN] = '\0';
        if (pico_id_parse_exact(buf, msg->id) != 0) continue;
        msg->bus = -1;
        msg->addr = pico_id_address(msg->id);
        return 1;
    }
}

/*******************************************************************************
 * @brief   Schickt eine Nachricht.
 * @param   msg   Daten
 * @param   size  Laenge
 * @return  1 wenn mqdisplay sie bekommt, sonst 0
*******************************************************************************/
static int send_message(const void *msg, size_t size)
{
    struct sockaddr_un to;
    socklen_t len;
    int fd = make_socket(&to, &len);
    if (fd < 0) return 0;
    int ok = sendto(fd, msg, size, 0, (const struct sockaddr *)&to, len) == (ssize_t)size;
    close(fd);
    return ok;
}

/*******************************************************************************
 * @brief   Meldet ein ueber I2C geladenes Layout.
 * @see     pico_notify.h
*******************************************************************************/
int pico_notify_send(int bus, int addr)
{
    uint8_t msg[MSG_LEN] = { (uint8_t)bus, (uint8_t)addr };
    return send_message(msg, sizeof msg);
}

/*******************************************************************************
 * @brief   Meldet ein ueber USB geladenes Layout.
 * @see     pico_notify.h
*******************************************************************************/
int pico_notify_send_usb(const char *id)
{
    return send_message(id, MSG_USB_LEN);
}
