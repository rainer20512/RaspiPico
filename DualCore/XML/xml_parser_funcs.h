
/**
  ******************************************************************************
  * @file    xml_parser_funcs.h
  * @author  Rainer
  * @brief   table driven XML parser: processes the events of the XML lexer
  *          and creates/updates the GUI elements
  ******************************************************************************
  *
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef _XML_PARSER_FUNCS_H_
#define _XML_PARSER_FUNCS_H_
#include "config/config.h"

//COP***** 019 *****
#include "xml_lexer.h"

/* max nesting depth of XML elements below the (invisible) root */
#define XP_MAXDEPTH             4

/* Error codes reported by the parser via the I2C output */
typedef enum {
  XPE_SYNTAX = 0,       /* syntax error from lexer                         */
  XPE_UNKNOWN_ELEM,     /* element name unknown or not allowed here        */
  XPE_TOO_DEEP,         /* nesting deeper than XP_MAXDEPTH                 */
  XPE_UNKNOWN_ATTR,     /* attribute name unknown for this element         */
  XPE_VALUE_TOO_LONG,   /* attribute value longer than XL_MAXVALUELEN      */
  XPE_INVALID_VALUE,    /* attribute value rejected by GUI_Edit_SetItem    */
  XPE_NO_ATTR,          /* element does not have any attributes            */
  XPE_UNEXP_CLOSE,      /* close tag without matching open element         */
  XPE_MISSING_CLOSE,    /* close tag of an outer element, inner ones closed*/
  XPE_ELEM_DROPPED,     /* element not created due to syntax error in tag  */
  XPE_MAX
} XML_ParseErr_T;

void        XP_Reset          (void);
void        XP_Event          (XML_LexEvent_T ev, XML_Lexer_T *lx);
uint8_t     XP_Depth          (void);
void        DumpToken         (const char* token, uint32_t tokenlength);
void        xml_parser_init   (void);
const char *xml_parser_version(void);
/*** EOC ***/

#endif /* _XML_PARSER_FUNCS_H */
