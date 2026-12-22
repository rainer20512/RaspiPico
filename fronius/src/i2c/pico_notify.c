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

#define MSG_LEN 2                       /**< Bus und Adresse, je ein Byte */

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
int pico_notify_receive(int fd, int *bus, int *addr)
{
    uint8_t msg[MSG_LEN + 1];
    if (fd < 0) return 0;
    while (1) {
        ssize_t n = recv(fd, msg, sizeof msg, 0);
        if (n < 0) return 0;
        if (n != MSG_LEN) continue;     /* nicht von i2csetup */
        *bus = msg[0];
        *addr = msg[1];
        return 1;
    }
}

/*******************************************************************************
 * @brief   Meldet ein geladenes Layout.
 * @see     pico_notify.h
*******************************************************************************/
int pico_notify_send(int bus, int addr)
{
    struct sockaddr_un to;
    socklen_t len;
    uint8_t msg[MSG_LEN] = { (uint8_t)bus, (uint8_t)addr };
    int fd = make_socket(&to, &len);
    if (fd < 0) return 0;
    int ok = sendto(fd, msg, sizeof msg, 0, (const struct sockaddr *)&to, len) == MSG_LEN;
    close(fd);
    return ok;
}
