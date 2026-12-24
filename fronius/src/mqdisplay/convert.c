/*******************************************************************************
 * @file    convert.c
 * @brief   Feld "Umrechnung": Rohwert skalieren und mit Formel umrechnen.
*******************************************************************************/
#include "convert.h"
#include "idfile.h"
#include "ini.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define SCALE_MAX   20      /**< groesster Betrag von scalefactor        */
#define DIGITS_MAX  80      /**< so viele Ziffern eines Rohwerts zaehlen */

/** Zerlegte Umrechnung. */
typedef struct {
    int  scale;                     /**< scalefactor, 0 wenn nicht angegeben */
    int  have_scale;                /**< 1 wenn scalefactor angegeben ist   */
    char formula[ID_MAX_CONV];      /**< rechte Seite von outval=, "" = keine */
} Conversion;

/** Zustand der Formelauswertung. */
typedef struct {
    const char *p;                  /**< naechstes Zeichen                  */
    int32_t     inval;              /**< Eingangswert                       */
    int         skip;               /**< > 0: nur Syntax pruefen            */
    const char *err;                /**< erster Fehler, NULL = keiner       */
} Parser;

/** Zweistellige Operatoren. */
typedef enum {
    OP_MUL, OP_DIV, OP_MOD, OP_ADD, OP_SUB, OP_SHL, OP_SHR, OP_LE, OP_GE, OP_LT, OP_GT,
    OP_EQ, OP_NE, OP_AND, OP_XOR, OP_OR, OP_LAND, OP_LOR
} Op;

/** Operatoren mit Vorrang wie in C; laengere stehen vor kuerzeren. */
static const struct { const char *text; Op op; int prec; } ops[] = {
    { "<<", OP_SHL, 8 }, { ">>", OP_SHR, 8 }, { "<=", OP_LE, 7 }, { ">=", OP_GE, 7 },
    { "==", OP_EQ, 6 },  { "!=", OP_NE, 6 },  { "&&", OP_LAND, 2 }, { "||", OP_LOR, 1 },
    { "*", OP_MUL, 10 }, { "/", OP_DIV, 10 }, { "%", OP_MOD, 10 },
    { "+", OP_ADD, 9 },  { "-", OP_SUB, 9 },  { "<", OP_LT, 7 },  { ">", OP_GT, 7 },
    { "&", OP_AND, 5 },  { "^", OP_XOR, 4 },  { "|", OP_OR, 3 },
};

/** Datumsfunktionen: Unix-Zeit in Sekunden -> Teil der Ortszeit. */
typedef enum { FN_HOUR, FN_MINUTE, FN_SECOND, FN_DAY, FN_MONTH, FN_YEAR, FN_WDAY, FN_COUNT } Func;

/** Namen der Datumsfunktionen in der Reihenfolge von Func. */
static const char *func_names[FN_COUNT] = {
    "HOUR", "MINUTE", "SECOND", "DAY", "MONTH", "YEAR", "WDAY"
};

static int32_t parse_ternary(Parser *ps);

/*******************************************************************************
 * @brief   Merkt sich den ersten Fehler.
 * @param   ps   Zustand
 * @param   msg  Fehlertext
 * @return  0 als Ersatzwert
*******************************************************************************/
static int32_t fail(Parser *ps, const char *msg)
{
    if (!ps->err) ps->err = msg;
    return 0;
}

/*******************************************************************************
 * @brief   Ueberspringt Leerzeichen.
 * @param   ps  Zustand
 * @return  naechstes Zeichen
*******************************************************************************/
static char peek(Parser *ps)
{
    while (isspace((unsigned char)*ps->p)) ps->p++;
    return *ps->p;
}

/*******************************************************************************
 * @brief   Prueft, ob ein Ergebnis in int32_t passt.
 * @param   ps  Zustand
 * @param   v   Ergebnis
 * @return  Ergebnis, 0 bei Ueberlauf
*******************************************************************************/
static int32_t narrow(Parser *ps, int64_t v)
{
    return v < INT32_MIN || v > INT32_MAX ? fail(ps, "Ueberlauf") : (int32_t)v;
}

