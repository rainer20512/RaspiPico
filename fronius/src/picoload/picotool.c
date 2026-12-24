/*******************************************************************************
 * @file    picotool.c
 * @brief   Spricht Picos im BOOTSEL-Modus ueber das Programm picotool an.
*******************************************************************************/
#include "picotool.h"

#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

/*******************************************************************************
 * @brief   Normiert eine ID.
 * @see     picotool.h
*******************************************************************************/
int pico_id_parse(const char *text, char id[PICO_ID_LEN])
{
    if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) text += 2;
    int n = 0;
    for (; n < PICO_ID_LEN - 1; n++) {
        if (!isxdigit((unsigned char)text[n])) return -1;
        id[n] = (char)toupper((unsigned char)text[n]);
    }
    id[n] = '\0';
    return text[n] == '\0' ? 0 : -1;
}

/*******************************************************************************
 * @brief   I2C-Adresse zu einer ID.
 * @see     picotool.h
*******************************************************************************/
int pico_id_address(const char *id)
{
    unsigned sum = 0;
    for (int i = 0; i < PICO_ID_LEN - 1; i += 2) {
        char hex[3] = { id[i], id[i + 1], '\0' };
        sum += (unsigned)strtoul(hex, NULL, 16);
    }
    return (int)((sum & 0xFF) % 0x70 + 8);      /* die Firmware summiert in uint8_t */
}

/*******************************************************************************
 * @brief   Startet picotool und wartet auf das Ende.
 * @param   argv  Argumente, argv[0] ist das Programm, NULL am Ende
 * @param   out   NULL: Ausgabe erscheint direkt. Sonst Puffer fuer stdout und
 *                stderr, zu lange Ausgaben werden abgeschnitten
 * @param   size  Groesse von out
 * @return  Rueckgabewert des Programms, -1 wenn es nicht gestartet werden kann
 *          oder abgebrochen wurde (gemeldet)
*******************************************************************************/
static int run(char *const argv[], char *out, size_t size)
{
    int fd[2] = { -1, -1 }, status;
    if (out && pipe(fd) != 0) { perror("pipe"); return -1; }
    fflush(NULL);

    pid_t pid = fork();
    if (pid < 0) {
        perror("fork");
        if (out) { close(fd[0]); close(fd[1]); }
        return -1;
    }
    if (pid == 0) {
        if (out) {
            dup2(fd[1], STDOUT_FILENO);
            dup2(fd[1], STDERR_FILENO);
            close(fd[0]);
            close(fd[1]);
        }
        execvp(argv[0], argv);
        _exit(127);
    }
    if (out) {
        size_t n = 0;
        char buf[512];
        ssize_t got;
        close(fd[1]);
        while ((got = read(fd[0], buf, sizeof buf)) != 0) {
            if (got < 0 && errno == EINTR) continue;
            if (got < 0) break;
            size_t len = (size_t)got < size - 1 - n ? (size_t)got : size - 1 - n;
            memcpy(out + n, buf, len);
            n += len;
        }
        out[n] = '\0';
        close(fd[0]);
    }
    while (waitpid(pid, &status, 0) < 0)
        if (errno != EINTR) { perror("waitpid"); return -1; }
    if (!WIFEXITED(status)) {
        fprintf(stderr, "%s wurde abgebrochen\n", argv[0]);
        return -1;
    }
    if (WEXITSTATUS(status) == 127) {
        fprintf(stderr, "%s laesst sich nicht starten. Ist picotool ab Version 2.1.1 installiert?\n", argv[0]);
        return -1;
    }
    return WEXITSTATUS(status);
}

/*******************************************************************************
 * @brief   Startet einen Befehl von picotool, die Ausgabe erscheint direkt.
 * @param   argv  Argumente, NULL am Ende
 * @return  0 bei Erfolg, -1 bei Fehler (gemeldet)
*******************************************************************************/
static int run_checked(char *const argv[])
{
    int rc = run(argv, NULL, 0);
    if (rc > 0) fprintf(stderr, "%s %s ist mit Fehler %d beendet\n", argv[0], argv[1], rc);
    return rc == 0 ? 0 : -1;
}

