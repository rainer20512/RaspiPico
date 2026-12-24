/**
  ******************************************************************************
  * @file    test/usb/usb_host.c
  * @brief   Host test: simulated USB controller ( dcd_xxx of TinyUSB ),
  *          interrupts, alarms and USB host
  ******************************************************************************
  */
#include "usb_host.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tusb.h"
#include "device/dcd.h"
#include "hardware/irq.h"
#include "hardware/timer.h"
#include "hardware/watchdog.h"
#include "pico/bootrom.h"
#include "pico/time.h"
#include "pico/unique_id.h"

bool    usb_connected;
int     usb_boot_calls, usb_watchdog_calls;
bool    usb_worker_masked;
bool    usb_reading = true;
uint8_t usb_rx[65536];
size_t  usb_rx_len;

/*---------------------------------------------------------------------------- SDK */
#define WORKER 31
static irq_handler_t worker_handler, usb_handler;
static bool worker_enabled, worker_pending, usb_enabled;

int  user_irq_claim_unused ( bool required ) { (void)required; return WORKER; }
void irq_set_exclusive_handler ( unsigned int num, irq_handler_t handler )
{
    if ( num != WORKER || worker_handler ) { fprintf(stderr, "irq_set_exclusive_handler\n"); abort(); }
    worker_handler = handler;
}
void irq_add_shared_handler ( unsigned int num, irq_handler_t handler, uint8_t order )
{
    (void)order;
    if ( num != USBCTRL_IRQ || usb_handler ) { fprintf(stderr, "irq_add_shared_handler\n"); abort(); }
    usb_handler = handler;
}
void irq_remove_handler ( unsigned int num, irq_handler_t handler )
{
    if ( num != USBCTRL_IRQ || usb_handler != handler ) { fprintf(stderr, "irq_remove_handler\n"); abort(); }
    usb_handler = NULL;
}
void irq_set_enabled ( unsigned int num, bool enabled ) { if ( num == WORKER ) worker_enabled = enabled; }
void irq_set_pending ( unsigned int num )
{
    if ( num != WORKER ) { fprintf(stderr, "irq_set_pending(%u)\n", num); abort(); }
    worker_pending = true;
}

void rom_reset_usb_boot_extra ( int gpio, uint32_t mask, bool low ) { (void)gpio; (void)mask; (void)low; usb_boot_calls++; }
void watchdog_reboot ( uint32_t pc, uint32_t sp, uint32_t ms ) { (void)pc; (void)sp; (void)ms; usb_watchdog_calls++; }
void pico_get_unique_board_id_string ( char *id, unsigned int len ) { snprintf(id, len, "E6614103E7AB1234"); }

static struct { alarm_callback_t cb; void *arg; uint32_t due; } alarms[4];
alarm_id_t add_alarm_in_ms ( uint32_t ms, alarm_callback_t cb, void *arg, bool past )
{
    (void)past;
    for ( int i = 0; i < 4; i++ ) if ( !alarms[i].cb ) {
        alarms[i].cb = cb; alarms[i].arg = arg; alarms[i].due = time_us_32() + ms * 1000;
        return i + 1;
    }
    fprintf(stderr, "too many alarms\n"); abort();
}

/*---------------------------------------------------------------------------- controller */
static struct { uint8_t *buf; uint16_t len; bool armed, open; } ep[3][2];
static bool stalled;

static void clear_eps ( void ) { memset(ep, 0, sizeof(ep)); }

bool dcd_init ( uint8_t rhport, const tusb_rhport_init_t *init ) { (void)rhport; (void)init; clear_eps(); usb_connected = true; return true; }
bool dcd_deinit ( uint8_t rhport ) { (void)rhport; clear_eps(); return true; }
void dcd_int_enable ( uint8_t rhport ) { (void)rhport; usb_enabled = true; }
void dcd_int_disable ( uint8_t rhport ) { (void)rhport; usb_enabled = false; }
void dcd_int_handler ( uint8_t rhport ) { (void)rhport; }
void dcd_connect ( uint8_t rhport ) { (void)rhport; usb_connected = true; }
void dcd_disconnect ( uint8_t rhport ) { (void)rhport; usb_connected = false; }
void dcd_remote_wakeup ( uint8_t rhport ) { (void)rhport; }
void dcd_sof_enable ( uint8_t rhport, bool en ) { (void)rhport; (void)en; }
void dcd_set_address ( uint8_t rhport, uint8_t addr ) { (void)addr; dcd_edpt_xfer(rhport, 0x80, NULL, 0); }
bool dcd_edpt_open ( uint8_t rhport, const tusb_desc_endpoint_t *d )
{
    (void)rhport;
    ep[d->bEndpointAddress & 0x7f][d->bEndpointAddress >> 7].open = true;
    return true;
}
void dcd_edpt_close ( uint8_t rhport, uint8_t a ) { (void)rhport; ep[a & 0x7f][a >> 7].open = false; }
void dcd_edpt_close_all ( uint8_t rhport ) { (void)rhport; memset(&ep[1], 0, 2 * sizeof(ep[0])); }
void dcd_edpt_stall ( uint8_t rhport, uint8_t a ) { (void)rhport; if ( ( a & 0x7f ) == 0 ) stalled = true; }
void dcd_edpt_clear_stall ( uint8_t rhport, uint8_t a ) { (void)rhport; (void)a; }
bool dcd_edpt_xfer ( uint8_t rhport, uint8_t a, uint8_t *buf, uint16_t len )
{
    (void)rhport;
    int n = a & 0x7f, in = a >> 7;
    if ( ep[n][in].armed ) { fprintf(stderr, "endpoint 0x%02x is busy\n", a); abort(); }
    ep[n][in].buf = buf; ep[n][in].len = len; ep[n][in].armed = true;
    return true;
}
uint32_t tusb_time_millis_api ( void ) { return time_us_32() / 1000; }

