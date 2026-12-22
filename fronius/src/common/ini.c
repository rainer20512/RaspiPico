/*******************************************************************************
 * @file    ini.c
 * @brief   Einfacher, erweiterbarer Parser fuer INI-Dateien.
*******************************************************************************/
#include "ini.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <errno.h>

/*******************************************************************************
 * @brief   Entfernt Leerzeichen am Anfang und Ende.
 * @see     ini.h
*******************************************************************************/
char *ini_trim(char *s)
{
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = '\0';
    return s;
}

/*******************************************************************************
 * @brief   Wandelt einen String vollstaendig in eine Ganzzahl.
 * @see     ini.h
*******************************************************************************/
int ini_parse_int(const char *s, int *out)
{
    char *end;
    long v = strtol(s, &end, 10);
    while (isspace((unsigned char)*end)) end++;
    if (end == s || *end != '\0') return -1;
    *out = (int)v;
    return 0;
}

/*******************************************************************************
 * @brief   Schneidet einen Kommentar (';' oder '#') ab.
 * @param   s  Zeile
*******************************************************************************/
static void strip_comment(char *s)
{
    for (char *p = s; *p; p++)
        if (*p == ';' || *p == '#') { *p = '\0'; return; }
}

/*******************************************************************************
 * @brief   Liest eine INI-Datei zeilenweise.
 * @see     ini.h
*******************************************************************************/
int ini_parse(const char *path, IniLineHandler handler, void *user)
{
    FILE *f = fopen(path, "r");
    if (!f) {
        if (errno == ENOENT) return INI_ERR_NOFILE;
        perror(path);
        return -1;
    }

    char buf[INI_LINE_MAX];
    char section[INI_SECTION_MAX] = "";
    int lineno = 0, rc = 0;

    while (fgets(buf, sizeof buf, f)) {
        lineno++;
        strip_comment(buf);
        char *line = ini_trim(buf);
        if (!*line) continue;

        if (*line == '[') {
            char *end = strchr(line, ']');
            if (!end) {
                fprintf(stderr, "%s:%d: ']' fehlt\n", path, lineno);
                rc = -1;
                break;
            }
            *end = '\0';
            snprintf(section, sizeof section, "%s", ini_trim(line + 1));
            continue;
        }
        if (handler(user, section, line, path, lineno) != 0) {
            rc = -1;
            break;
        }
    }
    fclose(f);
    return rc;
}

/*******************************************************************************
 * @brief   Verarbeitet eine "Schluessel = Wert"-Zeile anhand einer Tabelle.
 * @see     ini.h
*******************************************************************************/
int ini_apply_key(const IniKey *keys, size_t n, void *target, const char *section,
                  char *line, const char *path, int lineno)
{
    char *eq = strchr(line, '=');
    if (!eq) {
        fprintf(stderr, "%s:%d: '=' erwartet\n", path, lineno);
        return -1;
    }
    *eq = '\0';
    char *key = ini_trim(line), *value = ini_trim(eq + 1);

    for (size_t i = 0; i < n; i++) {
        if (strcasecmp(section, keys[i].section) == 0 && strcasecmp(key, keys[i].key) == 0) {
            if (keys[i].set(target, value) != 0) {
                fprintf(stderr, "%s:%d: ungueltiger Wert fuer %s: '%s'\n", path, lineno, key, value);
                return -1;
            }
            return 0;
        }
    }
    fprintf(stderr, "%s:%d: unbekannte Einstellung '%s' in [%s] (ignoriert)\n",
            path, lineno, key, section);
    return 0;
}
