/*******************************************************************************
 * @file    pimg_format.h
 * @brief   Aufbau des Bildbereichs im Flash des Pico.
 *
 * Wird von beiden Seiten benutzt: picoload (Raspi) baut den Bereich,
 * DualCore/GUI/flash_images.c (Core1) liest ihn. Nach jeder Aenderung am
 * Aufbau PIMG_VERSION erhoehen und beide Seiten neu bauen.
 *
 * @code
 * PIMG_BASE            Verzeichnis, 1 Sektor: PimgHeader, dann PimgEntry[]
 * PIMG_BASE + 0x1000   Bilddaten, jedes Bild beginnt an einer Sektorgrenze
 * @endcode
 *
 * PIMG_BASE und PIMG_SIZE stehen auch als Segment IMAGES in den Memory-Maps
 * von Core0 und Core1 (DualCore). "make test" vergleicht beide Stellen.
 *
 * Alle Zahlen liegen in Little Endian im Flash, wie auf Raspi und RP2040.
*******************************************************************************/
#ifndef PIMG_FORMAT_H
#define PIMG_FORMAT_H

#include <stddef.h>
#include <stdint.h>

#define PIMG_BASE       0x10040000u     /**< Beginn des Bildbereichs         */
#define PIMG_SIZE       0x000C0000u     /**< Groesse, 768 KB                 */
#define PIMG_SECTOR     0x1000u         /**< kleinste loeschbare Einheit     */
#define PIMG_MAGIC      0x474D4950u     /**< "PIMG"                          */
#define PIMG_EMPTY      0xFFFFFFFFu     /**< Kennung eines geloeschten Flash */
#define PIMG_VERSION    1u              /**< Version dieses Aufbaus          */
#define PIMG_LVGL_MAJOR 9u              /**< LVGL, zu dem PimgEntry passt    */
#define PIMG_LVGL_MINOR 4u
#define PIMG_NAME_LEN   16              /**< wie GUI_MAX_NAMELEN, mit '\0'   */
#define PIMG_MAX_IMAGES 63u             /**< passen in den Verzeichnissektor */
#define PIMG_LV_MAGIC   0x19u           /**< LV_IMAGE_HEADER_MAGIC           */

/** Kopf des Verzeichnisses, 64 Byte. */
typedef struct {
    uint32_t magic;             /**< PIMG_MAGIC                              */
    uint16_t version;           /**< PIMG_VERSION                            */
    uint8_t  lvgl_major;        /**< PIMG_LVGL_MAJOR                         */
    uint8_t  lvgl_minor;        /**< PIMG_LVGL_MINOR                         */
    uint32_t count;             /**< Anzahl Eintraege                        */
    uint32_t reserved[12];      /**< 0                                       */
    uint32_t crc;               /**< CRC32 ueber den Kopf bis hier und alle
                                     Eintraege                               */
} PimgHeader;

/**
 * Bildbeschreibung, gleicher Aufbau wie lv_image_dsc_t auf dem RP2040.
 */
typedef struct {
    uint8_t  magic;             /**< PIMG_LV_MAGIC                           */
    uint8_t  cf;                /**< Farbformat, lv_color_format_t           */
    uint16_t flags;             /**< lv_image_flags_t                        */
    uint16_t w;                 /**< Breite in Pixeln                        */
    uint16_t h;                 /**< Hoehe in Pixeln                         */
    uint16_t stride;            /**< Bytes je Zeile                          */
    uint16_t reserved_2;        /**< 0                                       */
    uint32_t data_size;         /**< Groesse der Bilddaten in Byte           */
    uint32_t data;              /**< Adresse der Bilddaten im Flash          */
    uint32_t ptr_reserved[2];   /**< 0                                       */
} PimgDsc;

/**
 * Ein Bild, 64 Byte. Der Anfang hat den Aufbau von GUI_RawImage_T, Core1 nimmt
 * den Eintrag deshalb ohne Kopie in seine Liste auf.
 */
typedef struct {
    char     name[PIMG_NAME_LEN];   /**< Name fuer rawimage="..." im XML     */
    uint32_t image;                 /**< Adresse von dsc im Flash            */
    PimgDsc  dsc;                   /**< Bildbeschreibung                    */
    uint32_t crc;                   /**< CRC32 der Bilddaten                 */
    uint32_t reserved[3];           /**< 0                                   */
} PimgEntry;

