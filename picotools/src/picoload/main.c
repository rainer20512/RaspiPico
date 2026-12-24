/*******************************************************************************
 * @file    main.c
 * @brief   picoload: laedt Bilder und Firmware ueber USB in den Flash eines
 *          Pico-Displays.
 *
 * Beide Cores kennen die Bilder danach unter ihrem Dateinamen, im XML z.B.
 * rawimage="Haus" fuer Haus.bin. Die Firmware wird dafuer nicht neu geflasht.
 *
 * Laeuft auf dem Pico eine Firmware mit USB (Changes 037), schaltet picoload ihn
 * selbst in den BOOTSEL-Modus. Sonst: BOOTSEL-Taste halten, dabei kurz RESET
 * druecken oder das USB-Kabel einstecken.
 *
 * Mit -s gibt es die Geraetezeilen fuer mqdisplay.cfg aus (siehe devblock.h).
 * Dabei wird kein Pico umgeschaltet und keine Verbindung geoeffnet.
 *
 * Ablauf:
 *  -# alle Dateien lesen und pruefen, der Pico bleibt unberuehrt
 *  -# den Pico suchen und in den BOOTSEL-Modus schalten
 *  -# Bilder, dann Cores schreiben (Reihenfolge siehe flash.h)
 *  -# Firmware starten, auf USB warten, Layout laden
 *  -# mqdisplay benachrichtigen, es verbindet sich dann sofort neu
*******************************************************************************/
#include "devblock.h"
#include "devcfg.h"
#include "flash.h"
#include "imgarea.h"
#include "layout.h"
#include "pico_notify.h"
#include "pico_usb.h"
#include "picotool.h"
#include "target.h"

#include <errno.h>
#include <getopt.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>

#define DEFAULT_CFG     "mqdisplay.cfg"
#define DEFAULT_TOOL    "picotool"
#define NEEDED_FLASH_KB 2048    /**< Core1 liegt im zweiten MB            */

/** Kommandozeile. */
typedef struct {
    const char *cfg;            /**< cfg-Datei von mqdisplay              */
    const char *tool;           /**< Programm picotool                    */
    const char *dir;            /**< Ordner mit Bildern oder NULL         */
    const char *out;            /**< Bildbereich in diese Datei oder NULL */
    const char *xml;            /**< Layout oder NULL                     */
    const char *uf2[2];         /**< Firmware fuer Core0 und Core1 oder NULL */
    const char *target;         /**< Display oder NULL                    */
    int         scan;           /**< 1 = Picos suchen                     */
} Options;

static ImgArea   area;          /**< Bildbereich, zu gross fuer den Stack */
static CoreImage core[2];       /**< Firmware fuer Core0 und Core1        */

/*******************************************************************************
 * @brief   Gibt die Hilfe aus.
 * @param   prog  Programmname
 * @param   out   Ausgabe
*******************************************************************************/
static void usage(const char *prog, FILE *out)
{
    fprintf(out,
        "Laedt Bilder und Firmware in den Flash eines Pico-Displays am USB.\n\n"
        "Aufruf: %s [-c cfg] [-p picotool] [-i ordner] [-0 uf2] [-1 uf2] [-x xml] <display>\n"
        "        %s [-c cfg] [-p picotool] -s\n"
        "        %s -i ordner [-o datei]\n\n"
        "  <display>    DeviceName aus der cfg-Datei, ID des Pico (16 Hexziffern) oder seine\n"
        "               I2C-Adresse. Ist er nicht im BOOTSEL-Modus, wird er umgeschaltet\n"
        "  -i ordner    alle *.bin des Ordners laden, der Dateiname ist der Bildname.\n"
        "               Bilder, die nicht im Ordner liegen, sind danach nicht mehr im Pico\n"
        "  -0 uf2       Firmware fuer Core0 laden, die Bilder bleiben\n"
        "  -1 uf2       Firmware fuer Core1 laden, die Bilder bleiben\n"
        "  -x xml       danach dieses Layout laden\n"
        "  -s           Picos am USB suchen und die Geraetezeilen fuer [I2C] ausgeben. Die\n"
        "               Ausgabe ersetzt in der cfg-Datei alle Zeilen, die mit Device beginnen.\n"
        "               Picos im BOOTSEL-Modus stehen als Kommentar darunter\n"
        "  -o datei     Bildbereich nur in eine Datei schreiben\n"
        "  -c cfg       cfg-Datei von mqdisplay (Standard %s)\n"
        "  -p picotool  Programm picotool (Standard: aus dem Suchpfad)\n"
        "  -h           diese Hilfe\n\n"
        "Ohne <display> werden die Dateien nur geprueft.\n",
        prog, prog, prog, DEFAULT_CFG);
}

