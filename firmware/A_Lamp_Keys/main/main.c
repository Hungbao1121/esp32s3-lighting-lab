// MIAT Lighting A2 | ESP32-S3 | ESP-IDF 6.1.1 | LED on GPIO18, active high
#include <errno.h>
#include <inttypes.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_event.h"
#include "esp_timer.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "esp_err.h"
#include "driver/gpio.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "lwip/sockets.h"
#include "lwip/inet.h"
#include "lamp.h"
#define DEMO_LAMP
#include "demo_policy.h"
#include "key.h"
#include "lighting_config.h"

#define A_IP "192.168.4.2"
#define A_PORT 5001
#define C_PORT 5000
#define LAMP_PIN GPIO_NUM_18
_Static_assert(sizeof(LIGHTING_SSID)>1 && sizeof(LIGHTING_SSID)<=33,"Check SSID");
_Static_assert(sizeof(LIGHTING_PSK)>=9 && sizeof(LIGHTING_PSK)<=64,"Check passphrase");

typedef struct {
    uint32_t epoch;
    int64_t time_ms;
    char line[A_LINE];
} packet_t;

static QueueHandle_t ctrl_q,net_tx_q,link_q;
static esp_netif_t *sta;
static _Atomic uint32_t live_epoch; // 0 = 尚未就緒
static _Atomic unsigned drops;
static int64_t clock_ms(void) { return esp_timer_get_time()/1000; }

static void wifi_event(void *ctx,esp_event_base_t base,int32_t id,void *data)
{
    (void)ctx; (void)base; (void)data;
    if (id==WIFI_EVENT_STA_START || id==WIFI_EVENT_STA_CONNECTED ||
        id==WIFI_EVENT_STA_DISCONNECTED || id==WIFI_EVENT_STA_STOP) {
        atomic_store(&live_epoch,0);
        if (xQueueOverwrite(link_q,&id)!=pdPASS) atomic_fetch_add(&drops,1);
    }
}

static uint32_t next_epoch(void)
{
    nvs_handle_t store;
    ESP_ERROR_CHECK(nvs_open("miat_a",NVS_READWRITE,&store));
    uint32_t e=0;
    esp_err_t err=nvs_get_u32(store,"epoch",&e);
    if (err!=ESP_ERR_NVS_NOT_FOUND) ESP_ERROR_CHECK(err);
    if (e==UINT32_MAX) abort();
    ++e;
    ESP_ERROR_CHECK(nvs_set_u32(store,"epoch",e));
    ESP_ERROR_CHECK(nvs_commit(store));
    nvs_close(store);
    return e;
}

static void wifi_start(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    sta=esp_netif_create_default_wifi_sta();
    if (!sta) abort();
    esp_err_t e=esp_netif_dhcpc_stop(sta);
    if (e!=ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED) ESP_ERROR_CHECK(e);
    esp_netif_ip_info_t ip={0};
    ESP_ERROR_CHECK(esp_netif_str_to_ip4(A_IP,&ip.ip));
    ESP_ERROR_CHECK(esp_netif_str_to_ip4(LIGHTING_IP,&ip.gw));
    ESP_ERROR_CHECK(esp_netif_str_to_ip4(LIGHTING_MASK,&ip.netmask));
    ESP_ERROR_CHECK(esp_netif_set_ip_info(sta,&ip));
    wifi_init_config_t init=WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT,ESP_EVENT_ANY_ID,wifi_event,NULL));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    wifi_config_t cfg={
        .sta={
            .ssid=LIGHTING_SSID,
            .password=LIGHTING_PSK,
            .threshold.authmode=WIFI_AUTH_WPA2_PSK,
        }
    };
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA,&cfg));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
}

static struct sockaddr_in address(const char *ip,uint16_t port)
{
    struct sockaddr_in addr={0};
    addr.sin_family=AF_INET;
    addr.sin_addr.s_addr=inet_addr(ip);
    addr.sin_port=htons(port);
    return addr;
}

