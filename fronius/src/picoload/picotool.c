/*******************************************************************************
 * @file    picotool.c
 * @brief   Spricht Picos im BOOTSEL-Modus ueber das Programm picotool an.
*******************************************************************************/
#include "picotool.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define USB_TRIES   3           /**< so oft wird ein gestoerter Aufruf versucht   */
#define USB_PAUSE_S 2           /**< Pause dazwischen                             */
/** Rueckgabewerte von picotool 2.1.1 fuer eine gestoerte Verbindung. */
#define USB_TROUBLE(rc) ((rc) == 247 || (rc) == 249 || (rc) == 250)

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
        signal(SIGINT, SIG_DFL);        /* Strg-C beendet picotool, picoload meldet es */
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
            dev[n].bootsel = 1;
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
int picotool_scan(const char *tool, PicoDevice *dev, int max, int show)
{
    static char out[16384];
    char *argv[] = { (char *)tool, "info", "-d", NULL };
    if (run(argv, out, sizeof out) < 0) return -1;
    int n = picotool_parse_info(out, dev, max);
    if (n == 0 && show) fprintf(stderr, "%s meldet:\n%s\n", tool, out);
    return n;
}

/*******************************************************************************
 * @brief   Startet picotool, bei gestoerter Verbindung noch einmal. Meldet der
 *          Kernel gerade das Laufwerk des BOOTSEL-Modus an, setzt er den
 *          Anschluss zurueck, und ein laufender Aufruf bricht ab. Nur fuer
 *          Aufrufe, die man wiederholen darf.
 * @param   argv  Argumente
 * @return  0 bei Erfolg, -1 bei Fehler (gemeldet)
*******************************************************************************/
static int run_repeated(char *const argv[])
{
    for (int i = 1; ; i++) {
        int rc = run(argv, NULL, 0);
        if (rc == 0) return 0;
        if (rc < 0) return -1;
        if (!USB_TROUBLE(rc) || i == USB_TRIES) {
            fprintf(stderr, "%s %s ist fehlgeschlagen (%d)\n", argv[0], argv[1], rc);
            return -1;
        }
        fprintf(stderr, "Die USB-Verbindung ist gestoert, versuche es noch einmal\n");
        sleep(USB_PAUSE_S);
    }
}

/*******************************************************************************
 * @brief   Legt eine leere temporaere Datei an.
 * @param   path  Vorlage mit XXXXXX, bekommt den Namen
 * @return  Datei zum Lesen und Schreiben oder NULL (gemeldet)
*******************************************************************************/
static FILE *temp_file(char *path)
{
    int fd = mkstemp(path);
    FILE *f = fd < 0 ? NULL : fdopen(fd, "w+b");
    if (f) return f;
    perror(path);
    if (fd >= 0) { close(fd); unlink(path); }
    return NULL;
}

/*******************************************************************************
 * @brief   Prueft, ob ein bestimmter Pico im BOOTSEL-Modus ist.
 * @see     picotool.h
*******************************************************************************/
int picotool_present(const char *tool, const char *id)
{
    char out[2000];
    char *argv[] = { (char *)tool, "info", "-d", "--ser", (char *)id, NULL };
    return run(argv, out, sizeof out) == 0;
}

/*******************************************************************************
 * @brief   Loescht einen Teil des Flash.
 * @see     picotool.h
*******************************************************************************/
int picotool_erase(const char *tool, const char *id, uint32_t from, uint32_t to)
{
    char a[16], b[16];
    snprintf(a, sizeof a, "%08x", (unsigned)from);
    snprintf(b, sizeof b, "%08x", (unsigned)to);
    char *argv[] = { (char *)tool, "erase", "-r", a, b, "--ser", (char *)id, NULL };
    return run_repeated(argv);
}

/*******************************************************************************
 * @brief   Schreibt einen Teil des Flash und prueft ihn.
 * @see     picotool.h
*******************************************************************************/
int picotool_load(const char *tool, const char *id, uint32_t addr, const uint8_t *data, size_t len)
{
    char path[] = "/tmp/picoload-XXXXXX", offset[16];
    FILE *f = temp_file(path);
    if (!f) return -1;
    size_t written = fwrite(data, 1, len, f);
    int rc = -1;
    if (fclose(f) != 0 || written != len) {
        perror(path);
    } else {
        snprintf(offset, sizeof offset, "%08x", (unsigned)addr);
        /* -u ueberspringt unveraenderte Sektoren, -v liest zur Kontrolle zurueck */
        char *argv[] = { (char *)tool, "load", "-u", "-v", path, "-t", "bin", "-o", offset,
                         "--ser", (char *)id, NULL };
        rc = run_repeated(argv);
    }
    unlink(path);
    return rc;
}

/*******************************************************************************
 * @brief   Liest einen Teil des Flash.
 * @see     picotool.h
*******************************************************************************/
int picotool_save(const char *tool, const char *id, uint32_t from, uint32_t to, uint8_t *data)
{
    char path[] = "/tmp/picoload-XXXXXX", a[16], b[16];
    FILE *f = temp_file(path);
    if (!f) return -1;
    snprintf(a, sizeof a, "%08x", (unsigned)from);
    snprintf(b, sizeof b, "%08x", (unsigned)to);
    char *argv[] = { (char *)tool, "save", "-r", a, b, path, "-t", "bin", "--ser", (char *)id, NULL };
    int rc = run_repeated(argv);
    fclose(f);                          /* picotool kann die Datei ersetzt haben */
    if (rc == 0) {
        size_t n = 0;
        f = fopen(path, "rb");
        if (f) { n = fread(data, 1, to - from, f); fclose(f); }
        if (n != to - from) {
            fprintf(stderr, "%s hat zu wenig Daten gelesen\n", tool);
            rc = -1;
        }
    }
    unlink(path);
    return rc;
}

/*******************************************************************************
 * @brief   Schaltet einen Pico in den BOOTSEL-Modus.
 * @see     picotool.h
*******************************************************************************/
int picotool_reboot_bootsel(const char *tool, const char *id)
{
    char out[2000];
    char *argv[] = { (char *)tool, "info", "-d", "-F", "--ser", (char *)id, NULL };
    int rc = run(argv, out, sizeof out);
    if (rc > 0) fprintf(stderr, "%s%s %s ist fehlgeschlagen (%d)\n", out, argv[0], argv[1], rc);
    return rc == 0 ? 0 : -1;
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
