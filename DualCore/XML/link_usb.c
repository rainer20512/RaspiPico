/**
  ******************************************************************************
  * @file    link_usb.c
  * @brief   COP***** 037 *****
  *          USB serial link to the Raspi, alternative to I2C
  ******************************************************************************
  * @addtogroup XML
  * @{
  */
#include "config/config.h"

#if USE_USB_LINK > 0

#include "hardware/irq.h"
#include "hardware/sync.h"
#include "hardware/timer.h"
#include "hardware/watchdog.h"
#include "pico/bootrom.h"
#include "pico/time.h"
#include "pico/unique_id.h"
#include "pico/usb_reset_interface.h"
#include "tusb.h"
#include "device/usbd_pvt.h"
#include "parser_specs.h"
#include "xml_feeder.h"
#include "link_i2c.h"
#include "link_usb.h"
#include "../../fronius/src/common/pico_frame.h"

/*******************************************************************************
 * Descriptors, same as pico_stdio_usb: picotool and the udev rules of the Raspi
 * know VID, PID and the reset interface. The serial number is the unique ID of
 * the flash, as with BOOTSEL.
 ******************************************************************************/
#define USB_VID             0x2E8A      /* Raspberry Pi                       */
#define USB_PID             0x000A      /* Raspberry Pi Pico SDK CDC, RP2040  */

enum { ITF_CDC = 0, ITF_CDC_DATA, ITF_RESET, ITF_MAX };
enum { STR_LANG = 0, STR_MANUF, STR_PRODUCT, STR_SERIAL, STR_CDC, STR_RESET, STR_MAX };

#define EP_CDC_CMD          0x81
#define EP_CDC_OUT          0x02
#define EP_CDC_IN           0x82
#define EP_CDC_CMD_SIZE     8
#define EP_CDC_DATA_SIZE    64
#define POWER_MA            250

#define RESET_DESC_LEN      9
#define CONFIG_LEN          (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN + RESET_DESC_LEN)

static const tusb_desc_device_t desc_device = {
    .bLength            = sizeof(tusb_desc_device_t),
    .bDescriptorType    = TUSB_DESC_DEVICE,
    .bcdUSB             = 0x0210,       /* with MS OS 2.0 descriptor          */
    .bDeviceClass       = TUSB_CLASS_MISC,
    .bDeviceSubClass    = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol    = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor           = USB_VID,
    .idProduct          = USB_PID,
    .bcdDevice          = 0x0100,
    .iManufacturer      = STR_MANUF,
    .iProduct           = STR_PRODUCT,
    .iSerialNumber      = STR_SERIAL,
    .bNumConfigurations = 1,
};

static const uint8_t desc_config[CONFIG_LEN] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_MAX, 0, CONFIG_LEN, 0, POWER_MA),
    TUD_CDC_DESCRIPTOR(ITF_CDC, STR_CDC, EP_CDC_CMD, EP_CDC_CMD_SIZE, EP_CDC_OUT, EP_CDC_IN, EP_CDC_DATA_SIZE),
    RESET_DESC_LEN, TUSB_DESC_INTERFACE, ITF_RESET, 0, 0, TUSB_CLASS_VENDOR_SPECIFIC,
    RESET_INTERFACE_SUBCLASS, RESET_INTERFACE_PROTOCOL, STR_RESET,
};

/* filled in link_usb_start */
static char serial_str[PICO_UNIQUE_BOARD_ID_SIZE_BYTES * 2 + 1];

static const char * const desc_strings[STR_MAX] = {
    [STR_MANUF]   = "Raspberry Pi",
    [STR_PRODUCT] = "Pico",
    [STR_SERIAL]  = serial_str,
    [STR_CDC]     = "Board CDC",
    [STR_RESET]   = "Reset",
};

const uint8_t *tud_descriptor_device_cb(void)
{
    return (const uint8_t *)&desc_device;
}

const uint8_t *tud_descriptor_configuration_cb(uint8_t index)
{
    UNUSED(index);
    return desc_config;
}

const uint16_t *tud_descriptor_string_cb(uint8_t index, uint16_t langid)
{
    static uint16_t desc_str[20];
    uint32_t len;
    UNUSED(langid);

    if ( index == STR_LANG ) {
        desc_str[1] = 0x0409;           /* English */
        len = 1;
    } else {
        if ( index >= STR_MAX ) return NULL;
        const char *str = desc_strings[index];
        for ( len = 0; len < TU_ARRAY_SIZE(desc_str) - 1 && str[len]; len++ ) desc_str[1 + len] = str[len];
    }
    desc_str[0] = (uint16_t)( ( TUSB_DESC_STRING << 8 ) | ( 2 * len + 2 ) );
    return desc_str;
}