// A21：只有 net_io 管理 socket 和 Wi-Fi 重連。重新入網後先持久化代號再送 HB。
static void net_io(void *arg)
{
    (void)arg;
    struct sockaddr_in local=address(A_IP,A_PORT);
    struct sockaddr_in c=address(LIGHTING_IP,C_PORT);
    bool associated=false;
    int fd=-1;
    int64_t try_at=INT64_MAX;
    uint32_t epoch=0;
    for (;;) {
        int32_t event;
        if (xQueueReceive(link_q,&event,0)==pdTRUE) {
            atomic_store(&live_epoch,0);
            if (fd>=0) { close(fd); fd=-1; }
            associated=event==WIFI_EVENT_STA_CONNECTED;
            epoch=associated?next_epoch():0;
            try_at=clock_ms()+(event==WIFI_EVENT_STA_DISCONNECTED?1500:0);
            if (event==WIFI_EVENT_STA_STOP) try_at=INT64_MAX;
            if (event==WIFI_EVENT_STA_DISCONNECTED)
                printf("[A] Wi-Fi lost; preserving GPIO18. Reconnecting.\n");
        }
        if (!associated) {
            if (clock_ms()>=try_at) {
                esp_err_t r=esp_wifi_connect();
                try_at=r==ESP_OK?INT64_MAX:clock_ms()+2000;
                if (r!=ESP_OK) printf("[A] connect: %s\n",esp_err_to_name(r));
            }
            vTaskDelay(1);
            continue;
        }
        if (fd<0) {
            if (clock_ms()<try_at || !esp_netif_is_netif_up(sta)) { vTaskDelay(1);continue; }
            esp_netif_ip_info_t actual={0};
            if (esp_netif_get_ip_info(sta,&actual)!=ESP_OK || actual.ip.addr!=local.sin_addr.s_addr) {
                printf("[A] waiting for static address %s\n",A_IP);
                try_at=clock_ms()+1000;
                vTaskDelay(1);
                continue;
            }
            fd=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
            if (fd<0 || bind(fd,(struct sockaddr *)&local,sizeof local)<0) {
                printf("[A] socket/bind errno=%d\n",errno);
                if (fd>=0) close(fd);
                fd=-1;
                try_at=clock_ms()+1000;
                vTaskDelay(1);
                continue;
            }
            atomic_store(&live_epoch,epoch);
            printf("[A] LINK UP ssid=%s ip=%s:%d epoch=%" PRIu32 "\n",
                   LIGHTING_SSID,A_IP,A_PORT,epoch);
        }
        for (int i=0;i<6 && atomic_load(&live_epoch)==epoch;i++) {
            packet_t in={.epoch=epoch};
            struct sockaddr_in src={0};
            socklen_t len=sizeof src;
            int n=recvfrom(fd,in.line,sizeof in.line,MSG_DONTWAIT,(struct sockaddr *)&src,&len);
            if (n<0) {
                if (errno!=EAGAIN && errno!=EWOULDBLOCK && errno!=EINTR) {
                    printf("[A] recv errno=%d. Reopening socket.\n",errno);
                    atomic_store(&live_epoch,0);
                    close(fd);
                    fd=-1;
                    try_at=clock_ms()+500;
                }
                break;
            }
            if (src.sin_addr.s_addr!=c.sin_addr.s_addr || src.sin_port!=c.sin_port ||
                n<1 || n>=A_LINE || memchr(in.line,0,n)) continue;
            in.line[n]=0;
            in.time_ms=clock_ms();
            if (xQueueSend(ctrl_q,&in,0)!=pdPASS) atomic_fetch_add(&drops,1);
        }
        packet_t tx;
        for (int i=0;fd>=0 && i<6 && xQueueReceive(net_tx_q,&tx,0)==pdTRUE;i++) {
            if (tx.epoch!=atomic_load(&live_epoch) || clock_ms()>=tx.time_ms) continue;
            int n=(int)strlen(tx.line);
            if (sendto(fd,tx.line,n,MSG_DONTWAIT,(struct sockaddr *)&c,sizeof c)!=n) {
                printf("[A] send errno=%d\n",errno);
                atomic_fetch_add(&drops,1);
            } else {
                printf("[A] TX %s\n",tx.line);
            }
        }
        vTaskDelay(1);
    }
}

