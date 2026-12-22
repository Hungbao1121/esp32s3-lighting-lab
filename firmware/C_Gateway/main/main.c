// MIAT v2.2 | C Gateway | ESP32-S3 DevKitM-1 | UART0 via USB-UART
#include "gateway.h"
#include <inttypes.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <errno.h>
#include <unistd.h>
#include "lwip/sockets.h"
#include "lwip/inet.h"
#include "esp_timer.h"
#include "nvs.h"
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "esp_err.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "nvs_flash.h"
#include "lighting_config.h"

_Static_assert(sizeof(LIGHTING_SSID) > 1 && sizeof(LIGHTING_SSID) <= 33, "SSID: 1-32 bytes");
_Static_assert(sizeof(LIGHTING_PSK) >= 9 && sizeof(LIGHTING_PSK) <= 64, "WPA2: 8-63 bytes");

static const char *TAG = "C_AP";

// 網路事件由 ESP-IDF event loop 呼叫。長度 1 的 Queue 只保留最新的 AP 狀態。
static void on_wifi(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)base;
    (void)data;
    QueueHandle_t state_q = (QueueHandle_t)arg;
    if (id == WIFI_EVENT_AP_START || id == WIFI_EVENT_AP_STOP) {
        bool up = (id == WIFI_EVENT_AP_START);
        if (xQueueOverwrite(state_q, &up) != pdPASS) {
            ESP_LOGE(TAG, "AP event queue error");
        }
        if (!up) {
            ESP_LOGW(TAG, "AP stopped");
        }
    } else if (id == WIFI_EVENT_AP_STACONNECTED) {
        ESP_LOGI(TAG, "STA joined (association only, no heartbeat check)");
    } else if (id == WIFI_EVENT_AP_STADISCONNECTED) {
        ESP_LOGI(TAG, "STA left");
    }
}

static void configure_ipv4(esp_netif_t *ap, const esp_netif_ip_info_t *addr)
{
    esp_err_t err = esp_netif_dhcps_stop(ap);
    if (err != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED) {
        ESP_ERROR_CHECK(err);
    }
    ESP_ERROR_CHECK(esp_netif_set_ip_info(ap, addr));
}

static bool check_ap(esp_netif_t *ap, const esp_netif_ip_info_t *want)
{
    esp_netif_ip_info_t actual = {0};
    esp_netif_dhcp_status_t dhcp;
    wifi_config_t current = {0};
    ESP_ERROR_CHECK(esp_netif_get_ip_info(ap, &actual));
    ESP_ERROR_CHECK(esp_netif_dhcps_get_status(ap, &dhcp));
    ESP_ERROR_CHECK(esp_wifi_get_config(WIFI_IF_AP, &current));
    return esp_netif_is_netif_up(ap) &&
           dhcp == ESP_NETIF_DHCP_STOPPED &&
           actual.ip.addr == want->ip.addr &&
           actual.gw.addr == want->gw.addr &&
           actual.netmask.addr == want->netmask.addr &&
           current.ap.authmode == WIFI_AUTH_WPA2_PSK &&
           current.ap.ssid_hidden == 0 &&
           current.ap.channel == LIGHTING_CHANNEL &&
           memcmp(current.ap.ssid, LIGHTING_SSID, sizeof(LIGHTING_SSID)-1) == 0;
}

static bool start_ap(void)
{
    // 不自動清除 NVS，避免抹掉其他專案留下的設定。
    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS init: %s. No data erased.", esp_err_to_name(err));
        return false;
    }
    QueueHandle_t state_q = xQueueCreate(1, sizeof(bool));
    if (!state_q) {
        ESP_LOGE(TAG, "Cannot create AP event queue");
        return false;
    }
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_t *ap = esp_netif_create_default_wifi_ap();
    if (!ap) {
        ESP_LOGE(TAG, "AP interface creation failed");
        return false;
    }

    esp_netif_ip_info_t want = {0};
    ESP_ERROR_CHECK(esp_netif_str_to_ip4(LIGHTING_IP, &want.ip));
    ESP_ERROR_CHECK(esp_netif_str_to_ip4(LIGHTING_MASK, &want.netmask));
    want.gw = want.ip;
    configure_ipv4(ap, &want);

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi, state_q));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    wifi_config_t cfg = {
        .ap = {
            .ssid = LIGHTING_SSID,
            .password = LIGHTING_PSK,
            .ssid_len = sizeof(LIGHTING_SSID) - 1,
            .channel = LIGHTING_CHANNEL,
            .authmode = WIFI_AUTH_WPA2_PSK,
            .max_connection = LIGHTING_MAX_CLIENTS,
            .ssid_hidden = 0,
        },
    };
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &cfg));
    ESP_ERROR_CHECK(esp_wifi_start());

    bool up = false;
    if (xQueueReceive(state_q, &up, pdMS_TO_TICKS(10000)) != pdTRUE || !up) {
        ESP_LOGE(TAG, "AP start not confirmed within 10 s");
        return false;
    }
    // 預設網路處理器可能在啟動時調整 DHCP 狀態，再讀回一次確認。
    esp_netif_dhcp_status_t status;
    ESP_ERROR_CHECK(esp_netif_dhcps_get_status(ap, &status));
    if (status != ESP_NETIF_DHCP_STOPPED) {
        configure_ipv4(ap, &want);
    }
    if (!check_ap(ap, &want)) {
        ESP_LOGE(TAG, "AP check failed. Check DHCP, IP, SSID and channel.");
        return false;
    }
    return true;
}

