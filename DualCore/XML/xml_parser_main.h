
/**
  ******************************************************************************
  * @file    xml_parser_main.h
  * @author  Rainer
  * @brief   XML parser toplevel functions / variables
  ******************************************************************************
  *
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef _XML_PARSER_MAIN_H_
#define _XML_PARSER_MAIN_H_
#include "config/config.h"
#include "system/circbuf.h"
#include "../../GUI/gui_editdef.h"

/* COP***** 019 *****
 * parser stack, Parser_Item_T and the token functions are replaced by
 * xml_lexer.c and the table driven parser in xml_parser_funcs.c
 */
bool task_init_xml    (void);
void task_handle_xml  (uint32_t param);

/* Circular buffer for all parser input */
extern CircBuffT in;
/*** EOC ***/

#endif /* _XML_PARSER_MAIN_H_  */
