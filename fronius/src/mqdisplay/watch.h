/*******************************************************************************
 * @file    watch.h
 * @brief   Ueberwacht, ob noch neue Werte per MQTT kommen.
 *
 * frpoll sendet in jedem Zyklus alle Werte, auch unveraenderte. Bleiben sie
 * WATCH_STALL_S lang aus, haengt die Aktualisierung (Wechselrichter, frpoll,
 * Broker oder Netz). Das wird auf stderr und im Kernel-Log gemeldet und
 * alle weiteren WATCH_STALL_S wiederholt, bis wieder ein Wert kommt.
*******************************************************************************/
#ifndef MQD_WATCH_H
#define MQD_WATCH_H

#ifndef WATCH_STALL_S
#define WATCH_STALL_S 900   /**< Zeit ohne neue Werte bis zur Meldung in s */
#endif

#define WATCH_IDLE_STEP_S 60    /**< Schrittweite von watch_idle() in s */

/** Zustand der Ueberwachung, Zeiten in ms. */
typedef struct {
    long long last_value;   /**< letzter neuer Wert, anfangs der Start  */
    long long next_report;  /**< Zeitpunkt der naechsten Meldung        */
} Watch;

/*******************************************************************************
 * @brief   Merkt einen neuen Wert oder den Programmstart. Die Zeit bis zur
 *          naechsten Meldung beginnt von vorn.
 * @param   w    Ueberwachung
 * @param   now  aktuelle Zeit in ms (CLOCK_MONOTONIC)
*******************************************************************************/
void watch_value(Watch *w, long long now);

/*******************************************************************************
 * @brief   Prueft, ob eine Meldung faellig ist, und plant die naechste.
 * @param   w    Ueberwachung
 * @param   now  aktuelle Zeit in ms (CLOCK_MONOTONIC)
 * @return  Sekunden seit dem letzten Wert, 0 = keine Meldung faellig
*******************************************************************************/
long watch_due(Watch *w, long long now);

/*******************************************************************************
 * @brief   Liefert die Zeit seit dem letzten neuen Wert, anfangs seit dem
 *          Programmstart, abgerundet auf ganze WATCH_IDLE_STEP_S.
 * @param   w    Ueberwachung
 * @param   now  aktuelle Zeit in ms (CLOCK_MONOTONIC)
 * @return  0, 60, 120, ... Sekunden
*******************************************************************************/
long watch_idle(const Watch *w, long long now);

/*******************************************************************************
 * @brief   Oeffnet das Kernel-Log (/dev/kmsg). Schreiben darf dort
 *          ueblicherweise nur root. Als Dienst laeuft mqdisplay ohne
 *          root, dann oeffnet systemd das Kernel-Log und uebergibt es.
 * @return  Dateideskriptor oder -1 (errno gesetzt)
*******************************************************************************/
int watch_open_klog(void);

/*******************************************************************************
 * @brief   Gibt eine Warnung auf stderr und im Kernel-Log aus.
 * @param   klog  Ergebnis von watch_open_klog(), -1 = nur stderr
 * @param   text  Meldung ohne Zeilenende
*******************************************************************************/
void watch_report(int klog, const char *text);

#endif /* MQD_WATCH_H */
