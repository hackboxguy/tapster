// SPDX-License-Identifier: GPL-2.0-or-later
//
// USB descriptors: one vendor-defined HID interface (usage page 0xFF54),
// 64-byte input and output reports, interrupt IN + OUT endpoints at 1 ms.

#include <string.h>

#include "pico/unique_id.h"
#include "tusb.h"

#include "tapster_proto.h"

#define TAPSTER_VID 0x1209 // pid.codes
#define TAPSTER_PID 0x0001 // pid.codes test PID — development only (spec §5.1)
#define TAPSTER_BCD 0x0010 // firmware 0.1

#define REPORT_SIZE 64

enum { ITF_NUM_HID, ITF_NUM_TOTAL };
enum { STRID_LANGID, STRID_MANUFACTURER, STRID_PRODUCT, STRID_SERIAL, STRID_HID };

#define EPNUM_HID_OUT 0x01
#define EPNUM_HID_IN  0x81

static const tusb_desc_device_t desc_device = {
    .bLength            = sizeof(tusb_desc_device_t),
    .bDescriptorType    = TUSB_DESC_DEVICE,
    .bcdUSB             = 0x0200,
    .bDeviceClass       = 0x00, // per interface
    .bDeviceSubClass    = 0x00,
    .bDeviceProtocol    = 0x00,
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor           = TAPSTER_VID,
    .idProduct          = TAPSTER_PID,
    .bcdDevice          = TAPSTER_BCD,
    .iManufacturer      = STRID_MANUFACTURER,
    .iProduct           = STRID_PRODUCT,
    .iSerialNumber      = STRID_SERIAL,
    .bNumConfigurations = 1,
};

const uint8_t *tud_descriptor_device_cb(void)
{
    return (const uint8_t *)&desc_device;
}

static const uint8_t desc_hid_report[] = {
    HID_USAGE_PAGE_N(TP_USAGE_PAGE, 2),
    HID_USAGE(TP_USAGE),
    HID_COLLECTION(HID_COLLECTION_APPLICATION),
        HID_USAGE(0x02),
        HID_LOGICAL_MIN(0x00),
        HID_LOGICAL_MAX_N(0xFF, 2),
        HID_REPORT_SIZE(8),
        HID_REPORT_COUNT(REPORT_SIZE),
        HID_INPUT(HID_DATA | HID_VARIABLE | HID_ABSOLUTE),
        HID_USAGE(0x03),
        HID_LOGICAL_MIN(0x00),
        HID_LOGICAL_MAX_N(0xFF, 2),
        HID_REPORT_SIZE(8),
        HID_REPORT_COUNT(REPORT_SIZE),
        HID_OUTPUT(HID_DATA | HID_VARIABLE | HID_ABSOLUTE),
    HID_COLLECTION_END,
};

const uint8_t *tud_hid_descriptor_report_cb(uint8_t instance)
{
    (void)instance;
    return desc_hid_report;
}

#define CONFIG_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_HID_INOUT_DESC_LEN)

static const uint8_t desc_configuration[] = {
    // Bus powered: RP2040 + one clicker (< 100 mA) on the dongle's 5 V.
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, CONFIG_TOTAL_LEN, 0x00, 250),
    TUD_HID_INOUT_DESCRIPTOR(ITF_NUM_HID, STRID_HID, HID_ITF_PROTOCOL_NONE,
                             sizeof(desc_hid_report), EPNUM_HID_OUT, EPNUM_HID_IN,
                             CFG_TUD_HID_EP_BUFSIZE, 1),
};

const uint8_t *tud_descriptor_configuration_cb(uint8_t index)
{
    (void)index;
    return desc_configuration;
}

static const char *const strings[] = {
    [STRID_MANUFACTURER] = "tapster project",
    [STRID_PRODUCT]      = "tapster (rp2040-zero)",
    [STRID_HID]          = "tapster control",
};

static uint16_t desc_str[33];

const uint16_t *tud_descriptor_string_cb(uint8_t index, uint16_t langid)
{
    (void)langid;
    size_t n;

    if (index == STRID_LANGID) {
        desc_str[1] = 0x0409;
        n = 1;
    } else {
        char serial[2 * PICO_UNIQUE_BOARD_ID_SIZE_BYTES + 1];
        const char *s;
        if (index == STRID_SERIAL) {
            pico_get_unique_board_id_string(serial, sizeof(serial));
            s = serial;
        } else if (index < sizeof(strings) / sizeof(strings[0]) && strings[index]) {
            s = strings[index];
        } else {
            return NULL;
        }
        n = strlen(s);
        if (n > 32)
            n = 32;
        for (size_t i = 0; i < n; i++)
            desc_str[1 + i] = (uint8_t)s[i];
    }
    desc_str[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2 * n + 2));
    return desc_str;
}