/*******************************************************************************
 * Reset interface of picotool ( picotool reboot, picotool load -f ), taken from
 * pico_stdio_usb/reset_interface.c of the SDK. The switch to BOOTSEL by 1200
 * baud is not included: ModemManager and terminals may set any baud rate.
 ******************************************************************************/
#define BOS_TOTAL_LEN        (TUD_BOS_DESC_LEN + TUD_BOS_MICROSOFT_OS_DESC_LEN)
#define MS_OS_20_DESC_LEN    166
#define RESET_FLASH_DELAY_MS 100

static const uint8_t desc_bos[] = {
    TUD_BOS_DESCRIPTOR(BOS_TOTAL_LEN, 1),
    TUD_BOS_MS_OS_20_DESCRIPTOR(MS_OS_20_DESC_LEN, 1)
};
TU_VERIFY_STATIC(sizeof(desc_bos) == BOS_TOTAL_LEN, "Incorrect size");

const uint8_t *tud_descriptor_bos_cb(void)
{
    return desc_bos;
}

/* Windows loads WinUSB for the reset interface */
static const uint8_t desc_ms_os_20[] = {
    // Set header: length, type, windows version, total length
    U16_TO_U8S_LE(0x000A), U16_TO_U8S_LE(MS_OS_20_SET_HEADER_DESCRIPTOR), U32_TO_U8S_LE(0x06030000), U16_TO_U8S_LE(MS_OS_20_DESC_LEN),
    // Function Subset header: length, type, first interface, reserved, subset length
    U16_TO_U8S_LE(0x0008), U16_TO_U8S_LE(MS_OS_20_SUBSET_HEADER_FUNCTION), ITF_RESET, 0, U16_TO_U8S_LE(0x009C),
    // MS OS 2.0 Compatible ID descriptor: length, type, compatible ID, sub compatible ID
    U16_TO_U8S_LE(0x0014), U16_TO_U8S_LE(MS_OS_20_FEATURE_COMPATBLE_ID), 'W', 'I', 'N', 'U', 'S', 'B', 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    // MS OS 2.0 Registry property descriptor: length, type
    U16_TO_U8S_LE(0x0080), U16_TO_U8S_LE(MS_OS_20_FEATURE_REG_PROPERTY),
    U16_TO_U8S_LE(0x0001), U16_TO_U8S_LE(0x0028), // wPropertyDataType, wPropertyNameLength and PropertyName "DeviceInterfaceGUID" in UTF-16
    'D', 0x00, 'e', 0x00, 'v', 0x00, 'i', 0x00, 'c', 0x00, 'e', 0x00, 'I', 0x00, 'n', 0x00, 't', 0x00, 'e', 0x00,
    'r', 0x00, 'f', 0x00, 'a', 0x00, 'c', 0x00, 'e', 0x00, 'G', 0x00, 'U', 0x00, 'I', 0x00, 'D', 0x00, 0x00, 0x00,
    U16_TO_U8S_LE(0x004E), // wPropertyDataLength
    // Vendor-defined Property Data: {bc7398c1-73cd-4cb7-98b8-913a8fca7bf6}
    '{', 0, 'b', 0, 'c', 0, '7', 0, '3', 0, '9', 0,
    '8', 0, 'c', 0, '1', 0, '-', 0, '7', 0, '3', 0,
    'c', 0, 'd', 0, '-', 0, '4', 0, 'c', 0, 'b', 0,
    '7', 0, '-', 0, '9', 0, '8', 0, 'b', 0, '8', 0,
    '-', 0, '9', 0, '1', 0, '3', 0, 'a', 0, '8', 0,
    'f', 0, 'c', 0, 'a', 0, '7', 0, 'b', 0, 'f', 0,
    '6', 0, '}', 0,   0, 0
};
TU_VERIFY_STATIC(sizeof(desc_ms_os_20) == MS_OS_20_DESC_LEN, "Incorrect size");

bool tud_vendor_control_xfer_cb(uint8_t rhport, uint8_t stage, const tusb_control_request_t *request)
{
    if ( stage != CONTROL_STAGE_SETUP ) return true;
    /* Get Microsoft OS 2.0 compatible descriptor */
    if ( request->bRequest == 1 && request->wIndex == 7 )
        return tud_control_xfer(rhport, request, (void *)(uintptr_t)desc_ms_os_20, sizeof(desc_ms_os_20));
    return false;
}

static uint8_t reset_itf;

static void resetd_init(void) {}

static void resetd_reset(uint8_t rhport)
{
    UNUSED(rhport);
    reset_itf = 0;
}

