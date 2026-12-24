/*******************************************************************************
 * @file    pico_id.h
 * @brief   ID eines Pico: die eindeutige Nummer seines Flash.
 *
 * Der Pico meldet sie am USB als Seriennummer und berechnet daraus seine
 * I2C-Adresse.
*******************************************************************************/
#ifndef PICO_ID_H
#define PICO_ID_H

#define PICO_ID_LEN     17      /**< 16 Hexziffern und '\0' */

/*******************************************************************************
 * @brief   Normiert eine ID: 16 Hexziffern, auch mit 0x davor.
 * @param   text  Eingabe
 * @param   id    Ergebnis, grosse Hexziffern
 * @return  0 bei Erfolg, sonst -1
*******************************************************************************/
int pico_id_parse(const char *text, char id[PICO_ID_LEN]);

/*******************************************************************************
 * @brief   Wie pico_id_parse(), erlaubt aber nur genau 16 Hexziffern. So steht
 *          die ID als DeviceSerial in der cfg-Datei.
 * @param   text  Eingabe
 * @param   id    Ergebnis, grosse Hexziffern
 * @return  0 bei Erfolg, sonst -1
*******************************************************************************/
int pico_id_parse_exact(const char *text, char id[PICO_ID_LEN]);

/*******************************************************************************
 * @brief   I2C-Adresse, die sich die Firmware aus der ID berechnet
 *          (Changes 034, Core0 main.c): Summe der 8 Byte in 8 Bit, also mit
 *          Ueberlauf bei 256, davon modulo 0x70, plus 8.
 * @param   id  gueltige ID
 * @return  Adresse 0x08 bis 0x77
*******************************************************************************/
int pico_id_address(const char *id);

#endif /* PICO_ID_H */