/*******************************************************************************
 * @brief   Liest eine Dezimal- oder Hexzahl.
 * @param   ps  Zustand
 * @return  Zahl
*******************************************************************************/
static int32_t parse_literal(Parser *ps)
{
    const char *s = ps->p;
    int hex = s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
    uint64_t v = 0, max = hex ? UINT32_MAX : INT32_MAX;

    if (hex) {
        s += 2;
        if (!isxdigit((unsigned char)*s)) return fail(ps, "ungueltige Hexzahl");
    } else if (s[0] == '0' && isdigit((unsigned char)s[1])) {
        return fail(ps, "Dezimalzahl mit fuehrender 0");
    }
    for (; hex ? isxdigit((unsigned char)*s) : isdigit((unsigned char)*s); s++) {
        int d = isdigit((unsigned char)*s) ? *s - '0' : tolower((unsigned char)*s) - 'a' + 10;
        v = v * (hex ? 16 : 10) + (uint64_t)d;
        if (v > max) return fail(ps, "Zahl passt nicht in 32 Bit");
    }
    if (*s == '.') return fail(ps, "Kommazahlen sind nicht erlaubt");
    if (isalnum((unsigned char)*s) || *s == '_') return fail(ps, "ungueltige Zahl");
    ps->p = s;
    return (int32_t)(uint32_t)v;
}

/*******************************************************************************
 * @brief   Berechnet eine Datumsfunktion.
 * @param   ps  Zustand
 * @param   fn  Funktion
 * @param   v   Unix-Zeit in Sekunden
 * @return  Teil der Ortszeit
*******************************************************************************/
static int32_t date_part(Parser *ps, Func fn, int32_t v)
{
    time_t t = v;
    const struct tm *tm = localtime(&t);
    if (!tm) return fail(ps, "ungueltige Zeit");
    switch (fn) {
    case FN_HOUR:   return tm->tm_hour;
    case FN_MINUTE: return tm->tm_min;
    case FN_SECOND: return tm->tm_sec;
    case FN_DAY:    return tm->tm_mday;
    case FN_MONTH:  return tm->tm_mon + 1;
    case FN_YEAR:   return tm->tm_year + 1900;
    case FN_WDAY:   return tm->tm_wday;
    default:        return 0;
    }
}

/*******************************************************************************
 * @brief   Liest inval oder den Aufruf einer Datumsfunktion.
 * @param   ps  Zustand, steht auf dem ersten Buchstaben
 * @return  Wert
*******************************************************************************/
static int32_t parse_name(Parser *ps)
{
    size_t n = 0;
    while (isalnum((unsigned char)ps->p[n]) || ps->p[n] == '_') n++;
    const char *name = ps->p;
    ps->p += n;
    if (n == 5 && strncasecmp(name, "inval", n) == 0) return ps->inval;

    int fn = 0;
    while (fn < FN_COUNT && (strlen(func_names[fn]) != n || strncasecmp(name, func_names[fn], n) != 0)) fn++;
    if (fn == FN_COUNT)
        return fail(ps, "unbekannter Name, erlaubt sind inval, HOUR(), MINUTE(), SECOND(), DAY(), "
                        "MONTH(), YEAR() und WDAY()");
    if (peek(ps) != '(') return fail(ps, "'(' nach Funktionsnamen fehlt");
    ps->p++;
    int32_t v = parse_ternary(ps);
    if (ps->err) return 0;
    if (peek(ps) != ')') return fail(ps, "')' fehlt");
    ps->p++;
    return ps->skip ? 0 : date_part(ps, (Func)fn, v);
}

/*******************************************************************************
 * @brief   Liest Vorzeichen, !, ~, Klammern, Zahlen, inval und Funktionen.
 * @param   ps  Zustand
 * @return  Wert
*******************************************************************************/
static int32_t parse_unary(Parser *ps)
{
    if (ps->err) return 0;
    char c = peek(ps);
    if (c && strchr("+-!~", c)) {
        if ((c == '+' || c == '-') && ps->p[1] == c) return fail(ps, "++ und -- sind nicht erlaubt");
        ps->p++;
        int32_t v = parse_unary(ps);
        if (ps->err || ps->skip) return 0;
        return c == '-' ? narrow(ps, -(int64_t)v) : c == '!' ? !v : c == '~' ? ~v : v;
    }
    if (c == '(') {
        ps->p++;
        int32_t v = parse_ternary(ps);
        if (ps->err) return 0;
        if (peek(ps) != ')') return fail(ps, "')' fehlt");
        ps->p++;
        return v;
    }
    if (isdigit((unsigned char)c)) return parse_literal(ps);
    if (isalpha((unsigned char)c) || c == '_') return parse_name(ps);
    return fail(ps, c ? "unerwartetes Zeichen" : "Formel ist unvollstaendig");
}

