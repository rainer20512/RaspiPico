/*******************************************************************************
 * @file    idfile.c
 * @brief   Lesen, Abgleichen und Schreiben des Abschnitts [Identifiers].
*******************************************************************************/
#include "idfile.h"
#include "ini.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <errno.h>

/*******************************************************************************
 * @brief   Haengt einen leeren Eintrag an.
 * @param   list    Liste
 * @param   path    Dateiname fuer Fehlermeldungen
 * @param   lineno  Zeilennummer fuer Fehlermeldungen
 * @return  neuer Eintrag oder NULL, wenn die Liste voll ist
*******************************************************************************/
static IdEntry *append_entry(IdList *list, const char *path, int lineno)
{
    if (list->count >= ID_MAX_ENTRIES) {
        fprintf(stderr, "%s:%d: zu viele Eintraege (max. %d)\n", path, lineno, ID_MAX_ENTRIES);
        return NULL;
    }
    IdEntry *e = &list->entries[list->count++];
    memset(e, 0, sizeof *e);
    e->id = ID_NONE;
    return e;
}

/*******************************************************************************
 * @brief   Prueft, ob ein Text mit "<Wort>=" beginnt (Teil einer Umrechnung).
 * @param   s  Text, Leerzeichen am Anfang sind erlaubt
 * @return  1 wenn ja, sonst 0
*******************************************************************************/
static int is_assignment(const char *s)
{
    while (isspace((unsigned char)*s)) s++;
    if (!isalpha((unsigned char)*s)) return 0;
    while (isalnum((unsigned char)*s) || *s == '_') s++;
    while (isspace((unsigned char)*s)) s++;
    return *s == '=';
}

/*******************************************************************************
 * @brief   Trennt die Umrechnung vom Rest der Zeile ab.
 * @param   line  Zeile, das Komma vor der Umrechnung wird zum Stringende
 * @return  Umrechnung samt Rest der Zeile oder NULL, wenn es keine gibt
*******************************************************************************/
static char *split_conv(char *line)
{
    int commas = 0;
    for (char *p = line; *p && *p != ';' && *p != '#'; p++)
        if (*p == ',' && ++commas > 3 && is_assignment(p + 1)) {
            *p = '\0';
            return p + 1;
        }
    return NULL;
}

/*******************************************************************************
 * @brief   Schneidet einen Kommentar am Zeilenende ab.
 * @param   s     Text
 * @param   conv  1: Umrechnung, ';' vor "<Wort>=" ist dort kein Kommentar
*******************************************************************************/
static void strip_comment(char *s, int conv)
{
    for (; *s; s++)
        if (*s == '#' || (*s == ';' && !(conv && is_assignment(s + 1)))) { *s = '\0'; return; }
}

/*******************************************************************************
 * @brief   Uebernimmt die Umrechnung in einen Eintrag.
 * @param   e       Eintrag
 * @param   conv    Umrechnung oder NULL
 * @param   path    Dateiname fuer Fehlermeldungen
 * @param   lineno  Zeilennummer fuer Fehlermeldungen
 * @return  0 bei Erfolg, -1 wenn sie zu lang ist
*******************************************************************************/
static int set_conv(IdEntry *e, char *conv, const char *path, int lineno)
{
    if (!conv) return 0;
    conv = ini_trim(conv);
    if (strlen(conv) >= sizeof e->conv) {
        fprintf(stderr, "%s:%d: Umrechnung zu lang (max. %d Zeichen)\n", path, lineno, ID_MAX_CONV - 1);
        return -1;
    }
    strcpy(e->conv, conv);
    return 0;
}

/*******************************************************************************
 * @brief   Zerlegt "<ID>, <FroniusName>, <FormatStr>, <DisplayName>".
 * @param   line     Zeile, wird veraendert
 * @param   id       Ergebnis: ID oder ID_NONE
 * @param   f        Ergebnis: Zeiger auf Name, Format, DisplayName
 * @param   need_id  1: ohne gueltige Zahl als ID ist es kein Eintrag
 * @return  0 bei Erfolg, -1 wenn die Zeile kein Eintrag ist
*******************************************************************************/
static int split_entry(char *line, int *id, char *f[3], int need_id)
{
    char *field[4] = { line, NULL, NULL, NULL };
    for (int i = 1; i < 4; i++) {
        char *c = strchr(field[i - 1], ',');
        if (!c) break;
        *c = '\0';
        field[i] = c + 1;
    }
    char *idstr = ini_trim(field[0]);
    if (!field[1]) return -1;
    f[0] = ini_trim(field[1]);
    f[1] = field[2] ? ini_trim(field[2]) : "";
    f[2] = field[3] ? ini_trim(field[3]) : "";
    size_t n = strlen(f[2]);                    /* Komma vor einer leeren Umrechnung */
    if (n > 0 && f[2][n - 1] == ',') { f[2][n - 1] = '\0'; f[2] = ini_trim(f[2]); }
    if (!*f[0] || strchr(f[0], ' ')) return -1;

    *id = ID_NONE;
    if (*idstr) {
        if (ini_parse_int(idstr, id) != 0 || *id < 0) return -1;
    } else if (need_id) {
        return -1;
    }
    return 0;
}

