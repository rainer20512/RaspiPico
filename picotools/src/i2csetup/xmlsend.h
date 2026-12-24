/*******************************************************************************
 * @file    xmlsend.h
 * @brief   Schickt den Inhalt einer XML-Datei an den Parser eines Pico.
 *
 * Der Inhalt wird nicht ausgewertet, auch <datapointlist> geht unveraendert
 * an den Pico.
*******************************************************************************/
#ifndef XMLSEND_H
#define XMLSEND_H

#include "pico_i2c.h"

/*******************************************************************************
 * @brief   Kuerzt Leerraum: Ausserhalb von "..." bleibt von mehreren
 *          Leerzeichen, Tabs und Zeilenenden nur das erste uebrig, als
 *          Leerzeichen.
 * @param   text  Text, wird veraendert
 * @param   len   Laenge
 * @return  neue Laenge
*******************************************************************************/
size_t xml_squeeze(char *text, size_t len);

/*******************************************************************************
 * @brief   Setzt den Parser des Pico zurueck und schickt den Text. Meldungen
 *          des Pico werden laufend abgeholt. Der Bus muss gesperrt sein.
 * @param   bus      Bus
 * @param   addr     7-Bit-Adresse
 * @param   text     XML-Text
 * @param   len      Laenge
 * @param   cb       Empfaenger fuer Meldungen des Pico
 * @param   user     wird an cb uebergeben
 * @param   packets  Ergebnis: Anzahl gesendeter Pakete
 * @return  PICO_OK oder PICO_ERR_...
*******************************************************************************/
int xml_send(PicoBus *bus, int addr, const char *text, size_t len, PicoTextCb cb, void *user,
             int *packets);

#endif /* XMLSEND_H */
