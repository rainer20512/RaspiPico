/**
  ******************************************************************************
  * @file    xml_parser_funcs.c
  * @author  Rainer
  * @brief   table driven XML parser
  *
  *          Processes the events of the XML lexer (xml_lexer.c). The allowed
  *          elements and their nesting are described in table xml_elems.
  *          Attributes are set via the GUI edit receipes, a GUI element is
  *          sent to Core1 when its start tag is complete ('>' or '/>').
  *          Unknown elements are skipped including all of their content.
  *          A close tag directly after "/>" of the same element is tolerated.
  *          No heap is used, the parser stack has a fixed size.
  ******************************************************************************
  *
  ******************************************************************************
  * @addtogroup XML
  * @{
  */
#include "config/config.h"
#include "debug/debug_helper.h"
#include "parser_specs.h"
#include "xml_parser_funcs.h"
#include "xml_feeder.h"
#include "../GUI/gui_edit.h"
#include "../GUI/gui_ops.h"

//COP***** 019 *****
/* Element identifiers, index into xml_elems */
typedef enum {
  XE_ROOT = 0,          /* invisible root, may contain several top level elements */
  XE_SCREEN,
  XE_DPLIST,
  XE_STYLE,
  XE_LABEL,
  XE_ARC,
  XE_SCALE,
  XE_IMAGE,
  XE_DATAPOINT,
  XE_COUNT
} XML_ElemId_T;

#define B(id)   ( 1u << (id) )

/* Description of one XML element */
typedef struct {
  const char      *name;        /* element name in lowercase                           */
  GUI_Edit_Enum    gui_type;    /* GUI element type, GUI_ELEM_NOTYPE: no attributes    */
  uint16_t         children;    /* bit mask B(XE_xxx) of allowed child elements        */
} XML_Elem_T;

static const XML_Elem_T xml_elems[XE_COUNT] = {
  [XE_ROOT]      = { "",              GUI_ELEM_NOTYPE,    B(XE_SCREEN) | B(XE_DPLIST) },
  [XE_SCREEN]    = { SCREEN_IDSTR,    GUI_ELEM_SCREEN,    B(XE_STYLE) | B(XE_LABEL) | B(XE_ARC) | B(XE_SCALE) | B(XE_IMAGE) },
  [XE_DPLIST]    = { "datapointlist", GUI_ELEM_NOTYPE,    B(XE_DATAPOINT) },
  [XE_STYLE]     = { STYLE_IDSTR,     GUI_ELEM_STYLE,     0 },
  [XE_LABEL]     = { LABEL_IDSTR,     GUI_ELEM_LABEL,     0 },
  [XE_ARC]       = { ARC_IDSTR,       GUI_ELEM_ARC,       0 },
  [XE_SCALE]     = { SCALE_IDSTR,     GUI_ELEM_SCALE,     0 },
  [XE_IMAGE]     = { IMAGE_IDSTR,     GUI_ELEM_IMAGE,     0 },
  [XE_DATAPOINT] = { DATAPOINT_IDSTR, GUI_ELEM_DATAPOINT, 0 },
};

/* Texts for XML_ParseErr_T */
static const char * const xp_errtxt[XPE_MAX] = {
  [XPE_SYNTAX]         = "syntax error",
  [XPE_UNKNOWN_ELEM]   = "unknown element",
  [XPE_TOO_DEEP]       = "nesting too deep",
  [XPE_UNKNOWN_ATTR]   = "unknown attribute",
  [XPE_VALUE_TOO_LONG] = "value too long",
  [XPE_INVALID_VALUE]  = "invalid value",
  [XPE_NO_ATTR]        = "no attributes allowed",
  [XPE_UNEXP_CLOSE]    = "unexpected close",
  [XPE_MISSING_CLOSE]  = "missing close",
  [XPE_ELEM_DROPPED]   = "element dropped",
};

/* Parser state */
static struct {
  uint8_t  stack[XP_MAXDEPTH];  /* XML_ElemId_T of open elements, [0] = outermost      */
  uint8_t  depth;               /* number of open elements, 0 = at root                */
  uint8_t  skip;                /* > 0: within unknown element(s), nesting count       */
  bool     tag_open;            /* start tag of the innermost element not finished     */
  uint8_t  attrs_ok;            /* number of attributes set for the current element    */
  uint16_t cur_sig;             /* signature of the element with open start tag        */
  uint16_t closed_sig;          /* signature of element just closed by "/>", or 0      */
} xp;