typedef struct { peer_t src; int64_t ts; char line[LINE_CAP]; } input_t;
static QueueHandle_t ctrl_q, net_tx_q, uart_tx_q;
static _Atomic uint32_t live_phase;
static _Atomic unsigned lost;
static gateway_t gateway;
static uint32_t boot_id;
static int64_t ms(void) { return esp_timer_get_time()/1000; }

static uint32_t next_boot(void)
{
    nvs_handle_t store;
    ESP_ERROR_CHECK(nvs_open("miat_gateway",NVS_READWRITE,&store));
    uint32_t val=0;
    esp_err_t r=nvs_get_u32(store,"boot",&val);
    if (r!=ESP_ERR_NVS_NOT_FOUND) ESP_ERROR_CHECK(r);
    if (val==UINT32_MAX) abort();
    ESP_ERROR_CHECK(nvs_set_u32(store,"boot",++val));
    ESP_ERROR_CHECK(nvs_commit(store));
    nvs_close(store);
    return val;
}

static bool emit(const frame_t *msg,void *context)
{
    gateway_t *g=context;
    atomic_store(&live_phase,g->generation);
    if (xQueueSend(msg->dst==PC?uart_tx_q:net_tx_q,msg,0)!=pdPASS) {
        atomic_fetch_add(&lost,1);
        return false;
    }
    return true;
}

static void queue_input(input_t *v)
{
    if (xQueueSend(ctrl_q,v,0)!=pdPASS) atomic_fetch_add(&lost,1);
}

static void gateway_ctrl(void *arg)
{
    (void)arg;
    gw_init(&gateway,boot_id,ms(),emit,&gateway);
    for (;;) {
        input_t in;
        int64_t wait=gw_wait(&gateway,ms());
        TickType_t ticks=pdMS_TO_TICKS((uint32_t)wait);
        if (xQueueReceive(ctrl_q,&in,ticks?ticks:1)==pdTRUE) {
            gw_step(&gateway,in.src,in.line,in.ts,ms());
        } else {
            int64_t now=ms();
            gw_step(&gateway,TICK,NULL,now,now);
        }
        atomic_store(&live_phase,gateway.generation);
    }
}

static struct sockaddr_in endpoint(const char *ip,int port)
{
    struct sockaddr_in addr={0};
    addr.sin_family=AF_INET;
    addr.sin_port=htons(port);
    addr.sin_addr.s_addr=inet_addr(ip);
    return addr;
}

static void send_uart(const char *line)
{
    char out[LINE_CAP+2];
    int n=snprintf(out,sizeof out,"%s\n",line);
    if (n<=0 || n>=(int)sizeof out || uart_write_bytes(UART_NUM_0,out,n)!=n)
        atomic_fetch_add(&lost,1);
}

