/*******************************************************************************
 * @file    pico_notify.h
 * @brief   Nachricht von i2csetup an mqdisplay: ein Layout wurde geladen.
 *
 * Nach dem Laden sind alle Datenpunkte wieder auf den Anfangswerten aus der
 * XML-Datei. An der Liste der Datenpunkte ist das nicht zu erkennen, wenn
 * dasselbe Layout noch einmal geladen wird. Deshalb sagt i2csetup Bescheid,
 * und mqdisplay sendet alle Werte neu.
 *
 * Die Nachricht laeuft ueber einen abstrakten Unix-Socket. Sie braucht keine
 * Datei und wirkt auch, wenn beide Programme unter verschiedenen Benutzern
 * laufen. Laeuft mqdisplay nicht, geht sie ins Leere.
*******************************************************************************/
#ifndef PICO_NOTIFY_H
#define PICO_NOTIFY_H

#ifndef PICO_NOTIFY_NAME
#define PICO_NOTIFY_NAME "mqdisplay-layout"     /**< Name des Sockets */
#endif

/*******************************************************************************
 * @brief   Oeffnet den Empfang (mqdisplay).
 * @return  Dateideskriptor oder -1 (errno gesetzt)
*******************************************************************************/
int pico_notify_open(void);

/*******************************************************************************
 * @brief   Holt eine Nachricht ab, ohne zu warten.
 * @param   fd    Ergebnis von pico_notify_open(), -1 = kein Empfang
 * @param   bus   Ergebnis: Nummer des I2C-Busses
 * @param   addr  Ergebnis: 7-Bit-Adresse des Pico
 * @return  1 wenn es eine Nachricht gab, sonst 0
*******************************************************************************/
int pico_notify_receive(int fd, int *bus, int *addr);

/*******************************************************************************
 * @brief   Meldet ein geladenes Layout (i2csetup).
 * @param   bus   Nummer des I2C-Busses
 * @param   addr  7-Bit-Adresse des Pico
 * @return  1 wenn mqdisplay die Nachricht bekommt, 0 wenn es nicht laeuft
*******************************************************************************/
int pico_notify_send(int bus, int addr);

#endif /* PICO_NOTIFY_H */