/*******************************************************************************
 * @brief   Wertet die Kommandozeile aus.
 * @param   argc  Anzahl Argumente
 * @param   argv  Argumente
 * @param   o     Ergebnis
 * @return  1 wenn es weitergeht, 0 nach -h, -1 bei falschem Aufruf
*******************************************************************************/
static int parse_options(int argc, char **argv, Options *o)
{
    int c;
    *o = (Options){ .cfg = DEFAULT_CFG, .tool = DEFAULT_TOOL };
    while ((c = getopt(argc, argv, "i:o:x:0:1:c:p:sh")) != -1) {
        switch (c) {
        case 'i': o->dir = optarg;    break;
        case 'o': o->out = optarg;    break;
        case 'x': o->xml = optarg;    break;
        case '0': o->uf2[0] = optarg; break;
        case '1': o->uf2[1] = optarg; break;
        case 'c': o->cfg = optarg;    break;
        case 'p': o->tool = optarg;   break;
        case 's': o->scan = 1;        break;
        case 'h': return 0;
        default:  return -1;
        }
    }
    int flash = o->dir || o->uf2[0] || o->uf2[1];
    if (argc - optind > 1) return -1;
    o->target = optind < argc ? argv[optind] : NULL;
    if (o->scan) return flash || o->out || o->xml || o->target ? -1 : 1;
    if (!flash) return -1;
    if (o->out && (!o->dir || o->uf2[0] || o->uf2[1] || o->xml || o->target)) return -1;
    return 1;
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
 * @brief   Zeigt die Picos am USB (-s).
 * @param   o     Kommandozeile
 * @param   cfg   Geraetezeilen
 * @param   ncfg  Anzahl
 * @return  0 wenn einer gefunden wurde, sonst 1
*******************************************************************************/
static int scan(const Options *o, const DevCfg *cfg, int ncfg)
{
    char usb[PICO_USB_MAX][PICO_ID_LEN];
    PicoDevice dev[PICOTOOL_MAX];
    int nusb = pico_usb_scan(usb, PICO_USB_MAX);
    devblock_print(stdout, o->cfg, cfg, ncfg, usb, nusb);
    fflush(stdout);
    int n = picotool_scan(o->tool, dev, PICOTOOL_MAX, nusb == 0);
    target_print(dev, n, cfg, ncfg, "; im BOOTSEL-Modus: ", stdout);
    if (nusb == 0 && n <= 0) fprintf(stderr, "Kein Pico am USB gefunden\n");
    return nusb > 0 || n > 0 ? 0 : 1;
}

/*******************************************************************************
 * @brief   Schreibt alles in den Flash.
 * @param   o   Kommandozeile
 * @param   id  ID des Pico, im BOOTSEL-Modus
 * @return  FLASH_OK, FLASH_BROKEN oder FLASH_UNCHANGED (Fehler sind gemeldet).
 *          Bei FLASH_UNCHANGED koennen die Bilder schon geladen sein
*******************************************************************************/
static int write_flash(const Options *o, const char *id)
{
    if (o->dir && flash_images(o->tool, id, &area) != 0) {
        fprintf(stderr, "Laden der Bilder abgebrochen. Der Pico ist noch im BOOTSEL-Modus. Bitte denselben "
                        "Aufruf wiederholen,\nbis dahin startet er mit den eingebauten Bildern.\n");
        return FLASH_BROKEN;
    }
    if (!core[0].used && !core[1].used) return FLASH_OK;
    int rc = flash_cores(o->tool, id, &core[0], &core[1]);
    if (rc == FLASH_BROKEN)
        fprintf(stderr, "Laden der Firmware abgebrochen. Der Pico hat jetzt keine vollstaendige Firmware und "
                        "bleibt im\nBOOTSEL-Modus, auch nach einem Reset. Bitte denselben Aufruf wiederholen, "
                        "das repariert ihn.\nSteht das Display ohne DeviceSerial in der cfg-Datei, dabei statt "
                        "des Namens die ID %s angeben.\n", id);
    if (rc == FLASH_UNCHANGED) fprintf(stderr, "Die Firmware wurde nicht veraendert.\n");
    return rc;
}

/*******************************************************************************
 * @brief   Laedt das Layout ueber USB.
 * @param   id    ID des Pico
 * @param   path  Dateiname fuer Meldungen
 * @param   text  Inhalt
 * @param   len   Laenge
 * @return  0 bei Erfolg, -1 bei Fehler (gemeldet)
*******************************************************************************/
static int send_layout(const char *id, const char *path, const char *text, size_t len)
{
    static PicoUsb usb;
    int rc = pico_usb_open_locked(&usb, id, LAYOUT_LOCK_MS);
    if (rc != PICO_USB_OK) {
        fprintf(stderr, "Pico %s: %s\n", id, rc == PICO_USB_LOCKED  ? "die USB-Verbindung ist belegt" :
                                             rc == PICO_USB_MISSING ? "ist nicht am USB" : strerror(errno));
        return -1;
    }
    rc = layout_check(&usb.bus, 0, id);
    if (rc == PICO_OK) rc = layout_wait_core1(&usb.bus, 0, id);
    if (rc == PICO_OK) rc = layout_send(&usb.bus, 0, id, path, text, len);
    pico_close(&usb.bus);
    return rc == PICO_OK ? 0 : -1;
}

/*******************************************************************************
 * @brief   Programmeinstieg.
 * @param   argc  Anzahl Argumente
 * @param   argv  Argumente, siehe usage()
 * @return  0 bei Erfolg, 1 bei Fehler, 2 bei falschem Aufruf
*******************************************************************************/
int main(int argc, char **argv)
{
    Options o;
    int rc = parse_options(argc, argv, &o);
    if (rc <= 0) {
        usage(argv[0], rc == 0 ? stdout : stderr);
        return rc == 0 ? 0 : 2;
    }

    /* zuerst alle Dateien, auch wenn schon eine fehlerhaft ist */
    char *text = NULL;
    size_t len = 0;
    int bad = 0;
    if (o.dir) {
        if (imgarea_build(o.dir, &area) < 0 || imgarea_verify(&area) != 0) bad = 1;
        else imgarea_list(&area, stdout);
    }
    for (int i = 0; i < 2; i++)
        if (o.uf2[i] && uf2_load(o.uf2[i], i, &core[i]) != 0) bad = 1;
    if (o.xml && !(text = layout_read(o.xml, &len))) bad = 1;
    if (bad) {
        if (o.target) fprintf(stderr, "Der Pico wurde nicht veraendert.\n");
        return 1;
    }
    if (o.out) return write_file(o.out) == 0 ? 0 : 1;
    if (!o.scan && !o.target) return 0;

    static DevCfg cfg[DEVCFG_MAX];
    PicoDevice dev[TARGET_MAX];
    int ncfg = devcfg_load(o.cfg, cfg, DEVCFG_MAX);
    if (ncfg < 0) ncfg = 0;             /* mit ID oder -s geht es auch ohne cfg */
    if (o.scan) return scan(&o, cfg, ncfg);

    int n = target_scan(o.tool, dev);
    if (n < 0) return 1;
    int i = target_find(o.tool, o.target, dev, n, cfg, ncfg);
    if (i < 0) return 1;
    PicoDevice *pico = &dev[i];

    if (core[0].used && !core[1].used)
        printf("Hinweis: Core1 bleibt, wie er ist. Ob beide Cores zusammenpassen, laesst sich nicht pruefen.\n");
    if (core[1].used && !core[0].used)
        printf("Hinweis: Core0 bleibt, wie er ist. Ob beide Cores zusammenpassen, laesst sich nicht pruefen.\n");

    /* Eine getrennte SSH-Sitzung oder Strg-C soll das Schreiben nicht ohne Meldung beenden */
    signal(SIGHUP, SIG_IGN);
    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, SIG_IGN);

    int was_running = !pico->bootsel;
    if (was_running) {
        printf("Schalte Pico %s in den BOOTSEL-Modus\n", pico->id);
        if (target_to_bootsel(o.tool, pico) != 0) {
            fprintf(stderr, "Der Flash wurde nicht veraendert.\n");
            return 1;
        }
    }
    if (pico->flash_kb && pico->flash_kb < NEEDED_FLASH_KB) {
        fprintf(stderr, "Der Pico hat nur %d KB Flash, noetig sind %d KB\n", pico->flash_kb, NEEDED_FLASH_KB);
        if (was_running) picotool_reboot(o.tool, pico->id);
        return 1;
    }
    rc = write_flash(&o, pico->id);
    if (rc == FLASH_UNCHANGED && was_running) picotool_reboot(o.tool, pico->id);
    if (rc != FLASH_OK) return 1;
    if (picotool_reboot(o.tool, pico->id) != 0) {
        fprintf(stderr, "Alles ist geladen, aber der Pico startet nicht. Bitte RESET druecken%s.\n",
                o.xml ? " und das Layout mit i2csetup laden" : "");
        return 1;
    }
    printf("Flash ist geschrieben und geprueft, der Pico startet neu\n");
    fflush(stdout);

    /* Nach der BOOTSEL-Taste kann es eine Firmware ohne USB sein, die kommt nicht wieder */
    int back = (was_running || core[0].used || o.xml) ? target_wait_usb(pico->id) == 0 : -1;
    if (back == 0) {
        fprintf(stderr, "Pico %s meldet sich nach dem Neustart nicht am USB\n", pico->id);
        return 1;
    }
    rc = 0;
    if (o.xml) {
        rc = send_layout(pico->id, o.xml, text, len);
    } else {
        int c = devcfg_by_pico(cfg, ncfg, pico->id);
        printf("Danach das Layout laden:\n");
        if (back == 1 || (c >= 0 && cfg[c].serial[0])) printf("  ./i2csetup %s <datei.xml>\n", pico->id);
        else printf("  ./i2csetup 0x%02x <datei.xml>\n", pico_id_address(pico->id));
    }
    free(text);
    /* ohne Nachricht verbindet sich mqdisplay erst nach 5 bis 60 s neu */
    if (pico_notify_send_usb(pico->id) && o.xml && rc == 0) printf("mqdisplay sendet jetzt alle Werte neu\n");
    return rc == 0 ? 0 : 1;
}
