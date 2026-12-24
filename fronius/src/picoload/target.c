/*******************************************************************************
 * @file    target.c
 * @brief   Sucht den gewuenschten Pico und schaltet ihn um.
*******************************************************************************/
#include "target.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define LOCK_MS         15000   /**< so lange auf mqdisplay oder i2csetup warten  */
#define BOOTSEL_TRIES   80      /**< so oft nach dem Pico im BOOTSEL-Modus sehen  */
#define BOOTSEL_MS      250     /**< Abstand dafuer                               */
#define FAILED_TRIES    12      /**< dasselbe, wenn picotool einen Fehler meldet  */
#define USB_TRIES       300     /**< so oft nach dem Neustart nachsehen           */
#define USB_MS          100     /**< Abstand dafuer                               */

/*******************************************************************************
 * @brief   Sucht alle Picos am USB.
 * @see     target.h
*******************************************************************************/
int target_scan(const char *tool, PicoDevice *dev)
{
    char usb[PICO_USB_MAX][PICO_ID_LEN];
    int nusb = pico_usb_scan(usb, PICO_USB_MAX);
    int n = picotool_scan(tool, dev, PICOTOOL_MAX, nusb == 0);
    if (n < 0) return -1;
    for (int i = 0; i < nusb; i++) {
        int known = 0;
        for (int k = 0; k < n; k++) known |= strcmp(dev[k].id, usb[i]) == 0;
        if (known) continue;
        memset(&dev[n], 0, sizeof dev[n]);
        memcpy(dev[n++].id, usb[i], PICO_ID_LEN);
    }
    return n;
}

/*******************************************************************************
 * @brief   Gibt Picos aus.
 * @see     target.h
*******************************************************************************/
void target_print(const PicoDevice *dev, int n, const DevCfg *cfg, int ncfg, const char *prefix, FILE *out)
{
    for (int i = 0; i < n; i++) {
        int c = devcfg_by_pico(cfg, ncfg, dev[i].id);
        fprintf(out, "%s%s  I2C 0x%02x  ", prefix, dev[i].id, pico_id_address(dev[i].id));
        if (dev[i].bootsel) fprintf(out, "Flash %d KB  ", dev[i].flash_kb);
        fprintf(out, "%s\n", c < 0 ? "(nicht in der cfg)" : cfg[c].name[0] ? cfg[c].name : "(ohne Namen)");
    }
}

/*******************************************************************************
 * @brief   Sucht das gewuenschte Display.
 * @see     target.h
*******************************************************************************/
int target_find(const char *tool, const char *target, PicoDevice *dev, int n, const DevCfg *cfg, int ncfg)
{
    char id[PICO_ID_LEN] = "", *end;
    int found = -1, count = 0, addr = 0;
    int c = devcfg_by_name(cfg, ncfg, target);      /* der Name hat Vorrang */

    if (c >= 0) {
        memcpy(id, cfg[c].serial, sizeof id);
        addr = cfg[c].address;
    } else if (pico_id_parse(target, id) != 0) {
        id[0] = '\0';
        int hex = target[0] == '0' && (target[1] == 'x' || target[1] == 'X');
        long v = strtol(target, &end, hex ? 16 : 10);
        if (end == target || *end || v < 0x03 || v > 0x77) {
            fprintf(stderr, "Display '%s' steht nicht in der cfg-Datei und ist weder ID noch I2C-Adresse\n", target);
            return -1;
        }
        addr = (int)v;
    }
    for (int i = 0; i < n; i++)
        if (id[0] ? strcmp(dev[i].id, id) == 0 : pico_id_address(dev[i].id) == addr) {
            found = i;
            count++;
        }
    if (count == 1) return found;
    if (id[0] && picotool_present(tool, id)) {
        memset(&dev[n], 0, sizeof dev[n]);
        memcpy(dev[n].id, id, sizeof id);
        dev[n].bootsel = 1;
        return n;
    }
    if (count > 1)
        fprintf(stderr, "%d Picos haben die I2C-Adresse von '%s'. Bitte die ID statt des Namens angeben:\n",
                count, target);
    else
        fprintf(stderr, "'%s' ist nicht am USB.%s%s\n", target,
                id[0] ? "" : " Ein Pico ohne Firmware ist nur ueber seine ID zu finden.",
                n ? " Gefunden wurden:" : "");
    target_print(dev, n, cfg, ncfg, "  ", stderr);
    return -1;
}

/*******************************************************************************
 * @brief   Schaltet einen Pico in den BOOTSEL-Modus.
 * @see     target.h
*******************************************************************************/
int target_to_bootsel(const char *tool, PicoDevice *dev)
{
    static PicoUsb u;
    PicoDevice all[PICOTOOL_MAX];

    /* mit der Sperre sendet gerade weder mqdisplay noch i2csetup */
    int rc = pico_usb_open_locked(&u, dev->id, LOCK_MS);
    if (rc != PICO_USB_OK) {
        fprintf(stderr, "Pico %s: %s\n", dev->id, rc == PICO_USB_LOCKED  ? "die USB-Verbindung ist belegt" :
                                                  rc == PICO_USB_MISSING ? "ist nicht mehr am USB" : strerror(errno));
        return -1;
    }
    rc = picotool_reboot_bootsel(tool, dev->id);
    pico_usb_drop(&u);

    /* nach einem Fehler kann er trotzdem umgeschaltet sein */
    const int tries = rc == 0 ? BOOTSEL_TRIES : FAILED_TRIES;
    for (int i = 0; i < tries; i++) {
        usleep(BOOTSEL_MS * 1000);
        int n = picotool_scan(tool, all, PICOTOOL_MAX, 0);
        if (n < 0) return -1;
        for (int k = 0; k < n; k++)
            if (strcmp(all[k].id, dev->id) == 0) { *dev = all[k]; return 0; }
    }
    fprintf(stderr, "Pico %s ist nach %d s nicht im BOOTSEL-Modus erschienen\n",
            dev->id, tries * BOOTSEL_MS / 1000);
    return -1;
}

/*******************************************************************************
 * @brief   Wartet, bis der Pico wieder am USB ist.
 * @see     target.h
*******************************************************************************/
int target_wait_usb(const char *id)
{
    char usb[PICO_USB_MAX][PICO_ID_LEN];
    for (int i = 0; i < USB_TRIES; i++) {
        int n = pico_usb_scan(usb, PICO_USB_MAX);
        for (int k = 0; k < n; k++)
            if (strcmp(usb[k], id) == 0) return 0;
        usleep(USB_MS * 1000);
    }
    return -1;
}
