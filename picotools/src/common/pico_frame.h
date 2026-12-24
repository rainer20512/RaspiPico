/*******************************************************************************
 * @file    pico_frame.h
 * @brief   Paketrahmen fuer die serielle USB-Verbindung zwischen Raspi und Pico.
 *
 * Wird von beiden Seiten benutzt: DualCore/XML/link_usb.c (Core0) und spaeter
 * die Programme auf dem Raspi. Reines C ohne Abhaengigkeiten.
 *
 * @code
 * Byte 0        PICO_FRAME_START
 * Byte 1        Laenge n der Daten, 0 bis PICO_FRAME_MAX_DATA
 * Byte 2        Kommando
 * Byte 3        n Byte Daten
 * Byte 3 + n    CRC16-CCITT ueber Laenge, Kommando und Daten, Low-Byte zuerst
 * @endcode
 *
 * Die Kommandos sind die gleichen wie bei I2C (i2c_specs.h), dazu kommt
 * PICO_FRAME_CMD_READ. Eine Antwort traegt das Kommando mit gesetztem Bit
 * PICO_FRAME_ANSWER. Ein Echo der Gegenseite (Terminal nicht im Raw-Modus)
 * wird dadurch nicht mit einer Anfrage verwechselt.
 *
 * @code
 * Anfrage               Daten der Antwort
 * 0x10 RESET            keine Antwort
 * 0x11 STATUS           Flags, Laenge des wartenden Textes
 * 0x12 READ             Flags, danach der Text (0 bis 128 Byte)
 * 0x20 VERSION          wie bei I2C, 2 Byte
 * 0x21 DPINFO           wie bei I2C, I2C_DPinfo_Answer_T
 * 0x22 GET_DP           wie bei I2C, 0 bis 5 mal I2C_DP_Transfer_T
 * 0x23 SET_DP           keine Antwort
 * 0x55 RAW              keine Antwort
 * @endcode
 *
 * Der Pico bearbeitet die Rahmen streng nacheinander. Kann er einen Rahmen noch
 * nicht annehmen, liest er nicht weiter und USB bremst den Raspi. Meldet STATUS
 * oder READ nicht mehr BUSY, ist alles davor Gesendete verarbeitet.
*******************************************************************************/
#ifndef PICO_FRAME_H
#define PICO_FRAME_H

#include <stddef.h>
#include <stdint.h>

#define PICO_FRAME_START    0xA5u   /**< erstes Byte jedes Rahmens            */
#define PICO_FRAME_MAX_DATA 129u    /**< Flags und 128 Byte Text              */
#define PICO_FRAME_OVERHEAD 5u      /**< Start, Laenge, Kommando, CRC         */
#define PICO_FRAME_SIZE     (PICO_FRAME_MAX_DATA + PICO_FRAME_OVERHEAD)
#define PICO_FRAME_CMD_READ 0x12u   /**< Flags und Text lesen, nur ueber USB  */
#define PICO_FRAME_ANSWER   0x80u   /**< Bit im Kommando einer Antwort        */

/** Empfaenger, Inhalt nur ueber die Funktionen benutzen. */
typedef struct {
    uint8_t  buf[PICO_FRAME_SIZE];  /**< noch nicht verarbeitete Bytes        */
    uint32_t count;                 /**< Anzahl Bytes in buf                  */
    uint32_t errors;                /**< verworfene Rahmenanfaenge            */
} PicoFrameParser;

/** Ein empfangener Rahmen. data zeigt in den Empfaenger. */
typedef struct {
    uint8_t        cmd;             /**< Kommando                             */
    uint8_t        len;             /**< Laenge der Daten                     */
    const uint8_t *data;            /**< Daten, nicht ausgerichtet            */
} PicoFrame;

/*******************************************************************************
 * @brief   CRC16-CCITT (Polynom 0x1021, Startwert 0xFFFF), auch in Teilen.
 * @param   crc   Ergebnis des vorigen Teils, 0xFFFF am Anfang
 * @param   data  Daten
 * @param   len   Laenge
 * @return  Pruefsumme
*******************************************************************************/
uint16_t pico_frame_crc(uint16_t crc, const uint8_t *data, size_t len);

/*******************************************************************************
 * @brief   Baut einen Rahmen.
 * @param   out   Ziel, mindestens len + PICO_FRAME_OVERHEAD Byte
 * @param   size  Groesse des Ziels
 * @param   cmd   Kommando
 * @param   data  Daten, darf bei len 0 NULL sein
 * @param   len   Laenge der Daten
 * @return  Laenge des Rahmens, 0 wenn er nicht passt
*******************************************************************************/
size_t pico_frame_build(uint8_t *out, size_t size, uint8_t cmd, const void *data, size_t len);

/*******************************************************************************
 * @brief   Leert den Empfaenger und setzt den Fehlerzaehler auf 0.
*******************************************************************************/
void pico_frame_init(PicoFrameParser *p);

/*******************************************************************************
 * @brief   Freier Platz fuer pico_frame_put(). Er ist nie 0, wenn
 *          pico_frame_get() gerade keinen Rahmen geliefert hat.
*******************************************************************************/
size_t pico_frame_space(const PicoFrameParser *p);

/*******************************************************************************
 * @brief   Uebernimmt empfangene Bytes in beliebiger Stueckelung.
 * @return  Anzahl uebernommener Bytes, hoechstens pico_frame_space()
*******************************************************************************/
size_t pico_frame_put(PicoFrameParser *p, const uint8_t *data, size_t len);

/*******************************************************************************
 * @brief   Liefert den naechsten vollstaendigen Rahmen mit richtiger CRC.
 *          Muell davor wird uebersprungen. Nach einem Fehler wird ab dem
 *          naechsten Byte neu gesucht, ein dahinter liegender guter Rahmen geht
 *          nicht verloren. Der Rahmen bleibt stehen bis pico_frame_drop().
 * @param   f  Ergebnis, gueltig bis zum naechsten Aufruf von drop, skip, init
 * @return  1 wenn ein Rahmen da ist, sonst 0
*******************************************************************************/
int pico_frame_get(PicoFrameParser *p, PicoFrame *f);

/*******************************************************************************
 * @brief   Entfernt den von pico_frame_get() gelieferten Rahmen.
*******************************************************************************/
void pico_frame_drop(PicoFrameParser *p);

/*******************************************************************************
 * @brief   Verwirft den Anfang eines unvollstaendigen Rahmens. Aufrufen, wenn
 *          laengere Zeit keine Bytes mehr kamen, danach wieder
 *          pico_frame_get().
*******************************************************************************/
void pico_frame_skip(PicoFrameParser *p);

#endif /* PICO_FRAME_H */
