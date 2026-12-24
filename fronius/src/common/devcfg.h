/*******************************************************************************
 * @file    devcfg.h
 * @brief   Liest die Geraetezeilen aus [I2C] in mqdisplay.cfg fuer i2csetup und
 *          picoload.
*******************************************************************************/
#ifndef DEVCFG_H
#define DEVCFG_H

#include "pico_id.h"

#define DEVCFG_MAX      160     /**< mehr als mqdisplay erlaubt           */
#define DEVCFG_NAME_LEN 32      /**< wie DISP_MAX_NAME in mqdisplay       */
#define DEVCFG_ID_LEN   16      /**< DeviceID ist beliebiger Text         */

/** Eine Zeile "DeviceID=..., DeviceName=..., DeviceAddr=..." oder mit
    DeviceSerial statt DeviceAddr. */
typedef struct {
    char number[DEVCFG_ID_LEN]; /**< DeviceID, darf leer sein             */
    char name[DEVCFG_NAME_LEN]; /**< DeviceName, darf leer sein           */
    int  address;               /**< DeviceAddr, bei DeviceSerial aus der ID berechnet */
    char serial[PICO_ID_LEN];   /**< DeviceSerial, leer = I2C             */
} DevCfg;

/*******************************************************************************
 * @brief   Liest alle Geraetezeilen. Zeilen ohne gueltige Adresse oder ID
 *          werden gemeldet und uebergangen, mqdisplay lehnt sie ab.
 * @param   path  Dateiname
 * @param   dev   Ergebnis
 * @param   max   Groesse von dev
 * @return  Anzahl, -1 wenn die Datei fehlt oder fehlerhaft ist (gemeldet)
*******************************************************************************/
int devcfg_load(const char *path, DevCfg *dev, int max);

/*******************************************************************************
 * @brief   Liest die Nummer des I2C-Busses.
 * @param   path  Dateiname
 * @return  Nummer, -1 wenn sie nicht in der Datei steht
*******************************************************************************/
int devcfg_bus(const char *path);

/*******************************************************************************
 * @brief   Sucht nach dem Namen (Gross-/Kleinschreibung zaehlt nicht). Bei
 *          mehreren gilt wie in mqdisplay zuerst eine Zeile mit DeviceSerial.
 * @return  Index oder -1
*******************************************************************************/
int devcfg_by_name(const DevCfg *dev, int n, const char *name);

/*******************************************************************************
 * @brief   Sucht nach der I2C-Adresse.
 * @return  Index oder -1
*******************************************************************************/
int devcfg_by_address(const DevCfg *dev, int n, int address);

/*******************************************************************************
 * @brief   Sucht die Zeile eines Pico: zuerst seine ID als DeviceSerial, dann
 *          die I2C-Adresse, die sich aus der ID ergibt.
 * @return  Index oder -1
*******************************************************************************/
int devcfg_by_pico(const DevCfg *dev, int n, const char *id);

#endif /* DEVCFG_H */