/** Kommentarzeilen, die write_section() selbst erzeugt (werden nicht uebernommen). */
static const char *own_comments[] = {
    "; <ID>, <FroniusName>, <FormatStr>, <DisplayName>, <Umrechnung>",
    "; Eintraege ohne ID liefert der Wechselrichter derzeit nicht.",
    "; Auskommentierte Eintraege behalten ihre ID.",
    "; <ID>, <FroniusName>, <FormatStr>, <DisplayName>",    /* alt, nur noch erkennen */
};
#define OWN_COMMENTS_WRITTEN 3      /**< so viele davon werden geschrieben */

/*******************************************************************************
 * @brief   Prueft, ob es einen Eintrag mit FroniusName und DisplayName gibt.
 *          Auskommentierte Eintraege zaehlen nicht.
 * @param   list     Liste
 * @param   name     FroniusName
 * @param   display  DisplayName
 * @return  1 wenn ja, sonst 0
*******************************************************************************/
static int has_active_entry(const IdList *list, const char *name, const char *display)
{
    for (int i = 0; i < list->count; i++) {
        const IdEntry *e = &list->entries[i];
        if (e->kind == IDE_ENTRY && strcmp(e->name, name) == 0 && strcmp(e->display, display) == 0)
            return 1;
    }
    return 0;
}

/*******************************************************************************
 * @brief   Verarbeitet eine Zeile innerhalb von [Identifiers].
 * @param   list    Liste
 * @param   line    Zeile ohne Zeilenende, wird veraendert
 * @param   path    Dateiname fuer Fehlermeldungen
 * @param   lineno  Zeilennummer fuer Fehlermeldungen
 * @return  0 bei Erfolg, -1 bei Fehler
*******************************************************************************/
static int load_line(IdList *list, char *line, const char *path, int lineno)
{
    char *t = ini_trim(line);
    if (!*t) return 0;

    if (*t == ';' || *t == '#') {
        for (size_t i = 0; i < sizeof own_comments / sizeof own_comments[0]; i++)
            if (strcmp(t, own_comments[i]) == 0) return 0;

        char copy[INI_LINE_MAX], *f[3];
        int id;
        snprintf(copy, sizeof copy, "%s", t + 1);
        char *conv = split_conv(copy);
        if (split_entry(copy, &id, f, 1) == 0) {           /* auskommentierter Eintrag */
            if (idlist_find_id(list, id)) {
                fprintf(stderr, "%s:%d: ID %d doppelt vergeben\n", path, lineno, id);
                return -1;
            }
            IdEntry *e = append_entry(list, path, lineno);
            if (!e) return -1;
            e->kind = IDE_DISABLED;
            e->id = id;
            snprintf(e->name, sizeof e->name, "%s", f[0]);
            snprintf(e->format, sizeof e->format, "%s", f[1]);
            snprintf(e->display, sizeof e->display, "%s", f[2]);
            return set_conv(e, conv, path, lineno);
        }
        IdEntry *e = append_entry(list, path, lineno);       /* sonstiger Kommentar */
        if (!e) return -1;
        e->kind = IDE_COMMENT;
        snprintf(e->display, sizeof e->display, "%s", t);
        return 0;
    }

    /* Kommentar am Zeilenende abschneiden */
    char *conv = split_conv(t);
    if (conv) strip_comment(conv, 1);
    else      strip_comment(t, 0);

    char *f[3];
    int id;
    if (split_entry(t, &id, f, 0) != 0) {
        fprintf(stderr, "%s:%d: erwartet '<ID>, <FroniusName>, <FormatStr>, <DisplayName>, <Umrechnung>'\n",
                path, lineno);
        return -1;
    }
    if (id != ID_NONE && idlist_find_id(list, id)) {
        fprintf(stderr, "%s:%d: ID %d doppelt vergeben\n", path, lineno, id);
        return -1;
    }
    if (has_active_entry(list, f[0], f[2])) {
        fprintf(stderr, "%s:%d: FroniusName '%s' mit DisplayName '%s' doppelt, "
                "weitere Eintraege brauchen einen eigenen DisplayName\n", path, lineno, f[0], f[2]);
        return -1;
    }
    IdEntry *e = append_entry(list, path, lineno);
    if (!e) return -1;
    e->kind = IDE_ENTRY;
    e->id = id;
    snprintf(e->name, sizeof e->name, "%s", f[0]);
    snprintf(e->format, sizeof e->format, "%s", f[1]);
    snprintf(e->display, sizeof e->display, "%s", f[2]);
    return set_conv(e, conv, path, lineno);
}

