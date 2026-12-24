/**
  ******************************************************************************
  * @file    test/usb/test_usb.c
  * @brief   Host tests for the USB link of Core0 ( XML/link_usb.c ) and the
  *          switch between USB and I2C. Real parts: XML/ *.c, TinyUSB device
  *          stack, pico_frame.c. Simulated: controller, host, interrupts.
  ******************************************************************************
  */
#include "mocks.h"
#include "test.h"
#include "usb_host.h"
#include "tusb.h"
#include <stdlib.h>
#include "system/circbuf.h"
#include "parser_specs.h"
#include "xml_parser_main.h"
#include "xml_feeder.h"
#include "link_i2c.h"
#include "link_usb.h"
#include "task/minitask.h"
#include "../../fronius/src/common/pico_frame.h"

void xml_parser_init ( void );

/*============================================================================ helpers */

#define I2C_ACTIVE()    ( mock_i2c1_hw.enable == 1 )

static PicoFrameParser hostrx;          /* receiver of the "Raspi" */
static char   txt[65536];               /* text received by READ */
static size_t txt_len;
static size_t rx_done;                  /* bytes of usb_rx already parsed */

static void send_frame ( uint8_t cmd, const void *data, size_t len )
{
    uint8_t f[PICO_FRAME_SIZE];
    size_t  n = pico_frame_build(f, sizeof(f), cmd, data, len);
    CHECK(n > 0);
    usb_send(f, n);
}

/* next answer of the Pico, retval length of the data or -1 */
static int get_answer ( uint8_t *cmd, uint8_t *data )
{
    PicoFrame f;
    usb_pump();
    while ( !pico_frame_get(&hostrx, &f) ) {
        if ( rx_done >= usb_rx_len ) { rx_done = usb_rx_len = 0; return -1; }
        rx_done += pico_frame_put(&hostrx, usb_rx + rx_done, usb_rx_len - rx_done);
    }
    *cmd = f.cmd;
    memcpy(data, f.data, f.len);
    int len = f.len;
    pico_frame_drop(&hostrx);
    return len;
}

/* send a query and get its answer */
static int query ( uint8_t cmd, const void *data, size_t len, uint8_t *answer )
{
    uint8_t acmd = 0;
    send_frame(cmd, data, len);
    int n = get_answer(&acmd, answer);
    if ( n >= 0 ) CHECK_EQ(acmd, cmd | PICO_FRAME_ANSWER);
    return n;
}

/* one pass of the main loop of Core0, an IPC message is completed */
static void core0_step ( void )
{
    task_handle_xml(0);
    if ( mock_ipc_busy ) { mock_ipc_busy = false; TaskNotify(TASK_XML); }
    usb_pump();
}

static void core0_run ( void )
{
    for ( int guard = 0; guard < 200000; guard++ ) {
        core0_step();
        if ( !mock_ipc_busy && CBUF_EMPTY(in) && !xml_reset_req ) { core0_step(); return; }
    }
    printf("    core0_run: no progress\n"); t_cur_fail++;
}

static void read_text ( void )
{
    uint8_t a[256];
    int n = query(PICO_FRAME_CMD_READ, NULL, 0, a);
    CHECK(n >= 1);
    if ( n > 1 ) { memcpy(txt + txt_len, a + 1, n - 1); txt_len += n - 1; }
    txt[txt_len] = '\0';
}