static void net_io(void *arg)
{
    (void)arg;
    struct sockaddr_in c=endpoint(LIGHTING_IP,5000);
    struct sockaddr_in a=endpoint("192.168.4.2",5001), b=endpoint("192.168.4.3",5002);
    for (;;) {
        int fd=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
        if (fd<0 || bind(fd,(struct sockaddr *)&c,sizeof c)<0) {
            if (fd>=0) close(fd);
            atomic_fetch_add(&lost,1);
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        frame_t note={.dst=PC,.expires=ms()+3000,.line="[C] UDP BOUND 192.168.4.1:5000"};
        if (xQueueSend(uart_tx_q,&note,0)!=pdPASS) atomic_fetch_add(&lost,1);
        bool reopen=false;
        while (!reopen) {
            // 每輪有限次收發。所有資料包均用同一個 UDP socket。
            for (int i=0;i<6;i++) {
                struct sockaddr_in sender={0};
                socklen_t sz=sizeof sender;
                input_t in={0};
                int n=recvfrom(fd,in.line,sizeof in.line,MSG_DONTWAIT,(struct sockaddr *)&sender,&sz);
                if (n<0) {
                    if (errno!=EAGAIN && errno!=EWOULDBLOCK && errno!=EINTR) reopen=true;
                    break;
                }
                if (!n || n>=LINE_CAP || memchr(in.line,0,n)) continue;
                if (sender.sin_addr.s_addr==a.sin_addr.s_addr && sender.sin_port==a.sin_port)
                    in.src=NODE_A;
                else if (sender.sin_addr.s_addr==b.sin_addr.s_addr && sender.sin_port==b.sin_port)
                    in.src=NODE_B;
                else continue;
                in.ts=ms();
                in.line[n]=0;
                queue_input(&in);
            }
            frame_t out;
            for (int i=0;!reopen && i<6 && xQueueReceive(net_tx_q,&out,0)==pdTRUE;i++) {
                if (ms()>=out.expires || (out.generation && out.generation!=atomic_load(&live_phase))) continue;
                struct sockaddr_in *dst=out.dst==NODE_A?&a:&b;
                int n=(int)strlen(out.line);
                if (sendto(fd,out.line,n,MSG_DONTWAIT,(struct sockaddr *)dst,sizeof *dst)!=n && out.generation)
                    atomic_fetch_add(&lost,1);
            }
            vTaskDelay(1);
        }
        close(fd);
        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

static void uart_io(void *arg)
{
    (void)arg;
    unsigned used=0, reported=0;
    bool discard=false;
    input_t in={.src=PC};
    for (;;) {
        unsigned char rx[128];
        int n=uart_read_bytes(UART_NUM_0,rx,sizeof rx,1);
        for (int i=0;i<n;i++) {
            unsigned char ch=rx[i];
            if (ch=='\n') {
                if (used && in.line[used-1]=='\r') used--;
                in.line[used]=0;
                if (!discard && used && !strncmp(in.line,"REQ ",4)) {
                    in.ts=ms();
                    queue_input(&in);
                }
                used=0;
                discard=false;
            } else if (used>=LINE_CAP-1 || (ch<' ' && ch!='\r') || ch>'~') {
                discard=true;
            } else if (!discard) {
                in.line[used++]=(char)ch;
            }
        }
        frame_t out;
        for (int i=0;i<6 && xQueueReceive(uart_tx_q,&out,0)==pdTRUE;i++)
            if (ms()<out.expires) send_uart(out.line);
        unsigned total=atomic_load(&lost);
        if (total!=reported) {
            char warning[64];
            snprintf(warning,sizeof warning,"[WARN] queue or I/O errors=%u",total);
            send_uart(warning);
            reported=total;
        }
    }
}

void app_main(void)
{
    int failed=gateway_selftest();
    if (failed) {
        printf("[SELFTEST] FAIL selftest.c line %d\n",failed);
        return;
    }
    printf("\n[SELFTEST] PASS (memory only)\n");
    if (!start_ap()) return;
    boot_id=next_boot();
    ctrl_q=xQueueCreate(16,sizeof(input_t));
    net_tx_q=xQueueCreate(8,sizeof(frame_t));
    uart_tx_q=xQueueCreate(8,sizeof(frame_t));
    if (!ctrl_q || !net_tx_q || !uart_tx_q) abort();

    printf("[C] SOFTAP READY %s DHCP=OFF boot=%" PRIu32 "\n",LIGHTING_SSID,boot_id);
    fflush(stdout);
    esp_log_level_set("*",ESP_LOG_NONE);
    // 沿用 sdkconfig 的預設 UART0 腳位。開機訊息後 UART 由 uart_io 管理。
    const uart_config_t uart_cfg={
        .baud_rate=115200,.data_bits=UART_DATA_8_BITS,.parity=UART_PARITY_DISABLE,
        .stop_bits=UART_STOP_BITS_1,.flow_ctrl=UART_HW_FLOWCTRL_DISABLE,
        .source_clk=UART_SCLK_DEFAULT
    };
    ESP_ERROR_CHECK(uart_param_config(UART_NUM_0,&uart_cfg));
    ESP_ERROR_CHECK(uart_driver_install(UART_NUM_0,2048,0,0,NULL,0));
    if (xTaskCreate(gateway_ctrl,"gateway_ctrl",6144,NULL,6,NULL)!=pdPASS) abort();
    if (xTaskCreate(uart_io,"uart_io",4096,NULL,4,NULL)!=pdPASS) abort();
    if (xTaskCreate(net_io,"net_io",6144,NULL,5,NULL)!=pdPASS) abort();
}
