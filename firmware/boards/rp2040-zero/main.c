// SPDX-License-Identifier: GPL-2.0-or-later
//
// tapster firmware — Waveshare RP2040-Zero board: pin map, HAL, USB glue.
// Pin map: docs/spec.md §4.1. Tip 0 is wired through a BSS138 level
// converter to a modified auto-clicker (5 V logic).

#include "hardware/gpio.h"
#include "hardware/sync.h"
#include "hardware/timer.h"
#include "hardware/watchdog.h"
#include "pico/bootrom.h"
#include "pico/stdlib.h"
#include "tusb.h"

#include "core.h"
#include "hal.h"

#define FW_MAJOR 0
#define FW_MINOR 3
#define FW_PATCH 0

#define PIN_PROBE 15

static const tp_tip_cfg_t tip_cfg[] = {
    // PULSE, ON, PLAY, MCU_PULSE, press ms, settle ms
    { 0, 5, 10, 29, 300, 2000 },
};

static const tp_board_t board = {
    .variant     = TP_VARIANT_RP2040_ZERO,
    .ntips       = sizeof(tip_cfg) / sizeof(tip_cfg[0]),
    .tips        = tip_cfg,
    .probe_pin   = PIN_PROBE,
    .report_size = 64,
    .features    = TP_FEAT_EDGE_TIMESTAMPS | TP_FEAT_TIME_SYNC | TP_FEAT_PROBE_OUT |
                   TP_FEAT_BOOTLOADER_CMD | TP_FEAT_TIP_READBACK | TP_FEAT_TIME_TX |
                   TP_FEAT_HOST_TIMEOUT,
    .fw_major    = FW_MAJOR,
    .fw_minor    = FW_MINOR,
    .fw_patch    = FW_PATCH,
    .fw_build    = 0,
};

// ---- Safe pin state, first thing after reset ------------------------------

static void out_low(int pin)
{
    gpio_init(pin); // SIO, input, output latch = 0
    gpio_disable_pulls(pin);
    gpio_put(pin, 0);
    gpio_set_dir(pin, GPIO_OUT);
}

static void input_no_pull(int pin)
{
    gpio_init(pin);
    gpio_disable_pulls(pin);
    gpio_put(pin, 0); // latch 0: a button pin only ever drives low
}

static void pins_safe_init(void)
{
    for (unsigned i = 0; i < board.ntips; i++) {
        out_low(tip_cfg[i].pulse);     // no touch
        input_no_pull(tip_cfg[i].on);  // button released (converter pull-up)
        input_no_pull(tip_cfg[i].play);
        if (tip_cfg[i].mcu_pulse != TP_NO_PIN)
            input_no_pull(tip_cfg[i].mcu_pulse);
    }
    out_low(PIN_PROBE);
}

// ---- HAL -------------------------------------------------------------------

static int alarm_num = -1;

uint64_t __not_in_flash_func(hal_now_us)(void) { return time_us_64(); }

void __not_in_flash_func(hal_pins_write)(uint32_t mask, uint32_t values) { gpio_put_masked(mask, values); }

void hal_pin_button(int pin, bool pressed)
{
    if (pin < 0)
        return;
    gpio_put(pin, 0);
    gpio_set_dir(pin, pressed ? GPIO_OUT : GPIO_IN);
}

bool hal_pin_read(int pin) { return gpio_get(pin); }

static void __not_in_flash_func(alarm_cb)(uint num)
{
    (void)num;
    core_timer_fire();
}

void __not_in_flash_func(hal_timer_arm)(uint64_t at_us)
{
    if (hardware_alarm_set_target(alarm_num, from_us_since_boot(at_us)))
        hardware_alarm_force_irq(alarm_num); // target already passed
}

void hal_timer_cancel(void) { hardware_alarm_cancel(alarm_num); }

uint32_t hal_irq_save(void) { return save_and_disable_interrupts(); }

void hal_irq_restore(uint32_t state) { restore_interrupts(state); }

void hal_reboot_bootloader(void)
{
    hal_pins_write((1u << tip_cfg[0].pulse) | (1u << PIN_PROBE), 0);
    reset_usb_boot(0, 0);
}

// ---- USB glue --------------------------------------------------------------

void tud_hid_set_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t type,
                           const uint8_t *buf, uint16_t len)
{
    (void)instance;
    (void)report_id;
    if (type == HID_REPORT_TYPE_OUTPUT || type == HID_REPORT_TYPE_INVALID)
        core_handle_report(buf, len);
}

uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t type,
                               uint8_t *buf, uint16_t reqlen)
{
    (void)instance;
    (void)report_id;
    (void)type;
    (void)buf;
    (void)reqlen;
    return 0;
}

void tud_hid_report_complete_cb(uint8_t instance, const uint8_t *report, uint16_t len)
{
    (void)instance;
    (void)report;
    (void)len;
    core_report_sent(time_us_64());
}

void tud_umount_cb(void) { core_usb_lost(true); }

void tud_suspend_cb(bool remote_wakeup_en)
{
    (void)remote_wakeup_en;
    core_usb_lost(false);
}

static void usb_send(void)
{
    static uint8_t buf[64];
    if (!tud_hid_ready())
        return;
    if (core_take_report(buf, sizeof(buf)) > 0)
        tud_hid_report(0, buf, sizeof(buf));
}

// ---- Main ------------------------------------------------------------------

int main(void)
{
    pins_safe_init();

    alarm_num = hardware_alarm_claim_unused(true);
    hardware_alarm_set_callback(alarm_num, alarm_cb);

    core_init(&board);
    tusb_init();
    watchdog_enable(500, true);

    for (;;) {
        watchdog_update();
        tud_task();
        core_poll();
        usb_send();
    }
}