/* I2C master */
static void m_packet ( uint8_t flags, const void *data, size_t len )
{
    uint8_t buf[300];
    buf[0] = (uint8_t)len; buf[1] = flags;
    if ( len ) memcpy(buf + 2, data, len);
    for ( size_t i = 0; i < len + 2; i++ ) { mock_rx_push(buf[i]); i2c_slave_handler(i2c1, I2C_SLAVE_RECEIVE); }
    i2c_slave_handler(i2c1, I2C_SLAVE_FINISH);
}
static size_t m_read ( uint8_t *ret, size_t len )
{
    mock_tx_len = 0;
    mock_txfifo_flush();
    mock_i2c1_hw.raw_intr_stat = 0;
    mock_master_remaining = (uint32_t)len;
    while ( mock_master_remaining > 0 ) {
        if ( mock_txfifo_count == 0 ) i2c_slave_handler(i2c1, I2C_SLAVE_REQUEST);
        if ( mock_txfifo_count == 0 || mock_master_remaining == 0 ) break;
        mock_tx[mock_tx_len++] = mock_txfifo_pop();
        mock_master_remaining--;
    }
    mock_i2c1_hw.raw_intr_stat |= I2C_IC_RAW_INTR_STAT_STOP_DET_BITS;
    i2c_slave_handler(i2c1, I2C_SLAVE_FINISH);
    mock_i2c1_hw.raw_intr_stat = 0;
    memcpy(ret, mock_tx, mock_tx_len);
    return mock_tx_len;
}
static bool i2c_version_ok ( void )
{
    uint8_t a[4];
    m_packet(I2C_CMD_QRY_VERSION, NULL, 0);
    return m_read(a, 4) == 4 && a[0] == 2 && a[1] == I2C_SLAVEFLAG_HASDATA
        && ( a[2] | a[3] << 8 ) == XML_PARSER_VERSION_BIN;
}
static bool usb_version_ok ( void )
{
    uint8_t a[256];
    return query(I2C_CMD_QRY_VERSION, NULL, 0, a) == 2 && ( a[0] | a[1] << 8 ) == XML_PARSER_VERSION_BIN;
}

static void open_port ( void )  { pico_frame_init(&hostrx); rx_done = usb_rx_len = 0; usb_set_dtr(true); }
static void close_port ( void ) { usb_set_dtr(false); }

static void test_setup ( void )
{
    usb_reading = true;
    usb_worker_masked = false;
    usb_drop();
    mock_reset();
    mock_dp_setup(0);
    link_usb_stop();
    link_usb_start();
    usb_pump();
    CHECK(usb_enumerate());
    xml_parser_init();
    core0_run();
    mock_reset();
    feeder_link_reset();
    txt_len = 0; txt[0] = '\0';
    usb_boot_calls = usb_watchdog_calls = 0;
    CHECK(I2C_ACTIVE());
}

/*============================================================================ tests */

TEST(USB_01, "descriptors: VID, PID, serial number, CDC and reset interface")
{
    uint8_t d[512];
    CHECK_EQ(usb_ctrl(0x80, TUSB_REQ_GET_DESCRIPTOR, TUSB_DESC_DEVICE << 8, 0, d, 18), 18);
    CHECK_EQ(d[8]  | d[9]  << 8, 0x2E8A);
    CHECK_EQ(d[10] | d[11] << 8, 0x000A);
    uint8_t iserial = d[16];

    CHECK_EQ(usb_ctrl(0x80, TUSB_REQ_GET_DESCRIPTOR, TUSB_DESC_CONFIGURATION << 8, 0, d, 9), 9);
    int total = d[2] | d[3] << 8;
    CHECK_EQ(d[4], 3);
    CHECK_EQ(usb_ctrl(0x80, TUSB_REQ_GET_DESCRIPTOR, TUSB_DESC_CONFIGURATION << 8, 0, d, total), total);
    int itf = 0, pos = 0;
    for ( ; pos < total && d[pos]; pos += d[pos] ) {
        if ( d[pos + 1] != TUSB_DESC_INTERFACE ) continue;
        if ( d[pos + 2] == 2 ) CHECK(d[pos + 5] == 0xff && d[pos + 6] == 0 && d[pos + 7] == 1 && d[pos + 4] == 0);
        itf++;
    }
    CHECK_EQ(itf, 3);
    CHECK_EQ(pos, total);

    char s[40] = "";
    int n = usb_ctrl(0x80, TUSB_REQ_GET_DESCRIPTOR, TUSB_DESC_STRING << 8 | iserial, 0x409, d, d[0] = 34);
    for ( int i = 2; i < n; i += 2 ) s[i / 2 - 1] = (char)d[i];
    CHECK(strcmp(s, "E6614103E7AB1234") == 0);

    /* Microsoft OS 2.0 descriptors for driverless access from Windows */
    CHECK_EQ(usb_ctrl(0x80, TUSB_REQ_GET_DESCRIPTOR, TUSB_DESC_BOS << 8, 0, d, 33), 33);
    CHECK_EQ(usb_ctrl(0xC0, 1, 0, 7, d, 166), 166);
    CHECK_EQ(usb_ctrl(0xC0, 1, 0, 8, d, 166), -1);
}

