/**
  ******************************************************************************
  * @file    test/xml/test_xml.c
  * @brief   Host tests for the XML part of Core0
  *          ( xml_lexer.c, xml_parser_funcs.c, xml_parser_main.c, xml_feeder.c
  *          together with the real gui_editdef.c and circbuf.c )
  *
  * LEX  lexer events
  * PAR  parser: GUI calls and error messages
  * BP   back pressure: at most one IPC message per lexer event, BUSY flag
  * FED  I2C feeder: packets, output buffer, reset, overrun
  * DPS  set datapoint ( I2C_CMD_SET_DP )
  * INT  example files in XML/XML-Examples against expected/<file>.txt,
  *      sent like the Raspi does ( i2c.gz: 32 byte packets, 0x04 at the end )
  *
  * Result of a parser run ( see expected/ ): first all GUI calls
  *   NEW <elem>                 GUI_Edit_SetUsedBits ( start of element )
  *   SET <elem> <attr>=<value>  GUI_Edit_SetItem
  *   SEND <elem>                GUI_new_or_update_entry_Core0 ( IPC to Core1 )
  * then "--" and all text lines the master reads via I2C
  *   ERR <text>                 parser message "XML <text>"
  *   OUT <text>                 any other text, the version line as "OUT <version>"
  ******************************************************************************
  */
#include "mocks.h"
#include "test.h"
#include <stdlib.h>
#include "system/circbuf.h"
#include "parser_specs.h"
#include "xml_lexer.h"
#include "xml_parser_funcs.h"
#include "xml_parser_main.h"
#include "xml_feeder.h"
#include "link_i2c.h"
#include "task/minitask.h"
#include "../../GUI/dp_lists.h"

void xml_parser_init ( void );

/*============================================================================ helpers */

static char out_txt[65536];             /* text lines read from slave, converted */
static size_t out_txt_len;
static char raw_txt[4096];              /* incomplete text line */
static size_t raw_txt_len;
static uint32_t core0_runs;             /* calls of task_handle_xml */
static uint32_t m_requests;             /* RD_REQ events in the last m_read */

static void txt_add ( const uint8_t *data, size_t len )
{
    for ( size_t i = 0; i < len; i++ ) {
        if ( data[i] != '\n' ) {
            if ( raw_txt_len < sizeof(raw_txt) - 1 ) raw_txt[raw_txt_len++] = (char)data[i];
            continue;
        }
        raw_txt[raw_txt_len] = '\0';
        const char *l = raw_txt;
        if ( strncmp(l, "XML-Parser V", 12) == 0 )
            out_txt_len += snprintf(out_txt + out_txt_len, sizeof(out_txt) - out_txt_len, "OUT <version>\n");
        else if ( strncmp(l, "XML ", 4) == 0 )
            out_txt_len += snprintf(out_txt + out_txt_len, sizeof(out_txt) - out_txt_len, "ERR %s\n", l + 4);
        else
            out_txt_len += snprintf(out_txt + out_txt_len, sizeof(out_txt) - out_txt_len, "OUT %s\n", l);
        raw_txt_len = 0;
    }
}

/* master writes bytes in one I2C transaction */
static void m_write ( const uint8_t *data, size_t len )
{
    for ( size_t i = 0; i < len; i++ ) {
        mock_rx_push(data[i]);
        i2c_slave_handler(i2c1, I2C_SLAVE_RECEIVE);
    }
    i2c_slave_handler(i2c1, I2C_SLAVE_FINISH);
}

static void m_packet ( uint8_t flags, const void *data, size_t len )
{
    uint8_t buf[300];
    buf[0] = (uint8_t)len;
    buf[1] = flags;
    if ( len ) memcpy(buf + 2, data, len);
    m_write(buf, len + 2);
}

/* master reads len bytes in one I2C transaction */
static size_t m_read ( uint8_t *ret, size_t len )
{
    mock_tx_len = 0;
    /* stale bytes of the previous read are dropped by the controller */
    mock_txfifo_flush();
    mock_i2c1_hw.raw_intr_stat = 0;
    mock_master_remaining = (uint32_t)len;
    m_requests = 0;
    while ( mock_master_remaining > 0 ) {
        if ( mock_txfifo_count == 0 ) { i2c_slave_handler(i2c1, I2C_SLAVE_REQUEST); m_requests++; }
        if ( mock_txfifo_count == 0 ) { printf("    slave did not answer RD_REQ\n"); t_cur_fail++; break; }
        if ( mock_master_remaining == 0 ) break;    /* read while the slave filled the FIFO */
        uint8_t c = mock_txfifo_pop();
        if ( mock_tx_len < sizeof(mock_tx) ) mock_tx[mock_tx_len++] = c;
        mock_master_remaining--;
    }
    mock_i2c1_hw.raw_intr_stat |= I2C_IC_RAW_INTR_STAT_STOP_DET_BITS;
    i2c_slave_handler(i2c1, I2C_SLAVE_FINISH);
    mock_i2c1_hw.raw_intr_stat = 0;
    if ( ret ) memcpy(ret, mock_tx, mock_tx_len);
    return mock_tx_len;
}

/* status query like Raspi "WaitForSlaveIdle" ( one poll ), returns len and flags */
static void m_status ( uint8_t *len, uint8_t *flags )
{
    uint8_t hdr[2];
    m_packet(I2C_CMD_QRY_STATUS, NULL, 0);
    m_read(hdr, 2);
    *len = hdr[0]; *flags = hdr[1];
}

/* Core0 main loop: run the XML task until there is nothing to do,
 * IPC messages are completed immediately ( IPC FSM notifies the task ) */
static void core0_run ( void )
{
    for ( int guard = 0; guard < 100000; guard++ ) {
        task_handle_xml(0);
        core0_runs++;
        if ( mock_ipc_busy ) {
            mock_ipc_busy = false;
            TaskNotify(TASK_XML);
            continue;
        }
        if ( CBUF_EMPTY(in) && !xml_reset_req ) return;
    }
    printf("    core0_run: no progress\n");
    t_cur_fail++;
}

/* Raspi "sendbuf_flush": wait for idle, then read text, if any */
static void m_flush ( void )
{
    uint8_t len = 0, flags = I2C_SLAVEFLAG_BUSY;
    for ( int i = 0; i < 100; i++ ) {
        m_status(&len, &flags);
        if ( !( flags & I2C_SLAVEFLAG_BUSY ) ) break;
        core0_run();
    }
    if ( flags & I2C_SLAVEFLAG_BUSY ) { printf("    slave stays busy\n"); t_cur_fail++; }
    if ( ( flags & I2C_SLAVEFLAG_HASDATA ) && len ) {
        uint8_t buf[256];
        size_t n = m_read(buf, len);
        txt_add(buf, n);
    }
}

/* read all pending text */
static void m_drain ( void )
{
    for ( int i = 0; i < 20; i++ ) {
        uint8_t len, flags;
        core0_run();
        m_status(&len, &flags);
        if ( len == 0 ) return;
        uint8_t buf[256];
        txt_add(buf, m_read(buf, len));
    }
}

/* send a document like the Raspi: reset, packets of pktsize, 0x04 at the end */
static void send_doc ( const char *doc, size_t len, size_t pktsize )
{
    uint8_t pkt[64];
    size_t  n = 0;

    m_packet(I2C_CMD_PARSER_RESET, NULL, 0);
    for ( size_t i = 0; i <= len; i++ ) {
        pkt[n++] = ( i < len ) ? (uint8_t)doc[i] : 0x04;
        if ( n == pktsize || i == len ) {
            m_flush();
            m_packet(I2C_CMD_RAW_DATA, pkt, n);
            n = 0;
        }
    }
    m_flush();
    m_flush();
    m_drain();
}

