/*******************************************************************************
 * @file    main.c
 * @brief   picoload: laedt Bilder ueber USB in den Flash eines Pico-Displays.
 *
 * Beide Cores kennen die Bilder danach unter ihrem Dateinamen, im XML z.B.
 * rawimage="Haus" fuer Haus.bin. Die Firmware wird dafuer nicht neu geflasht.
 *
 * Der Pico muss dafuer im BOOTSEL-Modus sein: BOOTSEL-Taste halten, dabei kurz
 * RESET druecken oder das USB-Kabel einstecken.
 *
 * Mit -s gibt es die Geraetezeilen fuer mqdisplay.cfg aus (siehe devblock.h).
 * Dabei wird kein Pico umgeschaltet und keine Verbindung geoeffnet.
 *
 * Ablauf:
 *  -# alle Bilder des Ordners lesen und pruefen, der Pico bleibt unberuehrt
 *  -# den Pico ueber seine ID suchen
 *  -# Verzeichnis loeschen, Bilddaten schreiben, Verzeichnis schreiben
 *  -# Firmware starten
*******************************************************************************/
#include "devblock.h"
#include "devcfg.h"
#include "imgarea.h"
#include "picotool.h"
#include "pico_usb.h"

#include <errno.h>
#include <getopt.h>
#include <string.h>

#define DEFAULT_CFG     "mqdisplay.cfg"
#define DEFAULT_TOOL    "picotool"
#define NEEDED_FLASH_KB 2048    /**< Core1 liegt im zweiten MB            */

static ImgArea area;            /**< Bildbereich, zu gross fuer den Stack */

/*******************************************************************************
 * @brief   Gibt die Hilfe aus.
 * @param   prog  Programmname
 * @param   out   Ausgabe
*******************************************************************************/
static void usage(const char *prog, FILE *out)
{
    fprintf(out,
        "Laedt Bilder in den Flash eines Pico-Displays (Pico im BOOTSEL-Modus).\n\n"
        "Aufruf: %s [-c cfg] [-p picotool] -i ordner <display>\n"
        "        %s [-c cfg] [-p picotool] -s\n"
        "        %s -i ordner [-o datei]\n\n"
        "  <display>    DeviceName aus der cfg-Datei oder die ID des Pico (16 Hexziffern)\n"
        "  -i ordner    alle *.bin des Ordners laden, der Dateiname ist der Bildname.\n"
        "               Bilder, die nicht im Ordner liegen, sind danach nicht mehr im Pico\n"
        "  -s           Picos am USB suchen und die Geraetezeilen fuer [I2C] ausgeben. Die\n"
        "               Ausgabe ersetzt in der cfg-Datei alle Zeilen, die mit Device beginnen.\n"
        "               Picos im BOOTSEL-Modus stehen als Kommentar darunter\n"
        "  -o datei     Bildbereich nur in eine Datei schreiben\n"
        "  -c cfg       cfg-Datei von mqdisplay (Standard %s)\n"
        "  -p picotool  Programm picotool (Standard: aus dem Suchpfad)\n"
        "  -h           diese Hilfe\n\n"
        "Ohne <display> und ohne -o werden die Bilder nur geprueft.\n",
        prog, prog, prog, DEFAULT_CFG);
}

/*******************************************************************************
 * @brief   Gibt die gefundenen Picos aus.
 * @param   dev   Picos
 * @param   n     Anzahl
 * @param   cfg   Geraetezeilen
 * @param   ncfg  Anzahl
 * @param   out   Ausgabe
*******************************************************************************/
static void print_devices(const PicoDevice *dev, int n, const DevCfg *cfg, int ncfg, FILE *out)
{
    for (int i = 0; i < n; i++) {
        int c = devcfg_by_pico(cfg, ncfg, dev[i].id);
        fprintf(out, "%s%s  I2C 0x%02x  Flash %d KB  %s\n", out == stdout ? "; im BOOTSEL-Modus: " : "",
                dev[i].id, pico_id_address(dev[i].id), dev[i].flash_kb,
                c < 0 ? "(nicht in der cfg)" : cfg[c].name[0] ? cfg[c].name : "(ohne Namen)");
    }
}

/*******************************************************************************
 * @brief   Sucht das gewuenschte Display unter den gefundenen Picos.
 * @param   target  DeviceName oder ID
 * @param   dev     Picos
 * @param   n       Anzahl
 * @param   cfg     Geraetezeilen
 * @param   ncfg    Anzahl
 * @return  Index in dev oder -1 (gemeldet)
*******************************************************************************/
static int find_target(const char *target, const PicoDevice *dev, int n, const DevCfg *cfg, int ncfg)
{
    char id[PICO_ID_LEN];
    int found = -1, count = 0;
    int c = devcfg_by_name(cfg, ncfg, target);      /* der Name hat Vorrang */

    if (c < 0 && pico_id_parse(target, id) != 0) {
        fprintf(stderr, "Display '%s' steht nicht in der cfg-Datei\n", target);
        return -1;
    }
    for (int i = 0; i < n; i++)
        if (c < 0             ? strcmp(dev[i].id, id) == 0 :
            cfg[c].serial[0]  ? strcmp(dev[i].id, cfg[c].serial) == 0 :
                                pico_id_address(dev[i].id) == cfg[c].address) {
            found = i;
            count++;
        }
    if (count == 1) return found;
    if (count > 1)
        fprintf(stderr, "%d Picos haben die I2C-Adresse von '%s'. Bitte die ID statt des Namens angeben:\n",
                count, target);
    else
        fprintf(stderr, "'%s' ist nicht im BOOTSEL-Modus%s\n", target, n ? ", gefunden wurden:" : "");
    print_devices(dev, n, cfg, ncfg, stderr);
    return -1;
}

