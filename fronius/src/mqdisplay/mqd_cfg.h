/*******************************************************************************
 * @file    mqd_cfg.h
 * @brief   Konfiguration von mqdisplay (mqdisplay.cfg).
 *
 * @code
 * [Settings]
 * WantedIDs          = 36, 17      ; nur diese IDs ausgeben
 * WantedDisplayNames = Netzleistung ; nur diese DisplayNames ausgeben
 *
 * [MQTT]
 * Host        = localhost
 * Port        = 1883
 * TopicPrefix = fronius/meter      ; wie in frpoll.cfg
 * ClientId    = mqdisplay
 * Keepalive   = 60
 *
 * [I2C]
 * Bus = 1                          ; /dev/i2c-1
 * ; eine Zeile je Pico-Display: am USB DeviceSerial (16 Hexziffern, siehe
 * ; picoload -s), am I2C-Bus DeviceAddr (auch dezimal). DeviceName steht in
 * ; Meldungen, DeviceID ist rein informativ.
 * DeviceID=1, DeviceName=ObenLinks,  DeviceSerial=E6611C08CB918622
 * DeviceID=2, DeviceName=ObenRechts, DeviceAddr=0x20
 *
 * [Identifiers]
 * ; <ID>, <FroniusName>, <FormatStr>, <DisplayName>, <Umrechnung>
 * 36, PowerReal_P_Sum, %.1f W, Netzleistung
 * @endcode
 *
 * Steht derselbe Pico mit DeviceSerial und mit seiner I2C-Adresse in der cfg,
 * gilt die Zeile mit DeviceSerial, die andere wird gemeldet und ignoriert.
 *
 * [Identifiers] erzeugt und aktualisiert frpoll -w mqdisplay.cfg; die
 * anderen Abschnitte bleiben dabei erhalten. Erweitern: Feld in MqdConfig
 * und Eintrag in keys[] (mqd_cfg.c).
*******************************************************************************/
#ifndef MQD_CFG_H
#define MQD_CFG_H

#include "display.h"
#include "idfile.h"
#include "selection.h"

#define MQD_MAX_HOST  128   /**< Maximale Laenge eines Hostnamens */
#define MQD_MAX_TOPIC 128   /**< Maximale Laenge von TopicPrefix  */
#define MQD_MAX_ID    64    /**< Maximale Laenge von ClientId     */

/** Gesamte Konfiguration von mqdisplay. */
typedef struct {
    Selection wanted;                       /**< [Settings] WantedIDs und
                                                 WantedDisplayNames       */
    char      mqtt_host[MQD_MAX_HOST];      /**< [MQTT] Host              */
    int       mqtt_port;                    /**< [MQTT] Port              */
    char      topic_prefix[MQD_MAX_TOPIC];  /**< [MQTT] TopicPrefix       */
    char      client_id[MQD_MAX_ID];        /**< [MQTT] ClientId          */
    int       keepalive;                    /**< [MQTT] Keepalive in s    */
    int        i2c_bus;                     /**< [I2C] Bus                */
    DisplayCfg displays[DISP_MAX];          /**< [I2C] DeviceAddr und
                                                 DeviceSerial             */
    int        display_count;               /**< Anzahl Displays          */
    IdList    ids;                          /**< [Identifiers]            */
} MqdConfig;

/*******************************************************************************
 * @brief   Setzt die Standardwerte (keine Auswahl, Broker
 *          localhost:1883, TopicPrefix fronius/meter, ClientId mqdisplay,
 *          Keepalive 60, I2C-Bus 1, keine Displays, keine Identifiers).
 * @param   cfg  Konfiguration
*******************************************************************************/
void mqd_cfg_defaults(MqdConfig *cfg);

/*******************************************************************************
 * @brief   Liest alle Abschnitte einschliesslich [Identifiers] und
 *          prueft alle FormatStr und Umrechnungen. Eine ungueltige
 *          Umrechnung ist ein Fehler.
 * @param   path      Dateiname
 * @param   cfg       Konfiguration, vorher mit mqd_cfg_defaults() vorbelegen
 * @param   required  1: fehlende Datei ist ein Fehler; 0: Warnung, Standardwerte
 * @return  0 bei Erfolg, -1 bei Fehler
*******************************************************************************/
int mqd_cfg_load(const char *path, MqdConfig *cfg, int required);

#endif /* MQD_CFG_H */