/* parse a document directly from the input ring ( no I2C ) */
static void parse_doc ( const char *doc )
{
    size_t len = strlen(doc);
    for ( size_t i = 0; i < len; ) {
        uint32_t chunk = CBUF_GET_FREE(in);
        if ( chunk > len - i ) chunk = len - i;
        CircBuff_PutStr(&in, (const uint8_t *)doc + i, chunk);
        i += chunk;
        core0_run();
    }
    m_drain();
}

/* complete result: GUI calls, "--", text lines */
static const char *result ( void )
{
    static char r[2*65536+8];
    snprintf(r, sizeof(r), "%s--\n%s", mock_gui_log, out_txt);
    return r;
}

static void print_diff ( const char *exp, const char *act )
{
    int line = 1;
    const char *e = exp, *a = act;
    while ( *e && *a && *e == *a ) { if ( *e == '\n' ) line++; e++; a++; }
    printf("    first difference in line %d\n", line);
    printf("    expected:\n%s\n    actual:\n%s\n", exp, act);
}

#define CHECK_RESULT(exp) do { const char *_act = result(); if ( strcmp(_act, exp) != 0 ) { \
    printf("    FAIL %s:%d: result differs\n", __FILE__, __LINE__); print_diff(exp, _act); t_cur_fail++; } } while (0)

static void test_setup ( void )
{
    mock_reset();
    mock_dp_setup(0);
    xml_parser_init();
    out_txt_len = raw_txt_len = 0;
    out_txt[0] = '\0';
    core0_runs = 0;
    /* drop version line */
    uint8_t len, flags, buf[256];
    m_status(&len, &flags);
    if ( len ) m_read(buf, len);
    mock_reset();
}

/*============================================================================ LEX */

static uint8_t   lbuf[1024];
static CircBuffT lring;

/* all lexer events of s, fed in chunks of chunk bytes */
static const char *lex ( const char *s, size_t chunk )
{
    static char r[8192];
    static XML_Lexer_T lx;
    size_t rl = 0, len = strlen(s);
    r[0] = '\0';
    CircBuff_Init(&lring, sizeof(lbuf), lbuf);
    XL_Reset(&lx);
    for ( size_t i = 0; i < len; i += chunk ) {
        size_t n = ( len - i < chunk ) ? len - i : chunk;
        CircBuff_PutStr(&lring, (const uint8_t *)s + i, n);
        XML_LexEvent_T ev;
        while ( ( ev = XL_Next(&lx, &lring) ) != XL_NONE ) {
            switch ( ev ) {
              case XL_OPEN:      rl += snprintf(r+rl, sizeof(r)-rl, "OPEN(%.*s", lx.namelen, lx.name); break;
              case XL_ATTR:      rl += snprintf(r+rl, sizeof(r)-rl, "ATTR(%.*s=%s", lx.namelen, lx.name, lx.value); break;
              case XL_TAGEND:    rl += snprintf(r+rl, sizeof(r)-rl, "TAGEND"); break;
              case XL_SELFCLOSE: rl += snprintf(r+rl, sizeof(r)-rl, "SELFCLOSE"); break;
              case XL_CLOSE:     rl += snprintf(r+rl, sizeof(r)-rl, "CLOSE(%.*s", lx.namelen, lx.name); break;
              case XL_ERROR:     rl += snprintf(r+rl, sizeof(r)-rl, "ERROR(%d@%u", lx.err, lx.pos); break;
              default:           rl += snprintf(r+rl, sizeof(r)-rl, "?%d", ev); break;
            }
            if ( ev == XL_OPEN || ev == XL_ATTR || ev == XL_CLOSE ) {
                if ( lx.flags & XL_FLAG_NAMETRUNC )  rl += snprintf(r+rl, sizeof(r)-rl, ",NT");
                if ( ev == XL_ATTR && ( lx.flags & XL_FLAG_VALUETRUNC ) ) rl += snprintf(r+rl, sizeof(r)-rl, ",VT");
                if ( ev == XL_ATTR && ( lx.flags & XL_FLAG_UNQUOTED ) )   rl += snprintf(r+rl, sizeof(r)-rl, ",U");
            }
            if ( ev == XL_OPEN || ev == XL_ATTR || ev == XL_CLOSE || ev == XL_ERROR ) rl += snprintf(r+rl, sizeof(r)-rl, ")");
            rl += snprintf(r+rl, sizeof(r)-rl, " ");
        }
    }
    return r;
}