TEST(USB_02, "opening the port, AT commands and bad frames keep I2C active")
{
    uint8_t f[PICO_FRAME_SIZE];
    open_port();
    CHECK(I2C_ACTIVE());
    usb_send("AT\r\nAT+CGMI\r\n", 13);
    size_t n = pico_frame_build(f, sizeof(f), I2C_CMD_QRY_VERSION, NULL, 0);
    f[n - 1] ^= 1;
    usb_send(f, n);                                             /* wrong CRC */
    send_frame(0x99, "x", 1);                                   /* unknown command */
    send_frame(I2C_CMD_QRY_VERSION | PICO_FRAME_ANSWER, "ab", 2); /* echo of an answer */
    usb_wait_ms(300);
    CHECK(I2C_ACTIVE());
    CHECK_EQ(usb_rx_len, 0);
    CHECK(i2c_version_ok());
    /* first valid frame */
    CHECK(usb_version_ok());
    CHECK(!I2C_ACTIVE());
}

TEST(USB_03, "a valid frame without DTR does not switch")
{
    send_frame(I2C_CMD_QRY_VERSION, NULL, 0);
    CHECK(I2C_ACTIVE());
    open_port();
    CHECK(usb_version_ok());
}

TEST(USB_04, "all queries, pending text is kept")
{
    uint8_t a[256];
    I2C_DPinfo_Answer_T info;
    I2C_DP_Transfer_T   dp;
    I2C_DP_Query_T      q = { 1, 10 };
    mock_dp_setup(8);
    open_port();
    CHECK(usb_version_ok());
    output_puts("hello");
    CHECK_EQ(query(I2C_CMD_QRY_STATUS, NULL, 0, a), 2);
    CHECK_EQ(a[0], I2C_SLAVEFLAG_HASDATA);
    CHECK_EQ(a[1], 5);
    CHECK_EQ(query(I2C_CMD_QRY_DPINFO, NULL, 0, a), sizeof(info));
    memcpy(&info, a, sizeof(info));
    CHECK_EQ(info.num_dp_total, 8);
    CHECK_EQ(info.num_dp_per_transfer, DP_PER_XML_XFER);
    CHECK_EQ(query(I2C_CMD_GET_DP, &q, sizeof(q), a), DP_PER_XML_XFER * sizeof(dp));
    memcpy(&dp, a + sizeof(dp), sizeof(dp));
    CHECK(dp.ordinal_num == 2 && dp.DP_Id == 102 && strcmp(dp.DP_name, "DP2") == 0 && dp.DP_datatype == GUI_INT16);
    CHECK_EQ(query(I2C_CMD_GET_DP, &q, 1, a), 0);
    CHECK_EQ(query(PICO_FRAME_CMD_READ, NULL, 0, a), 6);
    CHECK_EQ(a[0], I2C_SLAVEFLAG_HASDATA);
    CHECK(memcmp(a + 1, "hello", 5) == 0);
    CHECK_EQ(query(PICO_FRAME_CMD_READ, NULL, 0, a), 1);
    CHECK_EQ(a[0], 0);
    /* maximum length and lost chars */
    for ( int i = 0; i < 140; i++ ) output_putch((char)( 'a' + i % 26 ));
    CHECK_EQ(query(PICO_FRAME_CMD_READ, NULL, 0, a), 1 + SLAVE_TXSIZE);
    CHECK_EQ(a[SLAVE_TXSIZE], 'a' + 127 % 26);
    output_puts("x");
    read_text();
    CHECK(strcmp(txt, "(+12 lost) x") == 0);
}

