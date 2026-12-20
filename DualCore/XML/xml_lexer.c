/**
  ******************************************************************************
  * @file    xml_lexer.c
  * @author  Rainer
  * @brief   Character based XML lexer, see xml_lexer.h
  *
  *          The lexer reads one char after the other from the parser input
  *          ring buffer. Tags may be split at any position between I2C
  *          packets, the lexer state is kept until more input arrives.
  *          Recognized: <name attr="v" attr='v' attr=v > />  </name>
  *          <?...?> (prolog) and <!...> / <!-- ... --> are skipped.
  *          After a syntax error, input is skipped up to the end of the
  *          current tag ('>') or to the next '<'.
  ******************************************************************************
  *
  ******************************************************************************
  * @addtogroup XML
  * @{
  */
#include "config/config.h"
#include "xml_lexer.h"

//COP***** 018 *****
/* States of the lexer automaton */
enum {
  XS_TEXT = 0,          /* outside of tags, everything is skipped        */
  XS_LT,                /* after '<'                                     */
  XS_ELEMNAME,          /* within element name                           */
  XS_INTAG,             /* within start tag, between attributes          */
  XS_SLASH,             /* '/' within start tag, '>' must follow         */
  XS_ATTRNAME,          /* within attribute name                         */
  XS_BEFORE_EQ,         /* after attribute name, '=' expected            */
  XS_BEFORE_VAL,        /* after '=', value expected                     */
  XS_QVALUE,            /* within quoted value                           */
  XS_UVALUE,            /* within unquoted value                         */
  XS_AFTER_QVALUE,      /* after closing quote                           */
  XS_CLOSENAME,         /* within name of close tag                      */
  XS_AFTER_CLOSENAME,   /* after name of close tag, '>' expected         */
  XS_PI,                /* within <? ... ?>                              */
  XS_PI_Q,              /* '?' within <? ... ?>                          */
  XS_BANG,              /* after "<!"                                    */
  XS_BANG_DASH,         /* after "<!-"                                   */
  XS_DECL,              /* within <! ... >                               */
  XS_COMMENT,           /* within <!-- ... -->                           */
  XS_COMMENT_D1,        /* '-' within comment                            */
  XS_COMMENT_D2,        /* "--" within comment                           */
  XS_RESYNC,            /* after syntax error: skip to '>' or '<'        */
};

static bool is_ws ( char c )        { return (uint8_t)c <= 0x20; }
static bool is_namestart ( char c ) { return ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) || c == '_'; }
static bool is_namechar ( char c )  { return is_namestart(c) || ( c >= '0' && c <= '9' ) || c == '-' || c == '.' || c == ':'; }

/*******************************************************************************
* @brief  Start a new name with first char c
*******************************************************************************/
static void name_start ( XML_Lexer_T *lx, char c )
{
    lx->namelen  = 0;
    lx->valuelen = 0;
    lx->value[0] = '\0';
    lx->flags    = 0;
    if ( c ) {
        lx->name[0] = ( c >= 'A' && c <= 'Z' ) ? c + 'a' - 'A' : c;
        lx->namelen = 1;
    }
}

/*******************************************************************************
* @brief  Append c to name, converted to lowercase. Set truncation flag, if
*         name is too long
*******************************************************************************/
static void name_add ( XML_Lexer_T *lx, char c )
{
    if ( lx->namelen < XL_MAXNAMELEN ) {
        lx->name[lx->namelen++] = ( c >= 'A' && c <= 'Z' ) ? c + 'a' - 'A' : c;
    } else {
        lx->flags |= XL_FLAG_NAMETRUNC;
    }
}

/*******************************************************************************
* @brief  Append c to value, unchanged. Set truncation flag, if value is
*         too long. Value is always kept NUL terminated
*******************************************************************************/
static void value_add ( XML_Lexer_T *lx, char c )
{
    if ( lx->valuelen < XL_MAXVALUELEN ) {
        lx->value[lx->valuelen++] = c;
        lx->value[lx->valuelen]   = '\0';
    } else {
        lx->flags |= XL_FLAG_VALUETRUNC;
    }
}

