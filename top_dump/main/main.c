#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "driver/gpio.h"
#include "driver/twai.h"
#include "driver/usb_serial_jtag.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "archive.h"

static probe_t state;
static bool running, dumping;
static int64_t start_us, next_status, next_flush;
static uint32_t sid;
static unsigned sent, usb_lost, initial_rx_lost, initial_errors;

static bool output(const char *line)
{
    size_t n = strlen(line);
    if (usb_serial_jtag_write_bytes(line, n, dumping ? pdMS_TO_TICKS(1500) : 0) == (int)n)
        return true;
    ++usb_lost;
    return false;
}

static void info(const char *fmt, ...)
{
    char line[320];
    va_list ap;
    va_start(ap,fmt);
    int n = vsnprintf(line,sizeof(line),fmt,ap);
    va_end(ap);
    if (n>0 && n<(int)sizeof(line)) output(line);
}

static bool emit(const record_t *p)
{
    static const char *names[] = {"RX","TX_OK","TX_FAIL","TX_TIMEOUT"};
    if (p->kind > TX_TIMEOUT || p->dlc > 15) return false;
    char line[96];
    int n=snprintf(line,sizeof(line),"%lu %s %s %08lX %u ",
                   (unsigned long)p->us,names[p->kind],p->ext?"EXT":"STD",
                   (unsigned long)p->id,p->dlc);
    if (p->rtr) strcpy(line+n,"RTR\r\n");
    else {
        for (unsigned j=0; j<p->dlc && j<8; ++j)
            n+=snprintf(line+n,sizeof(line)-n,"%02X",p->data[j]);
        strcpy(line+n,"\r\n");
    }
    return output(line);
}

static void save(const record_t *r)
{
    archive_add(r);
    emit(r);
}

static void report(void)
{
    twai_status_info_t b;
    ESP_ERROR_CHECK(twai_get_status_info(&b));
    unsigned lost = b.rx_missed_count + b.rx_overrun_count;
    info("TOP1 %s sid=%08lX sec=%u rx=%u f5=%u groups=%u cells=%u tx=%u fail=%u other=%d "
         "bus=%d tec=%u rec=%u err=%u lost=%u usb_lost=%u free_pages=%u flash_error=%d\r\n",
         running?(state.active?"AUTO":"READ"):"IDLE",(unsigned long)sid,
         (unsigned)((esp_timer_get_time()-start_us)/1000000),state.frames,state.f5,
         state.groups,state.cells,sent,state.fails,state.foreign,b.state,
         (unsigned)b.tx_error_counter,(unsigned)b.rx_error_counter,
         (unsigned)b.bus_error_count-initial_errors,lost-initial_rx_lost,
         usb_lost,archive_free(),archive_fault());
}

static void start(bool active)
{
    if (running) { report(); return; }
    twai_status_info_t b;
    ESP_ERROR_CHECK(twai_get_status_info(&b));
    if (b.state!=TWAI_STATE_RUNNING) { output("BUS_NOT_READY\r\n"); return; }
    initial_rx_lost=b.rx_missed_count+b.rx_overrun_count;
    initial_errors=b.bus_error_count;
    state=(probe_t){.active=active};
    sent=usb_lost=0;
    sid=esp_random() | 1;
    archive_begin(sid);
    start_us=esp_timer_get_time();
    next_flush=start_us+1000000;
    next_status=0;
    running=true;
    info("SESSION %08lX\r\n",(unsigned long)sid);
}

static void stop(void)
{
    if (running) {
        archive_flush();
        report();
        running=false;
        info("END %08lX\r\n",(unsigned long)sid);
    }
    next_status=0;
}

static void command(const char *s)
{
    if (!strcmp(s,"TOP STOP")) stop();
    else if (!strcmp(s,"TOP READ")) start(false);
    else if (!strcmp(s,"TOP AUTO")) start(true);
    else if (!strcmp(s,"TOP DUMP") && !running) {
        dumping=true;
        if (output("DUMP_BEGIN\r\n") && !archive_dump(output,emit))
            output("DUMP_INTERRUPTED\r\n");
        dumping=false;
    } else report();
}

