/*******************************************************************************
 * @file    ini.h
 * @brief   Einfacher, erweiterbarer Parser fuer INI-Dateien.
 *
 * Kommentare beginnen mit ';' oder '#'. Leerzeichen um Schluessel und
 * Werte werden ignoriert. Abschnitts- und Schluesselnamen sind nicht
 * case-sensitiv.
 *
 * Fuer Abschnitte mit "Schluessel = Wert"-Zeilen gibt es die Tabelle
 * IniKey und ini_apply_key(). Abschnitte mit eigenem Zeilenformat (z.B.
 * [Identifiers]) behandelt der Aufrufer im IniLineHandler selbst.
*******************************************************************************/
#ifndef INI_H
#define INI_H

#include <stddef.h>

#define INI_LINE_MAX    1024    /**< Maximale Zeilenlaenge       */
#define INI_SECTION_MAX 64      /**< Maximale Laenge eines Abschnittsnamens */
#define INI_ERR_NOFILE  (-2)    /**< Rueckgabe: Datei existiert nicht */

/*******************************************************************************
 * @brief   Wird fuer jede Inhaltszeile aufgerufen (ohne Kommentar, ohne
 *          umgebende Leerzeichen, nie leer).
 * @param   user     Zeiger, der an ini_parse() uebergeben wurde
 * @param   section  aktueller Abschnitt ohne Klammern ("" vor dem ersten)
 * @param   line     Zeile, darf veraendert werden
 * @param   path     Dateiname fuer Fehlermeldungen
 * @param   lineno   Zeilennummer fuer Fehlermeldungen
 * @return  0 = weiter, sonst Abbruch mit Fehler
*******************************************************************************/
typedef int (*IniLineHandler)(void *user, const char *section, char *line,
                              const char *path, int lineno);

/** Uebernimmt den Wert eines Schluessels in die Zielstruktur. */
typedef int (*IniSetter)(void *target, const char *value);

/** Eintrag einer Schluessel-Tabelle. */
typedef struct {
    const char *section;    /**< Abschnitt, z.B. "MQTT"        */
    const char *key;        /**< Schluessel, z.B. "Port"       */
    IniSetter   set;        /**< Funktion zum Uebernehmen      */
} IniKey;

/*******************************************************************************
 * @brief   Liest eine INI-Datei zeilenweise.
 * @param   path     Dateiname
 * @param   handler  wird fuer jede Inhaltszeile aufgerufen
 * @param   user     wird an handler durchgereicht
 * @return  0 bei Erfolg, INI_ERR_NOFILE wenn die Datei fehlt,
 *          -1 bei sonstigem Fehler
*******************************************************************************/
int ini_parse(const char *path, IniLineHandler handler, void *user);

/*******************************************************************************
 * @brief   Verarbeitet eine "Schluessel = Wert"-Zeile anhand einer Tabelle.
 *
 * Unbekannte Schluessel erzeugen eine Warnung und werden ignoriert.
 *
 * @param   keys     Tabelle
 * @param   n        Anzahl Eintraege in keys
 * @param   target   Zielstruktur fuer die Setter
 * @param   section  aktueller Abschnitt
 * @param   line     Zeile, wird veraendert
 * @param   path     Dateiname fuer Fehlermeldungen
 * @param   lineno   Zeilennummer fuer Fehlermeldungen
 * @return  0 bei Erfolg, -1 bei Syntaxfehler oder ungueltigem Wert
*******************************************************************************/
int ini_apply_key(const IniKey *keys, size_t n, void *target, const char *section,
                  char *line, const char *path, int lineno);

/*******************************************************************************
 * @brief   Entfernt Leerzeichen am Anfang und Ende.
 * @param   s  String, wird am Ende veraendert
 * @return  Zeiger auf das erste Nicht-Leerzeichen
*******************************************************************************/
char *ini_trim(char *s);

/*******************************************************************************
 * @brief   Wandelt einen String vollstaendig in eine Ganzzahl.
 * @param   s    String
 * @param   out  Ergebnis
 * @return  0 bei Erfolg, -1 wenn s keine Ganzzahl ist
*******************************************************************************/
int ini_parse_int(const char *s, int *out);

#endif /* INI_H */