static void usb_irq_raise ( void ) { if ( usb_enabled && usb_handler ) usb_handler(); }

static void complete ( uint8_t a, uint32_t n )
{
    ep[a & 0x7f][a >> 7].armed = false;
    dcd_event_xfer_complete(0, a, n, XFER_RESULT_SUCCESS, true);
    usb_irq_raise();
}

static bool run_worker ( void )
{
    if ( !worker_pending || !worker_enabled || usb_worker_masked ) return false;
    worker_pending = false;
    worker_handler();
    return true;
}

/*---------------------------------------------------------------------------- host */
static uint8_t txq[200000];
static size_t  txq_rd, txq_wr;

void usb_pump ( void )
{
    for ( int guard = 0; guard < 1000000; guard++ ) {
        bool progress = run_worker();
        if ( txq_rd < txq_wr && ep[2][0].armed ) {
            size_t n = txq_wr - txq_rd;
            if ( n > ep[2][0].len ) n = ep[2][0].len;
            memcpy(ep[2][0].buf, txq + txq_rd, n);
            txq_rd += n;
            complete(0x02, (uint32_t)n);
            progress = true;
        }
        if ( usb_reading && ep[2][1].armed ) {
            size_t n = ep[2][1].len;
            if ( usb_rx_len + n > sizeof(usb_rx) ) usb_rx_len = 0;
            if ( n ) memcpy(usb_rx + usb_rx_len, ep[2][1].buf, n);
            usb_rx_len += n;
            complete(0x82, (uint32_t)n);
            progress = true;
        }
        if ( !progress ) return;
    }
    fprintf(stderr, "usb_pump: endless loop\n"); abort();
}

void usb_send ( const void *data, size_t len )
{
    if ( txq_rd == txq_wr ) txq_rd = txq_wr = 0;
    if ( txq_wr + len > sizeof(txq) ) { fprintf(stderr, "usb_send: queue full\n"); abort(); }
    memcpy(txq + txq_wr, data, len);
    txq_wr += len;
    usb_pump();
}
size_t usb_unsent ( void ) { return txq_wr - txq_rd; }
void   usb_drop ( void )   { txq_rd = txq_wr = 0; }

void usb_wait_ms ( uint32_t ms )
{
    uint32_t t0 = time_us_32();
    while ( time_us_32() - t0 < ms * 1000 ) {
        for ( int i = 0; i < 4; i++ ) {
            if ( !alarms[i].cb || (int32_t)( time_us_32() - alarms[i].due ) < 0 ) continue;
            alarm_callback_t cb = alarms[i].cb;
            alarms[i].cb = NULL;
            if ( cb(i + 1, alarms[i].arg) != 0 ) { fprintf(stderr, "alarm must not repeat\n"); abort(); }
            usb_pump();
        }
    }
}

void usb_bus_reset ( void )
{
    clear_eps();
    dcd_event_bus_reset(0, TUSB_SPEED_FULL, true);
    usb_irq_raise();
    usb_pump();
}

void usb_suspend ( void )
{
    dcd_event_bus_signal(0, DCD_EVENT_SUSPEND, true);
    usb_irq_raise();
    usb_pump();
}

int usb_ctrl ( uint8_t type, uint8_t req, uint16_t value, uint16_t index, void *data, uint16_t len )
{
    uint8_t setup[8] = { type, req, (uint8_t)value, (uint8_t)( value >> 8 ), (uint8_t)index, (uint8_t)( index >> 8 ),
                         (uint8_t)len, (uint8_t)( len >> 8 ) };
    uint16_t done = 0;
    stalled = false;
    ep[0][0].armed = ep[0][1].armed = false;
    dcd_event_setup_received(0, setup, true);
    usb_irq_raise();
    for ( int guard = 0; guard < 100; guard++ ) {
        usb_pump();
        if ( stalled ) return -1;
        bool in = ( type & 0x80 ) != 0;
        int  d  = ( in ? 1 : 0 );
        if ( ep[0][d].armed && done < len ) {
            uint16_t n = ep[0][d].len;
            if ( !in && n > len - done ) n = len - done;
            if ( n && in )  memcpy((uint8_t *)data + done, ep[0][d].buf, n);
            if ( n && !in ) memcpy(ep[0][d].buf, (uint8_t *)data + done, n);
            done += n;
            complete(in ? 0x80 : 0x00, n);
        } else if ( ep[0][!d].armed ) {         /* status stage */
            complete(in ? 0x00 : 0x80, 0);
            usb_pump();
            return done;
        } else {
            return -2;                          /* no answer */
        }
    }
    return -2;
}

bool usb_enumerate ( void )
{
    usb_bus_reset();
    return usb_ctrl(0x00, TUSB_REQ_SET_ADDRESS, 5, 0, NULL, 0) == 0
        && usb_ctrl(0x00, TUSB_REQ_SET_CONFIGURATION, 1, 0, NULL, 0) == 0;
}

void usb_set_dtr ( bool dtr ) { usb_ctrl(0x21, CDC_REQUEST_SET_CONTROL_LINE_STATE, dtr ? 3 : 0, 0, NULL, 0); }
void usb_set_baud ( uint32_t baud )
{
    uint8_t lc[7] = { (uint8_t)baud, (uint8_t)( baud >> 8 ), (uint8_t)( baud >> 16 ), (uint8_t)( baud >> 24 ), 0, 0, 8 };
    usb_ctrl(0x21, CDC_REQUEST_SET_LINE_CODING, 0, 0, lc, sizeof(lc));
}