static void controls(int64_t now)
{
    static char line[32];
    static unsigned n;
    uint8_t c;
    for (unsigned i=0;i<32 && usb_serial_jtag_read_bytes(&c,1,0)==1;++i) {
        if (c=='\n' || c=='\r') {
            if (n && n<sizeof(line)) { line[n]=0; command(line); }
            n=0;
        } else if (n<sizeof(line)) line[n++]=c?c:'?';
    }
    // Long press BOOT after power-up starts a stand-alone capture.
    static int64_t down;
    static bool armed;
    if (gpio_get_level(GPIO_NUM_0)) { armed=true; down=0; }
    else if (armed) {
        if (!down) down=now;
        if (now-down>=1500000) {
            armed=false;
            if (running) stop(); else start(true);
        }
    }
}

static void send_request(record_t *r)
{
    twai_message_t msg={.identifier=0xf4, .data_length_code=r->dlc};
    msg.extd=1;
    msg.ss=1;
    memcpy(msg.data,r->data,8);
    uint32_t a=0;
    twai_read_alerts(&a,0);
    r->us=(uint32_t)(esp_timer_get_time()-start_us);
    r->kind=TX_FAIL;
    if (twai_transmit(&msg,0)==ESP_OK) {
        if (twai_read_alerts(&a,pdMS_TO_TICKS(20))!=ESP_OK) r->kind=TX_TIMEOUT;
        else if (a&TWAI_ALERT_TX_SUCCESS) r->kind=TX_OK;
    }
    if (r->kind==TX_OK) ++sent; else ++state.fails;
    save(r);
}

void app_main(void)
{
    usb_serial_jtag_driver_config_t usb={.tx_buffer_size=32768,.rx_buffer_size=256};
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&usb));
    gpio_config_t boot={.pin_bit_mask=1ULL<<GPIO_NUM_0,.mode=GPIO_MODE_INPUT,
                        .pull_up_en=GPIO_PULLUP_ENABLE};
    ESP_ERROR_CHECK(gpio_config(&boot));
    archive_init();
    // LILYGO T-2CAN-FD CAN B, Classic CAN. Normal mode ACKs the BMS on a two-node bus.
    twai_general_config_t g=TWAI_GENERAL_CONFIG_DEFAULT(GPIO_NUM_7, GPIO_NUM_6, TWAI_MODE_NORMAL);
    g.rx_queue_len=512;
    g.tx_queue_len=0;
    g.alerts_enabled=TWAI_ALERT_TX_SUCCESS|TWAI_ALERT_TX_FAILED|TWAI_ALERT_BUS_OFF;
    twai_timing_config_t t=TWAI_TIMING_CONFIG_250KBITS();
    twai_filter_config_t f=TWAI_FILTER_CONFIG_ACCEPT_ALL();
    ESP_ERROR_CHECK(twai_driver_install(&g,&t,&f));
    ESP_ERROR_CHECK(twai_start());
    for (;;) {
        int64_t now=esp_timer_get_time();
        controls(now);
        now=esp_timer_get_time();
        if (running && now-start_us>=RECORD_SECONDS*1000000LL) stop();
        if (running && now>=next_flush) { archive_flush(); next_flush=now+1000000; }
        if (now>=next_status) { report(); next_status=now+1000000; }
        twai_status_info_t b;
        ESP_ERROR_CHECK(twai_get_status_info(&b));
        if (b.state==TWAI_STATE_BUS_OFF) {
            output("BUS_OFF\r\n");
            stop();
            ESP_ERROR_CHECK(twai_initiate_recovery());
        } else if (b.state==TWAI_STATE_STOPPED) {
            ESP_ERROR_CHECK(twai_start());
        } else if (b.state==TWAI_STATE_RUNNING) {
            twai_message_t m;
            if (twai_receive(&m,pdMS_TO_TICKS(5))==ESP_OK) {
                if (running) {
                    record_t r={.us=(uint32_t)(esp_timer_get_time()-start_us),
                        .id=m.identifier,.ext=m.extd,.rtr=m.rtr,.dlc=m.data_length_code};
                    if (!r.rtr) memcpy(r.data,m.data,8);
                    observe(&state,&r);
                    save(&r);
                }
            } else if (running) {
                record_t tx;
                if (request(&state,(uint32_t)((esp_timer_get_time()-start_us)/1000),&tx))
                    send_request(&tx);
            }
        } else vTaskDelay(pdMS_TO_TICKS(20));
    }
}
