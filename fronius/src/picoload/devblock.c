/*******************************************************************************
 * @file    devblock.c
 * @brief   Bildet die Geraetezeilen fuer [I2C] in mqdisplay.cfg.
*******************************************************************************/
#include "devblock.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MAX_LINES   (2 * DEVCFG_MAX)    /**< Zeilen der cfg und neue Picos */

/** Was mit einer Zeile der cfg geschieht. */
typedef enum {
    KEEP,                       /**< unveraendert                          */
    ABSENT,                     /**< unveraendert, Pico ist nicht am USB   */
    CONVERTED,                  /**< DeviceSerial statt DeviceAddr         */
    AMBIGUOUS,                  /**< mehrere Picos passen: Kommentar       */
    DUPLICATE                   /**< Pico steht schon mit DeviceSerial da  */
} Action;

/*******************************************************************************
 * @brief   Gibt eine Geraetezeile aus.
 * @param   out  Ausgabe
 * @param   d    Zeile
*******************************************************************************/
static void print_line(FILE *out, const DevCfg *d)
{
    if (d->number[0]) fprintf(out, "DeviceID=%s, ", d->number);
    if (d->name[0])   fprintf(out, "DeviceName=%s, ", d->name);
    if (d->serial[0]) fprintf(out, "DeviceSerial=%s\n", d->serial);
    else              fprintf(out, "DeviceAddr=0x%02x\n", d->address);
}

/*******************************************************************************
 * @brief   Sucht eine ID unter den Zeilen mit DeviceSerial.
 * @return  1 wenn sie vorkommt, sonst 0
*******************************************************************************/
static int has_serial(const DevCfg *d, int n, const char *id)
{
    for (int i = 0; i < n; i++)
        if (strcmp(d[i].serial, id) == 0) return 1;
    return 0;
}

/*******************************************************************************
 * @brief   Legt die Zeile fuer einen unbekannten Pico an: kleinste freie
 *          DeviceID, Name aus den letzten Ziffern der ID. Ist der Name schon
 *          vergeben, werden es mehr Ziffern.
 * @param   d     Ergebnis
 * @param   id    ID des Pico
 * @param   used  vergebene Zeilen
 * @param   n     Anzahl
*******************************************************************************/
static void new_line(DevCfg *d, const char *id, const DevCfg *used, int n)
{
    int number = 1, digits = 4;
    memset(d, 0, sizeof *d);
    for (int i = 0; i < n; i++)
        if (atoi(used[i].number) == number) { number++; i = -1; }
    do {
        snprintf(d->name, sizeof d->name, "Pico_%s", id + PICO_ID_LEN - 1 - digits);
        digits++;
    } while (devcfg_by_name(used, n, d->name) >= 0 && digits < PICO_ID_LEN);
    snprintf(d->number, sizeof d->number, "%d", number);
    memcpy(d->serial, id, PICO_ID_LEN);
    d->address = pico_id_address(id);
}

/*******************************************************************************
 * @brief   Entscheidet, was mit einer Zeile der cfg geschieht.
 * @param   d     Zeile, bekommt bei CONVERTED die ID
 * @param   cfg   alle Zeilen der cfg
 * @param   ncfg  Anzahl
 * @param   usb   IDs der Picos am USB
 * @param   nusb  Anzahl
 * @return  Action
*******************************************************************************/
static Action decide(DevCfg *d, const DevCfg *cfg, int ncfg, char usb[][PICO_ID_LEN], int nusb)
{
    int match = -1, matches = 0, known = 0;
    for (int i = 0; i < nusb; i++) {
        if (d->serial[0] && strcmp(usb[i], d->serial) == 0) return KEEP;
        if (pico_id_address(usb[i]) != d->address || has_serial(cfg, ncfg, usb[i])) continue;
        match = i;
        matches++;
    }
    if (d->serial[0]) return ABSENT;
    for (int i = 0; i < ncfg; i++) known |= cfg[i].serial[0] && cfg[i].address == d->address;
    if (known) return matches ? AMBIGUOUS : DUPLICATE;
    if (matches == 0) return ABSENT;
    if (matches > 1) return AMBIGUOUS;
    memcpy(d->serial, usb[match], PICO_ID_LEN);
    return CONVERTED;
}

/*******************************************************************************
 * @brief   Gibt den Block aus.
 * @see     devblock.h
*******************************************************************************/
void devblock_print(FILE *out, const char *path, const DevCfg *cfg, int ncfg,
                    char usb[][PICO_ID_LEN], int nusb)
{
    static DevCfg used[MAX_LINES];      /* Namen und Nummern, auch die der Kommentare */
    static Action action[DEVCFG_MAX];
    int n = ncfg;

    memcpy(used, cfg, (size_t)ncfg * sizeof *cfg);
    for (int i = 0; i < ncfg; i++) action[i] = decide(&used[i], cfg, ncfg, usb, nusb);

    fprintf(out, "; Geraetezeilen fuer [I2C], ersetzen alle Zeilen mit Device... in %s\n", path);
    for (int i = 0; i < ncfg; i++) {
        const DevCfg *d = &used[i];
        switch (action[i]) {
        case ABSENT:
            fprintf(out, d->serial[0] ? "; %s ist derzeit nicht am USB\n" : "; %s ist nicht am USB, bleibt am I2C-Bus\n",
                    d->name[0] ? d->name : "Dieses Display");
            break;
        case AMBIGUOUS:
            fprintf(out, "; mehrere Picos haben die Adresse 0x%02x, bitte unten den richtigen umbenennen:\n; ", d->address);
            break;
        case DUPLICATE:
            fprintf(out, "; dieser Pico steht schon mit DeviceSerial in der cfg:\n; ");
            break;
        case KEEP:
        case CONVERTED:
            break;
        }
        print_line(out, d);
    }
    for (int i = 0; i < nusb && n < MAX_LINES; i++) {
        if (has_serial(used, n, usb[i])) continue;
        new_line(&used[n], usb[i], used, n);
        fprintf(out, "; neuer Pico, I2C-Adresse waere 0x%02x\n", used[n].address);
        print_line(out, &used[n]);
        n++;
    }
}
