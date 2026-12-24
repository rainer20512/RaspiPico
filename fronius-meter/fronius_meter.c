/*
 * fronius_meter.c
 *
 * Liest alle Messwerte des Fronius Smart Meter IP ueber die Solar API v1
 * des Wechselrichters und speichert sie als Tripel (ID, FroniusName, Wert).
 *
 * Abfrage: GET /solar_api/v1/GetMeterRealtimeData.cgi?Scope=System
 *
 * Keine externen Bibliotheken noetig (nur POSIX-Sockets), daher auf dem
 * Raspberry Pi mit Raspberry Pi OS direkt baubar:
 *
 *     gcc -O2 -Wall -o fronius_meter fronius_meter.c
 *
 * Aufruf:
 *     ./fronius_meter                 (Standard-IP 192.168.1.30)
 *     ./fronius_meter 192.168.1.30
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
#include <netdb.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>

#define DEFAULT_HOST   "192.168.1.30"
#define API_PATH       "/solar_api/v1/GetMeterRealtimeData.cgi?Scope=System"
#define MAX_VALUES     256
#define MAX_NAME       96
#define MAX_TEXT       64

/* ------------------------------------------------------------------ */
/* Datenmodell: ein Tripel (ID, FroniusName, Wert)                     */
/* ------------------------------------------------------------------ */

typedef enum { VAL_NUMBER, VAL_TEXT } ValueType;

typedef struct {
    int       id;                 /* laufende Nummer, ab 1            */
    char      name[MAX_NAME];     /* Fronius-Feldname, z.B. PowerReal_P_Sum */
    ValueType type;               /* Zahl oder Text                    */
    double    number;             /* Wert, wenn type == VAL_NUMBER     */
    char      text[MAX_TEXT];     /* Wert, wenn type == VAL_TEXT       */
} MeterValue;

typedef struct {
    MeterValue values[MAX_VALUES];
    int        count;
} MeterData;

static void add_value(MeterData *md, const char *name, ValueType type,
                      double number, const char *text)
{
    if (md->count >= MAX_VALUES) return;
    MeterValue *v = &md->values[md->count];
    v->id = md->count + 1;
    snprintf(v->name, sizeof v->name, "%s", name);
    v->type = type;
    v->number = number;
    snprintf(v->text, sizeof v->text, "%s", text ? text : "");
    md->count++;
}

/* ------------------------------------------------------------------ */
/* HTTP-Abruf (HTTP/1.0, damit keine chunked-Antwort kommt)            */
/* ------------------------------------------------------------------ */

static char *http_get(const char *host, const char *path)
{
    struct addrinfo hints = {0}, *res = NULL, *ai;
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    int rc = getaddrinfo(host, "80", &hints, &res);
    if (rc != 0) {
        fprintf(stderr, "Adresse %s nicht aufloesbar: %s\n", host, gai_strerror(rc));
        return NULL;
    }

    int fd = -1;
    for (ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) continue;
        struct timeval tv = { 5, 0 };
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) {
        fprintf(stderr, "Keine Verbindung zu %s:80\n", host);
        return NULL;
    }

    char req[512];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: %s\r\nAccept: application/json\r\n"
                     "Connection: close\r\n\r\n", path, host);
    if (write(fd, req, (size_t)n) != n) {
        fprintf(stderr, "Senden fehlgeschlagen\n");
        close(fd);
        return NULL;
    }

    size_t cap = 16384, len = 0;
    char *buf = malloc(cap);
    if (!buf) { close(fd); return NULL; }
    for (;;) {
        if (len + 4096 + 1 > cap) {
            cap *= 2;
            char *nb = realloc(buf, cap);
            if (!nb) { free(buf); close(fd); return NULL; }
            buf = nb;
        }
        ssize_t r = read(fd, buf + len, cap - len - 1);
        if (r < 0) { fprintf(stderr, "Lesen fehlgeschlagen (Timeout?)\n"); free(buf); close(fd); return NULL; }
        if (r == 0) break;
        len += (size_t)r;
    }
    close(fd);
    buf[len] = '\0';

    int status = 0;
    if (sscanf(buf, "HTTP/%*s %d", &status) != 1 || status != 200) {
        fprintf(stderr, "Unerwartete HTTP-Antwort (Status %d)\n", status);
        free(buf);
        return NULL;
    }
    char *body = strstr(buf, "\r\n\r\n");
    if (!body) { free(buf); return NULL; }
    body += 4;
    memmove(buf, body, strlen(body) + 1);
    return buf;
}

