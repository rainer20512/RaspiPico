/*******************************************************************************
 * @file    display.h
 * @brief   Schickt Werte als Datenpunkte an die Pico-Displays.
 *
 * Welche Werte ein Display bekommt, bestimmt die <datapointlist> der
 * XML-Datei, die auf dem Pico geladen ist: Der Name eines Datenpunkts muss
 * gleich dem DisplayName in [Identifiers] sein (Gross-/Kleinschreibung
 * zaehlt, max. 15 Zeichen). Gesendet wird genau das, was in der cfg steht:
 *
 * - Text (z.B. property="caption"): der mit FormatStr formatierte Wert,
 *   max. 15 Zeichen
 * - ganze Zahl (z.B. property="curval") und Farbe (GUI_RGB888, 0xRRGGBB):
 *   das Ergebnis der Umrechnung, ohne Umrechnung der ganzzahlige Teil. Mit
 *   scalefactor=2 wird aus 0.576 die Zahl 58, im Label passt dazu
 *   scaler="-2" formatstr="%d.%02d".
 * - Passt es nicht zusammen, wird nichts gesendet, sondern der Grund auf
 *   stderr gemeldet: FormatStr bei einer Zahl oder Farbe, keine Zahl, Wert
 *   ausserhalb des Datentyps.
 *
 * Jeder Pico wird fuer sich behandelt. Displays mit DeviceSerial haben eine
 * eigene USB-Verbindung und werden in einem eigenen Thread bedient, alle
 * Displays mit DeviceAddr teilen sich den I2C-Bus und einen weiteren Thread.
 * Ein langsames oder fehlendes Display haelt deshalb nur die anderen am
 * selben I2C-Bus kurz auf. Das Layout laedt mqdisplay nicht selbst.
 *
 * Threads: Der Hauptthread aendert die Werte und merkt Aenderungen vor, die
 * anderen lesen beides und fuehren die Liste der Datenpunkte. Alles Gemeinsame
 * schuetzt displays_lock(). Waehrend einer Uebertragung ist es nicht gesperrt.
 *
 * Alle Werte werden einmal gesendet, wenn ein Display bereit wird: beim
 * Programmstart, nach einem Reset des Pico, sobald das Layout wieder da ist,
 * nach einem Ausfall und wenn i2csetup ein Layout geladen hat. Danach gehen
 * nur geaenderte Werte hinaus. Damit ein
 * Reset auch auffaellt, wenn sich kein Wert aendert, wird spaetestens alle
 * DISP_CHECK_S Sekunden die Liste der Datenpunkte gelesen.
*******************************************************************************/
#ifndef MQD_DISPLAY_H
#define MQD_DISPLAY_H

#include "pico_i2c.h"
#include "pico_usb.h"

#include <pthread.h>

#define DISP_MAX        (117 + PICO_USB_MAX)    /**< Maximale Anzahl Displays: eines
                                     je erlaubter I2C-Adresse (0x03..0x77),
                                     dazu die am USB                     */
#define DISP_MAX_NAME   32      /**< Maximale Laenge eines Displaynamens */
#define DISP_CHECK_S    5       /**< spaetestens so oft den Pico pruefen, in s */

/** Ein Display aus der cfg-Datei, Zeile "DeviceID=..., ..." in [I2C]. */
typedef struct {
    char name[DISP_MAX_NAME];   /**< Name fuer Meldungen        */
    int  address;               /**< I2C-Adresse, bei USB aus der ID berechnet */
    char serial[PICO_ID_LEN];   /**< ID des Pico am USB, leer = I2C */
} DisplayCfg;

/** Zustand eines Displays. */
typedef enum {
    DISP_NEW,                   /**< noch nicht angesprochen            */
    DISP_MISSING,               /**< kein Pico mit dieser ID am USB     */
    DISP_OFFLINE,               /**< antwortet nicht                    */
    DISP_OLD_FIRMWARE,          /**< kennt "Datenpunkt setzen" nicht    */
    DISP_NO_LAYOUT,             /**< meldet 0 Datenpunkte               */
    DISP_READY                  /**< bekommt Werte                      */
} DisplayState;

