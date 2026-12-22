/*******************************************************************************
 * @file    instance.h
 * @brief   Verhindert, dass mqdisplay zweimal gleichzeitig laeuft.
 *
 * Die Sperre ist ein Unix-Socket mit abstraktem Namen. Dazu gehoert keine
 * Datei: der Kernel gibt den Namen frei, sobald der Prozess endet, auch nach
 * einem Absturz oder kill -9. Der Name gilt fuer alle Benutzer des Rechners.
*******************************************************************************/
#ifndef MQD_INSTANCE_H
#define MQD_INSTANCE_H

#define INSTANCE_NAME "mqdisplay"   /**< Name der Sperre */

/*******************************************************************************
 * @brief   Holt die Sperre und behaelt sie bis zum Programmende.
 * @param   pid  Ergebnis bei 1: Prozess, der sie hat, 0 = unbekannt
 * @return  0 bei Erfolg, 1 wenn sie ein anderer Prozess hat, -1 bei Fehler
 *          (Grund in errno)
*******************************************************************************/
int instance_lock(long *pid);

#endif /* MQD_INSTANCE_H */
