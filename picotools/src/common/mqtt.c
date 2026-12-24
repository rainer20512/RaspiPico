/*******************************************************************************
 * @file    mqtt.c
 * @brief   Duenne Huelle um libmosquitto fuer frpoll und mqdisplay.
*******************************************************************************/
#include "mqtt.h"

#include <mosquitto.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>

/** Verbindungs-Kontext. */
struct MqttClient {
    struct mosquitto *mosq;             /**< libmosquitto-Handle          */
    volatile int      connected;        /**< 1 nach erfolgreichem CONNACK */
    char              status_topic[160];/**< Topic fuer online/offline    */
    char              host[128];        /**< Broker                       */
    int               port;             /**< Port                         */
    int               keepalive;        /**< Keepalive in Sekunden        */
    int               ever_connected;   /**< 1 nach erstem Verbindungsaufbau */
    int               backoff;          /**< aktuelle Wartezeit in s      */
    time_t            next_try;         /**< naechster Verbindungsversuch */
    int               reported;         /**< Fehler schon gemeldet        */
    MqttMessageCb     on_msg;           /**< Callback fuer Nachrichten    */
    void             *on_msg_user;      /**< Daten fuer on_msg            */
    char              subs[MQTT_MAX_SUBS][160]; /**< Abonnements          */
    int               sub_count;        /**< Anzahl Abonnements           */
};

/*******************************************************************************
 * @brief   Callback von libmosquitto nach dem Verbindungsaufbau.
 * @param   mosq  Handle
 * @param   obj   MqttClient
 * @param   rc    0 = Erfolg, sonst Ablehnungsgrund
*******************************************************************************/
static void on_connect(struct mosquitto *mosq, void *obj, int rc)
{
    MqttClient *c = obj;
    if (rc == 0) {
        c->connected = 1;
        c->ever_connected = 1;
        c->backoff = 1;
        c->reported = 0;
        fprintf(stderr, "MQTT: verbunden mit %s:%d\n", c->host, c->port);
        if (c->status_topic[0])
            mosquitto_publish(mosq, NULL, c->status_topic, 6, "online", 0, true);
        for (int i = 0; i < c->sub_count; i++)
            mosquitto_subscribe(mosq, NULL, c->subs[i], 0);
    } else {
        fprintf(stderr, "MQTT: Verbindung abgelehnt: %s\n", mosquitto_connack_string(rc));
    }
}

/*******************************************************************************
 * @brief   Callback von libmosquitto fuer eine empfangene Nachricht.
 * @param   mosq  Handle (unbenutzt)
 * @param   obj   MqttClient
 * @param   msg   Nachricht
*******************************************************************************/
static void on_message(struct mosquitto *mosq, void *obj,
                       const struct mosquitto_message *msg)
{
    (void)mosq;
    MqttClient *c = obj;
    if (!c->on_msg || !msg->topic) return;

    char payload[256];
    int len = msg->payloadlen;
    if (len < 0) len = 0;
    if (len > (int)sizeof payload - 1) len = (int)sizeof payload - 1;
    if (len > 0) memcpy(payload, msg->payload, (size_t)len);
    payload[len] = '\0';
    c->on_msg(c->on_msg_user, msg->topic, payload, msg->retain);
}

/*******************************************************************************
 * @brief   Callback von libmosquitto nach dem Verbindungsabbruch.
 * @param   mosq  Handle (unbenutzt)
 * @param   obj   MqttClient
 * @param   rc    0 = gewollt getrennt, sonst unerwartet
*******************************************************************************/
static void on_disconnect(struct mosquitto *mosq, void *obj, int rc)
{
    (void)mosq;
    MqttClient *c = obj;
    if (c->connected && rc != 0)
        fprintf(stderr, "MQTT: Verbindung verloren, versuche Neuaufbau\n");
    c->connected = 0;
    c->next_try = 0;        /* sofort neu versuchen */
}

/*******************************************************************************
 * @brief   Legt den Kontext an und versucht den ersten Verbindungsaufbau.
 * @see     mqtt.h
*******************************************************************************/
MqttClient *mqtt_open(const char *host, int port, const char *client_id,
                      int keepalive, const char *status_topic)
{
    mosquitto_lib_init();

    MqttClient *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    snprintf(c->status_topic, sizeof c->status_topic, "%s", status_topic ? status_topic : "");
    snprintf(c->host, sizeof c->host, "%s", host);
    c->port = port;

    c->mosq = mosquitto_new(client_id, true, c);
    if (!c->mosq) {
        fprintf(stderr, "MQTT: mosquitto_new fehlgeschlagen\n");
        free(c);
        return NULL;
    }
    mosquitto_connect_callback_set(c->mosq, on_connect);
    mosquitto_disconnect_callback_set(c->mosq, on_disconnect);
    mosquitto_message_callback_set(c->mosq, on_message);
    if (c->status_topic[0])
        mosquitto_will_set(c->mosq, c->status_topic, 7, "offline", 0, true);
    c->keepalive = keepalive;
    c->backoff = 1;
    c->next_try = 0;
    mqtt_service(c, 0);     /* erster Verbindungsversuch */
    return c;
}

