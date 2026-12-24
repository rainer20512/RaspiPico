/*******************************************************************************
 * @file    pico_i2c.h
 * @brief   I2C-Protokoll zwischen Raspi (Master) und Pico-Display (Slave).
 *
 * Entstanden aus packager.c/i2c_io.c des i2crunner. Unterschiede: keine
 * globalen Variablen, die Adresse wird bei jedem Aufruf uebergeben (mehrere
 * Picos an einem Bus), jeder Fehler kommt als Rueckgabewert zurueck.
 * Gegenstueck auf dem Pico: DualCore/XML/i2c_specs.h und xml_feeder.c.
 * Mit einem PicoBus aus pico_usb.h laeuft dasselbe Protokoll ueber USB.
 *
 * Paket Raspi -> Pico, immer in einer einzigen I2C-Uebertragung:
 * @code
 * Byte 0    Laenge der Nutzdaten (ohne Byte 0 und 1), max. 64
 * Byte 1    Kommando
 * ab 2      Nutzdaten
 * @endcode
 * Antwort Pico -> Raspi: erst 2 Byte lesen (Laenge, Flags), danach in einer
 * zweiten Uebertragung die Daten. Alle Zahlen sind Little Endian.
 *
 * Kommando PICO_CMD_SET_DP (0x23), "Datenpunkt setzen", ab Slave 1.2:
 * @code
 * Byte 0    4 + n
 * Byte 1    0x23
 * Byte 2-3  DP_Id, uint16 (die ID aus GET_DP, nicht die laufende Nummer)
 * Byte 4    Werttyp: 6 = GUI_INT32, 7 = GUI_STRING
 * Byte 5    n = Laenge des Werts: 4 bei GUI_INT32, 0..15 bei GUI_STRING
 * ab 6      Wert: int32 (Zweierkomplement) oder Text ohne Nullbyte
 * @endcode
 * Das Kommando hat keine eigene Antwort. Der Pico meldet BUSY, bis der Wert
 * an Core1 uebergeben ist; der Master wartet vor jedem weiteren Kommando auf
 * "nicht BUSY". Fehler (unbekannte ID, falscher Typ) meldet der Pico als
 * Text, den der Master mit der naechsten Statusabfrage abholt.
*******************************************************************************/
#ifndef PICO_I2C_H
#define PICO_I2C_H

#include <stddef.h>
#include <stdint.h>

#define PICO_CMD_PARSER_RESET 0x10  /**< XML-Parser zuruecksetzen         */
#define PICO_CMD_QRY_STATUS   0x11  /**< Status abfragen                  */
#define PICO_CMD_QRY_VERSION  0x20  /**< Version abfragen                 */
#define PICO_CMD_QRY_DPINFO   0x21  /**< Anzahl der Datenpunkte abfragen  */
#define PICO_CMD_GET_DP       0x22  /**< Beschreibung von Datenpunkten    */
#define PICO_CMD_SET_DP       0x23  /**< Datenpunkt setzen (ab Slave 1.2) */
#define PICO_CMD_RAW_DATA     0x55  /**< Text fuer den XML-Parser         */

#define PICO_FLAG_BUSY        0x01  /**< Slave ist beschaeftigt           */
#define PICO_FLAG_HASDATA     0x02  /**< Slave hat Daten                  */

#define PICO_NAME_LEN         16    /**< Datenpunktname mit Nullbyte      */
#define PICO_TEXT_MAX         15    /**< laengster Textwert ohne Nullbyte */
#define PICO_MAX_DPS          64    /**< Maximale Anzahl Datenpunkte      */

/** Version als eine Zahl, wie XML_PARSER_VERSION_BIN auf dem Pico. */
#define PICO_VERSION(maj, min, bld) (((maj) << 10) | ((min) << 5) | (bld))
#define PICO_VER_MAJOR(v)     ((v) >> 10)           /**< Hauptversion  */
#define PICO_VER_MINOR(v)     (((v) >> 5) & 0x1f)   /**< Unterversion  */
#define PICO_VER_BUILD(v)     ((v) & 0x1f)          /**< Build         */

/** Aelteste passende Firmware, sie kennt als erste "Datenpunkt setzen". */
#define PICO_MIN_VERSION      PICO_VERSION(1, 2, 0)

/** Rueckgabewerte. */
enum {
    PICO_OK        =  0,    /**< Erfolg                                  */
    PICO_ERR_IO    = -1,    /**< keine oder unvollstaendige Uebertragung */
    PICO_ERR_BUSY  = -2,    /**< Slave wird nicht fertig                 */
    PICO_ERR_PROTO = -3     /**< Antwort ist nicht plausibel             */
};

/** Datentypen eines Datenpunkts (XML_Datatype_Enum auf dem Pico). */
enum {
    PICO_T_UINT8 = 0, PICO_T_UINT16 = 1, PICO_T_RGB888 = 2, PICO_T_UINT32 = 3,
    PICO_T_INT8  = 4, PICO_T_INT16  = 5, PICO_T_INT32  = 6, PICO_T_STRING = 7
};

/** Beschreibung eines Datenpunkts. */
typedef struct {
    uint16_t id;                    /**< eindeutige ID          */
    uint16_t type;                  /**< Datentyp, PICO_T_...   */
    char     name[PICO_NAME_LEN];   /**< Name aus der XML-Datei */
} PicoDp;

/** Uebertragungsfunktionen, austauschbar fuer USB und Tests. Rueckgabe 0 oder -1.
    lock, unlock und close duerfen NULL sein, dann gilt flock() und close() auf
    PicoBus.fd. */
