/*******************************************************************************
 * @file    watch.c
 * @brief   Ueberwacht, ob noch neue Werte per MQTT kommen.
*******************************************************************************/
#include "watch.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define KLOG_WARNING "<4>"  /**< Prioritaet KERN_WARNING fuer /dev/kmsg */
#define SYSTEMD_FD   3      /**< erster von systemd uebergebener Deskriptor */

/*******************************************************************************
 * @brief   Prueft, ob systemd das Kernel-Log schon geoeffnet uebergeben hat
 *          (OpenFile=/dev/kmsg:kmsg in mqdisplay.service).
 * @return  Dateideskriptor oder -1
*******************************************************************************/
static int klog_from_systemd(void)
{
    const char *pid   = getenv("LISTEN_PID");
    const char *names = getenv("LISTEN_FDNAMES");
    if (!pid || !names || atol(pid) != (long)getpid() || strcmp(names, "kmsg") != 0) return -1;
    if (fcntl(SYSTEMD_FD, F_SETFD, FD_CLOEXEC) != 0) return -1;
    return SYSTEMD_FD;
}

/*******************************************************************************
 * @brief   Merkt einen neuen Wert oder den Programmstart.
 * @see     watch.h
*******************************************************************************/
void watch_value(Watch *w, long long now)
{
    w->last_value = now;
    w->next_report = now + WATCH_STALL_S * 1000LL;
}

/*******************************************************************************
 * @brief   Prueft, ob eine Meldung faellig ist, und plant die naechste.
 * @see     watch.h
*******************************************************************************/
long watch_due(Watch *w, long long now)
{
    if (now < w->next_report) return 0;
    w->next_report += WATCH_STALL_S * 1000LL;
    if (w->next_report <= now) w->next_report = now + WATCH_STALL_S * 1000LL;
    return (long)((now - w->last_value) / 1000);
}

/*******************************************************************************
 * @brief   Liefert die Zeit seit dem letzten neuen Wert.
 * @see     watch.h
*******************************************************************************/
long watch_idle(const Watch *w, long long now)
{
    long s = (long)((now - w->last_value) / 1000);
    return s - s % WATCH_IDLE_STEP_S;
}

/*******************************************************************************
 * @brief   Oeffnet das Kernel-Log.
 * @see     watch.h
*******************************************************************************/
int watch_open_klog(void)
{
    int fd = klog_from_systemd();
    return fd >= 0 ? fd : open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
}

/*******************************************************************************
 * @brief   Gibt eine Warnung auf stderr und im Kernel-Log aus.
 * @see     watch.h
*******************************************************************************/
void watch_report(int klog, const char *text)
{
    fprintf(stderr, "%s\n", text);
    if (klog < 0) return;

    /* der Kernel macht aus jedem write() genau eine Meldung */
    char line[256];
    int n = snprintf(line, sizeof line, KLOG_WARNING "mqdisplay: %s\n", text);
    if (n >= (int)sizeof line) n = sizeof line - 1;
    if (write(klog, line, (size_t)n) < 0)
        fprintf(stderr, "Kernel-Log: %s\n", strerror(errno));
}