static const char *examples[] = { "dptest", "gui", "imagetest", "imagetest2", "labeltest", "scaletest", "scaletest2",
                                  "screentest", "styleshort", "styletest", "styletest2", "test", NULL };

static char *read_example ( const char *name, size_t *len )
{
    char path[256];
    snprintf(path, sizeof(path), "../../XML/XML-Examples/%s.xml", name);
    FILE *f = fopen(path, "rb");
    if ( !f ) { printf("    FAIL cannot open %s\n", path); t_cur_fail++; return NULL; }
    char *buf = malloc(100000);
    *len = fread(buf, 1, 100000, f);
    fclose(f);
    return buf;
}

/* reference: input directly to the parser. Result in ref_gui and ref_txt */
static char ref_gui[65536], ref_txt[65536];
static void reference ( const char *doc, size_t len )
{
    uint8_t a[PICO_FRAME_MAX_DATA];
    size_t  n = 0;
    mock_reset();
    xml_parser_init();
    for ( size_t i = 0; i < len; i++ ) {
        CircBuff_PutStr(&in, (const uint8_t *)doc + i, 1);
        core0_run();
        int k = feeder_exec(PICO_FRAME_CMD_READ, NULL, 0, a);
        memcpy(ref_txt + n, a + 1, k - 1);
        n += k - 1;
    }
    ref_txt[n] = '\0';
    memcpy(ref_gui, mock_gui_log, mock_gui_len + 1);
    mock_reset();
}

TEST(USB_05, "examples: same result as without USB, text read in between")
{
    uint8_t a[256];
    for ( int e = 0; examples[e]; e++ ) {
        size_t len;
        char  *doc = read_example(examples[e], &len);
        if ( !doc ) return;
        reference(doc, len);
        txt_len = 0;
        open_port();
        send_frame(I2C_CMD_PARSER_RESET, NULL, 0);
        for ( size_t i = 0; i <= len; i += 20 ) {
            char pkt[20];
            size_t n = len - i < 20 ? len - i : 20;
            memcpy(pkt, doc + i, n);
            if ( n < 20 ) pkt[n++] = 0x04;
            send_frame(I2C_CMD_RAW_DATA, pkt, n);
            do {
                core0_step();
                CHECK_EQ(query(I2C_CMD_QRY_STATUS, NULL, 0, a), 2);
            } while ( a[0] & I2C_SLAVEFLAG_BUSY );
            read_text();
        }
        if ( strcmp(ref_gui, mock_gui_log) ) { printf("    FAIL %s: GUI calls differ\n", examples[e]); t_cur_fail++; }
        if ( strcmp(ref_txt, txt) )          { printf("    FAIL %s: text differs\n", examples[e]); t_cur_fail++; }
        close_port();
        free(doc);
    }
}