#define CHECK_LEX(s, exp) do { const char *_r = lex(s, 1000); if ( strcmp(_r, exp) != 0 ) { \
    printf("    FAIL %s:%d: lex(%s)\n      exp: %s\n      got: %s\n", __FILE__, __LINE__, #s, exp, _r); t_cur_fail++; } \
    _r = lex(s, 1); if ( strcmp(_r, exp) != 0 ) { \
    printf("    FAIL %s:%d: lex(%s) bytewise\n      exp: %s\n      got: %s\n", __FILE__, __LINE__, #s, exp, _r); t_cur_fail++; } } while (0)

TEST(LEX_01, "self closing element with attribute")
{
    CHECK_LEX("<style name=\"A\"/>", "OPEN(style) ATTR(name=A) SELFCLOSE ");
}

TEST(LEX_02, "start tag, end tag")
{
    CHECK_LEX("<style name=\"A\"> </style>", "OPEN(style) ATTR(name=A) TAGEND CLOSE(style) ");
    CHECK_LEX("<screen>", "OPEN(screen) TAGEND ");
}

TEST(LEX_03, "tag over 3 lines with tabs and CRLF, /> on its own line (D3)")
{
    CHECK_LEX("<style\r\n\tname=\"A\"\r\n\t\t/>", "OPEN(style) ATTR(name=A) SELFCLOSE ");
}

TEST(LEX_04, "blanks around '=' (D8)")
{
    CHECK_LEX("<arc name = \"Arc01\" x= \"0\" y =\"1\">", "OPEN(arc) ATTR(name=Arc01) ATTR(x=0) ATTR(y=1) TAGEND ");
}

TEST(LEX_05, "uppercase names are converted, values unchanged (D5)")
{
    CHECK_LEX("<SCALE Mode=\"8\" name=\"AbC\"/>", "OPEN(scale) ATTR(mode=8) ATTR(name=AbC) SELFCLOSE ");
}

TEST(LEX_06, "'=' and blanks inside values (D6), single quotes")
{
    CHECK_LEX("<label formatstr=\"V0=%+d\" textfont=\"BahnSbC 100\" caption='a\"b'/>",
              "OPEN(label) ATTR(formatstr=V0=%+d) ATTR(textfont=BahnSbC 100) ATTR(caption=a\"b) SELFCLOSE ");
}

TEST(LEX_07, "unquoted values (D9)")
{
    CHECK_LEX("<style bgopaqe=128 x=5>", "OPEN(style) ATTR(bgopaqe=128,U) ATTR(x=5,U) TAGEND ");
    CHECK_LEX("<style x=5/>", "OPEN(style) ATTR(x=5,U) SELFCLOSE ");
}

TEST(LEX_08, "value with 64, 65 and 200 chars")
{
    char doc[400], exp[400], v[201];
    memset(v, 'v', 200); v[200] = '\0';
    snprintf(doc, sizeof(doc), "<a b=\"%.64s\"/>", v);
    snprintf(exp, sizeof(exp), "OPEN(a) ATTR(b=%.64s) SELFCLOSE ", v);
    CHECK_LEX(doc, exp);
    snprintf(doc, sizeof(doc), "<a b=\"%.65s\"/>", v);
    snprintf(exp, sizeof(exp), "OPEN(a) ATTR(b=%.64s,VT) SELFCLOSE ", v);
    CHECK_LEX(doc, exp);
    snprintf(doc, sizeof(doc), "<a b=\"%s\"/>", v);
    CHECK_LEX(doc, exp);
}

TEST(LEX_09, "names with 16, 17 and 40 chars")
{
    CHECK_LEX("<abcdefghijklmnop/>", "OPEN(abcdefghijklmnop) SELFCLOSE ");
    CHECK_LEX("<abcdefghijklmnopq/>", "OPEN(abcdefghijklmnop,NT) SELFCLOSE ");
    CHECK_LEX("<a abcdefghijklmnopqrstuvwxyzabcdefghijklmn=\"1\"/>", "OPEN(a) ATTR(abcdefghijklmnop=1,NT) SELFCLOSE ");
}

TEST(LEX_10, "compact elements without blanks (X13)")
{
    CHECK_LEX("<label x=\"1\"/><label y=\"2\"/>", "OPEN(label) ATTR(x=1) SELFCLOSE OPEN(label) ATTR(y=2) SELFCLOSE ");
    CHECK_LEX("<label x=\"1\"y=\"2\">", "OPEN(label) ATTR(x=1) ATTR(y=2) TAGEND ");
}

TEST(LEX_11, "fed in chunks of 1..9 bytes: same events")
{
    const char *doc = "<?xml version=\"1.0\"?><screen name=\"S\" x=5>\r\n\t<label caption=\"a b\"/></label><!-- c --></screen>";
    char ref[8192];
    strcpy(ref, lex(doc, 1000));
    for ( size_t c = 1; c < 10; c++ ) CHECK(strcmp(lex(doc, c), ref) == 0);
}

TEST(LEX_13, "missing opening quote (D10): error, next element ok")
{
    CHECK_LEX("<arc curval=50\" ><style/>", "OPEN(arc) ERROR(4@15) OPEN(style) SELFCLOSE ");
}

TEST(LEX_14, "'</arc>/>': text after close tag is ignored")
{
    CHECK_LEX("</arc>/> <a/>", "CLOSE(arc) OPEN(a) SELFCLOSE ");
}

TEST(LEX_15, "unclosed quote: truncated, '<' ends it with error, no hang")
{
    char doc[400];
    memset(doc, 'q', sizeof(doc));
    memcpy(doc, "<a b=\"", 6);
    doc[306] = '\0';
    CHECK_LEX(doc, "OPEN(a) ");
    strcpy(doc + 306, "<c/>");
    CHECK_LEX(doc, "OPEN(a) ERROR(4@307) OPEN(c) SELFCLOSE ");
}

TEST(LEX_16, "prolog is skipped (X11)")
{
    CHECK_LEX("<?xml version=\"1.0\" encoding=\"UTF-8\"?><screen>", "OPEN(screen) TAGEND ");
}

TEST(LEX_17, "comments and declarations are skipped")
{
    CHECK_LEX("<!-- comment with <tag> -- and - --><!DOCTYPE x><a/>", "OPEN(a) SELFCLOSE ");
}

TEST(LEX_18, "UTF-8 in value unchanged")
{
    CHECK_LEX("<a caption=\"Gr\xc3\xbc\xc3\x9f" "e \xc2\xb0" "C\"/>", "OPEN(a) ATTR(caption=Gr\xc3\xbc\xc3\x9f" "e \xc2\xb0" "C) SELFCLOSE ");
}

TEST(LEX_19, "empty input, white space, text outside tags")
{
    CHECK_LEX("", "");
    CHECK_LEX(" \r\n\t ", "");
    CHECK_LEX("some text > / = \"", "");
}

TEST(LEX_20, "malformed tags: error and resync")
{
    CHECK_LEX("< label><a/>", "ERROR(1@2) OPEN(a) SELFCLOSE ");
    CHECK_LEX("<><a/>", "ERROR(1@2) OPEN(a) SELFCLOSE ");
    CHECK_LEX("</><a/>", "ERROR(5@3) OPEN(a) SELFCLOSE ");
    CHECK_LEX("<label =\"1\"><a/>", "OPEN(label) ERROR(2@8) OPEN(a) SELFCLOSE ");
    CHECK_LEX("<label x><a/>", "OPEN(label) ERROR(3@9) OPEN(a) SELFCLOSE ");
    CHECK_LEX("<label x=><a/>", "OPEN(label) ERROR(3@10) OPEN(a) SELFCLOSE ");
    CHECK_LEX("<label / ><a/>", "OPEN(label) ERROR(2@9) OPEN(a) SELFCLOSE ");
    CHECK_LEX("</label x><a/>", "ERROR(5@9) OPEN(a) SELFCLOSE ");
}

/*============================================================================ PAR */

TEST(PAR_01, "screen with 3 attributes and TAGEND")
{
    parse_doc("<screen name=\"S\" bgcolor=\"0xff\" rotate=\"180\"></screen>");
    CHECK_RESULT("NEW screen\nSET screen name=S\nSET screen bgcolor=0xff\nSET screen rotate=180\nSEND screen\n--\n");
    CHECK_EQ(XP_Depth(), 0);
}

TEST(PAR_02, "self closing style in screen")
{
    parse_doc("<screen name=\"S\"><style name=\"A\"/>");
    CHECK_RESULT("NEW screen\nSET screen name=S\nSEND screen\nNEW style\nSET style name=A\nSEND style\n--\n");
    CHECK_EQ(XP_Depth(), 1);
}

TEST(PAR_03, "'/>' followed by close tag (D2) is tolerated")
{
    parse_doc("<screen name=\"S\"><label x=\"1\"/>\r\n\t</label><label x=\"2\"/></label></screen>");
    CHECK_RESULT("NEW screen\nSET screen name=S\nSEND screen\nNEW label\nSET label x=1\nSEND label\n"
                 "NEW label\nSET label x=2\nSEND label\n--\n");
    CHECK_EQ(XP_Depth(), 0);
}

TEST(PAR_04, "label with TAGEND: sent once, at TAGEND")
{
    parse_doc("<screen name=\"S\"><label x=\"1\">");
    CHECK_RESULT("NEW screen\nSET screen name=S\nSEND screen\nNEW label\nSET label x=1\nSEND label\n--\n");
    mock_reset();
    parse_doc(" text </label>");
    CHECK_RESULT("--\n");
    CHECK_EQ(XP_Depth(), 1);
}

TEST(PAR_05, "datapointlist: datapoints are sent, the list itself never")
{
    parse_doc("<datapointlist><datapoint name=\"V0\" ref=\"D\" property=\"bgcolor\" /><datapoint name=\"V1\"/></datapointlist>");
    CHECK_RESULT("NEW datapoint\nSET datapoint name=V0\nSET datapoint ref=D\nSET datapoint property=bgcolor\nSEND datapoint\n"
                 "NEW datapoint\nSET datapoint name=V1\nSEND datapoint\n--\n");
}

TEST(PAR_06, "two screens, then datapointlist (D1)")
{
    parse_doc("<screen name=\"1\"></screen><screen name=\"2\"></screen><datapointlist><datapoint name=\"V\"/></datapointlist>");
    CHECK_RESULT("NEW screen\nSET screen name=1\nSEND screen\nNEW screen\nSET screen name=2\nSEND screen\n"
                 "NEW datapoint\nSET datapoint name=V\nSEND datapoint\n--\n");
}

TEST(PAR_07, "unknown element with children: skipped as a whole")
{
    /*          1         2         3         4         5         6
     * 123456789012345678901234567890123456789012345678901234567890123 */
    parse_doc("<component name=\"x\"><style name=\"A\"/><label></label></component><screen name=\"S\"/>");
    CHECK_RESULT("NEW screen\nSET screen name=S\nSEND screen\n--\nERR unknown element @11: component\n");
}

TEST(PAR_08, "known element at wrong place")
{
    /* 1234567890 */
    parse_doc("<style name=\"A\"/><datapointlist><label x=\"1\"/></datapointlist>");
    CHECK_RESULT("--\nERR unknown element @7: style\nERR unknown element @39: label\n");
}

TEST(PAR_09, "unknown attribute and typo: message, element is sent anyway")
{
    /*          1         2         3         4         5
     * 1234567890123456789012345678901234567890123456789012345678 */
    parse_doc("<screen name=\"S\"><style name=\"A\" hut=\"x\" heigth=\"5\"/>");
    CHECK_RESULT("NEW screen\nSET screen name=S\nSEND screen\nNEW style\nSET style name=A\nSEND style\n--\n"
                 "ERR unknown attribute @40: hut\nERR unknown attribute @51: heigth\n");
}

TEST(PAR_10, "attribute name as prefix is not accepted (X9)")
{
    /*          1         2         3         4
     * 12345678901234567890123456789012345678901234 */
    parse_doc("<screen name=\"S\"><style wid=\"5\"/><image x=\"1\" xofsx=\"2\"/>");
    CHECK_RESULT("NEW screen\nSET screen name=S\nSEND screen\nNEW style\nNEW image\n--\n"
                 "ERR unknown attribute @31: wid\nERR unknown attribute @45: x\nERR unknown attribute @55: xofsx\n");
}

TEST(PAR_11, "shadowcolor (X10)")
{
    parse_doc("<screen name=\"S\"><style shadowcolor=\"0xff\" shadowColor=\"0x1\"/>");
    CHECK_RESULT("NEW screen\nSET screen name=S\nSEND screen\nNEW style\nSET style shadowcolor=0xff\nSET style shadowcolor=0x1\nSEND style\n--\n");
}

TEST(PAR_12, "SetItem fails: message, element is sent anyway")
{
    mock_invalid_value = "bad";
    /*          1         2         3
     * 1234567890123456789012345678901234567 */
    parse_doc("<screen name=\"S\" rotate=\"bad\"></screen>");
    CHECK_RESULT("NEW screen\nSET screen name=S\nSET screen rotate=bad\nSEND screen\n--\nERR invalid value @29: rotate\n");
}

TEST(PAR_13, "attribute at datapointlist (X8)")
{
    /*          1         2
     * 123456789012345678901234 */
    parse_doc("<datapointlist name=\"x\"></datapointlist>");
    CHECK_RESULT("--\nERR no attributes allowed @23: name\n");
}

TEST(PAR_14, "wrong close tag")
{
    /*          1         2         3         4
     * 12345678901234567890123456789012345678901 */
    parse_doc("<screen name=\"S\"><style name=\"A\"></label>");
    CHECK_RESULT("NEW screen\nSET screen name=S\nSEND screen\nNEW style\nSET style name=A\nSEND style\n--\n"
                 "ERR unexpected close @41: label\n");
    CHECK_EQ(XP_Depth(), 2);
}

TEST(PAR_15, "missing close tag of inner element")
{
    /*          1         2         3         4
     * 1234567890123456789012345678901234567890123 */
    parse_doc("<screen name=\"S\"><style name=\"A\"></screen>");
    CHECK_RESULT("NEW screen\nSET screen name=S\nSEND screen\nNEW style\nSET style name=A\nSEND style\n--\n"
                 "ERR missing close @42: style\n");
    CHECK_EQ(XP_Depth(), 0);
}

TEST(PAR_16, "nesting too deep: skipped, no overflow")
{
    /* screen > label is the deepest legal nesting, label has no children */
    /*          1         2         3
     * 1234567890123456789012345678901234567 */
    parse_doc("<screen name=\"S\"><label x=\"1\"><style name=\"A\"><arc/></style></label></screen><screen name=\"T\"/>");
    CHECK_RESULT("NEW screen\nSET screen name=S\nSEND screen\nNEW label\nSET label x=1\nSEND label\n"
                 "NEW screen\nSET screen name=T\nSEND screen\n--\nERR unknown element @37: style\n");
    CHECK_EQ(XP_Depth(), 0);
}

TEST(PAR_17, "element name too long: unknown")
{
    parse_doc("<screenscreenscreen1 name=\"S\"/>");
    CHECK_RESULT("--\nERR unknown element @21: screenscreenscre\n");
}

TEST(PAR_18, "value too long: message, attribute dropped")
{
    char doc[200];
    snprintf(doc, sizeof(doc), "<screen name=\"%070d\" rotate=\"1\"/>", 0);
    parse_doc(doc);
    CHECK_RESULT("NEW screen\nSET screen rotate=1\nSEND screen\n--\nERR value too long @85: name\n");
}

TEST(PAR_19, "reset within an element")
{
    parse_doc("<screen name=\"S\"><component><style name=\"A");
    xml_parser_init();
    mock_reset();
    out_txt_len = 0; out_txt[0] = '\0';
    parse_doc("<screen name=\"T\"/>");
    CHECK_RESULT("NEW screen\nSET screen name=T\nSEND screen\n--\nOUT <version>\n");
    CHECK_EQ(XP_Depth(), 0);
}

TEST(PAR_20, "syntax error in start tag: element dropped, close tag tolerated")
{
    /*          1         2         3         4
     * 1234567890123456789012345678901234567890123 */
    parse_doc("<screen name=\"S\"><arc x=\"1\" y=2\" ></arc><label x=\"5\"/></screen>");
    CHECK_RESULT("NEW screen\nSET screen name=S\nSEND screen\nNEW arc\nSET arc x=1\n"
                 "NEW label\nSET label x=5\nSEND label\n--\nERR syntax error @32 (4)\nERR element dropped @32: arc\n");
    CHECK_EQ(XP_Depth(), 0);
}

TEST(PAR_21, "screen without attributes is not sent, children are")
{
    parse_doc("<screen><style name=\"A\"/></screen>");
    CHECK_RESULT("NEW screen\nNEW style\nSET style name=A\nSEND style\n--\n");
}

/*============================================================================ BP */

TEST(BP_01, "one IPC message per task run")
{
    const char *doc = "<screen name=\"s\"><style name=\"a\"/><style name=\"b\"/><style name=\"c\"/></screen>";
    CircBuff_PutStr(&in, (const uint8_t *)doc, strlen(doc));
    for ( int i = 1; i <= 4; i++ ) {
        task_handle_xml(0);
        CHECK_EQ(mock_send_count, i);
        CHECK(mock_ipc_busy);
        /* while busy, nothing happens */
        uint32_t used = CBUF_GET_USED(in);
        task_handle_xml(0);
        CHECK_EQ(CBUF_GET_USED(in), used);
        CHECK_EQ(mock_send_count, i);
        mock_ipc_busy = false;
    }
    task_handle_xml(0);
    CHECK_EQ(mock_send_count, 4);
    CHECK(CBUF_EMPTY(in));
    CHECK_EQ(XP_Depth(), 0);
}

TEST(BP_02, "IPC busy at start of task: no char consumed")
{
    CircBuff_PutStr(&in, (const uint8_t *)"<screen name=\"s\">", 17);
    mock_ipc_busy = true;
    task_handle_xml(0);
    CHECK_EQ(CBUF_GET_USED(in), 17);
    CHECK_EQ(mock_send_count, 0);
}

TEST(BP_03, "two compact elements in one chunk, IPC busy after first")
{
    const char *doc = "<screen name=\"s\"><label x=\"1\"/><label y=\"2\"/>";
    CircBuff_PutStr(&in, (const uint8_t *)doc, strlen(doc));
    task_handle_xml(0);
    CHECK_EQ(mock_send_count, 1);
    mock_ipc_busy = false;
    task_handle_xml(0);
    CHECK_EQ(mock_send_count, 2);
    mock_ipc_busy = false;
    task_handle_xml(0);
    CHECK_EQ(mock_send_count, 3);
    CHECK_RESULT("NEW screen\nSET screen name=s\nSEND screen\nNEW label\nSET label x=1\nSEND label\n"
                 "NEW label\nSET label y=2\nSEND label\n--\n");
}

TEST(BP_04, "BUSY flag: ring not empty, IPC busy, reset pending, idle")
{
    uint8_t len, flags;
    CircBuff_PutStr(&in, (const uint8_t *)" ", 1);
    m_status(&len, &flags);
    CHECK_EQ(flags & I2C_SLAVEFLAG_BUSY, I2C_SLAVEFLAG_BUSY);
    core0_run();
    mock_ipc_busy = true;
    m_status(&len, &flags);
    CHECK_EQ(flags & I2C_SLAVEFLAG_BUSY, I2C_SLAVEFLAG_BUSY);
    mock_ipc_busy = false;
    m_packet(I2C_CMD_PARSER_RESET, NULL, 0);
    CHECK(xml_reset_req);
    CHECK(mock_notify_mask & ( 1u << TASK_XML ));
    m_status(&len, &flags);
    CHECK_EQ(flags & I2C_SLAVEFLAG_BUSY, I2C_SLAVEFLAG_BUSY);
    core0_run();
    CHECK(!xml_reset_req);
    m_status(&len, &flags);
    CHECK_EQ(flags & I2C_SLAVEFLAG_BUSY, 0);
}

/*============================================================================ FED */

TEST(FED_01, "RAW packet with 64 bytes")
{
    uint8_t d[64];
    memset(d, 'a', sizeof(d));
    m_packet(I2C_CMD_RAW_DATA, d, 64);
    CHECK_EQ(CBUF_GET_USED(in), 64);
    CHECK(mock_notify_mask & ( 1u << TASK_XML ));
}

TEST(FED_02, "length byte 65 and 255: packet dropped (X3)")
{
    uint8_t d[300];
    memset(d, 'a', sizeof(d));
    d[0] = 65; d[1] = I2C_CMD_RAW_DATA;
    m_write(d, 67);
    CHECK_EQ(CBUF_GET_USED(in), 0);
    d[0] = 255;
    m_write(d, 257);
    CHECK_EQ(CBUF_GET_USED(in), 0);
    /* next valid packet is ok */
    m_packet(I2C_CMD_RAW_DATA, "abc", 3);
    CHECK_EQ(CBUF_GET_USED(in), 3);
}

TEST(FED_03, "termination char after 10 bytes of announced 64")
{
    uint8_t d[66];
    memset(d, 'x', sizeof(d));
    d[0] = 64; d[1] = I2C_CMD_RAW_DATA;
    memcpy(d + 2, "0123456789\x04", 11);
    m_write(d, 13);
    CHECK_EQ(CBUF_GET_USED(in), 10);
    char got[16] = { 0 };
    CircBuff_GetStr(&in, got, 10);
    CHECK(memcmp(got, "0123456789", 10) == 0);
}

TEST(FED_04, "write aborted after 5 bytes, then valid packet (X6)")
{
    uint8_t d[22];
    memset(d, 'y', sizeof(d));
    d[0] = 20; d[1] = I2C_CMD_RAW_DATA;
    m_write(d, 5);
    CHECK_EQ(CBUF_GET_USED(in), 0);
    uint8_t len = 0xee, flags = 0xee;
    m_status(&len, &flags);
    CHECK_EQ(len, 0);
    CHECK_EQ(flags, 0);
    m_packet(I2C_CMD_RAW_DATA, "abc", 3);
    CHECK_EQ(CBUF_GET_USED(in), 3);
}

static void fed05_query ( uint16_t first, uint16_t count, int exp_n )
{
    I2C_DP_Query_T q = { first, count };
    uint8_t hdr[2], data[256];
    m_packet(I2C_CMD_GET_DP, &q, sizeof(q));
    m_read(hdr, 2);
    CHECK_EQ(hdr[0], exp_n * sizeof(I2C_DP_Transfer_T));
    CHECK_EQ(hdr[1], I2C_SLAVEFLAG_HASDATA);
    size_t n = m_read(data, hdr[0]);
    CHECK_EQ(n, hdr[0]);
    for ( int i = 0; i < exp_n; i++ ) {
        I2C_DP_Transfer_T t;
        memcpy(&t, data + i * sizeof(t), sizeof(t));
        char name[ID_MAXNAMELEN];
        snprintf(name, sizeof(name), "DP%d", first + i);
        CHECK_EQ(t.ordinal_num, first + i);
        CHECK_EQ(t.DP_Id, 100 + first + i);
        CHECK(strcmp(t.DP_name, name) == 0);
    }
}

TEST(FED_05, "GET_DP: count limited, first out of range, no DP list (X4)")
{
    CHECK_EQ(DP_PER_XML_XFER, 5);
    fed05_query(0, 1, 0);                 /* no DP list yet */
    mock_dp_setup(8);
    fed05_query(0, 1, 1);
    fed05_query(0, 5, 5);
    fed05_query(0, 6, 5);
    fed05_query(2, 0xffff, 5);
    fed05_query(6, 5, 2);
    fed05_query(0xfffe, 5, 0);
    /* DPINFO */
    uint8_t hdr[2];
    I2C_DPinfo_Answer_T a;
    m_packet(I2C_CMD_QRY_DPINFO, NULL, 0);
    m_read(hdr, 2);
    CHECK_EQ(hdr[0], sizeof(a));
    m_read((uint8_t *)&a, sizeof(a));
    CHECK_EQ(a.num_dp_total, 8);
    CHECK_EQ(a.num_dp_per_transfer, 5);
    mock_dp_setup(0);
    m_packet(I2C_CMD_QRY_DPINFO, NULL, 0);
    m_read(hdr, 2);
    m_read((uint8_t *)&a, sizeof(a));
    CHECK_EQ(a.num_dp_total, 0);
}

TEST(FED_06, "master reads only 2 of 50 bytes, then status (X5, C3)")
{
    uint8_t len, flags, buf[256];
    output_printf("%049d\n", 7);
    m_status(&len, &flags);
    CHECK_EQ(len, 50);
    CHECK_EQ(flags, I2C_SLAVEFLAG_HASDATA);
    CHECK_EQ(m_read(buf, 2), 2);
    CHECK_EQ(buf[0], '0');
    m_status(&len, &flags);
    CHECK_EQ(len, 50);
    CHECK_EQ(m_read(buf, 50), 50);
    CHECK(memcmp(buf, "000000000000000000000000000000000000000000000000" "7\n", 50) == 0);
    m_status(&len, &flags);
    CHECK_EQ(len, 0);
    CHECK_EQ(flags, 0);
    /* header and data in one read */
    output_puts("abc");
    m_packet(I2C_CMD_QRY_STATUS, NULL, 0);
    CHECK_EQ(m_read(buf, 8), 8);
    CHECK(memcmp(buf, "\x03\x02" "abc\xff\xff\xff", 8) == 0);
    m_status(&len, &flags);
    CHECK_EQ(len, 0);
}

TEST(FED_07, "PARSER_RESET while lexer is within a value (X7)")
{
    m_packet(I2C_CMD_RAW_DATA, "<screen name=\"Ab", 16);
    core0_run();
    m_packet(I2C_CMD_PARSER_RESET, NULL, 0);
    CHECK(xml_reset_req);
    CHECK_EQ(mock_irq_disabled, 0);
    core0_run();
    CHECK(!xml_reset_req);
    m_packet(I2C_CMD_RAW_DATA, "<screen name=\"X\"/>", 18);
    m_drain();
    CHECK_RESULT("NEW screen\nNEW screen\nSET screen name=X\nSEND screen\n--\nOUT <version>\n");
}

TEST(FED_08, "RAW data between PARSER_RESET and task run is dropped")
{
    uint8_t len, flags;
    m_packet(I2C_CMD_PARSER_RESET, NULL, 0);
    m_packet(I2C_CMD_RAW_DATA, "<screen name=\"X\"/>", 18);
    CHECK_EQ(CBUF_GET_USED(in), 0);
    m_status(&len, &flags);
    CHECK_EQ(flags & I2C_SLAVEFLAG_BUSY, I2C_SLAVEFLAG_BUSY);
    core0_run();
    m_status(&len, &flags);
    CHECK_EQ(flags & I2C_SLAVEFLAG_BUSY, 0);
    CHECK_EQ(mock_send_count, 0);
}

//COP***** 039 *****
TEST(FED_08a, "PARSER_RESET is executed while the next packet is received")
{
    static const uint8_t qry[2] = { 0, I2C_CMD_QRY_VERSION };
    static const char    xml[]  = "<screen name=\"X\"/>";
    uint8_t  hdr[2], ver[2], raw[2] = { sizeof(xml)-1, I2C_CMD_RAW_DATA };
    uint16_t errors = i2c_feeder_errors();

    /* reset task runs after 0, 1 or all bytes of a query */
    for ( int split = 0; split <= 2; split++ ) {
        m_packet(I2C_CMD_PARSER_RESET, NULL, 0);
        for ( int i = 0; i < 2; i++ ) {
            if ( i == split ) core0_run();
            mock_rx_push(qry[i]);
            i2c_slave_handler(i2c1, I2C_SLAVE_RECEIVE);
        }
        i2c_slave_handler(i2c1, I2C_SLAVE_FINISH);
        if ( split == 2 ) core0_run();
        m_read(hdr, 2);
        CHECK_EQ(hdr[0], 2);
        CHECK_EQ(hdr[1], I2C_SLAVEFLAG_HASDATA);
        m_read(ver, 2);
        CHECK_EQ(ver[0] | ver[1] << 8, XML_PARSER_VERSION_BIN);
        core0_run();
        CHECK(!xml_reset_req);
        m_drain();
    }

    /* an answer, that was not read before the reset, is dropped */
    m_write(qry, 2);
    m_packet(I2C_CMD_PARSER_RESET, NULL, 0);
    core0_run();
    m_status(&hdr[0], &hdr[1]);
    CHECK(hdr[0] != 2);
    m_drain();

    /* ... and within XML text */
    m_packet(I2C_CMD_PARSER_RESET, NULL, 0);
    for ( int i = 0; i < 2; i++ ) { mock_rx_push(raw[i]); i2c_slave_handler(i2c1, I2C_SLAVE_RECEIVE); }
    core0_run();
    for ( unsigned i = 0; i < sizeof(xml)-1; i++ ) { mock_rx_push(xml[i]); i2c_slave_handler(i2c1, I2C_SLAVE_RECEIVE); }
    i2c_slave_handler(i2c1, I2C_SLAVE_FINISH);
    core0_run();
    CHECK_EQ(mock_send_count, 1);
    CHECK_EQ(i2c_feeder_errors(), errors);
}

TEST(FED_09, "input ring overrun (X16)")
{
    uint8_t d[64];
    memset(d, 'z', sizeof(d));
    for ( int i = 0; i < 5; i++ ) m_packet(I2C_CMD_RAW_DATA, d, 64);
    CHECK_EQ(CBUF_GET_USED(in), 255);
    m_packet(I2C_CMD_RAW_DATA, "<screen name=\"X\"/>", 18);
    core0_run();
    parse_doc("<screen name=\"Y\"/>");
    CHECK_RESULT("NEW screen\nSET screen name=Y\nSEND screen\n--\n"
                 "OUT Parser input overrun, 1 chars lost\nOUT Parser input overrun, 64 chars lost\nOUT Parser input overrun, 18 chars lost\n");
}

TEST(FED_10, "text pending, then QRY_VERSION: lost text is reported (C2)")
{
    uint8_t hdr[2], buf[256];
    output_puts("err1\n");
    m_packet(I2C_CMD_QRY_VERSION, NULL, 0);
    m_read(hdr, 2);
    CHECK_EQ(hdr[0], 2);
    CHECK_EQ(hdr[1], I2C_SLAVEFLAG_HASDATA);
    m_read(buf, 2);
    CHECK_EQ(buf[0] | buf[1] << 8, XML_PARSER_VERSION_BIN);
    /* text while binary answer is pending is lost, too */
    m_packet(I2C_CMD_QRY_VERSION, NULL, 0);
    output_puts("ab");
    m_read(hdr, 2);
    m_read(buf, 2);
    CHECK_EQ(buf[0] | buf[1] << 8, XML_PARSER_VERSION_BIN);
    output_puts("next\n");
    m_drain();
    CHECK_RESULT("--\nOUT (+7 lost) next\n");
}

TEST(FED_11, "text added by task while master reads")
{
    uint8_t len, flags, buf[256];
    output_puts("AAAA\n");
    m_status(&len, &flags);
    CHECK_EQ(len, 5);
    output_puts("BBBB\n");
    CHECK_EQ(m_read(buf, 5), 5);
    CHECK(memcmp(buf, "AAAA\n", 5) == 0);
    m_status(&len, &flags);
    CHECK_EQ(len, 5);
    CHECK_EQ(m_read(buf, 5), 5);
    CHECK(memcmp(buf, "BBBB\n", 5) == 0);
    CHECK_EQ(mock_irq_disabled, 0);
}

TEST(FED_12, "output buffer full: lost chars are reported")
{
    for ( int i = 0; i < 10; i++ ) output_printf("line %02d 0123456789\n", i);
    m_drain();
    /* 6 lines and 14 chars fit, the lost chars are reported with the next text */
    output_puts("x\n");
    m_drain();
    CHECK_RESULT("--\nOUT line 00 0123456789\nOUT line 01 0123456789\nOUT line 02 0123456789\nOUT line 03 0123456789\n"
                 "OUT line 04 0123456789\nOUT line 05 0123456789\nOUT line 06 012345(+62 lost) x\n");
}


TEST(FED_13, "SDK signals FINISH before the last received bytes (target test 1)")
{
    uint8_t d[34];
    d[0] = 32; d[1] = I2C_CMD_RAW_DATA;
    for ( int i = 0; i < 32; i++ ) d[2+i] = (uint8_t)( 'A' + i );
    uint16_t err = i2c_feeder_errors();
    /* last byte still in RX FIFO when STOP is handled */
    for ( int i = 0; i < 33; i++ ) { mock_rx_push(d[i]); i2c_slave_handler(i2c1, I2C_SLAVE_RECEIVE); }
    mock_rx_push(d[33]);
    i2c_slave_handler(i2c1, I2C_SLAVE_FINISH);
    i2c_slave_handler(i2c1, I2C_SLAVE_RECEIVE);
    CHECK_EQ(CBUF_GET_USED(in), 32);
    /* whole packet in RX FIFO, interrupt was delayed */
    for ( int i = 0; i < 34; i++ ) mock_rx_push(d[i]);
    i2c_slave_handler(i2c1, I2C_SLAVE_FINISH);
    CHECK_EQ(CBUF_GET_USED(in), 64);
    CHECK_EQ(i2c_feeder_errors(), err);
    CHECK_EQ(mock_rx_count(), 0);
    /* status query in the same way */
    uint8_t q[2] = { 0, I2C_CMD_QRY_STATUS }, hdr[2];
    mock_rx_push(q[0]); i2c_slave_handler(i2c1, I2C_SLAVE_RECEIVE);
    mock_rx_push(q[1]);
    i2c_slave_handler(i2c1, I2C_SLAVE_FINISH);
    CHECK_EQ(m_read(hdr, 2), 2);
    CHECK_EQ(hdr[1] & I2C_SLAVEFLAG_BUSY, I2C_SLAVEFLAG_BUSY);
    CHECK_EQ(i2c_feeder_errors(), err);
}

TEST(FED_14, "data read without clock stretching within the data (target test 2)")
{
    uint8_t len, flags, buf[256], exp[128];
    for ( int i = 0; i < 120; i++ ) exp[i] = (uint8_t)( '0' + i % 64 );
    exp[119] = '\n';
    output_putsl((const char *)exp, 120);
    m_status(&len, &flags);
    CHECK_EQ(len, 120);
    CHECK_EQ(m_requests, 1);
    CHECK_EQ(m_read(buf, 120), 120);
    CHECK_EQ(m_requests, 1);
    CHECK(memcmp(buf, exp, 120) == 0);
    m_status(&len, &flags);
    CHECK_EQ(len, 0);
}

TEST(FED_15, "master stops data read after 20 of 120 bytes")
{
    uint8_t len, flags, buf[256], exp[128];
    for ( int i = 0; i < 120; i++ ) exp[i] = (uint8_t)( 'a' + i % 26 );
    output_putsl((const char *)exp, 120);
    m_status(&len, &flags);
    CHECK_EQ(m_read(buf, 20), 20);
    CHECK(memcmp(buf, exp, 20) == 0);
    /* nothing lost: next read starts again */
    m_status(&len, &flags);
    CHECK_EQ(len, 120);
    CHECK_EQ(m_read(buf, 120), 120);
    CHECK(memcmp(buf, exp, 120) == 0);
}

TEST(FED_16, "master stalls during data read: interrupt returns after timeout")
{
    uint8_t len, flags, buf[256];
    char txt[100];
    memset(txt, 'x', sizeof(txt));
    output_putsl(txt, 100);
    m_status(&len, &flags);
    /* RD_REQ for the data, but the master does not clock */
    mock_txfifo_flush();
    mock_i2c1_hw.raw_intr_stat = 0;
    mock_master_remaining = 0;
    i2c_slave_handler(i2c1, I2C_SLAVE_REQUEST);
    CHECK_EQ(mock_txfifo_count, 16);
    i2c_slave_handler(i2c1, I2C_SLAVE_FINISH);
    /* the text is still complete */
    m_status(&len, &flags);
    CHECK_EQ(len, 100);
    CHECK_EQ(m_read(buf, 100), 100);
    CHECK(memcmp(buf, txt, 100) == 0);
}

/*============================================================================ DPS */

static void m_setdp ( uint16_t id, uint8_t type, const void *data, uint8_t len )
{
    uint8_t d[64] = { (uint8_t)id, (uint8_t)( id >> 8 ), type, len };
    memcpy(d + 4, data, len);
    m_packet(I2C_CMD_SET_DP, d, 4u + len);
}

static void m_setdp_int ( uint16_t id, int32_t val ) { m_setdp(id, GUI_INT32, &val, 4); }

TEST(DPS_01, "SET_DP: int and text, BUSY until Core1 has acknowledged")
{
    uint8_t len, flags;
    mock_dp_setup(3);
    mock_dp_settype(1, GUI_STRING);
    m_setdp_int(100, -136);
    CHECK(mock_notify_mask & ( 1u << TASK_XML ));
    CHECK_EQ(mock_gui_len, 0);                      /* nothing sent in interrupt */
    m_status(&len, &flags);
    CHECK_EQ(flags, I2C_SLAVEFLAG_BUSY);
    task_handle_xml(0);
    m_status(&len, &flags);
    CHECK_EQ(flags, I2C_SLAVEFLAG_BUSY);            /* IPC in progress */
    mock_ipc_busy = false;
    m_status(&len, &flags);
    CHECK_EQ(flags, 0);
    m_setdp(101, GUI_STRING, "1.36 A", 6);          /* example of pico_i2c.h */
    core0_run();
    m_setdp(101, GUI_STRING, "123456789012345", 15);
    core0_run();
    m_setdp(101, GUI_STRING, "", 0);
    m_drain();
    CHECK_RESULT("DP 100 I32 -136\nDP 101 STR 1.36 A\nDP 101 STR 123456789012345\nDP 101 STR \n--\n");
}

TEST(DPS_02, "SET_DP while IPC is busy: value is kept and sent afterwards")
{
    mock_dp_setup(1);
    mock_ipc_busy = true;
    m_setdp_int(100, 5);
    task_handle_xml(0);
    task_handle_xml(0);
    CHECK_EQ(mock_gui_len, 0);
    m_drain();
    CHECK_RESULT("DP 100 I32 5\n--\n");
}

TEST(DPS_03, "second SET_DP while first is pending: dropped and counted")
{
    uint16_t err = i2c_feeder_errors();
    mock_dp_setup(2);
    m_setdp_int(100, 1);
    m_setdp_int(101, 2);
    CHECK_EQ(i2c_feeder_errors(), err + 1);
    m_drain();
    CHECK_RESULT("DP 100 I32 1\n--\n");
}

TEST(DPS_04, "SET_DP: unknown ID, no list, wrong type, send failed")
{
    mock_dp_setup(0);
    m_setdp_int(100, 1);
    m_drain();
    mock_dp_setup(3);
    mock_dp_settype(1, GUI_STRING);
    mock_dp_settype(2, GUI_FONT);
    m_setdp_int(99, 1);
    m_drain();
    m_setdp_int(356, 1);                            /* 356 & 0xff = 100 */
    m_drain();
    m_setdp_int(101, 1);
    m_drain();
    m_setdp(100, GUI_STRING, "abcd", 4);
    m_drain();
    m_setdp(100, GUI_INT32, "ab", 2);
    m_drain();
    m_setdp_int(102, 1);
    m_drain();
    mock_dp_fail = true;
    m_setdp_int(100, 1);
    m_drain();
    uint8_t len, flags;
    m_status(&len, &flags);
    CHECK_EQ(flags, 0);                             /* not busy forever */
    CHECK_RESULT("--\nOUT DP 100: unknown ID\nOUT DP 99: unknown ID\nOUT DP 356: unknown ID\n"
                 "OUT DP 101: wrong type\nOUT DP 100: wrong type\nOUT DP 100: wrong type\n"
                 "OUT DP 102: wrong type\nOUT DP 100: send failed\n");
}

TEST(DPS_05, "SET_DP: bad packet lengths are dropped and counted")
{
    uint16_t err = i2c_feeder_errors();
    uint8_t d[64] = { 100, 0, GUI_STRING, 16 };
    mock_dp_setup(1);
    m_packet(I2C_CMD_SET_DP, d, 0);
    m_packet(I2C_CMD_SET_DP, d, 3);
    m_packet(I2C_CMD_SET_DP, d, 20);                /* text of 16 chars */
    m_packet(I2C_CMD_SET_DP, d, 64);
    m_packet(I2C_CMD_SET_DP, d, 10);                /* len does not match */
    CHECK_EQ(i2c_feeder_errors(), err + 5);
    m_drain();
    CHECK_RESULT("--\n");
}

TEST(DPS_06, "PARSER_RESET drops a pending value and new ones until executed")
{
    mock_dp_setup(1);
    m_setdp_int(100, 1);
    m_packet(I2C_CMD_PARSER_RESET, NULL, 0);
    m_drain();
    m_packet(I2C_CMD_PARSER_RESET, NULL, 0);
    m_setdp_int(100, 2);
    m_drain();
    m_setdp_int(100, 3);
    m_drain();
    CHECK_RESULT("DP 100 I32 3\n--\nOUT <version>\nOUT <version>\n");
}

TEST(DPS_07, "SET_DP between XML data: elements first, one IPC message at a time")
{
    mock_dp_setup(1);
    m_packet(I2C_CMD_RAW_DATA, "<screen name=\"X\"/>", 18);
    m_setdp_int(100, 7);
    task_handle_xml(0);
    CHECK_EQ(mock_send_count, 1);
    m_drain();
    CHECK_RESULT("NEW screen\nSET screen name=X\nSEND screen\nDP 100 I32 7\n--\n");
}

//COP***** 033 *****
TEST(DPS_08, "SET_DP: color datapoint takes int32 0xRRGGBB unchanged, no text")
{
    mock_dp_setup(1);
    mock_dp_settype(0, GUI_RGB888);
    m_setdp_int(100, 0xFF8001);
    core0_run();
    m_setdp_int(100, 0);
    m_drain();
    m_setdp(100, GUI_STRING, "red", 3);
    m_drain();
    CHECK_RESULT("DP 100 I32 16744449\nDP 100 I32 0\n--\nOUT DP 100: wrong type\n");
}

/*============================================================================ INT */

static char *read_file ( const char *path, size_t *len )
{
    FILE *f = fopen(path, "rb");
    if ( !f ) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc(n + 1);
    *len = fread(buf, 1, n, f);
    buf[*len] = '\0';
    fclose(f);
    return buf;
}

static const char *examples[] = {
    "dptest", "gui", "imagetest", "imagetest2", "labeltest", "scaletest", "scaletest2",
    "screentest", "styleshort", "styletest", "styletest2", "test", NULL
};

/* run one example file with given packet size, return result */
static const char *run_example ( const char *name, size_t pktsize )
{
    char path[256];
    size_t len;
    snprintf(path, sizeof(path), "../../XML/XML-Examples/%s.xml", name);
    char *doc = read_file(path, &len);
    if ( !doc ) { printf("    cannot read %s\n", path); t_cur_fail++; return ""; }
    test_setup();
    send_doc(doc, len, pktsize);
    free(doc);
    return result();
}

static void check_example ( const char *name )
{
    char path[256];
    size_t len;
    snprintf(path, sizeof(path), "expected/%s.txt", name);
    char *exp = read_file(path, &len);
    const char *act = run_example(name, 32);
    /* write actual result for comparison */
    char opath[256];
    snprintf(opath, sizeof(opath), "out/%s.txt", name);
    FILE *f = fopen(opath, "wb");
    if ( f ) { fputs(act, f); fclose(f); }
    if ( !exp ) { printf("    FAIL no reference %s, actual result in %s\n", path, opath); t_cur_fail++; return; }
    /* references may have CRLF */
    char *w = exp;
    for ( char *r = exp; *r; r++ ) if ( *r != '\r' ) *w++ = *r;
    *w = '\0';
    if ( strcmp(exp, act) != 0 ) {
        printf("    FAIL %s: result differs from reference, see %s\n", name, opath);
        print_diff(exp, act);
        t_cur_fail++;
    }
    /* packet size must not matter */
    char ref[2*65536+8];
    strcpy(ref, act);
    static const size_t sizes[] = { 1, 7, 64 };
    for ( int i = 0; i < 3; i++ ) {
        if ( strcmp(run_example(name, sizes[i]), ref) != 0 ) {
            printf("    FAIL %s: different result with packet size %zu\n", name, sizes[i]);
            t_cur_fail++;
        }
    }
    free(exp);
}

#define EXAMPLE_TEST(id, name) TEST(id, "example " name ".xml") { check_example(name); }
EXAMPLE_TEST(INT_01, "dptest")
EXAMPLE_TEST(INT_02, "gui")
EXAMPLE_TEST(INT_03, "imagetest")
EXAMPLE_TEST(INT_04, "imagetest2")
EXAMPLE_TEST(INT_05, "labeltest")
EXAMPLE_TEST(INT_06, "scaletest")
EXAMPLE_TEST(INT_07, "scaletest2")
EXAMPLE_TEST(INT_08, "screentest")
EXAMPLE_TEST(INT_09, "styleshort")
EXAMPLE_TEST(INT_10, "styletest")
EXAMPLE_TEST(INT_11, "styletest2")
EXAMPLE_TEST(INT_12, "test")

TEST(INT_15, "all examples one after another, reset in between")
{
    static char single[2*65536+8], all[2*65536+8];
    char gui[65536], txt[65536];
    gui[0] = txt[0] = '\0';
    for ( int i = 0; examples[i]; i++ ) {
        run_example(examples[i], 32);
        strcat(gui, mock_gui_log);
        strcat(txt, out_txt);
    }
    snprintf(single, sizeof(single), "%s--\n%s", gui, txt);
    /* now without test_setup in between */
    test_setup();
    for ( int i = 0; examples[i]; i++ ) {
        char path[256];
        size_t len;
        snprintf(path, sizeof(path), "../../XML/XML-Examples/%s.xml", examples[i]);
        char *doc = read_file(path, &len);
        if ( !doc ) { t_cur_fail++; return; }
        send_doc(doc, len, 32);
        free(doc);
    }
    snprintf(all, sizeof(all), "%s", result());
    /* the very first version line was dropped by test_setup */
    char *p = strstr(single, "--\nOUT <version>\n");
    CHECK(p != NULL);
    CHECK(strcmp(single, all) == 0);
}

TEST(INT_16, "fuzzing: 10000 random documents")
{
    static const char alpha[] = "<<<>>>//==\"\"'  \t\r\n?!-abcdefghijklmnopqrstuvwxyzSTYLE0123456789"
                                "screen style label arc scale image datapoint datapointlist name x ";
    srand(4711);
    char doc[300];
    for ( int run = 0; run < 10000; run++ ) {
        int len = rand() % ( sizeof(doc) - 1 );
        for ( int i = 0; i < len; i++ ) {
            if ( rand() % 4 == 0 ) {
                static const char *frag[] = { "<screen ", "<style ", "<label ", "</screen>", "</style>", "/>", "name=\"", "\" ",
                                              "<datapointlist>", "<datapoint ", "<arc ", "x=\"1\"", "<!--", "-->", "<?", "?>" };
                const char *f = frag[rand() % 16];
                while ( *f && i < len ) doc[i++] = *f++;
                i--;
            } else {
                doc[i] = alpha[rand() % ( sizeof(alpha) - 1 )];
            }
        }
        doc[len] = '\0';
        mock_ipc_autobusy = ( run & 1 );
        CircBuff_PutStr(&in, (const uint8_t *)doc, len);
        core0_run();
        CHECK(XP_Depth() <= XP_MAXDEPTH);
        if ( run % 50 == 0 ) {
            m_drain();
            mock_reset();
        }
        if ( run % 500 == 0 ) xml_parser_init();
    }
}

/*============================================================================ main */

TEST_MAIN_BEGIN("XML host tests")
    task_init_xml();

    RUN(LEX_01); RUN(LEX_02); RUN(LEX_03); RUN(LEX_04); RUN(LEX_05);
    RUN(LEX_06); RUN(LEX_07); RUN(LEX_08); RUN(LEX_09); RUN(LEX_10);
    RUN(LEX_11); RUN(LEX_13); RUN(LEX_14); RUN(LEX_15); RUN(LEX_16);
    RUN(LEX_17); RUN(LEX_18); RUN(LEX_19); RUN(LEX_20);

    RUN(PAR_01); RUN(PAR_02); RUN(PAR_03); RUN(PAR_04); RUN(PAR_05);
    RUN(PAR_06); RUN(PAR_07); RUN(PAR_08); RUN(PAR_09); RUN(PAR_10);
    RUN(PAR_11); RUN(PAR_12); RUN(PAR_13); RUN(PAR_14); RUN(PAR_15);
    RUN(PAR_16); RUN(PAR_17); RUN(PAR_18); RUN(PAR_19); RUN(PAR_20);
    RUN(PAR_21);

    RUN(BP_01); RUN(BP_02); RUN(BP_03); RUN(BP_04);

    RUN(FED_01); RUN(FED_02); RUN(FED_03); RUN(FED_04); RUN(FED_05);
    RUN(FED_06); RUN(FED_07); RUN(FED_08); RUN(FED_08a); RUN(FED_09); RUN(FED_10);
    RUN(FED_11); RUN(FED_12); RUN(FED_13); RUN(FED_14);
    RUN(FED_15); RUN(FED_16);
    RUN(DPS_01); RUN(DPS_02); RUN(DPS_03); RUN(DPS_04);
    RUN(DPS_05); RUN(DPS_06); RUN(DPS_07);
    RUN(DPS_08);

    RUN(INT_01); RUN(INT_02); RUN(INT_03); RUN(INT_04); RUN(INT_05);
    RUN(INT_06); RUN(INT_07); RUN(INT_08); RUN(INT_09); RUN(INT_10);
    RUN(INT_11); RUN(INT_12); RUN(INT_15); RUN(INT_16);
TEST_MAIN_END()
