/*******************************************************************************
 * @file    devcfg.c
 * @brief   Liest die Geraetezeilen aus [I2C] in mqdisplay.cfg.
*******************************************************************************/
#include "devcfg.h"

#include "ini.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/** Ziel fuer handle_line(). */
typedef struct {
    DevCfg *dev;                /**< Ergebnis */
    int     n;                  /**< Anzahl   */
    int     max;                /**< Groesse  */
} Target;

/*******************************************************************************
 * @brief   Zeilen-Handler fuer ini_parse().
 * @see     IniLineHandler
*******************************************************************************/
static int handle_line(void *user, const char *section, char *line, const char *path, int lineno)
{
    Target *t = user;
    DevCfg d = { "", "", 0, "" };
    char *save;

    if (strcasecmp(section, "I2C") != 0 || strncasecmp(line, "Device", 6) != 0 || t->n >= t->max) return 0;
    for (char *part = strtok_r(line, ",", &save); part; part = strtok_r(NULL, ",", &save)) {
        char *eq = strchr(part, '=');
        if (!eq) continue;
        *eq = '\0';
        const char *key = ini_trim(part), *value = ini_trim(eq + 1);
        if (strcasecmp(key, "DeviceName") == 0) {
            snprintf(d.name, sizeof d.name, "%s", value);
        } else if (strcasecmp(key, "DeviceID") == 0) {
            snprintf(d.number, sizeof d.number, "%s", value);
        } else if (strcasecmp(key, "DeviceSerial") == 0) {
            if (pico_id_parse_exact(value, d.serial) != 0) d.serial[0] = '\0';
        } else if (strcasecmp(key, "DeviceAddr") == 0) {
            int hex = value[0] == '0' && (value[1] == 'x' || value[1] == 'X');
            d.address = (int)strtol(value, NULL, hex ? 16 : 10);
        }
    }
    if (d.serial[0]) d.address = pico_id_address(d.serial);
    if (d.address >= 0x03 && d.address <= 0x77) t->dev[t->n++] = d;
    else fprintf(stderr, "%s:%d: keine gueltige DeviceAddr oder DeviceSerial, Zeile uebergangen\n", path, lineno);
    return 0;
}

/*******************************************************************************
 * @brief   Zeilen-Handler fuer devcfg_bus().
 * @see     IniLineHandler
*******************************************************************************/
static int handle_bus(void *user, const char *section, char *line, const char *path, int lineno)
{
    (void)path; (void)lineno;
    char *eq = strchr(line, '=');
    int n;
    if (strcasecmp(section, "I2C") != 0 || !eq) return 0;
    *eq = '\0';
    if (strcasecmp(ini_trim(line), "Bus") == 0 && ini_parse_int(ini_trim(eq + 1), &n) == 0) *(int *)user = n;
    return 0;
}

/*******************************************************************************
 * @brief   Liest die Nummer des I2C-Busses.
 * @see     devcfg.h
*******************************************************************************/
int devcfg_bus(const char *path)
{
    int bus = -1;
    return ini_parse(path, handle_bus, &bus) == 0 ? bus : -1;
}

/*******************************************************************************
 * @brief   Liest alle Geraetezeilen.
 * @see     devcfg.h
*******************************************************************************/
int devcfg_load(const char *path, DevCfg *dev, int max)
{
    Target t = { dev, 0, max };
    int rc = ini_parse(path, handle_line, &t);
    if (rc == INI_ERR_NOFILE) fprintf(stderr, "%s: Datei fehlt\n", path);
    return rc == 0 ? t.n : -1;
}

/*******************************************************************************
 * @brief   Sucht nach dem Namen.
 * @see     devcfg.h
*******************************************************************************/
int devcfg_by_name(const DevCfg *dev, int n, const char *name)
{
    int found = -1;
    for (int i = 0; i < n; i++) {
        if (strcasecmp(dev[i].name, name) != 0) continue;
        if (dev[i].serial[0]) return i;
        if (found < 0) found = i;
    }
    return found;
}

/*******************************************************************************
 * @brief   Sucht nach der I2C-Adresse.
 * @see     devcfg.h
*******************************************************************************/
int devcfg_by_address(const DevCfg *dev, int n, int address)
{
    for (int i = 0; i < n; i++)
        if (dev[i].address == address) return i;
    return -1;
}

/*******************************************************************************
 * @brief   Sucht die Zeile eines Pico.
 * @see     devcfg.h
*******************************************************************************/
int devcfg_by_pico(const DevCfg *dev, int n, const char *id)
{
    for (int i = 0; i < n; i++)
        if (strcmp(dev[i].serial, id) == 0) return i;
    for (int i = 0; i < n; i++)
        if (!dev[i].serial[0] && dev[i].address == pico_id_address(id)) return i;
    return -1;
}