TEST(USB_06, "back pressure: complete file at once, frames of 1..129 bytes, slow Core1")
{
    static const size_t sizes[] = { 1, 63, 64, 65, 129 };
    size_t len;
    char  *doc = read_example("gui", &len);
    if ( !doc ) return;
    reference(doc, len);
    for ( int k = 0; k < 5; k++ ) {
        mock_reset();
        xml_parser_init();
        open_port();
        mock_ipc_busy = true;                   /* Core1 does not answer */
        for ( size_t i = 0; i < len; i += sizes[k] )
            send_frame(I2C_CMD_RAW_DATA, doc + i, len - i < sizes[k] ? len - i : sizes[k]);
        /* parser input, receiver, CDC FIFO and nothing more */
        size_t left = usb_unsent();
        CHECK(left > len - 256 - 256 - 200 && left > 0);
        for ( int i = 0; i < 5; i++ ) task_handle_xml(0);
        usb_wait_ms(1000);
        CHECK_EQ(usb_unsent(), left);
        CHECK_EQ(mock_gui_len, 0);
        mock_ipc_busy = false;
        core0_run();
        while ( usb_unsent() ) core0_run();
        core0_run();
        if ( strcmp(ref_gui, mock_gui_log) ) { printf("    FAIL size %zu: GUI calls differ\n", sizes[k]); t_cur_fail++; }
        CHECK(usb_version_ok());
        close_port();
    }
    free(doc);
}

TEST(USB_07, "queries are answered in order, status BUSY until everything before is done")
{
    uint8_t a[256];
    open_port();
    mock_ipc_busy = true;
    send_frame(I2C_CMD_RAW_DATA, "<screen name=\"A\"/>", 18);
    CHECK_EQ(query(I2C_CMD_QRY_STATUS, NULL, 0, a), 2);
    CHECK(a[0] & I2C_SLAVEFLAG_BUSY);
    core0_run();
    CHECK_EQ(query(I2C_CMD_QRY_STATUS, NULL, 0, a), 2);
    CHECK(!( a[0] & I2C_SLAVEFLAG_BUSY ));
}

TEST(USB_08, "reset: following data waits, version text is returned")
{
    uint8_t cmd, a[256];
    open_port();
    send_frame(I2C_CMD_RAW_DATA, "<screen name=\"OLD\" ", 19);
    send_frame(I2C_CMD_PARSER_RESET, NULL, 0);
    send_frame(I2C_CMD_RAW_DATA, "<screen name=\"A\"/>", 18);
    send_frame(PICO_FRAME_CMD_READ, NULL, 0);
    CHECK_EQ(get_answer(&cmd, a), -1);
    core0_run();
    int n = get_answer(&cmd, a);
    CHECK(n > 12 && memcmp(a + 1, "XML-Parser V", 12) == 0);
    CHECK(strcmp(mock_gui_log, "NEW screen\nSET screen name=A\nSEND screen\n") == 0);
}

TEST(USB_09, "several datapoints without polling, none is lost")
{
    mock_dp_setup(3);
    open_port();
    mock_ipc_busy = true;
    for ( int i = 0; i < 20; i++ ) {
        uint8_t d[8] = { (uint8_t)( 100 + i % 3 ), 0, GUI_INT32, 4, (uint8_t)i, 0, 0, 0 };
        send_frame(I2C_CMD_SET_DP, d, sizeof(d));
    }
    for ( int i = 0; i < 100; i++ ) core0_step();
    char exp[1000] = "";
    for ( int i = 0; i < 20; i++ ) sprintf(exp + strlen(exp), "DP %d I32 %d\n", 100 + i % 3, i);
    CHECK(strcmp(mock_gui_log, exp) == 0);
}

TEST(USB_10, "host does not read: answers wait, all of them arrive later")
{
    uint8_t cmd, a[256];
    open_port();
    usb_reading = false;
    for ( int i = 0; i < 200; i++ ) send_frame(I2C_CMD_QRY_VERSION, NULL, 0);
    send_frame(I2C_CMD_RAW_DATA, "<screen name=\"A\"/>", 18);
    usb_wait_ms(200);
    CHECK(usb_unsent() > 0);
    usb_reading = true;
    int n = 0;
    while ( get_answer(&cmd, a) == 2 ) n++;
    CHECK_EQ(n, 200);
    core0_run();
    CHECK(strstr(mock_gui_log, "SEND screen") != NULL);
}