/*******************************************************************************
 * @brief   Wendet einen zweistelligen Operator an (ohne && und ||).
 * @param   ps  Zustand
 * @param   op  Operator
 * @param   a   linker Wert
 * @param   b   rechter Wert
 * @return  Ergebnis
*******************************************************************************/
static int32_t apply(Parser *ps, Op op, int32_t a, int32_t b)
{
    switch (op) {
    case OP_MUL: return narrow(ps, (int64_t)a * b);
    case OP_DIV: return b ? narrow(ps, (int64_t)a / b) : fail(ps, "Division durch 0");
    case OP_MOD: return b ? (int32_t)((int64_t)a % b) : fail(ps, "Division durch 0");
    case OP_ADD: return narrow(ps, (int64_t)a + b);
    case OP_SUB: return narrow(ps, (int64_t)a - b);
    case OP_SHL:
    case OP_SHR:
        if (b < 0 || b > 31) return fail(ps, "Schiebeweite nicht in 0..31");
        return op == OP_SHL ? (int32_t)((uint32_t)a << b) : a >> b;
    case OP_LE:  return a <= b;
    case OP_GE:  return a >= b;
    case OP_LT:  return a < b;
    case OP_GT:  return a > b;
    case OP_EQ:  return a == b;
    case OP_NE:  return a != b;
    case OP_AND: return a & b;
    case OP_XOR: return a ^ b;
    case OP_OR:  return a | b;
    default:     return 0;
    }
}

/*******************************************************************************
 * @brief   Liest zweistellige Operatoren ab einem Vorrang.
 * @param   ps    Zustand
 * @param   prec  kleinster Vorrang, der noch dazugehoert
 * @return  Wert
*******************************************************************************/
static int32_t parse_binary(Parser *ps, int prec)
{
    int32_t a = parse_unary(ps);
    while (!ps->err) {
        size_t i, n = sizeof ops / sizeof ops[0];
        peek(ps);
        for (i = 0; i < n; i++)
            if (strncmp(ps->p, ops[i].text, strlen(ops[i].text)) == 0) break;
        if (i == n || ops[i].prec < prec) break;
        if ((ops[i].op == OP_ADD || ops[i].op == OP_SUB) && ps->p[1] == ps->p[0])
            return fail(ps, "++ und -- sind nicht erlaubt");
        ps->p += strlen(ops[i].text);

        /* && und || werten die rechte Seite nur bei Bedarf aus */
        int shortcut = (ops[i].op == OP_LAND && !a) || (ops[i].op == OP_LOR && a);
        ps->skip += shortcut;
        int32_t b = parse_binary(ps, ops[i].prec + 1);
        ps->skip -= shortcut;
        if (ps->err) break;
        if (ops[i].op == OP_LAND)     a = a && b;
        else if (ops[i].op == OP_LOR) a = a || b;
        else                          a = ps->skip ? 0 : apply(ps, ops[i].op, a, b);
    }
    return ps->err ? 0 : a;
}

/*******************************************************************************
 * @brief   Liest einen Ausdruck einschliesslich "a ? b : c".
 * @param   ps  Zustand
 * @return  Wert
*******************************************************************************/
static int32_t parse_ternary(Parser *ps)
{
    int32_t cond = parse_binary(ps, 1);
    if (ps->err || peek(ps) != '?') return cond;
    ps->p++;
    ps->skip += !cond;
    int32_t a = parse_ternary(ps);
    ps->skip -= !cond;
    if (ps->err) return 0;
    if (peek(ps) != ':') return fail(ps, "':' fehlt");
    ps->p++;
    ps->skip += !!cond;
    int32_t b = parse_ternary(ps);
    ps->skip -= !!cond;
    return cond ? a : b;
}

/*******************************************************************************
 * @brief   Wertet eine Formel aus.
 * @param   formula  rechte Seite von outval=
 * @param   inval    Eingangswert
 * @param   check    1: nur Syntax pruefen
 * @param   out      Ergebnis
 * @return  Fehlertext oder NULL
*******************************************************************************/
static const char *evaluate(const char *formula, int32_t inval, int check, int32_t *out)
{
    Parser ps = { formula, inval, check, NULL };
    *out = parse_ternary(&ps);
    if (!ps.err && peek(&ps)) {
        if (*ps.p == '=')      fail(&ps, "'=' ist nicht erlaubt, Vergleich ist '=='");
        else if (*ps.p == ')') fail(&ps, "')' ohne '('");
        else                   fail(&ps, "unerwartetes Zeichen");
    }
    return ps.err;
}

