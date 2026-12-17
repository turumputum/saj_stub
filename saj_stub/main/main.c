#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "driver/twai.h"
#include "driver/usb_serial_jtag.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "pylon.h"

// LILYGO T-2CAN-FD V1.0, CAN B (TWAI). CAN A is intentionally untouched.
static uint8_t address;
static bool extra, muted;
static unsigned received, queries, sent, failed;
static int64_t last_query = -1;

static void log_usb(const char *fmt, ...)
{
    char line[224];
    va_list ap;
    va_start(ap, fmt);
    int len = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (len > 0 && len < sizeof(line)) usb_serial_jtag_write_bytes(line, len, 0);
}

static void trace(const char *tag, const can_packet_t *p)
{
    char hex[25] = {0};
    for (unsigned i = 0; !p->rtr && i < p->dlc && i < 8; ++i)
        snprintf(hex + 3*i, 4, " %02X", p->data[i]);
    log_usb("%lld %s %s %03lX [%u]%s\r\n", esp_timer_get_time()/1000, tag,
            p->ext ? "EXT" : "STD", (unsigned long)p->id, p->dlc,
            p->rtr ? " RTR" : hex);
}

static void status(void)
{
    twai_status_info_t s;
    ESP_ERROR_CHECK(twai_get_status_info(&s));
    long long age = last_query < 0 ? -1 : (esp_timer_get_time()-last_query)/1000;
    log_usb("CAN B 500k %s addr=%u extra=%d rx=%u queries=%u age_ms=%lld tx_ok=%u fail=%u "
            "state=%d TEC=%lu REC=%lu errors=%lu lost=%lu\r\n",
            muted ? "MUTE" : "STUB", address, extra, received, queries, age, sent, failed,
            s.state, (unsigned long)s.tx_error_counter, (unsigned long)s.rx_error_counter,
            (unsigned long)s.bus_error_count, (unsigned long)(s.rx_missed_count+s.rx_overrun_count));
}

static void console(void)
{
    uint8_t c;
    if (usb_serial_jtag_read_bytes(&c, 1, 0) != 1) return;
    switch (c) {
        case '0': case '1': address = c - '0'; break;
        case 'm': muted = true; break;
        case 'r': muted = false; break;
        case 'e': extra = !extra; break;
        case '?': log_usb("0/1 address, m mute replies, r reply, e toggle 42A-E, ? status. "
                          "Bench only, BAT disconnected, CCL=DCL=0.\r\n"); break;
        default: return;
    }
    status();
}

// Only one transmission in flight. Success means a CAN ACK, not application acceptance.
static bool send_one(const can_packet_t *p)
{
    twai_message_t msg = {.identifier = p->id, .data_length_code = 8};
    msg.extd = p->ext;
    msg.ss = 1;
    memcpy(msg.data, p->data, 8);
    uint32_t alerts = 0;
    twai_status_info_t s;
    if (twai_get_status_info(&s) != ESP_OK || s.msgs_to_tx || s.state != TWAI_STATE_RUNNING)
        return false;
    twai_read_alerts(&alerts, 0); // discard any completion after a prior timeout
    if (twai_transmit(&msg, 0) != ESP_OK) return false;
    if (twai_read_alerts(&alerts, pdMS_TO_TICKS(12)) != ESP_OK) return false;
    return (alerts & TWAI_ALERT_TX_SUCCESS) != 0;
}

static void handle_frame(const twai_message_t *msg)
{
    can_packet_t req = {.id = msg->identifier, .ext = msg->extd, .rtr = msg->rtr,
                        .dlc = msg->data_length_code};
    memcpy(req.data, msg->data, 8);
    ++received;
    trace("RX", &req);
    can_packet_t frames[MAX_REPLIES];
    int64_t now = esp_timer_get_time();
    unsigned n = pylon_reply(&req, address, extra, (uint8_t)(now/1000000), frames);
    if (!n) return;
    ++queries;
    last_query = now;
    if (muted) return;
    for (unsigned i = 0; i < n; ++i) {
        if (!send_one(&frames[i])) {
            ++failed;
            trace("TX_FAIL", &frames[i]);
            break;
        }
        ++sent;
        trace("TX_OK", &frames[i]);
    }
}

void app_main(void)
{
    usb_serial_jtag_driver_config_t usb = {.tx_buffer_size = 4096, .rx_buffer_size = 128};
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&usb));
    twai_general_config_t g = TWAI_GENERAL_CONFIG_DEFAULT(GPIO_NUM_7, GPIO_NUM_6, TWAI_MODE_NORMAL);
    g.tx_queue_len = 0;
    g.rx_queue_len = 64;
    g.alerts_enabled = TWAI_ALERT_TX_SUCCESS | TWAI_ALERT_TX_FAILED | TWAI_ALERT_BUS_OFF;
    twai_timing_config_t t = TWAI_TIMING_CONFIG_500KBITS();
    twai_filter_config_t f = TWAI_FILTER_CONFIG_ACCEPT_ALL();
    ESP_ERROR_CHECK(twai_driver_install(&g, &t, &f));
    ESP_ERROR_CHECK(twai_start());
    log_usb("SAJ Pylon HV bench only. BAT disconnected. 84S 277.2V 60%% idle 0A. ? for help\r\n");
    int64_t next_status = 0;
    for (;;) {
        console();
        int64_t now = esp_timer_get_time();
        if (now >= next_status) {
            status();
            next_status = now + 5000000;
        }
        twai_status_info_t s;
        ESP_ERROR_CHECK(twai_get_status_info(&s));
        if (s.state == TWAI_STATE_BUS_OFF) {
            log_usb("BUS_OFF: check wiring and bitrate, replies muted until r\r\n");
            muted = true;
            ESP_ERROR_CHECK(twai_initiate_recovery());
        } else if (s.state == TWAI_STATE_STOPPED) {
            ESP_ERROR_CHECK(twai_start());
        } else if (s.state == TWAI_STATE_RUNNING) {
            twai_message_t msg;
            if (twai_receive(&msg, pdMS_TO_TICKS(10)) == ESP_OK) handle_frame(&msg);
        } else {
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }
}
