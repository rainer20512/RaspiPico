/*******************************************************************************
 * @file    selection.c
 * @brief   Auswahl der auszugebenden Werte ueber IDs und DisplayNames.
*******************************************************************************/
#include "selection.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/*******************************************************************************
 * @brief   Liefert das naechste Element einer Komma-Liste ohne umgebende
 *          Leerzeichen.
 * @param   p     Lesezeiger, wird hinter das Element (und das Komma) gesetzt
 * @param   out   Puffer fuer das Element
 * @param   size  Groesse von out
 * @return  1 wenn ein Element gelesen wurde, 0 am Listenende
*******************************************************************************/
static int next_item(const char **p, char *out, size_t size)
{
    const char *s = *p;
    if (!*s) return 0;
    const char *comma = strchr(s, ',');
    const char *end = comma ? comma : s + strlen(s);
    *p = comma ? comma + 1 : end;

    while (s < end && isspace((unsigned char)*s)) s++;
    while (end > s && isspace((unsigned char)end[-1])) end--;
    size_t n = (size_t)(end - s);
    if (n >= size) n = size - 1;
    memcpy(out, s, n);
    out[n] = '\0';
    return 1;
}

/*******************************************************************************
 * @brief   Ueberspringt Leerzeichen und ein fuehrendes '='.
 * @param   list  Liste
 * @return  Zeiger auf den Listenanfang
*******************************************************************************/
static const char *skip_prefix(const char *list)
{
    while (isspace((unsigned char)*list)) list++;
    if (*list == '=') list++;
    return list;
}

/*******************************************************************************
 * @brief   Fuegt eine einzelne ID hinzu, falls noch nicht enthalten.
 * @param   sel  Auswahl
 * @param   id   ID
 * @return  0 bei Erfolg, -1 wenn die Auswahl voll ist
*******************************************************************************/
static int add_id(Selection *sel, int id)
{
    for (int i = 0; i < sel->id_count; i++)
        if (sel->ids[i] == id) return 0;
    if (sel->id_count >= SEL_MAX_IDS) {
        fprintf(stderr, "Zu viele IDs (max. %d)\n", SEL_MAX_IDS);
        return -1;
    }
    sel->ids[sel->id_count++] = id;
    return 0;
}

/*******************************************************************************
 * @brief   Fuegt einen einzelnen DisplayName hinzu, falls noch nicht
 *          enthalten.
 * @param   sel   Auswahl
 * @param   name  DisplayName
 * @return  0 bei Erfolg, -1 wenn die Auswahl voll ist
*******************************************************************************/
static int add_name(Selection *sel, const char *name)
{
    for (int i = 0; i < sel->name_count; i++)
        if (strcmp(sel->names[i], name) == 0) return 0;
    if (sel->name_count >= SEL_MAX_NAMES) {
        fprintf(stderr, "Zu viele DisplayNames (max. %d)\n", SEL_MAX_NAMES);
        return -1;
    }
    snprintf(sel->names[sel->name_count++], SEL_MAX_DISPLAY, "%s", name);
    return 0;
}

/*******************************************************************************
 * @brief   Leert eine Auswahl.
 * @see     selection.h
*******************************************************************************/
void selection_init(Selection *sel)
{
    sel->id_count = 0;
    sel->name_count = 0;
}

/*******************************************************************************
 * @brief   Fuegt eine Komma-Liste von IDs hinzu.
 * @see     selection.h
*******************************************************************************/
int selection_add_ids(Selection *sel, const char *list)
{
    char item[32];
    const char *p = skip_prefix(list);
    while (next_item(&p, item, sizeof item)) {
        if (!*item) continue;                 /* z.B. "1,,2" oder "1," */
        char *end;
        long id = strtol(item, &end, 10);
        if (*end != '\0' || id < 0) {
            fprintf(stderr, "Ungueltige ID: '%s'\n", item);
            return -1;
        }
        if (add_id(sel, (int)id) != 0) return -1;
    }
    return 0;
}

/*******************************************************************************
 * @brief   Fuegt eine Komma-Liste von DisplayNames hinzu.
 * @see     selection.h
*******************************************************************************/
int selection_add_names(Selection *sel, const char *list)
{
    char item[SEL_MAX_DISPLAY];
    const char *p = skip_prefix(list);
    while (next_item(&p, item, sizeof item)) {
        if (!*item) continue;
        if (add_name(sel, item) != 0) return -1;
    }
    return 0;
}

/*******************************************************************************
 * @brief   Bildet die Vereinigungsmenge von dst und src in dst.
 * @see     selection.h
*******************************************************************************/
void selection_merge(Selection *dst, const Selection *src)
{
    for (int i = 0; i < src->id_count; i++)   add_id(dst, src->ids[i]);
    for (int i = 0; i < src->name_count; i++) add_name(dst, src->names[i]);
}

/*******************************************************************************
 * @brief   Prueft, ob die Auswahl leer ist.
 * @see     selection.h
*******************************************************************************/
int selection_is_empty(const Selection *sel)
{
    return sel->id_count == 0 && sel->name_count == 0;
}

/*******************************************************************************
 * @brief   Prueft, ob ID oder DisplayName ausgewaehlt sind.
 * @see     selection.h
*******************************************************************************/
int selection_matches(const Selection *sel, int id, const char *display_name)
{
    for (int i = 0; i < sel->id_count; i++)
        if (sel->ids[i] == id) return 1;
    if (display_name && *display_name)
        for (int i = 0; i < sel->name_count; i++)
            if (strcmp(sel->names[i], display_name) == 0) return 1;
    return 0;
}