/** Zuletzt gesendeter Wert eines Datenpunkts. */
typedef struct {
    int     valid;                      /**< 1 wenn schon gesendet */
    int32_t number;                     /**< Zahl                  */
    char    text[PICO_TEXT_MAX + 1];    /**< Text                  */
} SentValue;

/** Ein Display zur Laufzeit. */
typedef struct {
    const DisplayCfg *cfg;              /**< Name und Adresse            */
    DisplayState state;                 /**< Zustand                     */
    PicoUsb      usb;                   /**< Verbindung, nur mit DeviceSerial */
    int          lock_reported;         /**< belegte Verbindung ist gemeldet  */
    int          reload;                /**< Layout wurde neu geladen    */
    int          pending;               /**< Werte haben sich geaendert  */
    int          backoff;               /**< Pause bis zum naechsten Versuch in s */
    long long    next_try;              /**< fruehester naechster Versuch in ms   */
    long long    last_check;            /**< zuletzt angesprochen in ms  */
    int          count;                 /**< Anzahl Datenpunkte          */
    PicoDp       dps[PICO_MAX_DPS];     /**< Datenpunkte des Pico        */
    SentValue    sent[PICO_MAX_DPS];    /**< zuletzt gesendete Werte     */
    const char  *error[PICO_MAX_DPS];   /**< gemeldeter Fehler, NULL = keiner */
    int          known_count;           /**< Anzahl in known             */
    PicoDp       known[PICO_MAX_DPS];   /**< letzte nicht leere Liste, bleibt
                                             bei Ausfall oder Reset des Pico */
} Display;

/** Sucht zu einem DisplayName FormatStr und Wert; 0 = kein Wert.
    raw ist das Ergebnis der Umrechnung, ohne Umrechnung der Rohwert. */
typedef int (*DisplayLookup)(void *user, const char *display_name,
                             const char **format, const char **raw);

/** Ein Thread fuer eine Verbindung: den I2C-Bus oder ein Display am USB. */
typedef struct {
    struct Displays *d;                 /**< alle Displays                    */
    int              usb;               /**< Index des Displays, -1 = I2C-Bus */
    pthread_t        thread;            /**< Thread                           */
} DisplayWorker;

/** Alle Displays. */
typedef struct Displays {
    PicoBus       bus;                  /**< I2C-Bus                          */
    int           bus_reported;         /**< belegter Bus wurde schon gemeldet */
    DisplayLookup lookup;               /**< liefert die Werte                */
    void         *user;                 /**< wird an lookup uebergeben        */
    int           count;                /**< Anzahl Displays                  */
    Display       items[DISP_MAX];      /**< Displays                         */
    pthread_mutex_t mutex;              /**< siehe displays_lock()            */
    pthread_cond_t  wake;               /**< etwas ist zu tun oder fertig     */
    int           stop;                 /**< 1 = Threads sollen enden         */
    int           workers;              /**< Anzahl Threads                   */
    int           passes;               /**< Threads mit beendetem ersten Durchgang */
    DisplayWorker worker[PICO_USB_MAX + 1]; /**< Threads                      */
} Displays;

/*******************************************************************************
 * @brief   Sperrt die Werte und die Displays gegen andere Threads. Darf
 *          geschachtelt werden. Nur kurz halten und nichts dabei uebertragen.
 * @param   d  Displays
*******************************************************************************/
void displays_lock(const Displays *d);

/*******************************************************************************
 * @brief   Hebt displays_lock() auf.
 * @param   d  Displays
*******************************************************************************/
void displays_unlock(const Displays *d);

/*******************************************************************************
 * @brief   Bereitet die Displays vor. Gibt es Displays am I2C-Bus, muss er
 *          danach mit pico_open() geoeffnet werden.
 * @param   d        Ergebnis
 * @param   cfg      Displays aus der cfg-Datei (muss gueltig bleiben)
 * @param   count    Anzahl
 * @param   lookup   liefert die Werte, laeuft in den Threads der Displays und
 *                   unter displays_lock()
 * @param   user     wird an lookup uebergeben
*******************************************************************************/
void displays_init(Displays *d, const DisplayCfg *cfg, int count, DisplayLookup lookup,
                   void *user);

/*******************************************************************************
 * @brief   Merkt vor, dass sich Werte geaendert haben.
 * @param   d  Displays
*******************************************************************************/
void displays_notify(Displays *d);