typedef struct {
    int (*write)(void *ctx, int addr, const uint8_t *data, size_t len);
    int (*read)(void *ctx, int addr, uint8_t *data, size_t len);
    int  checked;               /**< 1 = Pakete haben eine Pruefsumme: nichts
                                     wiederholen, keine Pause vor den Daten  */
    int  (*lock)(void *ctx);    /**< sperren, ohne zu warten                 */
    void (*unlock)(void *ctx);  /**< wieder freigeben                        */
    void (*close)(void *ctx);   /**< schliessen                              */
} PicoIo;

/** I2C-Bus oder USB-Verbindung. */
typedef struct {
    int           fd;       /**< Geraet, -1 = geschlossen         */
    const PicoIo *io;       /**< Uebertragungsfunktionen          */
    void         *ctx;      /**< wird an io uebergeben            */
} PicoBus;

/** Empfaenger fuer Meldungen des Pico; text ist nullterminiert. */
typedef void (*PicoTextCb)(void *user, const char *text);

/*******************************************************************************
 * @brief   Oeffnet /dev/i2c-n.
 * @param   bus  Ergebnis
 * @param   n    Nummer des Busses
 * @return  0 bei Erfolg, -1 bei Fehler (errno gesetzt)
*******************************************************************************/
int pico_open(PicoBus *bus, int n);

/*******************************************************************************
 * @brief   Schliesst den Bus.
 * @param   bus  Bus
*******************************************************************************/
void pico_close(PicoBus *bus);

/*******************************************************************************
 * @brief   Sperrt den Bus gegen andere Programme (flock auf das Geraet),
 *          ohne zu warten. Wirkt nur, wenn alle Programme die Sperre nutzen.
 * @param   bus  Bus
 * @return  0 bei Erfolg, -1 wenn ein anderes Programm den Bus haelt
*******************************************************************************/
int pico_lock(PicoBus *bus);

/*******************************************************************************
 * @brief   Gibt den Bus wieder frei.
 * @param   bus  Bus
*******************************************************************************/
void pico_unlock(PicoBus *bus);

/*******************************************************************************
 * @brief   Wartet, bis der Pico bereit ist, und holt dabei seine Meldungen ab.
 * @param   bus         Bus
 * @param   addr        7-Bit-Adresse
 * @param   timeout_ms  laengste Wartezeit
 * @param   cb          Empfaenger fuer Meldungen, darf NULL sein
 * @param   user        wird an cb uebergeben
 * @return  PICO_OK, PICO_ERR_IO, PICO_ERR_BUSY oder PICO_ERR_PROTO
*******************************************************************************/
int pico_wait_idle(PicoBus *bus, int addr, int timeout_ms, PicoTextCb cb, void *user);

/*******************************************************************************
 * @brief   Fragt die Version ab.
 * @param   bus      Bus
 * @param   addr     7-Bit-Adresse
 * @param   version  Ergebnis, siehe PICO_VERSION
 * @return  PICO_OK oder PICO_ERR_...
*******************************************************************************/
int pico_get_version(PicoBus *bus, int addr, int *version);

/*******************************************************************************
 * @brief   Prueft, ob die Firmware passt.
 * @param   version  Version aus pico_get_version()
 * @return  1 ab PICO_MIN_VERSION mit gleicher Hauptversion, sonst 0
*******************************************************************************/
int pico_version_ok(int version);

/*******************************************************************************
 * @brief   Setzt den XML-Parser zurueck. Der Pico ist danach BUSY, bis das
 *          erledigt ist. Das Layout auf dem Display bleibt.
 * @param   bus   Bus
 * @param   addr  7-Bit-Adresse
 * @return  PICO_OK oder PICO_ERR_IO
*******************************************************************************/
int pico_reset_parser(PicoBus *bus, int addr);

/*******************************************************************************
 * @brief   Schickt ein Stueck Text an den XML-Parser. Der Pico muss bereit
 *          sein.
 * @param   bus   Bus
 * @param   addr  7-Bit-Adresse
 * @param   text  Text ohne das Zeichen 0x04
 * @param   len   Laenge, 1 bis 64
 * @return  PICO_OK oder PICO_ERR_IO
*******************************************************************************/
int pico_send_xml(PicoBus *bus, int addr, const char *text, size_t len);

/*******************************************************************************
 * @brief   Liest die Liste der Datenpunkte. Der Pico muss bereit sein.
 * @param   bus   Bus
 * @param   addr  7-Bit-Adresse
 * @param   dps   Ergebnis
 * @param   max   Groesse von dps, weitere Datenpunkte werden weggelassen
 * @return  Anzahl (0 = kein Layout geladen) oder PICO_ERR_...
*******************************************************************************/
int pico_get_dps(PicoBus *bus, int addr, PicoDp *dps, int max);

/*******************************************************************************
 * @brief   Setzt einen Datenpunkt auf eine Zahl. Der Pico muss bereit sein.
 * @param   bus    Bus
 * @param   addr   7-Bit-Adresse
 * @param   id     ID des Datenpunkts
 * @param   value  Wert
 * @return  PICO_OK oder PICO_ERR_IO
*******************************************************************************/
int pico_set_int(PicoBus *bus, int addr, uint16_t id, int32_t value);

/*******************************************************************************
 * @brief   Setzt einen Datenpunkt auf einen Text. Der Pico muss bereit sein.
 * @param   bus   Bus
 * @param   addr  7-Bit-Adresse
 * @param   id    ID des Datenpunkts
 * @param   text  Text, wird nach PICO_TEXT_MAX Byte abgeschnitten
 * @return  PICO_OK oder PICO_ERR_IO
*******************************************************************************/
int pico_set_text(PicoBus *bus, int addr, uint16_t id, const char *text);

#endif /* PICO_I2C_H */
