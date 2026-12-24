/*******************************************************************************
 * @file    devcfg.h
 * @brief   Liest die Geraetezeilen aus [I2C] in mqdisplay.cfg.
*******************************************************************************/
#ifndef DEVCFG_H
#define DEVCFG_H

#define DEVCFG_MAX      117     /**< so viele I2C-Adressen gibt es        */
#define DEVCFG_NAME_LEN 32      /**< wie DISP_MAX_NAME in mqdisplay       */

/** Eine Zeile "DeviceID=..., DeviceName=..., DeviceAddr=...". */
typedef struct {
    char name[DEVCFG_NAME_LEN]; /**< DeviceName                           */
    int  address;               /**< DeviceAddr                           */
} DevCfg;

/*******************************************************************************
 * @brief   Liest alle Geraetezeilen. Zeilen ohne Namen oder ohne gueltige
 *          Adresse werden uebergangen, darum kuemmert sich mqdisplay.
 * @param   path  Dateiname
 * @param   dev   Ergebnis
 * @param   max   Groesse von dev
 * @return  Anzahl, -1 wenn die Datei fehlt oder fehlerhaft ist (gemeldet)
*******************************************************************************/
int devcfg_load(const char *path, DevCfg *dev, int max);

/*******************************************************************************
 * @brief   Sucht nach dem Namen (Gross-/Kleinschreibung zaehlt nicht).
 * @return  Index oder -1
*******************************************************************************/
int devcfg_by_name(const DevCfg *dev, int n, const char *name);

/*******************************************************************************
 * @brief   Sucht nach der I2C-Adresse.
 * @return  Index oder -1
*******************************************************************************/
int devcfg_by_address(const DevCfg *dev, int n, int address);

#endif /* DEVCFG_H */
