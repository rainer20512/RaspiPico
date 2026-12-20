/**
  ******************************************************************************
  * @file    xml_lexer.h
  * @author  Rainer
  * @brief   Character based XML lexer: reads the parser input ring buffer
  *          char by char and delivers events (open tag, attribute, tag end,
  *          self close, close tag, syntax error) to the XML parser
  ******************************************************************************
  *
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef _XML_LEXER_H_
#define _XML_LEXER_H_
#include "config/config.h"
#include "system/circbuf.h"
#include "i2c_specs.h"

//COP***** 018 *****
/* max length of element and attribute names, longer names are truncated */
#define XL_MAXNAMELEN           ID_MAXNAMELEN
/* max length of attribute values, longer values are truncated */
#define XL_MAXVALUELEN          64

/******************************************************************************
 * Events delivered by XL_Next
 *****************************************************************************/
typedef enum {
  XL_NONE = 0,          /* input exhausted, lexer state is kept           */
  XL_OPEN,              /* "<name"            name valid                  */
  XL_ATTR,              /* name="value"       name and value valid        */
  XL_TAGEND,            /* ">" of a start tag                             */
  XL_SELFCLOSE,         /* "/>"                                           */
  XL_CLOSE,             /* "</name>"          name valid                  */
  XL_ERROR,             /* syntax error, err holds the reason             */
} XML_LexEvent_T;

/******************************************************************************
 * Syntax error codes ( XML_Lexer_T.err )
 *****************************************************************************/
typedef enum {
  XLE_NONE = 0,
  XLE_BADNAME,          /* "<" not followed by a valid element name       */
  XLE_BADTAG,           /* unexpected character within a tag              */
  XLE_NOVALUE,          /* attribute name without "=" and value           */
  XLE_BADVALUE,         /* illegal character in attribute value           */
  XLE_BADCLOSE,         /* malformed close tag "</name>"                  */
} XML_LexErr_T;

/* flags ( XML_Lexer_T.flags ), valid for the event just delivered */
#define XL_FLAG_NAMETRUNC       0x01    /* name was longer than XL_MAXNAMELEN   */
#define XL_FLAG_VALUETRUNC      0x02    /* value was longer than XL_MAXVALUELEN */
#define XL_FLAG_UNQUOTED        0x04    /* value was given without quotes       */

/******************************************************************************
 * Lexer state and the data of the last event
 *****************************************************************************/
typedef struct {
  uint8_t  state;                       /* state of the lexer automaton          */
  uint8_t  quote;                       /* active quote char of a quoted value   */
  uint8_t  pending;                     /* event to be delivered with next call  */
  uint8_t  err;                         /* XML_LexErr_T of the last XL_ERROR     */
  uint8_t  flags;                       /* XL_FLAG_xxx                           */
  uint8_t  namelen;                     /* length of name                        */
  uint8_t  valuelen;                    /* length of value                       */
  uint16_t pos;                         /* number of chars read since reset      */
  char     name [XL_MAXNAMELEN];        /* element or attribute name, lowercase  */
  char     value[XL_MAXVALUELEN+1];     /* attribute value, NUL terminated       */
} XML_Lexer_T;

void           XL_Reset ( XML_Lexer_T *lx );
XML_LexEvent_T XL_Next  ( XML_Lexer_T *lx, CircBuffT *in );
/*** EOC ***/

#endif /* _XML_LEXER_H_  */