/*******************************************************************************
 * @brief   Prueft, ob eine Zeile eine Abschnittsueberschrift ist, und
 *          liefert ggf. den Namen.
 * @param   line  Zeile (unveraendert)
 * @param   name  Puffer fuer den Abschnittsnamen
 * @param   size  Groesse von name
 * @return  1 bei Abschnittsueberschrift, sonst 0
*******************************************************************************/
static int section_header(const char *line, char *name, size_t size)
{
    while (isspace((unsigned char)*line)) line++;
    if (*line != '[') return 0;
    const char *end = strchr(line, ']');
    if (!end) return 0;
    char tmp[INI_SECTION_MAX];
    size_t n = (size_t)(end - line - 1);
    if (n >= sizeof tmp) n = sizeof tmp - 1;
    memcpy(tmp, line + 1, n);
    tmp[n] = '\0';
    snprintf(name, size, "%s", ini_trim(tmp));
    return 1;
}

/*******************************************************************************
 * @brief   Liest den Abschnitt [Identifiers] einer Datei.
 * @see     idfile.h
*******************************************************************************/
int idfile_load(const char *path, IdList *list)
{
    list->count = 0;
    FILE *f = fopen(path, "r");
    if (!f) {
        if (errno == ENOENT) return 1;
        perror(path);
        return -1;
    }

    char buf[INI_LINE_MAX], name[INI_SECTION_MAX];
    int lineno = 0, in_ids = 0, rc = 0;
    while (fgets(buf, sizeof buf, f)) {
        lineno++;
        buf[strcspn(buf, "\r\n")] = '\0';
        if (section_header(buf, name, sizeof name)) {
            in_ids = (strcasecmp(name, ID_SECTION) == 0);
            continue;
        }
        if (in_ids && load_line(list, buf, path, lineno) != 0) {
            rc = -1;
            break;
        }
    }
    fclose(f);
    return rc;
}

/*******************************************************************************
 * @brief   Sucht den ersten Eintrag mit einem FroniusNamen.
 * @see     idfile.h
*******************************************************************************/
const IdEntry *idlist_find_name(const IdList *list, const char *name)
{
    for (int i = 0; i < list->count; i++)
        if (list->entries[i].kind != IDE_COMMENT && strcmp(list->entries[i].name, name) == 0)
            return &list->entries[i];
    return NULL;
}

/*******************************************************************************
 * @brief   Sucht einen Eintrag ueber die ID.
 * @see     idfile.h
*******************************************************************************/
const IdEntry *idlist_find_id(const IdList *list, int id)
{
    if (id == ID_NONE) return NULL;
    for (int i = 0; i < list->count; i++)
        if (list->entries[i].kind != IDE_COMMENT && list->entries[i].id == id)
            return &list->entries[i];
    return NULL;
}

/*******************************************************************************
 * @brief   Prueft, ob der Wechselrichter einen Namen geliefert hat.
 * @param   md    Messwerte
 * @param   name  FroniusName
 * @return  1 wenn enthalten, sonst 0
*******************************************************************************/
static int md_has_name(const MeterData *md, const char *name)
{
    for (int i = 0; i < md->count; i++)
        if (strcmp(md->values[i].name, name) == 0) return 1;
    return 0;
}

