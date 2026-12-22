/*******************************************************************************
 * @file    valfmt.c
 * @brief   printf-artige Formatierung von Rohwerten (FormatStr).
*******************************************************************************/
#include "valfmt.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SPEC_MAX 32     /**< Maximale Laenge der umgebauten Umwandlung */

/** Ergebnis der Zerlegung eines FormatStr. */
typedef struct {
    size_t start;           /**< Position des '%' der Umwandlung        */
    size_t end;             /**< Position hinter dem Umwandlungszeichen */
    char   conv;            /**< Umwandlungszeichen, z.B. 'f'           */
    char   spec[SPEC_MAX];  /**< neue Umwandlung, z.B. "%6.2f", "%lld"  */
} FmtSpec;

/*******************************************************************************
 * @brief   Zerlegt einen FormatStr und baut die Umwandlung passend zum
 *          Argumenttyp neu auf (long long, unsigned long long, double
 *          oder const char *).
 * @param   fmt  FormatStr
 * @param   fs   Ergebnis
 * @return  0 bei Erfolg, -1 wenn fmt ungueltig ist
*******************************************************************************/
static int parse(const char *fmt, FmtSpec *fs)
{
    int found = 0;
    for (size_t i = 0; fmt[i]; i++) {
        if (fmt[i] != '%') continue;
        if (fmt[i + 1] == '%') { i++; continue; }
        if (found) return -1;               /* nur eine Umwandlung */
        found = 1;
        fs->start = i;

        size_t j = i + 1;
        char flags[8];
        size_t nf = 0;
        while (fmt[j] && strchr("-+ #0", fmt[j])) {
            if (nf + 1 >= sizeof flags) return -1;
            flags[nf++] = fmt[j++];
        }
        flags[nf] = '\0';

        size_t w0 = j;
        while (isdigit((unsigned char)fmt[j])) j++;
        size_t w1 = j;
        size_t p0 = j, p1 = j;
        if (fmt[j] == '.') {
            j++;
            p0 = j;
            while (isdigit((unsigned char)fmt[j])) j++;
            p1 = j;
        }
        if (w1 - w0 > 3 || p1 - p0 > 2) return -1;   /* Breite < 1000, Genauigkeit < 100 */

        while (fmt[j] && strchr("hlLqjzt", fmt[j])) j++;    /* Laengen ignorieren */

        char conv = fmt[j];
        if (!conv) return -1;
        const char *len;
        if (strchr("di", conv))              len = "ll";
        else if (strchr("uxXo", conv))       len = "ll";
        else if (strchr("fFeEgGaA", conv))   len = "";
        else if (conv == 's')                len = "";
        else return -1;

        char prec[8] = "";
        if (p0 != w1) snprintf(prec, sizeof prec, ".%.*s", (int)(p1 - p0), fmt + p0);
        snprintf(fs->spec, sizeof fs->spec, "%%%s%.*s%s%s%c",
                 flags, (int)(w1 - w0), fmt + w0, prec, len, conv);
        fs->conv = conv;
        fs->end = j + 1;
        i = j;
    }
    return found ? 0 : -1;
}

/*******************************************************************************
 * @brief   Haengt Text an, auf Wunsch mit "%%" als "%".
 * @param   out       Ziel
 * @param   size      Groesse von out
 * @param   pos       aktuelle Laenge, wird erhoeht
 * @param   s         Quelle
 * @param   n         Anzahl Zeichen aus s
 * @param   unescape  1: "%%" wird zu "%" (Text aus dem FormatStr)
*******************************************************************************/
static void append_text(char *out, size_t size, size_t *pos, const char *s, size_t n,
                        int unescape)
{
    for (size_t i = 0; i < n && *pos + 1 < size; i++) {
        out[(*pos)++] = s[i];
        if (unescape && s[i] == '%' && i + 1 < n && s[i + 1] == '%') i++;
    }
    out[*pos] = '\0';
}

/*******************************************************************************
 * @brief   Liest eine Zahl; nur Leerzeichen duerfen folgen.
 * @param   raw  Text
 * @param   v    Ergebnis
 * @return  0 bei Erfolg, -1 wenn raw keine Zahl ist
*******************************************************************************/
static int parse_number(const char *raw, double *v)
{
    char *end;
    *v = strtod(raw, &end);
    if (end == raw) return -1;
    while (isspace((unsigned char)*end)) end++;
    return (*end || !isfinite(*v)) ? -1 : 0;
}

/*******************************************************************************
 * @brief   Prueft einen FormatStr.
 * @see     valfmt.h
*******************************************************************************/
int valfmt_check(const char *fmt)
{
    FmtSpec fs;
    return parse(fmt, &fs);
}

/*******************************************************************************
 * @brief   Formatiert einen Rohwert.
 * @see     valfmt.h
*******************************************************************************/
int valfmt_format(const char *fmt, const char *raw, char *out, size_t size)
{
    FmtSpec fs;
    double v = 0;
    if (size == 0) return -1;

    if (!fmt || !*fmt || parse(fmt, &fs) != 0 ||
        (fs.conv != 's' && parse_number(raw, &v) != 0) ||
        (strchr("diuxXo", fs.conv) && fabs(v) > 9.0e18)) {
        snprintf(out, size, "%s", raw);
        return -1;
    }

    char conv[256];
    if (strchr("di", fs.conv))
        snprintf(conv, sizeof conv, fs.spec, (long long)llround(v));
    else if (strchr("uxXo", fs.conv))
        snprintf(conv, sizeof conv, fs.spec, (unsigned long long)(long long)llround(v));
    else if (fs.conv == 's')
        snprintf(conv, sizeof conv, fs.spec, raw);
    else
        snprintf(conv, sizeof conv, fs.spec, v);

    size_t pos = 0;
    out[0] = '\0';
    append_text(out, size, &pos, fmt, fs.start, 1);
    append_text(out, size, &pos, conv, strlen(conv), 0);
    append_text(out, size, &pos, fmt + fs.end, strlen(fmt + fs.end), 1);
    return 0;
}