static void schedule_packet(const char *line,uint32_t epoch,int64_t deadline)
{
    packet_t out={.epoch=epoch,.time_ms=deadline};
    snprintf(out.line,sizeof out.line,"%s",line);
    if (xQueueSend(net_tx_q,&out,0)!=pdPASS) atomic_fetch_add(&drops,1);
}

static bool set_pin(bool on,void *ctx)
{
    const lamp_t *s=ctx;
    if (s->epoch!=atomic_load(&live_epoch)) return false;
    return gpio_set_level(LAMP_PIN,on?1:0)==ESP_OK;
}

// A22–A24：控制任務即使沒有收到 SET，也會按時送 HB。
static void lamp_ctrl(void *arg)
{
    (void)arg;
    lamp_t s={0};
    experiment_t trial={0};
    int64_t next_hb=0;
    unsigned reported=0;
    for (;;) {
        int64_t now=clock_ms();
        uint32_t epoch=atomic_load(&live_epoch);
        if (epoch && epoch!=s.epoch) {
            s.epoch=epoch;
            s.session_floor=s.last_id;
            next_hb=now;
        }
        if (epoch && now>=next_hb) {
            char hb[A_LINE];
            snprintf(hb,sizeof hb,"HB A %" PRIu32 " %" PRId64,epoch,now);
            schedule_packet(hb,epoch,now+450);
            next_hb=now+1000;
        }
        unsigned lost=atomic_load(&drops);
        if (lost!=reported) {
            printf("[A] queue or send errors=%u\n",lost);
            reported=lost;
        }
        int64_t delay=epoch?next_hb-now:50;
        if (delay>20) delay=20;
        read_key('A',now);
        TickType_t ticks=pdMS_TO_TICKS((uint32_t)delay);
        packet_t p;
        if (xQueueReceive(ctrl_q,&p,ticks?ticks:1)!=pdTRUE) continue;
        if (!epoch || epoch!=p.epoch || epoch!=atomic_load(&live_epoch)) continue;
        char done[A_LINE];
        decision_t d=lamp_set(&s,p.line,(uint64_t)clock_ms(),set_pin,&s,done);
        if (done[0] && !omit_done(&trial,&s,d,read_key('A',clock_ms())))
            schedule_packet(done,epoch,clock_ms()+1000);
        printf("[A] %s last_id=%" PRIu32 " GPIO18=%s writes=%" PRIu32 " rx_ms=%" PRId64 "\n",
               decision_name(d),s.last_id,s.on?"ON":"OFF",s.writes,p.time_ms);
    }
}

void app_main(void)
{
    init_key();
    gpio_config_t led={.pin_bit_mask=1ULL<<LAMP_PIN,.mode=GPIO_MODE_OUTPUT,
        .pull_up_en=GPIO_PULLUP_DISABLE,.pull_down_en=GPIO_PULLDOWN_DISABLE,
        .intr_type=GPIO_INTR_DISABLE};
    ESP_ERROR_CHECK(gpio_config(&led));
    ESP_ERROR_CHECK(gpio_set_level(LAMP_PIN,0));
    printf("\n[A] START GPIO18=OFF\n");
    int fail=lamp_selftest();
    if (fail) { printf("[A] SELFTEST FAIL line %d\n",fail); return; }
    printf("[A] SELFTEST PASS (memory only)\n");
    esp_err_t r=nvs_flash_init();
    if (r!=ESP_OK) { printf("[A] NVS ERROR %s. Not erased.\n",esp_err_to_name(r)); return; }
    ctrl_q=xQueueCreate(16,sizeof(packet_t));
    net_tx_q=xQueueCreate(8,sizeof(packet_t));
    link_q=xQueueCreate(1,sizeof(int32_t));
    if (!ctrl_q || !net_tx_q || !link_q) abort();
    wifi_start();
    if (xTaskCreate(lamp_ctrl,"lamp_ctrl",4096,NULL,6,NULL)!=pdPASS) abort();
    if (xTaskCreate(net_io,"net_io",6144,NULL,5,NULL)!=pdPASS) abort();
}