/* ------------------------------------------------------------------ */
/* Kleiner JSON-Parser: geht den Baum durch und legt jedes Blatt       */
/* (Zahl/Text/Bool) unter seinem Pfad ab, z.B. "Details.Model".        */
/* ------------------------------------------------------------------ */

typedef struct {
    const char *p;
    int error;
} Json;

static void skip_ws(Json *j) { while (*j->p && isspace((unsigned char)*j->p)) j->p++; }

/* Liest einen JSON-String in out (gekuerzt auf outsz). */
static void parse_string(Json *j, char *out, size_t outsz)
{
    size_t o = 0;
    if (*j->p != '"') { j->error = 1; return; }
    j->p++;
    while (*j->p && *j->p != '"') {
        char c = *j->p++;
        if (c == '\\' && *j->p) {
            char e = *j->p++;
            switch (e) {
            case 'n': c = '\n'; break;
            case 't': c = '\t'; break;
            case 'r': c = '\r'; break;
            case 'b': c = '\b'; break;
            case 'f': c = '\f'; break;
            case 'u': c = '?'; for (int k = 0; k < 4 && *j->p; k++) j->p++; break;
            default:  c = e; break;
            }
        }
        if (o + 1 < outsz) out[o++] = c;
    }
    if (*j->p != '"') { j->error = 1; return; }
    j->p++;
    if (outsz) out[o] = '\0';
}

static void parse_value(Json *j, const char *path, MeterData *md);

static void join_path(char *out, size_t sz, const char *base, const char *key)
{
    if (base[0]) snprintf(out, sz, "%s.%s", base, key);
    else         snprintf(out, sz, "%s", key);
}

static void parse_object(Json *j, const char *path, MeterData *md)
{
    j->p++; /* '{' */
    skip_ws(j);
    if (*j->p == '}') { j->p++; return; }
    while (!j->error) {
        char key[MAX_NAME], sub[MAX_NAME * 2];
        skip_ws(j);
        parse_string(j, key, sizeof key);
        skip_ws(j);
        if (*j->p != ':') { j->error = 1; return; }
        j->p++;
        join_path(sub, sizeof sub, path, key);
        parse_value(j, sub, md);
        skip_ws(j);
        if (*j->p == ',') { j->p++; continue; }
        if (*j->p == '}') { j->p++; return; }
        j->error = 1;
    }
}

static void parse_array(Json *j, const char *path, MeterData *md)
{
    int idx = 0;
    j->p++; /* '[' */
    skip_ws(j);
    if (*j->p == ']') { j->p++; return; }
    while (!j->error) {
        char sub[MAX_NAME * 2];
        snprintf(sub, sizeof sub, "%s[%d]", path, idx++);
        parse_value(j, sub, md);
        skip_ws(j);
        if (*j->p == ',') { j->p++; continue; }
        if (*j->p == ']') { j->p++; return; }
        j->error = 1;
    }
}