static uint16_t resetd_open(uint8_t rhport, const tusb_desc_interface_t *itf_desc, uint16_t max_len)
{
    UNUSED(rhport);
    TU_VERIFY(    TUSB_CLASS_VENDOR_SPECIFIC == itf_desc->bInterfaceClass
               && RESET_INTERFACE_SUBCLASS   == itf_desc->bInterfaceSubClass
               && RESET_INTERFACE_PROTOCOL   == itf_desc->bInterfaceProtocol, 0);
    TU_VERIFY(max_len >= sizeof(tusb_desc_interface_t), 0);
    reset_itf = itf_desc->bInterfaceNumber;
    return sizeof(tusb_desc_interface_t);
}

static bool resetd_control_xfer_cb(uint8_t rhport, uint8_t stage, const tusb_control_request_t *request)
{
    UNUSED(rhport);
    if ( stage != CONTROL_STAGE_SETUP ) return true;
    if ( request->wIndex != reset_itf ) return false;

    if ( request->bRequest == RESET_REQUEST_BOOTSEL ) {
        int gpio = ( request->wValue & 0x100 ? request->wValue >> 9 : -1 );
        rom_reset_usb_boot_extra(gpio, request->wValue & 0x7f, ( request->wValue & 0x200 ) != 0);
        /* does not return */
    }
    if ( request->bRequest == RESET_REQUEST_FLASH ) {
        watchdog_reboot(0, 0, RESET_FLASH_DELAY_MS);
        return true;
    }
    return false;
}

static bool resetd_xfer_cb(uint8_t rhport, uint8_t ep_addr, xfer_result_t result, uint32_t xferred_bytes)
{
    UNUSED(rhport); UNUSED(ep_addr); UNUSED(result); UNUSED(xferred_bytes);
    return true;
}

static const usbd_class_driver_t reset_driver = {
    .init            = resetd_init,
    .reset           = resetd_reset,
    .open            = resetd_open,
    .control_xfer_cb = resetd_control_xfer_cb,
    .xfer_cb         = resetd_xfer_cb,
};

const usbd_class_driver_t *usbd_app_driver_get_cb(uint8_t *driver_count)
{
    *driver_count = 1;
    return &reset_driver;
}

/*******************************************************************************
 * Link
 *
 * All TinyUSB calls and the frame handling run in one low priority interrupt,
 * the worker ( same pattern as pico_stdio_usb ). It is triggered by the USB
 * interrupt, by task_handle_xml ( link_usb_kick ) and by an alarm. Priorities:
 *   0x40 I2C, 0x80 USB, timer and all others, 0xc0 worker, main loop
 * So the worker may use the functions of xml_feeder.c like the I2C interrupt.
 *
 * Only one link is active. I2C is active, until the first valid frame arrives:
 * opening the port alone ( ModemManager ) does not switch. I2C is active again,
 * when the port is closed ( DTR off ) or USB is disconnected or suspended.
 *
 * A frame that cannot be accepted yet ( parser input full, reset or datapoint
 * pending, no space for the answer ) stays in the receiver and nothing is read
 * from the CDC FIFO meanwhile. When that FIFO is full, USB stops the Raspi.
 ******************************************************************************/
#define WORKER_PRIORITY     0xc0
#define FRAME_TIMEOUT_US    100000      /* an incomplete frame is discarded   */
#define ALARM_MS            50

/* flags and text of PICO_FRAME_CMD_READ fit into one frame, a frame with raw
 * data fits into the parser input buffer */
_Static_assert(PICO_FRAME_MAX_DATA >= SLAVE_TXSIZE + 1, "PICO_FRAME_MAX_DATA");
_Static_assert(PICO_FRAME_SIZE     <= CFG_TUD_CDC_TX_BUFSIZE, "CFG_TUD_CDC_TX_BUFSIZE");

static int              worker_num = -1;    /* user interrupt of the worker   */
static bool             started;            /* TinyUSB is running             */
static bool             active;             /* true: USB link, false: I2C     */
static volatile bool    waiting;            /* a frame waits for the parser   */
static volatile bool    alarm_pending;
static PicoFrameParser  rx;
static uint32_t         last_rx;            /* time of the last progress      */

/*******************************************************************************
* @brief switch between the links. Packet state and output buffer are reset,
*        input already passed to the parser is kept.
*******************************************************************************/
static void set_active(bool on)
{
    if ( active == on ) return;
    uint32_t irqstate = save_and_disable_interrupts();
    if ( on ) link_i2c_enable(false);
    feeder_link_reset();
    if ( !on ) link_i2c_enable(true);
    active = on;
    restore_interrupts(irqstate);
}

/*******************************************************************************
* @brief port closed or USB disconnected: back to I2C, drop what is left
*******************************************************************************/
static void link_closed(void)
{
    set_active(false);
    pico_frame_init(&rx);
    waiting = false;
    tud_cdc_read_flush();
    tud_cdc_write_clear();
}