/*******************************************************************************
* @brief  Syntax error detected with char c: report it and resynchronize.
*         If c is '<', it starts the next tag, otherwise skip to the end of
*         the current tag or to the next '<'
*******************************************************************************/
static XML_LexEvent_T lex_error ( XML_Lexer_T *lx, XML_LexErr_T err, char c )
{
    lx->err = err;
    if ( c == '<' )      lx->state = XS_LT;
    else if ( c == '>' ) lx->state = XS_TEXT;
    else                 lx->state = XS_RESYNC;
    return XL_ERROR;
}

/*******************************************************************************
* @brief  Process one input char
* @retval event, that is complete with this char, or XL_NONE
*******************************************************************************/
static XML_LexEvent_T lex_step ( XML_Lexer_T *lx, char c )
{
    switch ( lx->state ) {
      case XS_TEXT:
        if ( c == '<' ) lx->state = XS_LT;
        return XL_NONE;

      case XS_LT:
        if ( c == '/' )          { name_start(lx, 0); lx->state = XS_CLOSENAME; return XL_NONE; }
        if ( c == '?' )          { lx->state = XS_PI;   return XL_NONE; }
        if ( c == '!' )          { lx->state = XS_BANG; return XL_NONE; }
        if ( is_namestart(c) )   { name_start(lx, c); lx->state = XS_ELEMNAME; return XL_NONE; }
        return lex_error(lx, XLE_BADNAME, c);

      case XS_ELEMNAME:
        if ( is_namechar(c) )    { name_add(lx, c); return XL_NONE; }
        if ( is_ws(c) )          { lx->state = XS_INTAG; return XL_OPEN; }
        if ( c == '>' )          { lx->state = XS_TEXT;  lx->pending = XL_TAGEND; return XL_OPEN; }
        if ( c == '/' )          { lx->state = XS_SLASH; return XL_OPEN; }
        return lex_error(lx, XLE_BADNAME, c);

      case XS_INTAG:
        if ( is_ws(c) )          return XL_NONE;
        if ( c == '>' )          { lx->state = XS_TEXT; return XL_TAGEND; }
        if ( c == '/' )          { lx->state = XS_SLASH; return XL_NONE; }
        if ( is_namestart(c) )   { name_start(lx, c); lx->state = XS_ATTRNAME; return XL_NONE; }
        return lex_error(lx, XLE_BADTAG, c);

      case XS_SLASH:
        if ( c == '>' )          { lx->state = XS_TEXT; return XL_SELFCLOSE; }
        return lex_error(lx, XLE_BADTAG, c);

      case XS_ATTRNAME:
        if ( is_namechar(c) )    { name_add(lx, c); return XL_NONE; }
        if ( is_ws(c) )          { lx->state = XS_BEFORE_EQ;  return XL_NONE; }
        if ( c == '=' )          { lx->state = XS_BEFORE_VAL; return XL_NONE; }
        return lex_error(lx, XLE_NOVALUE, c);

      case XS_BEFORE_EQ:
        if ( is_ws(c) )          return XL_NONE;
        if ( c == '=' )          { lx->state = XS_BEFORE_VAL; return XL_NONE; }
        return lex_error(lx, XLE_NOVALUE, c);

      case XS_BEFORE_VAL:
        if ( is_ws(c) )          return XL_NONE;
        if ( c == '"' || c == '\'' ) { lx->quote = c; lx->state = XS_QVALUE; return XL_NONE; }
        if ( c == '>' || c == '/' || c == '<' || c == '=' ) return lex_error(lx, XLE_NOVALUE, c);
        lx->flags |= XL_FLAG_UNQUOTED;
        value_add(lx, c);
        lx->state = XS_UVALUE;
        return XL_NONE;

      case XS_QVALUE:
        if ( c == lx->quote )    { lx->state = XS_AFTER_QVALUE; return XL_ATTR; }
        /* '<' is not allowed in attribute values: most likely a missing quote */
        if ( c == '<' )          return lex_error(lx, XLE_BADVALUE, c);
        value_add(lx, c);
        return XL_NONE;

      case XS_AFTER_QVALUE:
        if ( is_ws(c) )          { lx->state = XS_INTAG; return XL_NONE; }
        if ( c == '>' )          { lx->state = XS_TEXT; return XL_TAGEND; }
        if ( c == '/' )          { lx->state = XS_SLASH; return XL_NONE; }
        /* missing blank between attributes is tolerated */
        if ( is_namestart(c) )   { name_start(lx, c); lx->state = XS_ATTRNAME; return XL_NONE; }
        return lex_error(lx, XLE_BADTAG, c);

      case XS_UVALUE:
        if ( is_ws(c) )          { lx->state = XS_INTAG; return XL_ATTR; }
        if ( c == '>' )          { lx->state = XS_TEXT;  lx->pending = XL_TAGEND; return XL_ATTR; }
        if ( c == '/' )          { lx->state = XS_SLASH; return XL_ATTR; }
        if ( c == '"' || c == '\'' || c == '=' || c == '<' ) return lex_error(lx, XLE_BADVALUE, c);
        value_add(lx, c);
        return XL_NONE;

      case XS_CLOSENAME:
        if ( lx->namelen == 0 ) {
            if ( is_namestart(c) ) { name_add(lx, c); return XL_NONE; }
            return lex_error(lx, XLE_BADCLOSE, c);
        }
        if ( is_namechar(c) )    { name_add(lx, c); return XL_NONE; }
        if ( is_ws(c) )          { lx->state = XS_AFTER_CLOSENAME; return XL_NONE; }
        if ( c == '>' )          { lx->state = XS_TEXT; return XL_CLOSE; }
        return lex_error(lx, XLE_BADCLOSE, c);

      case XS_AFTER_CLOSENAME:
        if ( is_ws(c) )          return XL_NONE;
        if ( c == '>' )          { lx->state = XS_TEXT; return XL_CLOSE; }
        return lex_error(lx, XLE_BADCLOSE, c);

      case XS_PI:
        if ( c == '?' )          lx->state = XS_PI_Q;
        return XL_NONE;

      case XS_PI_Q:
        if ( c == '>' )          lx->state = XS_TEXT;
        else if ( c != '?' )     lx->state = XS_PI;
        return XL_NONE;

      case XS_BANG:
        if ( c == '-' )          lx->state = XS_BANG_DASH;
        else if ( c == '>' )     lx->state = XS_TEXT;
        else                     lx->state = XS_DECL;
        return XL_NONE;

      case XS_BANG_DASH:
        if ( c == '-' )          lx->state = XS_COMMENT;
        else if ( c == '>' )     lx->state = XS_TEXT;
        else                     lx->state = XS_DECL;
        return XL_NONE;

      case XS_DECL:
        if ( c == '>' )          lx->state = XS_TEXT;
        return XL_NONE;

      case XS_COMMENT:
        if ( c == '-' )          lx->state = XS_COMMENT_D1;
        return XL_NONE;

      case XS_COMMENT_D1:
        lx->state = ( c == '-' ) ? XS_COMMENT_D2 : XS_COMMENT;
        return XL_NONE;

      case XS_COMMENT_D2:
        if ( c == '>' )          lx->state = XS_TEXT;
        else if ( c != '-' )     lx->state = XS_COMMENT;
        return XL_NONE;

      case XS_RESYNC:
        if ( c == '>' )          lx->state = XS_TEXT;
        else if ( c == '<' )     lx->state = XS_LT;
        return XL_NONE;

      default:
        lx->state = XS_TEXT;
        return XL_NONE;
    } /* switch */
}

/*******************************************************************************
* @brief  Reset lexer to its initial state ( outside of any tag )
*******************************************************************************/
void XL_Reset ( XML_Lexer_T *lx )
{
    memset(lx, 0, sizeof(XML_Lexer_T));
    lx->state = XS_TEXT;
}

/*******************************************************************************
* @brief  Read input chars until the next event is complete or the input
*         buffer is empty
* @param  lx - lexer state
* @param  in - input ring buffer
* @retval next event or XL_NONE, if input is exhausted. In the latter case
*         the lexer state is kept, so a tag may be continued with the next
*         chunk of input
*******************************************************************************/
XML_LexEvent_T XL_Next ( XML_Lexer_T *lx, CircBuffT *in )
{
    uint8_t c;
    XML_LexEvent_T ev;

    if ( lx->pending ) {
        ev = (XML_LexEvent_T)lx->pending;
        lx->pending = XL_NONE;
        return ev;
    }

    while ( CircBuff_Get(in, &c) ) {
        lx->pos++;
        ev = lex_step(lx, (char)c);
        if ( ev != XL_NONE ) return ev;
    }
    return XL_NONE;
}
/*** EOC ***/

  /**
  * @}
  */
