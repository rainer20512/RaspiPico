/*******************************************************************************
 * @file    mqtt.h
 * @brief   Duenne Huelle um libmosquitto fuer frpoll und mqdisplay.
 *
 * Single-threaded: mqtt_service() muss regelmaessig aufgerufen werden
 * (z.B. waehrend der Wartezeit zwischen zwei Zyklen). Dort wird die
 * Verbindung bedient und bei Abbruch wiederhergestellt
 * (Wartezeit 1 s, 2 s, 4 s ... bis 30 s), empfangene Nachrichten werden
 * an den Callback aus mqtt_set_message_cb() uebergeben.
 * Ist ein Status-Topic angegeben, wird dort "online" veroeffentlicht; als
 * Last Will ist "offline" hinterlegt (beides retained).
*******************************************************************************/
#ifndef MQTT_H
#define MQTT_H

/** Undurchsichtiger Verbindungs-Kontext. */
typedef struct MqttClient MqttClient;

/** Callback fuer empfangene Nachrichten; payload ist nullterminiert. retained
    ist 1, wenn der Broker einen vorgehaltenen (alten) Wert nachliefert. */
typedef void (*MqttMessageCb)(void *user, const char *topic, const char *payload, int retained);

#define MQTT_MAX_SUBS 8     /**< Maximale Anzahl Abonnements */

/*******************************************************************************
 * @brief   Legt den Kontext an und versucht den ersten Verbindungsaufbau.
 *          Ist der Broker nicht erreichbar, versucht mqtt_service() es weiter.
 * @param   host          Broker
 * @param   port          Port
 * @param   client_id     Client-Kennung
 * @param   keepalive     Keepalive in Sekunden
 * @param   status_topic  Topic fuer online/offline, NULL = kein Status
 * @return  Kontext oder NULL bei schwerem Fehler (Meldung auf stderr)
*******************************************************************************/
MqttClient *mqtt_open(const char *host, int port, const char *client_id,
                      int keepalive, const char *status_topic);

/*******************************************************************************
 * @brief   Bedient die Verbindung (senden, empfangen, Keepalive,
 *          Neuaufbau) fuer die angegebene Zeit.
 * @param   c   Kontext
 * @param   ms  Dauer in Millisekunden (0 = nur einmal kurz)
*******************************************************************************/
void mqtt_service(MqttClient *c, int ms);

/*******************************************************************************
 * @brief   Prueft, ob die Verbindung zum Broker steht.
 * @param   c  Kontext
 * @return  1 wenn verbunden, sonst 0
*******************************************************************************/
int mqtt_is_connected(MqttClient *c);

/*******************************************************************************
 * @brief   Veroeffentlicht eine Nachricht (QoS 0).
 * @param   c        Kontext
 * @param   topic    Topic
 * @param   payload  Inhalt als String
 * @param   retain   1 = Broker haelt die Nachricht vor
 * @return  0 bei Erfolg, -1 bei Fehler (z.B. nicht verbunden)
*******************************************************************************/
int mqtt_publish(MqttClient *c, const char *topic, const char *payload, int retain);

/*******************************************************************************
 * @brief   Setzt den Callback fuer empfangene Nachrichten.
 * @param   c     Kontext
 * @param   cb    Callback (NULL = keiner)
 * @param   user  wird unveraendert an cb uebergeben
*******************************************************************************/
void mqtt_set_message_cb(MqttClient *c, MqttMessageCb cb, void *user);

/*******************************************************************************
 * @brief   Abonniert ein Topic (QoS 0, Platzhalter + und # erlaubt). Das
 *          Abonnement wird nach jedem (Neu-)Aufbau der Verbindung erneuert.
 * @param   c      Kontext
 * @param   topic  Topic-Filter, z.B. "fronius/meter/#"
 * @return  0 bei Erfolg, -1 wenn schon MQTT_MAX_SUBS Abonnements bestehen
*******************************************************************************/
int mqtt_subscribe(MqttClient *c, const char *topic);

/*******************************************************************************
 * @brief   Meldet "offline" (falls Status-Topic), trennt die Verbindung
 *          und gibt alles frei.
 * @param   c  Kontext (darf NULL sein)
*******************************************************************************/
void mqtt_close(MqttClient *c);

#endif /* MQTT_H */