/*******************************************************************************
 * @brief   Zerlegt "scalefactor=...; outval=...".
 * @param   def  Umrechnung
 * @param   c    Ergebnis
 * @return  Fehlertext oder NULL
*******************************************************************************/
static const char *split(const char *def, Conversion *c)
{
    char buf[ID_MAX_CONV];
    memset(c, 0, sizeof *c);
    if (strlen(def) >= sizeof buf) return "zu lang";
    strcpy(buf, def);

    for (char *part = buf, *next; part; part = next) {
        next = strchr(part, ';');
        if (next) *next++ = '\0';
        part = ini_trim(part);
        if (!*part) continue;
        char *eq = strchr(part, '=');
        if (!eq) return "'=' fehlt";
        *eq = '\0';
        char *key = ini_trim(part), *value = ini_trim(eq + 1);
        if (strcasecmp(key, "scalefactor") == 0) {
            if (c->have_scale) return "scalefactor doppelt";
            if (ini_parse_int(value, &c->scale) != 0 || abs(c->scale) > SCALE_MAX)
                return "scalefactor muss eine ganze Zahl von -20 bis 20 sein";
            c->have_scale = 1;
        } else if (strcasecmp(key, "outval") == 0) {
            if (c->formula[0]) return "outval doppelt";
            if (!*value) return "Formel fehlt";
            strcpy(c->formula, value);
        } else {
            return "erwartet scalefactor=... oder outval=...";
        }
    }
    return NULL;
}

/*******************************************************************************
 * @brief   Verschiebt das Komma im Text und liefert eine ganze Zahl.
 * @param   raw    Rohwert, auch mit Exponent ("1.5e-05")
 * @param   scale  Anzahl Stellen
 * @param   nearest  1: runden (,5 vom Nullpunkt weg), 0: abschneiden
 * @param   out    Ergebnis
 * @return  Fehlertext oder NULL
*******************************************************************************/
static const char *shift_decimal(const char *raw, int scale, int nearest, int32_t *out)
{
    static const char *no_number = "Rohwert ist keine Zahl";
    char digits[DIGITS_MAX];
    int n = 0, before = 0, point = 0, nonzero = 0;
    long exponent = 0;

    while (isspace((unsigned char)*raw)) raw++;
    int neg = *raw == '-';
    if (*raw == '-' || *raw == '+') raw++;
    for (; isdigit((unsigned char)*raw) || (*raw == '.' && !point); raw++) {
        if (*raw == '.') { point = 1; continue; }
        if (n >= DIGITS_MAX) return "Rohwert ist zu lang";
        digits[n++] = *raw;
        if (*raw != '0') nonzero = 1;
        if (!point) before++;
    }
    if (n == 0) return no_number;
    if (*raw == 'e' || *raw == 'E') {
        char *end;
        const char *e = raw + 1;
        if (!isdigit((unsigned char)e[*e == '-' || *e == '+'])) return no_number;
        exponent = strtol(e, &end, 10);
        if (exponent < -1000 || exponent > 1000) exponent = exponent < 0 ? -1000 : 1000;
        raw = end;
    }
    while (isspace((unsigned char)*raw)) raw++;
    if (*raw) return no_number;

    int64_t v = 0;
    long count = nonzero ? before + exponent + scale : 0;
    for (long i = 0; i < count; i++) {
        v = v * 10 + (i < n ? digits[i] - '0' : 0);
        if (v > (int64_t)INT32_MAX + neg) return "skalierter Wert passt nicht in 32 Bit";
    }
    /* count < 0: der Wert ist kleiner als 0.1 */
    if (nearest && nonzero && count >= 0 && count < n && digits[count] >= '5') v++;
    if (v > (int64_t)INT32_MAX + neg) return "skalierter Wert passt nicht in 32 Bit";
    *out = (int32_t)(neg ? -v : v);
    return NULL;
}

/*******************************************************************************
 * @brief   Prueft die Schreibweise einer Umrechnung.
 * @see     convert.h
*******************************************************************************/
int convert_check(const char *def, const char **err)
{
    Conversion c;
    int32_t dummy;
    const char *e = split(def, &c);
    if (!e && c.formula[0]) e = evaluate(c.formula, 0, 1, &dummy);
    if (e) *err = e;
    return e ? -1 : 0;
}

/*******************************************************************************
 * @brief   Rechnet einen Rohwert um.
 * @see     convert.h
*******************************************************************************/
int convert_apply(const char *def, const char *raw, int32_t *out, const char **err)
{
    Conversion c;
    int32_t v = 0;
    const char *e = split(def, &c);
    if (!e) e = shift_decimal(raw, c.scale, c.have_scale, &v);
    if (!e && c.formula[0]) e = evaluate(c.formula, v, 0, &v);
    if (e) { *err = e; return -1; }
    *out = v;
    return 0;
}