/*******************************************************************************
* @brief  Short signature of a name, used to recognize the redundant close
*         tag after "/>" (also for unknown elements, whose name is not stored)
*******************************************************************************/
static uint16_t name_sig ( const char *name, uint8_t len )
{
    uint8_t x = 0;
    for ( uint8_t i = 0; i < len; i++ ) x = (uint8_t)( ( x << 1 | x >> 7 ) ^ (uint8_t)name[i] );
    return (uint16_t)( ( (uint16_t)( len + 1 ) << 8 ) | x );
}

/*******************************************************************************
* @brief  Exact comparison of a name with given length to a NUL terminated
*         string
*******************************************************************************/
static bool name_equals ( const char *name, uint8_t len, const char *str )
{
    return strlen(str) == len && strncmp(name, str, len) == 0;
}

/*******************************************************************************
* @brief  Report an error to I2C master ( and to debug output )
*******************************************************************************/
static void xp_error ( XML_ParseErr_T code, const XML_Lexer_T *lx, const char *name, uint8_t len )
{
    if ( name ) {
        output_printf("XML %s @%u: %.*s\n", xp_errtxt[code], lx->pos, (int)len, name);
    } else {
        output_printf("XML %s @%u (%u)\n", xp_errtxt[code], lx->pos, lx->err);
    }
    #if DEBUG_PARSER > 0
        if ( name ) DEBUG_PRINTF("XML %s @%u: %.*s\n", xp_errtxt[code], lx->pos, (int)len, name);
        else        DEBUG_PRINTF("XML %s @%u (%u)\n", xp_errtxt[code], lx->pos, lx->err);
    #endif
}

/*******************************************************************************
* @brief  innermost open element, XE_ROOT if none
*******************************************************************************/
static XML_ElemId_T xp_top ( void )
{
    return xp.depth ? (XML_ElemId_T)xp.stack[xp.depth-1] : XE_ROOT;
}

/*******************************************************************************
* @brief  edit receipe of the innermost open element or NULL
*******************************************************************************/
static const GUI_Edit_T *xp_edit ( void )
{
    GUI_Edit_Enum t = xml_elems[xp_top()].gui_type;
    return t == GUI_ELEM_NOTYPE ? NULL : Find_EditInfoByType(t);
}

/*******************************************************************************
* @brief  Start tag of the innermost element is complete: create or update
*         the GUI element, if at least one attribute has been set
*******************************************************************************/
static void xp_send ( void )
{
    const GUI_Edit_T *edit = xp_edit();
    if ( !edit || xp.attrs_ok == 0 ) return;
    #if DEBUG_PARSER > 1
        if ( xp_top() == XE_SCREEN ) GUI_edit_dump_all(edit, true );
    #endif
    GUI_new_or_update_entry_Core0(edit->workspace, edit->gui_elem_type);
}

/*******************************************************************************
* @brief  Handle start tag "<name"
*******************************************************************************/
static void xp_open ( XML_Lexer_T *lx )
{
    xp.closed_sig = 0;
    xp.tag_open   = true;
    xp.cur_sig    = name_sig(lx->name, lx->namelen);

    if ( xp.skip ) {
        if ( xp.skip < 255 ) xp.skip++;
        return;
    }

    /* search name in allowed children of the current element */
    uint16_t children = xml_elems[xp_top()].children;
    XML_ElemId_T found = XE_COUNT;
    if ( !( lx->flags & XL_FLAG_NAMETRUNC ) ) {
        for ( uint8_t i = 1; i < XE_COUNT; i++ ) {
            if ( ( children & B(i) ) && name_equals(lx->name, lx->namelen, xml_elems[i].name) ) {
                found = (XML_ElemId_T)i;
                break;
            }
        }
    }

    if ( found == XE_COUNT || xp.depth >= XP_MAXDEPTH ) {
        xp_error(found == XE_COUNT ? XPE_UNKNOWN_ELEM : XPE_TOO_DEEP, lx, lx->name, lx->namelen);
        xp.skip = 1;
        return;
    }

    xp.stack[xp.depth++] = found;
    xp.attrs_ok = 0;
    const GUI_Edit_T *edit = xp_edit();
    /* Reset all data fields of the GUI element */
    if ( edit ) GUI_Edit_SetUsedBits(edit, 0, 0);
}

/*******************************************************************************
* @brief  Handle attribute name="value"
*******************************************************************************/
static void xp_attr ( XML_Lexer_T *lx )
{
    if ( xp.skip || !xp.tag_open || xp.depth == 0 ) return;

    const GUI_Edit_T *edit = xp_edit();
    if ( !edit ) {
        xp_error(XPE_NO_ATTR, lx, lx->name, lx->namelen);
        return;
    }
    if ( lx->flags & XL_FLAG_VALUETRUNC ) {
        xp_error(XPE_VALUE_TOO_LONG, lx, lx->name, lx->namelen);
        return;
    }
    int32_t idx = ( lx->flags & XL_FLAG_NAMETRUNC ) ? -1 : GetReceipeIdxByName(edit, lx->name, lx->namelen);
    if ( idx < 0 ) {
        xp_error(XPE_UNKNOWN_ATTR, lx, lx->name, lx->namelen);
        return;
    }
    if ( !GUI_Edit_SetItem(lx->value, lx->valuelen, edit, (uint32_t)idx) ) {
        xp_error(XPE_INVALID_VALUE, lx, lx->name, lx->namelen);
        return;
    }
    xp.attrs_ok++;
}