/*******************************************************************************
 * @brief   Liest die Ausgabe von "picotool info -d".
 *
 * Je Pico steht dort "flash size:  2048K" und danach "flash id:  0x...".
 *
 * @see     picotool.h
*******************************************************************************/
int picotool_parse_info(const char *text, PicoDevice *dev, int max)
{
    int n = 0, flash_kb = 0;
    while (*text && n < max) {
        char line[256];
        size_t len = strcspn(text, "\r\n");
        snprintf(line, sizeof line, "%.*s", (int)(len < sizeof line ? len : sizeof line - 1), text);
        text += len;
        text += strspn(text, "\r\n");

        char *p, value[64];
        if ((p = strstr(line, "flash size:")) != NULL) {
            flash_kb = atoi(p + strlen("flash size:"));
        } else if ((p = strstr(line, "flash id:")) != NULL &&
                   sscanf(p + strlen("flash id:"), "%63s", value) == 1 &&
                   pico_id_parse(value, dev[n].id) == 0) {
            dev[n++].flash_kb = flash_kb;
            flash_kb = 0;
        }
    }
    return n;
}

/*******************************************************************************
 * @brief   Sucht alle Picos im BOOTSEL-Modus.
 * @see     picotool.h
*******************************************************************************/
int picotool_scan(const char *tool, PicoDevice *dev, int max)
{
    static char out[16384];
    char *argv[] = { (char *)tool, "info", "-d", NULL };
    if (run(argv, out, sizeof out) < 0) return -1;
    int n = picotool_parse_info(out, dev, max);
    if (n == 0) fprintf(stderr, "%s meldet:\n%s\n", tool, out);     /* z.B. fehlende Rechte */
    return n;
}

/*******************************************************************************
 * @brief   Schreibt einen Teil des Bildbereichs und prueft ihn.
 * @param   tool  Programm
 * @param   id    ID des Pico
 * @param   addr  Adresse im Flash
 * @param   data  Daten
 * @param   len   Laenge
 * @return  0 bei Erfolg, -1 bei Fehler (gemeldet)
*******************************************************************************/
static int load(const char *tool, const char *id, uint32_t addr, const uint8_t *data, size_t len)
{
    char path[] = "/tmp/picoload-XXXXXX", offset[16];
    int fd = mkstemp(path);
    FILE *f = fd < 0 ? NULL : fdopen(fd, "wb");
    if (!f) {
        perror(path);
        if (fd >= 0) { close(fd); unlink(path); }
        return -1;
    }
    size_t written = fwrite(data, 1, len, f);
    int rc = -1;
    if (fclose(f) != 0 || written != len) {
        perror(path);
    } else {
        snprintf(offset, sizeof offset, "%08x", (unsigned)addr);
        /* -u ueberspringt unveraenderte Sektoren, -v liest zur Kontrolle zurueck */
        char *argv[] = { (char *)tool, "load", "-u", "-v", path, "-t", "bin", "-o", offset,
                         "--ser", (char *)id, NULL };
        rc = run_checked(argv);
    }
    unlink(path);
    return rc;
}

/*******************************************************************************
 * @brief   Schreibt den Bildbereich.
 * @see     picotool.h
*******************************************************************************/
int picotool_write_images(const char *tool, const char *id, const ImgArea *area)
{
    char from[16], to[16];
    snprintf(from, sizeof from, "%08x", PIMG_BASE);
    snprintf(to, sizeof to, "%08x", PIMG_BASE + PIMG_SECTOR);
    char *erase[] = { (char *)tool, "erase", "-r", from, to, "--ser", (char *)id, NULL };

    if (run_checked(erase) != 0) return -1;
    if (area->used > PIMG_SECTOR &&
        load(tool, id, PIMG_BASE + PIMG_SECTOR, area->data + PIMG_SECTOR, area->used - PIMG_SECTOR) != 0)
        return -1;
    return load(tool, id, PIMG_BASE, area->data, PIMG_SECTOR);
}

/*******************************************************************************
 * @brief   Startet die Firmware des Pico.
 * @see     picotool.h
*******************************************************************************/
int picotool_reboot(const char *tool, const char *id)
{
    char *argv[] = { (char *)tool, "reboot", "--ser", (char *)id, NULL };
    return run_checked(argv);
}