/*******************************************************************************
 * @brief   Merkt vor, dass sich ein Wert geaendert hat. Nur Displays mit
 *          diesem Datenpunkt werden angesprochen.
 * @param   d     Displays
 * @param   name  DisplayName
*******************************************************************************/
void displays_notify_name(Displays *d, const char *name);

/*******************************************************************************
 * @brief   Behandelt ein Display wie beim Programmstart, weil sein Layout neu
 *          geladen wurde: Datenpunkte neu lesen und alle Werte senden.
 * @param   d     Displays
 * @param   addr  7-Bit-Adresse, unbekannte werden ignoriert
*******************************************************************************/
void displays_reload(Displays *d, int addr);

/*******************************************************************************
 * @brief   Wie displays_reload(), wenn das Layout ueber USB geladen wurde. Gilt
 *          auch fuer ein Display, das mit seiner I2C-Adresse in der cfg steht.
 * @param   d   Displays
 * @param   id  ID des Pico, unbekannte werden ignoriert
*******************************************************************************/
void displays_reload_usb(Displays *d, const char *id);

/*******************************************************************************
 * @brief   Sendet einmal alle faelligen Werte an alle Displays, ohne Threads.
 *          Nicht zusammen mit displays_start() benutzen.
 * @param   d  Displays
*******************************************************************************/
void displays_service(Displays *d);

/*******************************************************************************
 * @brief   Startet die Threads. Ab jetzt bekommen die Displays ihre Werte von
 *          selbst.
 * @param   d  Displays
 * @return  0 bei Erfolg, -1 wenn ein Thread nicht startet (gemeldet)
*******************************************************************************/
int displays_start(Displays *d);

/*******************************************************************************
 * @brief   Wartet, bis jedes Display einmal bedient ist. Danach sind die
 *          Datenpunkte der erreichbaren Displays bekannt.
 * @param   d   Displays
 * @param   ms  laengste Wartezeit
 * @return  1 wenn alle bedient sind, sonst 0
*******************************************************************************/
int displays_wait_first(Displays *d, int ms);

/*******************************************************************************
 * @brief   Beendet die Threads und schliesst alle Verbindungen. Eine laufende
 *          Uebertragung wird noch beendet.
 * @param   d  Displays
*******************************************************************************/
void displays_stop(Displays *d);

/*******************************************************************************
 * @brief   Sagt, ob ein DisplayName auf den Displays vorkommt. Es gilt die
 *          zuletzt gelesene Liste, auch wenn ein Pico ausfaellt.
 * @param   d     Displays
 * @param   name  DisplayName
 * @return  1 wenn es einen Datenpunkt mit diesem Namen gibt, sonst 0
*******************************************************************************/
int displays_has(const Displays *d, const char *name);

/*******************************************************************************
 * @brief   Liefert den Wert so, wie ihn die Datenpunkte mit diesem Namen
 *          bekommen, als Text: Zahlen dezimal, Farben als 0x%06x, Texte
 *          unveraendert, sonst "(wird nicht gesendet)". Gibt es den Namen mit mehreren Datentypen, stehen
 *          die Werte durch " / " getrennt hintereinander.
 * @param   d          Displays
 * @param   name       DisplayName
 * @param   format     FormatStr
 * @param   raw        Wert als Text
 * @param   out        Ergebnis
 * @param   size       Groesse von out
 * @return  1 bei Erfolg, 0 wenn es keinen Datenpunkt mit diesem Namen gibt
*******************************************************************************/
int displays_sent_text(const Displays *d, const char *name, const char *format, const char *raw,
                       char *out, size_t size);

/*******************************************************************************
 * @brief   Liefert die Zahl, die ein Zahlen- oder Farb-Datenpunkt bekommt.
 * @param   type       Datentyp PICO_T_...
 * @param   format     FormatStr, muss leer sein
 * @param   raw        Wert als Text, nur der ganzzahlige Teil zaehlt
 * @param   out        Ergebnis
 * @return  NULL bei Erfolg, sonst der Grund als Text
*******************************************************************************/
const char *display_number(int type, const char *format, const char *raw, int32_t *out);

#endif /* MQD_DISPLAY_H */
