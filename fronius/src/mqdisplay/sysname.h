/*******************************************************************************
 * @file    sysname.h
 * @brief   Systemnamen: Werte, die mqdisplay selbst liefert.
 *
 * Ein Systemname beginnt mit '$' und steht in [Identifiers] an der Stelle
 * des FroniusNamens. Er kommt nicht aus MQTT und gilt ueberall:
 * @code
 * 48, $UNIXTIME, %H, HOUR
 * 51, $IDLETIME, , MQTTDEAD, outval=(inval >= 300 ? 1 : 0)
 * @endcode
 *
 * - $UNIXTIME: Systemzeit in Sekunden wie time(). Ein FormatStr ist hier ein
 *   Format von strftime() und liefert die Ortszeit, auch mit mehreren
 *   Umwandlungen ("%H:%M"). Das Ergebnis ist der Wert, "%H" geht deshalb
 *   auch an Zahlen-Datenpunkte. Namen von Tagen und Monaten sind englisch.
 * - $IDLETIME: Sekunden ohne neue Werte per MQTT in Schritten von
 *   WATCH_IDLE_STEP_S (siehe watch_idle()). Der FormatStr wirkt wie bei
 *   allen anderen Werten.
*******************************************************************************/
#ifndef MQD_SYSNAME_H
#define MQD_SYSNAME_H

#include <stddef.h>

/** Art eines Namens in [Identifiers]. */
typedef enum {
    SYS_UNIXTIME,               /**< $UNIXTIME                          */
    SYS_IDLETIME,               /**< $IDLETIME                          */
    SYS_COUNT,                  /**< Anzahl der Systemnamen             */
    SYS_UNKNOWN,                /**< beginnt mit '$', ist aber keiner   */
    SYS_NONE                    /**< FroniusName                        */
} SysName;

/*******************************************************************************
 * @brief   Bestimmt die Art eines Namens (Gross-/Kleinschreibung zaehlt).
 * @param   name  Name aus [Identifiers]
 * @return  Art
*******************************************************************************/
SysName sysname_find(const char *name);

/*******************************************************************************
 * @brief   Liefert den Text eines Systemnamens.
 * @param   sys  SYS_UNIXTIME oder SYS_IDLETIME
 * @return  Name mit '$'
*******************************************************************************/
const char *sysname_text(SysName sys);

/*******************************************************************************
 * @brief   Prueft ein Format fuer strftime(). Mindestens eine Umwandlung muss
 *          vorkommen.
 * @param   fmt  FormatStr
 * @return  0 wenn gueltig, -1 wenn nicht
*******************************************************************************/
int sysname_time_check(const char *fmt);

/*******************************************************************************
 * @brief   Formatiert eine Zeit als Ortszeit.
 * @param   fmt   gueltiges Format fuer strftime()
 * @param   unix_time  Sekunden seit 1.1.1970 UTC
 * @param   out   Ergebnis, "" wenn es nicht passt
 * @param   size  Groesse von out
*******************************************************************************/
void sysname_time_format(const char *fmt, long long unix_time, char *out, size_t size);

#endif /* MQD_SYSNAME_H */