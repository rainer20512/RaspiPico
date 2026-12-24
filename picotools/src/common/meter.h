/*******************************************************************************
 * @file    meter.h
 * @brief   Messwerte des Fronius Smart Meter IP ueber die Solar API v1
 *          des Wechselrichters abrufen.
*******************************************************************************/
#ifndef METER_H
#define METER_H

#define MAX_VALUES 256  /**< Maximale Anzahl Messwerte pro Abruf */
#define MAX_NAME   96   /**< Maximale Laenge eines FroniusNamens  */
#define MAX_TEXT   64   /**< Maximale Laenge eines Textwerts      */

/** Art eines Messwerts. */
typedef enum {
    VAL_NUMBER,         /**< Zahlenwert, steht in MeterValue::number */
    VAL_TEXT            /**< Textwert, steht in MeterValue::text     */
} ValueType;

/** Ein Messwert, wie ihn die Solar API liefert. */
typedef struct {
    int       id;               /**< laufende Nummer in der Antwort, ab 1   */
    char      name[MAX_NAME];   /**< FroniusName, z.B. "PowerReal_P_Sum"    */
    ValueType type;             /**< Art des Werts                          */
    double    number;           /**< Wert, wenn type == VAL_NUMBER          */
    char      text[MAX_TEXT];   /**< Wert, wenn type == VAL_TEXT            */
} MeterValue;

/** Alle Messwerte eines Abrufs. */
typedef struct {
    MeterValue values[MAX_VALUES];  /**< Messwerte in der Reihenfolge der Antwort */
    int        count;               /**< Anzahl gueltiger Eintraege in values     */
} MeterData;

/*******************************************************************************
 * @brief   Liest alle Zaehlerwerte vom Wechselrichter.
 *
 * Fragt GetMeterRealtimeData.cgi?Scope=System ab und zerlegt die
 * JSON-Antwort in einzelne Messwerte.
 *
 * @param   host  IP-Adresse oder Hostname des Wechselrichters
 * @param   md    Ziel fuer die Messwerte
 * @return  0 bei Erfolg, -1 bei Fehler (Meldung auf stderr)
*******************************************************************************/
int meter_read(const char *host, MeterData *md);

#endif /* METER_H */