TEST(USB_11, "DTR off: I2C again, packet state and output buffer are empty")
{
    uint8_t hdr[2], f[PICO_FRAME_SIZE];
    /* incomplete I2C packet, text pending */
    mock_rx_push(5); mock_rx_push(I2C_CMD_RAW_DATA); mock_rx_push('x');
    i2c_slave_handler(i2c1, I2C_SLAVE_RECEIVE);
    output_puts("old text");
    open_port();
    CHECK(usb_version_ok());
    CHECK(!I2C_ACTIVE());
    /* rest of the interrupted transaction is ignored */
    uint16_t err = i2c_feeder_errors();
    mock_rx_push('y');
    i2c_slave_handler(i2c1, I2C_SLAVE_RECEIVE);
    i2c_slave_handler(i2c1, I2C_SLAVE_FINISH);
    CHECK_EQ(i2c_feeder_errors(), err);
    CHECK_EQ(mock_rx_count(), 0);
    read_text();
    CHECK_EQ(txt_len, 0);

    output_puts("for usb");
    pico_frame_build(f, sizeof(f), I2C_CMD_RAW_DATA, "abc", 3);
    usb_send(f, 4);                             /* incomplete frame */
    close_port();
    CHECK(I2C_ACTIVE());
    m_packet(I2C_CMD_QRY_STATUS, NULL, 0);
    m_read(hdr, 2);
    CHECK(hdr[0] == 0 && hdr[1] == 0);
    CHECK(i2c_version_ok());
    /* and USB again */
    open_port();
    CHECK(I2C_ACTIVE());
    CHECK(usb_version_ok());
    CHECK(!I2C_ACTIVE());
}

TEST(USB_12, "suspend ( cable removed ) and bus reset: I2C again")
{
    open_port();
    CHECK(usb_version_ok());
    usb_suspend();
    CHECK(I2C_ACTIVE() && i2c_version_ok());
    usb_enumerate();
    CHECK(I2C_ACTIVE());
    open_port();
    CHECK(usb_version_ok() && !I2C_ACTIVE());
    usb_bus_reset();
    CHECK(I2C_ACTIVE() && i2c_version_ok());
    CHECK(usb_enumerate());
    open_port();
    CHECK(usb_version_ok() && !I2C_ACTIVE());
}

TEST(USB_13, "link is closed while a frame waits")
{
    open_port();
    mock_ipc_busy = true;
    for ( int i = 0; i < 10; i++ ) send_frame(I2C_CMD_RAW_DATA, "<!-- 0123456789012345678901234567890123456789 -->", 49);
    usb_drop();
    close_port();
    CHECK(I2C_ACTIVE() && i2c_version_ok());
    mock_ipc_busy = false;
    core0_run();
    m_packet(I2C_CMD_PARSER_RESET, NULL, 0);
    core0_run();
    m_packet(I2C_CMD_RAW_DATA, "<screen name=\"A\"/>", 18);
    core0_run();
    CHECK(strcmp(mock_gui_log, "NEW screen\nSET screen name=A\nSEND screen\n") == 0);
    open_port();
    CHECK(usb_version_ok());
}

TEST(USB_14, "incomplete frame ends after 100 ms, not earlier")
{
    uint8_t f[PICO_FRAME_SIZE], cmd, a[256];
    size_t  n = pico_frame_build(f, sizeof(f), I2C_CMD_QRY_VERSION, NULL, 0);
    open_port();
    /* pause within a frame */
    usb_send(f, 3);
    usb_wait_ms(60);
    usb_send(f + 3, n - 3);
    CHECK_EQ(get_answer(&cmd, a), 2);
    /* aborted long frame, a valid one follows and is swallowed at first */
    usb_send("\xA5\x64\x55" "abc", 6);
    send_frame(I2C_CMD_QRY_VERSION, NULL, 0);
    CHECK_EQ(get_answer(&cmd, a), -1);
    usb_wait_ms(200);
    CHECK_EQ(get_answer(&cmd, a), 2);
    CHECK_EQ(mock_gui_len, 0);
}