/*******************************************************************************
 * @brief   Versucht einen (Neu-)Aufbau der Verbindung, wenn die Wartezeit
 *          abgelaufen ist (1 s, 2 s, 4 s ... bis 30 s).
 * @param   c  Kontext
*******************************************************************************/
static void try_connect(MqttClient *c)
{
    time_t now = time(NULL);
    if (now < c->next_try) return;

    int rc = c->ever_connected ? mosquitto_reconnect(c->mosq)
                               : mosquitto_connect(c->mosq, c->host, c->port, c->keepalive);
    if (rc == MOSQ_ERR_SUCCESS) return;     /* CONNACK kommt in mosquitto_loop() */

    if (!c->reported) {
        fprintf(stderr, "MQTT: %s:%d nicht erreichbar (%s), versuche es weiter\n",
                c->host, c->port, mosquitto_strerror(rc));
        c->reported = 1;
    }
    c->next_try = now + c->backoff;
    if (c->backoff < 30) c->backoff = c->backoff * 2 > 30 ? 30 : c->backoff * 2;
}

/*******************************************************************************
 * @brief   Bedient die Verbindung fuer die angegebene Zeit.
 * @see     mqtt.h
*******************************************************************************/
void mqtt_service(MqttClient *c, int ms)
{
    struct timespec start, now;
    clock_gettime(CLOCK_MONOTONIC, &start);
    for (;;) {
        clock_gettime(CLOCK_MONOTONIC, &now);
        long elapsed = (now.tv_sec - start.tv_sec) * 1000L + (now.tv_nsec - start.tv_nsec) / 1000000L;
        long left = ms - elapsed;
        int slice = left > 100 ? 100 : (left > 0 ? (int)left : 0);

        /* kehrt sofort zurueck, solange noch Daten zu senden sind */
        int rc = mosquitto_loop(c->mosq, slice, 1);
        if (rc != MOSQ_ERR_SUCCESS) {
            if (c->connected) {
                fprintf(stderr, "MQTT: Verbindung verloren, versuche Neuaufbau\n");
                c->connected = 0;
            }
            try_connect(c);
            if (slice > 0) usleep((useconds_t)slice * 1000);
        }
        if (left <= 0) break;
    }
}

/*******************************************************************************
 * @brief   Prueft, ob die Verbindung zum Broker steht.
 * @see     mqtt.h
*******************************************************************************/
int mqtt_is_connected(MqttClient *c)
{
    return c && c->connected;
}

/*******************************************************************************
 * @brief   Veroeffentlicht eine Nachricht (QoS 0).
 * @see     mqtt.h
*******************************************************************************/
int mqtt_publish(MqttClient *c, const char *topic, const char *payload, int retain)
{
    if (!c || !c->connected) return -1;
    int rc = mosquitto_publish(c->mosq, NULL, topic, (int)strlen(payload), payload, 0, retain != 0);
    return rc == MOSQ_ERR_SUCCESS ? 0 : -1;
}

/*******************************************************************************
 * @brief   Setzt den Callback fuer empfangene Nachrichten.
 * @see     mqtt.h
*******************************************************************************/
void mqtt_set_message_cb(MqttClient *c, MqttMessageCb cb, void *user)
{
    c->on_msg = cb;
    c->on_msg_user = user;
}

/*******************************************************************************
 * @brief   Abonniert ein Topic.
 * @see     mqtt.h
*******************************************************************************/
int mqtt_subscribe(MqttClient *c, const char *topic)
{
    if (c->sub_count >= MQTT_MAX_SUBS) return -1;
    snprintf(c->subs[c->sub_count++], sizeof c->subs[0], "%s", topic);
    if (c->connected) mosquitto_subscribe(c->mosq, NULL, topic, 0);
    return 0;
}

/*******************************************************************************
 * @brief   Meldet "offline", trennt die Verbindung und gibt alles frei.
 * @see     mqtt.h
*******************************************************************************/
void mqtt_close(MqttClient *c)
{
    if (!c) return;
    if (c->connected && c->status_topic[0]) {
        mosquitto_publish(c->mosq, NULL, c->status_topic, 7, "offline", 0, true);
    }
    mqtt_service(c, 300);   /* ausstehende Nachrichten senden */
    mosquitto_disconnect(c->mosq);
    mosquitto_destroy(c->mosq);
    mosquitto_lib_cleanup();
    free(c);
}
