/*******************************************************************************
 * @file    frpoll_cfg.h
 * @brief   Konfiguration von frpoll (frpoll.cfg).
 *
 * @code
 * [Settings]
 * Host        = 192.168.1.30   ; Wechselrichter
 * Interval    = 10             ; Abfrageintervall in s (-d hat Vorrang)
 *
 * [MQTT]
 * Host        = localhost      ; Broker
 * Port        = 1883
 * TopicPrefix = fronius/meter  ; Topic = <TopicPrefix>/<FroniusName>
 * ClientId    = frpoll
 * Retain      = 1              ; letzte Werte beim Broker vorhalten
 * Keepalive   = 60
 * @endcode
 *
 * Der Abschnitt [Identifiers] darf in derselben Datei stehen; frpoll
 * selbst ignoriert ihn. Erweitern: Feld in FrpollConfig und Eintrag in
 * keys[] (frpoll_cfg.c).
*******************************************************************************/
#ifndef FRPOLL_CFG_H
#define FRPOLL_CFG_H

#define FRPOLL_MAX_HOST  128    /**< Maximale Laenge eines Hostnamens */
#define FRPOLL_MAX_TOPIC 128    /**< Maximale Laenge von TopicPrefix  */
#define FRPOLL_MAX_ID    64     /**< Maximale Laenge von ClientId     */
#define FRPOLL_DEFAULT_CFG_INTERVAL 10 /**< Interval ohne Eintrag und ohne -d */

/** Gesamte Konfiguration von frpoll. */
typedef struct {
    char inverter_host[FRPOLL_MAX_HOST];    /**< [Settings] Host          */
    int  interval;                          /**< [Settings] Interval in s */
    char mqtt_host[FRPOLL_MAX_HOST];        /**< [MQTT] Host              */
    int  mqtt_port;                         /**< [MQTT] Port              */
    char topic_prefix[FRPOLL_MAX_TOPIC];    /**< [MQTT] TopicPrefix       */
    char client_id[FRPOLL_MAX_ID];          /**< [MQTT] ClientId          */
    int  retain;                            /**< [MQTT] Retain (0/1)      */
    int  keepalive;                         /**< [MQTT] Keepalive in s    */
} FrpollConfig;

/*******************************************************************************
 * @brief   Setzt die Standardwerte (WR 192.168.1.30, Interval 10 s, Broker localhost:1883,
 *          TopicPrefix fronius/meter, ClientId frpoll, Retain 1,
 *          Keepalive 60).
 * @param   cfg  Konfiguration
*******************************************************************************/
void frpoll_cfg_defaults(FrpollConfig *cfg);

/*******************************************************************************
 * @brief   Liest die Konfigurationsdatei.
 * @param   path      Dateiname
 * @param   cfg       Konfiguration, vorher mit frpoll_cfg_defaults() vorbelegen
 * @param   required  1: fehlende Datei ist ein Fehler; 0: Warnung, Standardwerte
 * @return  0 bei Erfolg, -1 bei Fehler
*******************************************************************************/
int frpoll_cfg_load(const char *path, FrpollConfig *cfg, int required);

#endif /* FRPOLL_CFG_H */