TEST(USB_15, "reset interface: BOOTSEL and reboot, but not by 1200 baud")
{
    usb_ctrl(0x21, 0x02, 0, 2, NULL, 0);
    CHECK_EQ(usb_watchdog_calls, 1);
    usb_ctrl(0x21, 0x01, 0, 2, NULL, 0);
    CHECK_EQ(usb_boot_calls, 1);
    usb_boot_calls = usb_watchdog_calls = 0;
    CHECK_EQ(usb_ctrl(0x21, 0x07, 0, 2, NULL, 0), -1);
    open_port();
    usb_set_baud(1200);
    close_port();
    usb_wait_ms(200);
    CHECK(usb_boot_calls == 0 && usb_watchdog_calls == 0);
}

TEST(USB_16, "stop and start ( restart of Core1 )")
{
    open_port();
    CHECK(usb_version_ok());
    link_usb_stop();
    CHECK(!usb_connected && I2C_ACTIVE() && i2c_version_ok());
    link_usb_kick();
    link_usb_stop();
    link_usb_start();
    link_usb_start();
    CHECK(usb_connected && I2C_ACTIVE());
    CHECK(usb_enumerate());
    open_port();
    CHECK(usb_version_ok() && !I2C_ACTIVE());
}

TEST(USB_17, "worker is delayed ( main loop has interrupts disabled )")
{
    uint8_t cmd, a[256];
    open_port();
    CHECK(usb_version_ok());
    usb_worker_masked = true;
    for ( int i = 0; i < 10; i++ ) send_frame(I2C_CMD_QRY_VERSION, NULL, 0);
    CHECK_EQ(get_answer(&cmd, a), -1);
    usb_worker_masked = false;
    int n = 0;
    while ( get_answer(&cmd, a) == 2 ) n++;
    CHECK_EQ(n, 10);
}

TEST(USB_18, "random: garbage, aborted frames, opening and closing")
{
    uint8_t f[PICO_FRAME_SIZE], a[256];
    srand(4711);
    for ( int run = 0; run < 3000; run++ ) {
        switch ( rand() % 8 ) {
          case 0:  close_port(); CHECK(I2C_ACTIVE()); CHECK(i2c_version_ok()); break;
          case 1:  open_port(); break;
          case 2:  { int n = rand() % 200; while ( n-- ) { uint8_t c = (uint8_t)rand(); usb_send(&c, 1); } break; }
          case 3:  { size_t n = pico_frame_build(f, sizeof(f), I2C_CMD_RAW_DATA, "<a b=\"c\"/>", 10);
                     usb_send(f, rand() % n); break; }
          case 4:  mock_ipc_busy = true; break;
          case 5:  core0_run(); break;
          case 6:  usb_wait_ms(rand() % 150); break;
          default: send_frame(I2C_CMD_RAW_DATA, "<screen name=\"A\"/>", 18); break;
        }
        mock_gui_len = 0;
        mock_dbg_len = 0;
    }
    /* works again after a pause */
    open_port();
    core0_run();
    usb_wait_ms(300);
    core0_run();
    uint8_t cmd;
    while ( get_answer(&cmd, a) >= 0 ) {}
    CHECK(usb_version_ok());
}

/*============================================================================ main */

TEST_MAIN_BEGIN("USB link host tests")
    task_init_xml();
    link_i2c_enable(true);
    link_usb_start();

    RUN(USB_01); RUN(USB_02); RUN(USB_03); RUN(USB_04); RUN(USB_05); RUN(USB_06);
    RUN(USB_07); RUN(USB_08); RUN(USB_09); RUN(USB_10); RUN(USB_11); RUN(USB_12);
    RUN(USB_13); RUN(USB_14); RUN(USB_15); RUN(USB_16); RUN(USB_17); RUN(USB_18);
TEST_MAIN_END()
