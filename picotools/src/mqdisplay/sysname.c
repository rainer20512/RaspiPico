/*******************************************************************************
 * @file    sysname.c
 * @brief   Systemnamen: Werte, die mqdisplay selbst liefert.
*******************************************************************************/
#include "sysname.h"

#include <string.h>
#include <time.h>

/** Umwandlungen, die strftime() kennt. */
#define TIME_CONV "aAbBcCdDeFgGhHIjklmMnpPrRsStTuUVwWxXyYzZ"

/** Die Systemnamen in der Reihenfolge von SysName. */
static const char *names[SYS_COUNT] = { "$UNIXTIME", "$IDLETIME" };

/*******************************************************************************
 * @brief   Bestimmt die Art eines Namens.
 * @see     sysname.h
*******************************************************************************/
SysName sysname_find(const char *name)
{
    if (name[0] != '$') return SYS_NONE;
    for (int i = 0; i < SYS_COUNT; i++)
        if (strcmp(name, names[i]) == 0) return (SysName)i;
    return SYS_UNKNOWN;
}

/*******************************************************************************
 * @brief   Liefert den Text eines Systemnamens.
 * @see     sysname.h
*******************************************************************************/
const char *sysname_text(SysName sys)
{
    return names[sys];
}

/*******************************************************************************
 * @brief   Prueft ein Format fuer strftime().
 * @see     sysname.h
*******************************************************************************/
int sysname_time_check(const char *fmt)
{
    int found = 0;
    for (; *fmt; fmt++) {
        if (*fmt != '%') continue;
        fmt++;
        if (*fmt == '%') continue;
        if (*fmt && strchr("-_0^", *fmt)) fmt++;        /* z.B. %-H ohne fuehrende 0 */
        if (!*fmt || !strchr(TIME_CONV, *fmt)) return -1;
        found = 1;
    }
    return found ? 0 : -1;
}

/*******************************************************************************
 * @brief   Formatiert eine Zeit als Ortszeit.
 * @see     sysname.h
*******************************************************************************/
void sysname_time_format(const char *fmt, long long unix_time, char *out, size_t size)
{
    time_t t = (time_t)unix_time;
    const struct tm *tm = localtime(&t);
    if (!tm || strftime(out, size, fmt, tm) == 0) out[0] = '\0';
}