/*******************************************************************************
* @brief  Handle "/>": start tag complete and element closed
*******************************************************************************/
static void xp_selfclose ( void )
{
    xp.tag_open   = false;
    xp.closed_sig = xp.cur_sig;
    if ( xp.skip ) {
        xp.skip--;
        return;
    }
    xp_send();
    if ( xp.depth ) xp.depth--;
}

/*******************************************************************************
* @brief  Handle close tag "</name>"
*******************************************************************************/
static void xp_close ( XML_Lexer_T *lx )
{
    uint16_t sig       = name_sig(lx->name, lx->namelen);
    bool     redundant = ( xp.closed_sig != 0 && sig == xp.closed_sig );
    xp.closed_sig = 0;

    /* close tag directly after "/>" of the same element: tolerated */
    if ( redundant ) return;

    if ( xp.skip ) {
        xp.skip--;
        return;
    }

    /* normal case: close innermost element */
    if ( xp.depth && name_equals(lx->name, lx->namelen, xml_elems[xp_top()].name) ) {
        xp.depth--;
        return;
    }

    /* close tag of an outer element: close all inner elements, too */
    for ( int8_t i = (int8_t)xp.depth - 2; i >= 0; i-- ) {
        if ( name_equals(lx->name, lx->namelen, xml_elems[xp.stack[i]].name) ) {
            xp_error(XPE_MISSING_CLOSE, lx, xml_elems[xp_top()].name, (uint8_t)strlen(xml_elems[xp_top()].name));
            xp.depth = (uint8_t)i;
            return;
        }
    }

    xp_error(XPE_UNEXP_CLOSE, lx, lx->name, lx->namelen);
}

/*******************************************************************************
* @brief  Handle syntax error. A start tag with syntax error is dropped
*******************************************************************************/
static void xp_syntax_error ( XML_Lexer_T *lx )
{
    xp_error(XPE_SYNTAX, lx, NULL, 0);
    if ( !xp.tag_open ) return;

    /* the broken start tag ends here, a following close tag is tolerated */
    xp.tag_open   = false;
    xp.closed_sig = xp.cur_sig;
    if ( xp.skip ) {
        xp.skip--;
        return;
    }
    if ( xp.depth ) {
        const char *n = xml_elems[xp_top()].name;
        xp_error(XPE_ELEM_DROPPED, lx, n, (uint8_t)strlen(n));
        xp.depth--;
    }
}

/*******************************************************************************
* @brief  Reset parser to root level
*******************************************************************************/
void XP_Reset ( void )
{
    memset(&xp, 0, sizeof(xp));
}

/*******************************************************************************
* @brief  Number of open elements ( for tests and diagnostics )
*******************************************************************************/
uint8_t XP_Depth ( void )
{
    return xp.depth;
}

/*******************************************************************************
* @brief  Process one lexer event
* @param  ev - event from XL_Next
* @param  lx - lexer, holds name and value of the event
* @note   only XL_TAGEND and XL_SELFCLOSE may send an IPC message, at most
*         one per event
*******************************************************************************/
void XP_Event ( XML_LexEvent_T ev, XML_Lexer_T *lx )
{
    switch ( ev ) {
      case XL_OPEN:
        xp_open(lx);
        break;
      case XL_ATTR:
        xp_attr(lx);
        break;
      case XL_TAGEND:
        xp.tag_open = false;
        if ( !xp.skip ) xp_send();
        break;
      case XL_SELFCLOSE:
        xp_selfclose();
        break;
      case XL_CLOSE:
        xp_close(lx);
        break;
      case XL_ERROR:
        xp_syntax_error(lx);
        break;
      default:
        break;
    }
}

/*******************************************************************************
* @brief  print a vector with length len
*******************************************************************************/
void DumpToken ( const char* token, uint32_t tokenlength )
{
    for( ; tokenlength--; token++) {
        DEBUG_PUTC(*token);
    }
}

/*******************************************************************************
* @brief  Return XML parser version str
*******************************************************************************/
const char *xml_parser_version ( void )
{
    return XML_PARSER_VERSION_STR;
}
/*** EOC ***/

  /**
  * @}
  */
