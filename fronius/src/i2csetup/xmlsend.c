/*******************************************************************************
 * @file    xmlsend.c
 * @brief   Schickt den Inhalt einer XML-Datei an den Parser eines Pico.
*******************************************************************************/
#include "xmlsend.h"

#include <string.h>
#include <unistd.h>

#define PACKET_LEN  32          /**< Nutzdaten je Paket, wie beim i2crunner      */
#define IDLE_MS     2000        /**< so lange auf einen beschaeftigten Pico warten */
#define LATE_MS     200         /**< Wartezeit auf letzte Meldungen des Pico     */

/*******************************************************************************
 * @brief   Kuerzt Leerraum ausserhalb von "...".
 * @see     xmlsend.h
*******************************************************************************/
size_t xml_squeeze(char *text, size_t len)
{
    size_t out = 0;
    int quoted = 0, space = 0;
    for (size_t i = 0; i < len; i++) {
        char c = text[i];
        if (c == '\x04') c = ' ';       /* beendet beim Pico ein Paket vorzeitig */
        if (c == '"') quoted = !quoted;
        if (!quoted && c && strchr(" \t\n\v\f\r", c)) {
            if (space) continue;
            space = 1;
            c = ' ';
        } else {
            space = 0;
        }
        text[out++] = c;
    }
    return out;
}

/*******************************************************************************
 * @brief   Setzt den Parser zurueck und schickt den Text.
 * @see     xmlsend.h
*******************************************************************************/
int xml_send(PicoBus *bus, int addr, const char *text, size_t len, PicoTextCb cb, void *user,
             int *packets)
{
    *packets = 0;
    int rc = pico_wait_idle(bus, addr, IDLE_MS, cb, user);
    if (rc == PICO_OK) rc = pico_reset_parser(bus, addr);
    if (rc == PICO_OK) rc = pico_wait_idle(bus, addr, IDLE_MS, cb, user);

    for (size_t pos = 0; rc == PICO_OK && pos < len; pos += PACKET_LEN) {
        size_t n = len - pos < PACKET_LEN ? len - pos : PACKET_LEN;
        rc = pico_send_xml(bus, addr, text + pos, n);
        if (rc != PICO_OK) break;
        ++*packets;
        rc = pico_wait_idle(bus, addr, IDLE_MS, cb, user);
    }
    if (rc != PICO_OK) return rc;

    /* Meldungen zum letzten Element kommen erst kurz danach */
    usleep(LATE_MS * 1000);
    return pico_wait_idle(bus, addr, IDLE_MS, cb, user);
}