static void parse_value(Json *j, const char *path, MeterData *md)
{
    skip_ws(j);
    char c = *j->p;
    if (c == '{') {
        parse_object(j, path, md);
    } else if (c == '[') {
        parse_array(j, path, md);
    } else if (c == '"') {
        char text[MAX_TEXT];
        parse_string(j, text, sizeof text);
        if (!j->error) add_value(md, path, VAL_TEXT, 0.0, text);
    } else if (c == 't' && strncmp(j->p, "true", 4) == 0) {
        j->p += 4; add_value(md, path, VAL_NUMBER, 1.0, NULL);
    } else if (c == 'f' && strncmp(j->p, "false", 5) == 0) {
        j->p += 5; add_value(md, path, VAL_NUMBER, 0.0, NULL);
    } else if (c == 'n' && strncmp(j->p, "null", 4) == 0) {
        j->p += 4; add_value(md, path, VAL_TEXT, 0.0, "null");
    } else {
        char *end;
        double d = strtod(j->p, &end);
        if (end == j->p) { j->error = 1; return; }
        j->p = end;
        add_value(md, path, VAL_NUMBER, d, NULL);
    }
}

/* Sucht in der Antwort das Objekt Body.Data und liest die Werte jedes
 * Zaehlers. Bei mehreren Zaehlern wird die Geraetenummer dem Namen
 * vorangestellt (z.B. "1.PowerReal_P_Sum"), bei einem nicht. */
static int parse_meter_json(const char *json, MeterData *md)
{
    const char *data = strstr(json, "\"Data\"");
    if (!data) { fprintf(stderr, "Antwort enthaelt kein \"Data\"-Objekt\n"); return -1; }
    Json j = { data + 6, 0 };
    skip_ws(&j);
    if (*j.p != ':') return -1;
    j.p++;
    skip_ws(&j);
    if (*j.p != '{') return -1;
    j.p++;

    static MeterData tmp;
    char dev_of[MAX_VALUES][16];
    int devices = 0;
    tmp.count = 0;

    skip_ws(&j);
    while (*j.p && *j.p != '}' && !j.error) {
        char dev[16];
        int first = tmp.count;
        parse_string(&j, dev, sizeof dev);
        skip_ws(&j);
        if (*j.p != ':') { j.error = 1; break; }
        j.p++;
        parse_value(&j, "", &tmp);
        for (int i = first; i < tmp.count; i++)
            snprintf(dev_of[i], sizeof dev_of[i], "%s", dev);
        devices++;
        skip_ws(&j);
        if (*j.p == ',') { j.p++; skip_ws(&j); }
    }
    if (j.error) { fprintf(stderr, "JSON-Fehler in der Antwort\n"); return -1; }

    md->count = 0;
    for (int i = 0; i < tmp.count; i++) {
        char name[MAX_NAME];
        if (devices > 1)
            snprintf(name, sizeof name, "%.15s.%.79s", dev_of[i], tmp.values[i].name);
        else
            snprintf(name, sizeof name, "%s", tmp.values[i].name);
        add_value(md, name, tmp.values[i].type, tmp.values[i].number, tmp.values[i].text);
    }
    return devices;
}

/* ------------------------------------------------------------------ */
/* Ausgabe                                                             */
/* ------------------------------------------------------------------ */

static void print_values(const MeterData *md)
{
    printf("%-4s  %-36s  %s\n", "ID", "FroniusName", "Wert");
    printf("----  ------------------------------------  --------------------\n");
    for (int i = 0; i < md->count; i++) {
        const MeterValue *v = &md->values[i];
        if (v->type == VAL_NUMBER)
            printf("%4d  %-36s  %.3f\n", v->id, v->name, v->number);
        else
            printf("%4d  %-36s  %s\n", v->id, v->name, v->text);
    }
    printf("\n%d Werte gelesen.\n", md->count);
}

int main(int argc, char **argv)
{
    const char *host = argc > 1 ? argv[1] : DEFAULT_HOST;
    static MeterData md;

    char *json = http_get(host, API_PATH);
    if (!json) return 1;

    int devices = parse_meter_json(json, &md);
    free(json);
    if (devices < 0) return 2;
    if (devices == 0) { fprintf(stderr, "Kein Zaehler gefunden\n"); return 3; }

    print_values(&md);
    return 0;
}
