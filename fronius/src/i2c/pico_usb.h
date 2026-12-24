/*******************************************************************************
 * @file    pico_usb.h
 * @brief   Verbindung zu einem Pico-Display ueber USB statt I2C.
 *
 * pico_usb_open() liefert einen PicoBus, mit dem alle Funktionen aus pico_i2c.h
 * arbeiten. Die 7-Bit-Adresse ist dabei ohne Bedeutung. Unterschiede zu I2C:
 *
 * - Der Pico wird ueber die ID seines Flash gefunden, sie steht im Namen unter
 *   /dev/serial/by-id.
 * - Jedes Paket hat eine CRC (pico_frame.h). Abfragen werden deshalb weder
 *   wiederholt noch doppelt gestellt.
 * - Nach einem Fehler ist die Verbindung unbrauchbar, alle weiteren Aufrufe
 *   scheitern sofort. Schliessen und neu oeffnen.
 *
 * Solange der Port offen ist und benutzt wurde, antwortet der Pico nicht auf
 * I2C. Mehrere Programme duerfen den Port gleichzeitig offen haben (mqdisplay
 * haelt ihn dauernd offen), sprechen darf nur, wer pico_lock() bekommen hat.
 * Waehrend der Sperre kann auch kein fremdes Programm den Port oeffnen.
*******************************************************************************/
#ifndef PICO_USB_H
#define PICO_USB_H

#include "pico_frame.h"
#include "pico_i2c.h"
#include "pico_id.h"

#define PICO_USB_MAX    32      /**< so viele Picos findet pico_usb_scan()     */
#define PICO_USB_DIR    "/dev/serial/by-id"     /**< Umgebungsvariable gleichen
                                     Namens nennt fuer Tests einen anderen Ordner */

/** Rueckgabewerte von pico_usb_open(). */
enum {
    PICO_USB_OK      =  0,      /**< offen                                     */
    PICO_USB_MISSING = -1,      /**< kein Pico mit dieser ID                   */
    PICO_USB_LOCKED  = -2,      /**< ein anderes Programm spricht gerade       */
    PICO_USB_ERROR   = -3       /**< sonstiger Fehler, errno gesetzt           */
};

/** Verbindung zu einem Pico. Darf nach dem Oeffnen nicht verschoben werden. */
typedef struct {
    PicoBus         bus;        /**< fuer die Funktionen aus pico_i2c.h        */
    int             locked;     /**< 1 = diese Verbindung hat die Sperre       */
    int             failed;     /**< 1 = Verbindung ist unbrauchbar            */
    int             unsettled;  /**< 1 = der Pico kann noch beschaeftigt sein  */
    PicoFrameParser rx;         /**< Empfaenger                                */
    uint8_t         answer[2 + PICO_FRAME_MAX_DATA];    /**< Antwort wie bei I2C:
                                     Laenge, Flags, Daten                      */
    int             head_read;  /**< 1 = Laenge und Flags sind gelesen         */
} PicoUsb;

/*******************************************************************************
 * @brief   Sucht alle Picos am USB, sortiert nach ihrer ID. Es wird kein Port
 *          geoeffnet.
 * @param   id   Ergebnis
 * @param   max  Groesse von id
 * @return  Anzahl
*******************************************************************************/
int pico_usb_scan(char id[][PICO_ID_LEN], int max);

/*******************************************************************************
 * @brief   Beschreibt die Picos am USB fuer eine Meldung, z.B. "gefunden: A, B".
 * @param   out   Ergebnis
 * @param   size  Groesse von out
*******************************************************************************/
void pico_usb_found_text(char *out, size_t size);

/*******************************************************************************
 * @brief   Oeffnet die Verbindung. Gesperrt ist sie danach noch nicht.
 * @param   u   Ergebnis; u->bus.fd ist -1, wenn es nicht klappt
 * @param   id  ID, 16 grosse Hexziffern
 * @return  PICO_USB_OK oder ein anderer Wert PICO_USB_...
*******************************************************************************/
int pico_usb_open(PicoUsb *u, const char *id);

/*******************************************************************************
 * @brief   Oeffnet und sperrt die Verbindung. Spricht gerade ein anderes Programm,
 *          wird gewartet. Ein Fehler beim Oeffnen gilt erst nach einer Sekunde:
 *          Gleich nach dem Anstecken fehlen noch die Zugriffsrechte.
 * @param   u   Ergebnis; u->bus.fd ist -1, wenn es nicht klappt
 * @param   id  ID, 16 grosse Hexziffern
 * @param   ms  laengste Wartezeit
 * @return  PICO_USB_OK oder ein anderer Wert PICO_USB_...
*******************************************************************************/
int pico_usb_open_locked(PicoUsb *u, const char *id, int ms);

/*******************************************************************************
 * @brief   Schliesst die Verbindung sofort. pico_close(&u->bus) wartet vorher,
 *          bis der Pico alles verarbeitet hat; dafuer muss sie gesperrt sein.
 * @param   u   Verbindung
*******************************************************************************/
void pico_usb_drop(PicoUsb *u);

#endif /* PICO_USB_H */