_Static_assert(sizeof(PimgHeader) == 64, "PimgHeader");
_Static_assert(sizeof(PimgDsc)    == 28, "PimgDsc");
_Static_assert(sizeof(PimgEntry)  == 64, "PimgEntry");
_Static_assert(sizeof(PimgHeader) + PIMG_MAX_IMAGES * sizeof(PimgEntry) == PIMG_SECTOR, "Verzeichnis");
_Static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "Little Endian noetig");

/** Ergebnis einer Pruefung. */
typedef enum {
    PIMG_OK = 0,
    PIMG_ERR_EMPTY,             /**< Bereich ist geloescht, keine Bilder     */
    PIMG_ERR_MAGIC,             /**< fremder Inhalt                          */
    PIMG_ERR_VERSION,           /**< anderer Aufbau                          */
    PIMG_ERR_LVGL,              /**< fuer eine andere LVGL-Version gebaut    */
    PIMG_ERR_COUNT,             /**< zu viele Eintraege                      */
    PIMG_ERR_CRC,               /**< Verzeichnis ist beschaedigt             */
    PIMG_ERR_NAME,              /**< Name ist nicht erlaubt                  */
    PIMG_ERR_FORMAT,            /**< Farbformat oder Groesse passt nicht     */
    PIMG_ERR_RANGE,             /**< Adresse ausserhalb des Bereichs         */
    PIMG_ERR_DATA               /**< Bilddaten sind beschaedigt              */
} PimgResult;

/*******************************************************************************
 * @brief   CRC32 (wie zlib), auch in Teilen: erg = pimg_crc32(erg, ...).
 * @param   crc   Ergebnis des vorigen Teils, 0 am Anfang
 * @param   data  Daten
 * @param   len   Laenge
 * @return  Pruefsumme
*******************************************************************************/
uint32_t pimg_crc32(uint32_t crc, const void *data, size_t len);

/*******************************************************************************
 * @brief   Prueft einen Bildnamen: 1 bis 15 Zeichen aus A-Z a-z 0-9 _ - . ,
 *          das erste ein Buchstabe oder '_', nicht "NULL". Zahlen gelten im
 *          XML als laufende Nummer und sind deshalb nicht erlaubt.
 * @param   name  Name
 * @param   size  Groesse des Felds, muss das '\0' enthalten
 * @return  1 wenn erlaubt, sonst 0
*******************************************************************************/
int pimg_name_ok(const char *name, size_t size);

/*******************************************************************************
 * @brief   Berechnet die Groesse der Bilddaten.
 * @param   cf      Farbformat
 * @param   w       Breite
 * @param   h       Hoehe
 * @param   stride  Bytes je Zeile
 * @return  Groesse in Byte, 0 wenn das Display das Format nicht zeichnen kann
 *          oder stride zu klein ist
*******************************************************************************/
uint32_t pimg_data_size(uint8_t cf, uint16_t w, uint16_t h, uint16_t stride);

/*******************************************************************************
 * @brief   Kleinster zulaessiger Wert fuer stride.
 * @param   cf  Farbformat
 * @param   w   Breite
 * @return  Bytes je Zeile, 0 bei nicht unterstuetztem Farbformat
*******************************************************************************/
uint32_t pimg_min_stride(uint8_t cf, uint16_t w);

/*******************************************************************************
 * @brief   Prueft den Kopf und die CRC des Verzeichnisses.
 * @param   area  Bildbereich, mindestens ein Sektor
 * @return  PIMG_OK oder der Fehler
*******************************************************************************/
PimgResult pimg_check_dir(const uint8_t *area);

/*******************************************************************************
 * @brief   Prueft einen Eintrag und seine Bilddaten. Vorher muss
 *          pimg_check_dir() erfolgreich gewesen sein.
 * @param   area  Bildbereich
 * @param   base  Adresse des Bildbereichs im Flash
 * @param   size  Groesse des Bildbereichs
 * @param   idx   Nummer des Eintrags ab 0
 * @return  PIMG_OK oder der Fehler
*******************************************************************************/
PimgResult pimg_check_entry(const uint8_t *area, uint32_t base, uint32_t size, uint32_t idx);

/*******************************************************************************
 * @brief   Liefert einen Eintrag des Verzeichnisses.
 * @param   area  Bildbereich
 * @param   idx   Nummer ab 0
*******************************************************************************/
const PimgEntry *pimg_entry(const uint8_t *area, uint32_t idx);

/*******************************************************************************
 * @brief   Kurzer englischer Text zu einem Ergebnis, fuer die Konsole.
 * @param   r  Ergebnis
*******************************************************************************/
const char *pimg_result_text(PimgResult r);

#endif /* PIMG_FORMAT_H */
