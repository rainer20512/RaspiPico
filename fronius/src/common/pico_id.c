/*******************************************************************************
 * @file    pico_id.c
 * @brief   ID eines Pico: die eindeutige Nummer seines Flash.
*******************************************************************************/
#include "pico_id.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/*******************************************************************************
 * @brief   Normiert eine ID.
 * @see     pico_id.h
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
 * @brief   Normiert eine ID aus genau 16 Hexziffern.
 * @see     pico_id.h
*******************************************************************************/
int pico_id_parse_exact(const char *text, char id[PICO_ID_LEN])
{
    return strlen(text) == PICO_ID_LEN - 1 ? pico_id_parse(text, id) : -1;
}

/*******************************************************************************
 * @brief   I2C-Adresse zu einer ID.
 * @see     pico_id.h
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