/* TinyUSB callbacks, called by tud_task */
void tud_cdc_line_state_cb(uint8_t itf, bool dtr, bool rts)
{
    UNUSED(itf); UNUSED(rts);
    if ( !dtr ) link_closed();
}
void tud_mount_cb  (void)       { link_closed(); }
void tud_umount_cb (void)       { link_closed(); }
/* the controller always reports VBUS, so a removed cable is a suspend */
void tud_suspend_cb(bool wakeup){ UNUSED(wakeup); link_closed(); }

/*******************************************************************************
* @brief execute one frame
* @retval false, if the frame cannot be accepted yet
*******************************************************************************/
static bool handle_frame(const PicoFrame *f)
{
    static uint32_t answer[( PICO_FRAME_MAX_DATA + 3 ) / 4];    /* aligned */
    static uint8_t  out[PICO_FRAME_SIZE];

    Feeder_Cmd_Enum type = feeder_cmd_type(f->cmd);
    if ( type == FEEDER_CMD_UNKNOWN || !tud_cdc_connected() ) return true;
    set_active(true);

    if ( type == FEEDER_CMD_QUERY && tud_cdc_write_available() < sizeof(out) ) return false;

    int32_t len = feeder_exec(f->cmd, f->data, f->len, (uint8_t *)answer);
    if ( len == FEEDER_LATER ) return false;
    if ( len >= 0 ) {
        size_t n = pico_frame_build(out, sizeof(out), f->cmd | PICO_FRAME_ANSWER, answer, (size_t)len);
        tud_cdc_write(out, n);
        tud_cdc_write_flush();
    }
    return true;
}

static int64_t alarm_cb(alarm_id_t id, void *user_data)
{
    UNUSED(id); UNUSED(user_data);
    alarm_pending = false;
    irq_set_pending(worker_num);
    return 0;
}

/*******************************************************************************
* @brief the worker: USB events, then received frames
* @note  executed in interrupt context, lowest priority
*******************************************************************************/
static void worker_irq(void)
{
    PicoFrame f;
    uint8_t   data[EP_CDC_DATA_SIZE];
    bool      held = false;

    tud_task();
    /* a bus reset is not reported by a callback */
    if ( active && !tud_cdc_connected() ) link_closed();

    for ( ;; ) {
        if ( pico_frame_get(&rx, &f) ) {
            held = !handle_frame(&f);
            if ( held ) break;
            pico_frame_drop(&rx);
            last_rx = time_us_32();
            continue;
        }
        uint32_t n = pico_frame_space(&rx);
        n = tud_cdc_read(data, n < sizeof(data) ? n : sizeof(data));
        if ( n > 0 ) {
            pico_frame_put(&rx, data, n);
            last_rx = time_us_32();
        } else if ( rx.count > 0 && time_us_32() - last_rx >= FRAME_TIMEOUT_US ) {
            pico_frame_skip(&rx);
        } else {
            break;
        }
    }
    waiting = held;

    /* The alarm ends an incomplete frame. A held frame is tried again by
     * link_usb_kick or by the USB interrupt, the alarm is only a backup. */
    if ( ( held || rx.count > 0 ) && !alarm_pending ) {
        alarm_pending = true;
        if ( add_alarm_in_ms(ALARM_MS, alarm_cb, NULL, true) < 0 ) alarm_pending = false;
    }
}

/* second handler of the USB interrupt, after the one of TinyUSB */
static void usb_irq(void)
{
    irq_set_pending(worker_num);
}

void link_usb_kick(void)
{
    if ( waiting ) irq_set_pending(worker_num);
}

void link_usb_start(void)
{
    static const tusb_rhport_init_t init = { .role = TUSB_ROLE_DEVICE, .speed = TUSB_SPEED_FULL };
    if ( started ) return;

    if ( worker_num < 0 ) {
        pico_get_unique_board_id_string(serial_str, sizeof(serial_str));
        worker_num = user_irq_claim_unused(true);
        irq_set_exclusive_handler(worker_num, worker_irq);
        irq_set_priority(worker_num, WORKER_PRIORITY);
    }
    pico_frame_init(&rx);
    if ( !tusb_init(0, &init) ) {
        printf("USB init failed\n");
        return;
    }
    started = true;
    irq_add_shared_handler(USBCTRL_IRQ, usb_irq, PICO_SHARED_IRQ_HANDLER_LOWEST_ORDER_PRIORITY);
    irq_set_enabled(worker_num, true);
    /* events may be queued already */
    irq_set_pending(worker_num);
    printf("USB serial started, ID %s\n", serial_str);
}

void link_usb_stop(void)
{
    if ( !started ) return;
    /* from now on, TinyUSB is used by this function only */
    irq_set_enabled(worker_num, false);
    link_closed();
    tud_deinit(0);
    irq_remove_handler(USBCTRL_IRQ, usb_irq);
    started = false;
}

#endif /* USE_USB_LINK */

/**
  * @}
  */