/*******************************************************************************
 * @brief   Schreibt den Bildbereich in eine Datei.
 * @param   path  Dateiname
 * @return  0 bei Erfolg, -1 bei Fehler (gemeldet)
*******************************************************************************/
static int write_file(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "%s: %s\n", path, strerror(errno)); return -1; }
    size_t n = fwrite(area.data, 1, area.used, f);
    if (fclose(f) != 0 || n != area.used) {
        fprintf(stderr, "%s: %s\n", path, strerror(errno));
        return -1;
    }
    printf("%s geschrieben, gehoert an Adresse 0x%08x\n", path, PIMG_BASE);
    return 0;
}

/*******************************************************************************
 * @brief   Programmeinstieg.
 * @param   argc  Anzahl Argumente
 * @param   argv  Argumente, siehe usage()
 * @return  0 bei Erfolg, 1 bei Fehler, 2 bei falschem Aufruf
*******************************************************************************/
int main(int argc, char **argv)
{
    const char *cfg_path = DEFAULT_CFG, *tool = DEFAULT_TOOL, *dir = NULL, *out = NULL;
    int scan = 0, opt;
    while ((opt = getopt(argc, argv, "i:o:c:p:sh")) != -1) {
        switch (opt) {
        case 'i': dir = optarg;      break;
        case 'o': out = optarg;      break;
        case 'c': cfg_path = optarg; break;
        case 'p': tool = optarg;     break;
        case 's': scan = 1;          break;
        case 'h': usage(argv[0], stdout); return 0;
        default:  usage(argv[0], stderr); return 2;
        }
    }
    const char *target = optind < argc ? argv[optind] : NULL;
    if (argc - optind > 1 || (scan ? dir || out || target : !dir) || (out && target)) {
        usage(argv[0], stderr);
        return 2;
    }

    if (dir) {
        if (imgarea_build(dir, &area) < 0 || imgarea_verify(&area) != 0) {
            if (target) fprintf(stderr, "Der Pico wurde nicht veraendert.\n");
            return 1;
        }
        imgarea_list(&area, stdout);
        if (out) return write_file(out) == 0 ? 0 : 1;
        if (!target) return 0;
    }

    static DevCfg cfg[DEVCFG_MAX];
    PicoDevice dev[PICOTOOL_MAX];
    char id[PICO_ID_LEN];
    int ncfg = devcfg_load(cfg_path, cfg, DEVCFG_MAX);
    if (ncfg < 0) {
        if (target && pico_id_parse(target, id) != 0) return 1;
        ncfg = 0;                       /* mit ID oder -s geht es auch ohne cfg */
    }

    if (scan) {
        char usb[PICO_USB_MAX][PICO_ID_LEN];
        int nusb = pico_usb_scan(usb, PICO_USB_MAX);
        devblock_print(stdout, cfg_path, cfg, ncfg, usb, nusb);
        fflush(stdout);
        int n = picotool_scan(tool, dev, PICOTOOL_MAX, nusb == 0);
        print_devices(dev, n, cfg, ncfg, stdout);
        if (nusb == 0 && n <= 0) fprintf(stderr, "Kein Pico am USB gefunden\n");
        return nusb > 0 || n > 0 ? 0 : 1;
    }
    int n = picotool_scan(tool, dev, PICOTOOL_MAX, 1);
    if (n < 0) return 1;

    int i = find_target(target, dev, n, cfg, ncfg);
    if (i < 0) return 1;
    if (dev[i].flash_kb && dev[i].flash_kb < NEEDED_FLASH_KB) {
        fprintf(stderr, "Der Pico hat nur %d KB Flash, noetig sind %d KB\n", dev[i].flash_kb, NEEDED_FLASH_KB);
        return 1;
    }
    if (picotool_write_images(tool, dev[i].id, &area) != 0) {
        fprintf(stderr, "Laden abgebrochen. Der Pico startet mit den eingebauten Bildern, "
                        "bitte picoload noch einmal aufrufen.\n");
        return 1;
    }
    if (picotool_reboot(tool, dev[i].id) != 0) {
        fprintf(stderr, "Die Bilder sind geladen, aber der Pico startet nicht. Bitte RESET druecken.\n");
        return 1;
    }
    int c = devcfg_by_pico(cfg, ncfg, dev[i].id);
    printf("Bilder sind geladen, der Pico startet neu. Danach das Layout laden:\n");
    if (c >= 0 && cfg[c].serial[0]) printf("  ./i2csetup %s <datei.xml>\n", dev[i].id);
    else                            printf("  ./i2csetup 0x%02x <datei.xml>\n", pico_id_address(dev[i].id));
    return 0;
}