/*******************************************************************************
 * @brief   Gleicht die Liste mit den aktuell gelesenen Werten ab.
 * @see     idfile.h
*******************************************************************************/
int idfile_merge(IdList *list, const MeterData *md, int *added, int *dropped)
{
    int n_added = 0, n_dropped = 0, next_id = 1;

    for (int i = 0; i < list->count; i++)
        if (list->entries[i].id >= next_id) next_id = list->entries[i].id + 1;

    /* Namen, die der WR nicht mehr liefert, verlieren ihre ID. Systemnamen
       ("$...") liefert mqdisplay selbst, sie behalten sie. */
    for (int i = 0; i < list->count; i++) {
        IdEntry *e = &list->entries[i];
        if (e->kind == IDE_ENTRY && e->id != ID_NONE && e->name[0] != '$' &&
            !md_has_name(md, e->name)) {
            e->id = ID_NONE;
            n_dropped++;
        }
    }

    /* aktuelle Namen: vorhandene behalten, fehlende IDs vergeben, neue anhaengen */
    for (int i = 0; i < md->count; i++) {
        int found = 0;
        for (int k = 0; k < list->count; k++) {     /* ein Name kann mehrere Eintraege haben */
            IdEntry *old = &list->entries[k];
            if (old->kind == IDE_COMMENT || strcmp(old->name, md->values[i].name) != 0) continue;
            found = 1;                  /* auskommentierte Eintraege bleiben, wie sie sind */
            if (old->kind == IDE_ENTRY && old->id == ID_NONE) { old->id = next_id++; n_added++; }
        }
        if (found) continue;
        if (list->count >= ID_MAX_ENTRIES) {
            fprintf(stderr, "Zu viele Eintraege (max. %d)\n", ID_MAX_ENTRIES);
            return -1;
        }
        IdEntry *e = &list->entries[list->count++];
        e->kind = IDE_ENTRY;
        e->id = next_id++;
        snprintf(e->name, sizeof e->name, "%s", md->values[i].name);
        e->format[0] = '\0';
        e->display[0] = '\0';
        e->conv[0] = '\0';
        n_added++;
    }

    if (added)   *added = n_added;
    if (dropped) *dropped = n_dropped;
    return 0;
}

/*******************************************************************************
 * @brief   Schreibt den Abschnitt [Identifiers] mit allen Eintraegen.
 * @param   out   Zieldatei
 * @param   list  Eintraege
*******************************************************************************/
static void write_section(FILE *out, const IdList *list)
{
    fprintf(out, "[%s]\n", ID_SECTION);
    for (size_t i = 0; i < OWN_COMMENTS_WRITTEN; i++)
        fprintf(out, "%s\n", own_comments[i]);
    for (int i = 0; i < list->count; i++) {
        const IdEntry *e = &list->entries[i];
        if (e->kind == IDE_COMMENT) {
            fprintf(out, "%s\n", e->display);
            continue;
        }
        char buf[INI_LINE_MAX];
        char idstr[16] = "";
        if (e->id != ID_NONE) snprintf(idstr, sizeof idstr, "%d", e->id);
        snprintf(buf, sizeof buf, "%s%s, %s, %s, %s%s%s",
                 e->kind == IDE_DISABLED ? "; " : "", idstr,
                 e->name, e->format, e->display, e->conv[0] ? ", " : "", e->conv);
        size_t len = strlen(buf);
        while (len > 0 && buf[len - 1] == ' ') buf[--len] = '\0';
        fprintf(out, "%s\n", buf);
    }
}

/*******************************************************************************
 * @brief   Schreibt den Abschnitt [Identifiers] in eine Datei.
 * @see     idfile.h
*******************************************************************************/
int idfile_write(const char *path, const IdList *list)
{
    char tmp_path[1024];
    snprintf(tmp_path, sizeof tmp_path, "%s.tmp", path);

    FILE *in = fopen(path, "r");
    if (!in && errno != ENOENT) {
        perror(path);
        return -1;
    }
    FILE *out = fopen(tmp_path, "w");
    if (!out) {
        perror(tmp_path);
        if (in) fclose(in);
        return -1;
    }

    int written = 0, in_existed = (in != NULL);
    if (in) {
        char buf[INI_LINE_MAX], name[INI_SECTION_MAX];
        int in_ids = 0;
        while (fgets(buf, sizeof buf, in)) {
            if (section_header(buf, name, sizeof name)) {
                if (strcasecmp(name, ID_SECTION) == 0) {
                    if (!written) { write_section(out, list); written = 1; }
                    in_ids = 1;
                    continue;
                }
                if (in_ids) fputc('\n', out);
                in_ids = 0;
            }
            if (!in_ids) fputs(buf, out);   /* alles ausserhalb [Identifiers] unveraendert */
        }
        fclose(in);
    } else {
        fprintf(out, "; Erzeugt von frpoll -w\n\n");
    }
    if (!written) {
        if (in_existed) fputc('\n', out);
        write_section(out, list);
    }

    if (fclose(out) != 0 || rename(tmp_path, path) != 0) {
        perror(path);
        remove(tmp_path);
        return -1;
    }
    return 0;
}
