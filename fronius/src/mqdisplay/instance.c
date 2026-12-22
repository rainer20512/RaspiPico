/*******************************************************************************
 * @file    instance.c
 * @brief   Verhindert, dass mqdisplay zweimal gleichzeitig laeuft.
*******************************************************************************/
#define _GNU_SOURCE                     /* struct ucred, SOCK_CLOEXEC */
#include "instance.h"

#include <errno.h>
#include <stddef.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

/*******************************************************************************
 * @brief   Fragt den Kernel, welcher Prozess die Sperre hat.
 * @param   addr  Adresse des Sockets
 * @param   len   Laenge der Adresse
 * @return  Prozessnummer, 0 = unbekannt
*******************************************************************************/
static long owner_pid(const struct sockaddr_un *addr, socklen_t len)
{
    long pid = 0;
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) return 0;
    if (connect(fd, (const struct sockaddr *)addr, len) == 0) {
        struct ucred cred;
        socklen_t n = sizeof cred;
        if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &n) == 0) pid = cred.pid;
    }
    close(fd);
    return pid;
}

/*******************************************************************************
 * @brief   Holt die Sperre.
 * @see     instance.h
*******************************************************************************/
int instance_lock(long *pid)
{
    struct sockaddr_un addr = { .sun_family = AF_UNIX };
    /* sun_path[0] = '\0' macht den Namen abstrakt */
    memcpy(addr.sun_path + 1, INSTANCE_NAME, sizeof INSTANCE_NAME - 1);
    socklen_t len = offsetof(struct sockaddr_un, sun_path) + sizeof INSTANCE_NAME;

    *pid = 0;
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    if (bind(fd, (const struct sockaddr *)&addr, len) != 0) {
        int err = errno;
        close(fd);
        errno = err;
        if (err != EADDRINUSE) return -1;
        *pid = owner_pid(&addr, len);
        return 1;
    }
    /* Verbindungen werden nie angenommen, listen() macht nur die PID abfragbar */
    (void)listen(fd, SOMAXCONN);
    return 0;                           /* fd bleibt bis zum Programmende offen */
}
