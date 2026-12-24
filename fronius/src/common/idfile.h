/*******************************************************************************
 * @file    idfile.h
 * @brief   Abschnitt [Identifiers]: Zuordnung FroniusName zu ID,
 *          Formatstring, DisplayName und Umrechnung.
 *
 * Zeilenformat:
 * @code
 * [Identifiers]
 * ; <ID>, <FroniusName>, <FormatStr>, <DisplayName>, <Umrechnung>
 * 36, PowerReal_P_Sum, %.1f W, Netzleistung
 * 1, Current_AC_Phase_1, , I1, scalefactor=2; outval=(inval > 1600 ? 1 : 0)
 * 46, Current_AC_Phase_1, , I1_Farbe, outval=(inval > 16 ? 0xff0000 : 0x00ff00)
 * , Altes_Feld, ,              ; ohne ID: liefert der WR nicht mehr
 * ; 38, Visible, ,             ; auskommentiert: bleibt so, ID bleibt belegt
 * @endcode
 *
 * Ein FroniusName darf mehrere Eintraege haben, jeder mit eigener ID,
 * eigenem DisplayName und eigener Umrechnung.
 *
 * Die Umrechnung ist optional und beginnt nach dem ersten Komma hinter
 * dem DisplayName, auf das "<Wort>=" folgt; das Semikolon zwischen ihren
 * Teilen ist kein Kommentar. Alles andere nach dem dritten Komma gehoert
 * zum DisplayName, ein Komma ganz am Ende wird ignoriert. Den Inhalt der Umrechnung prueft mqdisplay (convert.h),
 * hier wird sie nur gelesen und unveraendert geschrieben. Kommentarzeilen
 * innerhalb von [Identifiers] bleiben beim Schreiben an ihrer Stelle
 * erhalten. Eine Kommentarzeile der Form "; <ID>, <FroniusName>, ..."
 * gilt als auskommentierter Eintrag: der Name ist bekannt, seine ID bleibt
 * belegt, und idfile_merge() aendert ihn nicht.
*******************************************************************************/
#ifndef IDFILE_H
#define IDFILE_H

#include "meter.h"

#define ID_NONE         (-1)        /**< Eintrag hat keine ID          */
#define ID_MAX_ENTRIES  512         /**< Maximale Anzahl Eintraege     */
#define ID_MAX_FORMAT   32          /**< Maximale Laenge FormatStr     */
#define ID_MAX_DISPLAY  64          /**< Maximale Laenge DisplayName   */
#define ID_MAX_CONV     160         /**< Maximale Laenge Umrechnung    */
#define ID_SECTION      "Identifiers" /**< Name des Abschnitts         */

/** Art einer Zeile in [Identifiers]. */
typedef enum {
    IDE_ENTRY,                      /**< normaler Eintrag                    */
    IDE_DISABLED,                   /**< auskommentierter Eintrag            */
    IDE_COMMENT                     /**< sonstige Kommentarzeile (in display) */
} IdEntryKind;

/** Eine Zeile aus [Identifiers]. */
typedef struct {
    IdEntryKind kind;               /**< Art der Zeile             */
    int  id;                        /**< ID oder ID_NONE           */
    char name[MAX_NAME];            /**< FroniusName               */
    char format[ID_MAX_FORMAT];     /**< printf-Format, leer = Standard */
    char display[ID_MAX_DISPLAY * 2]; /**< DisplayName (bei IDE_COMMENT:
                                           die ganze Kommentarzeile)  */
    char conv[ID_MAX_CONV];         /**< Umrechnung, leer = keine  */
} IdEntry;

/** Alle Eintraege in Dateireihenfolge. */
typedef struct {
    IdEntry entries[ID_MAX_ENTRIES];    /**< Eintraege               */
    int     count;                      /**< Anzahl gueltiger Eintraege */
} IdList;

/*******************************************************************************
 * @brief   Liest den Abschnitt [Identifiers] einer Datei.
 * @param   path  Dateiname
 * @param   list  Ergebnis (wird vorher geleert)
 * @return  0 bei Erfolg, 1 wenn die Datei nicht existiert, -1 bei Fehler
*******************************************************************************/
int idfile_load(const char *path, IdList *list);

/*******************************************************************************
 * @brief   Gleicht die Liste mit den aktuell gelesenen Werten ab.
 *
 * - vorhandene Eintraege behalten ID, FormatStr, DisplayName und
 *   Umrechnung, auch mehrere mit demselben Namen
 * - neue Namen werden mit der naechsten freien ID angehaengt
 * - Eintraege ohne ID, deren Name geliefert wird, bekommen eine neue ID
 * - Namen, die der WR nicht mehr liefert, bleiben ohne ID erhalten
 * - Systemnamen von mqdisplay (beginnen mit '$') behalten ihre ID
 * - auskommentierte Eintraege und Kommentare bleiben unveraendert
 *
 * @param   list     Liste, wird aktualisiert
 * @param   md       aktuell vom Wechselrichter gelesene Werte
 * @param   added    Anzahl neu vergebener IDs (darf NULL sein)
 * @param   dropped  Anzahl Eintraege, die ihre ID verloren haben (darf NULL sein)
 * @return  0 bei Erfolg, -1 wenn die Liste voll ist
*******************************************************************************/
int idfile_merge(IdList *list, const MeterData *md, int *added, int *dropped);

/*******************************************************************************
 * @brief   Schreibt den Abschnitt [Identifiers] in eine Datei.
 *
 * Existiert die Datei, bleiben alle anderen Zeilen und Abschnitte
 * unveraendert; nur der Inhalt von [Identifiers] wird ersetzt (fehlt der
 * Abschnitt, wird er angehaengt). Geschrieben wird ueber eine temporaere
 * Datei, die danach umbenannt wird.
 *
 * @param   path  Dateiname
 * @param   list  Eintraege
 * @return  0 bei Erfolg, -1 bei Fehler
*******************************************************************************/
int idfile_write(const char *path, const IdList *list);

/*******************************************************************************
 * @brief   Sucht den ersten Eintrag (auch auskommentiert) mit einem
 *          FroniusNamen. Es kann weitere geben.
 *
 * Kommentarzeilen werden uebersprungen; ob ein Eintrag auskommentiert
 * ist, steht in IdEntry::kind.
 *
 * @param   list  Liste
 * @param   name  FroniusName
 * @return  Eintrag oder NULL
*******************************************************************************/
const IdEntry *idlist_find_name(const IdList *list, const char *name);

/*******************************************************************************
 * @brief   Sucht einen Eintrag (auch auskommentiert) ueber die ID.
 * @param   list  Liste
 * @param   id    ID
 * @return  Eintrag oder NULL
*******************************************************************************/
const IdEntry *idlist_find_id(const IdList *list, int id);

#endif /* IDFILE_H */
