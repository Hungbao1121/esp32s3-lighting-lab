// MIAT Lighting A3 | ESP32-S3 | ESP-IDF 6.1.1 | ADC on GPIO4 and ILI9341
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
#include "esp_adc/adc_oneshot.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "lwip/sockets.h"
#include "lwip/inet.h"
#include "sense.h"
#include "demo_policy.h"
#include "key.h"
#include "lighting_config.h"

#define B_IP "192.168.4.3"
#define B_PORT 5002
#define C_PORT 5000

_Static_assert(sizeof(LIGHTING_SSID)>1 && sizeof(LIGHTING_SSID)<=33,"Check SSID");
_Static_assert(sizeof(LIGHTING_PSK)>=9 && sizeof(LIGHTING_PSK)<=64,"Check passphrase");

typedef struct {
    uint32_t epoch;
    int64_t time_ms;
    uint32_t job_id;
    int sample;
    char line[B_LINE];
} packet_t;

static QueueHandle_t ctrl_q,net_tx_q,link_q,adc_q,screen_q;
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
    ESP_ERROR_CHECK(nvs_open("miat_b",NVS_READWRITE,&store));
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
    ESP_ERROR_CHECK(esp_netif_str_to_ip4(B_IP,&ip.ip));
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

// A31：只有 net_io 管理 socket 和 Wi-Fi 重連。重新入網後先持久化代號再送 HB。
static void net_io(void *arg)
{
    (void)arg;
    struct sockaddr_in local=address(B_IP,B_PORT);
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
                printf("[B] Wi-Fi lost; Reconnecting.\n");
        }
        if (!associated) {
            if (clock_ms()>=try_at) {
                esp_err_t r=esp_wifi_connect();
                try_at=r==ESP_OK?INT64_MAX:clock_ms()+2000;
                if (r!=ESP_OK) printf("[B] connect: %s\n",esp_err_to_name(r));
            }
            vTaskDelay(1);
            continue;
        }
        if (fd<0) {
            if (clock_ms()<try_at || !esp_netif_is_netif_up(sta)) { vTaskDelay(1);continue; }
            esp_netif_ip_info_t actual={0};
            if (esp_netif_get_ip_info(sta,&actual)!=ESP_OK || actual.ip.addr!=local.sin_addr.s_addr) {
                printf("[B] waiting for static address %s\n",B_IP);
                try_at=clock_ms()+1000;
                vTaskDelay(1);
                continue;
            }
            fd=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
            if (fd<0 || bind(fd,(struct sockaddr *)&local,sizeof local)<0) {
                printf("[B] socket/bind errno=%d\n",errno);
                if (fd>=0) close(fd);
                fd=-1;
                try_at=clock_ms()+1000;
                vTaskDelay(1);
                continue;
            }
            atomic_store(&live_epoch,epoch);
            printf("[B] LINK UP ssid=%s ip=%s:%d epoch=%" PRIu32 "\n",
                   LIGHTING_SSID,B_IP,B_PORT,epoch);
        }
        for (int i=0;i<6 && atomic_load(&live_epoch)==epoch;i++) {
            packet_t in={.epoch=epoch};
            struct sockaddr_in src={0};
            socklen_t len=sizeof src;
            int n=recvfrom(fd,in.line,sizeof in.line,MSG_DONTWAIT,(struct sockaddr *)&src,&len);
            if (n<0) {
                if (errno!=EAGAIN && errno!=EWOULDBLOCK && errno!=EINTR) {
                    printf("[B] recv errno=%d. Reopening socket.\n",errno);
                    atomic_store(&live_epoch,0);
                    close(fd);
                    fd=-1;
                    try_at=clock_ms()+500;
                }
                break;
            }
            if (src.sin_addr.s_addr!=c.sin_addr.s_addr || src.sin_port!=c.sin_port ||
                n<1 || n>=B_LINE || memchr(in.line,0,n)) continue;
            in.line[n]=0;
            in.time_ms=clock_ms();
            if (xQueueSend(ctrl_q,&in,0)!=pdPASS) atomic_fetch_add(&drops,1);
        }
        packet_t tx;
        for (int i=0;fd>=0 && i<6 && xQueueReceive(net_tx_q,&tx,0)==pdTRUE;i++) {
            if (tx.epoch!=atomic_load(&live_epoch) || clock_ms()>=tx.time_ms) continue;
            int n=(int)strlen(tx.line);
            if (sendto(fd,tx.line,n,MSG_DONTWAIT,(struct sockaddr *)&c,sizeof c)!=n) {
                printf("[B] send errno=%d\n",errno);
                atomic_fetch_add(&drops,1);
            } else {
                printf("[B] TX %s\n",tx.line);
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

typedef struct {uint32_t epoch,id;} job_t;

// A32. Only this task owns the ADC unit.
static void adc_worker(void *arg)
{
    (void)arg;
    adc_oneshot_unit_handle_t unit=NULL;
    adc_oneshot_unit_init_cfg_t init={.unit_id=ADC_UNIT_1};
    adc_oneshot_chan_cfg_t cfg={.atten=ADC_ATTEN_DB_12,.bitwidth=ADC_BITWIDTH_12};
    esp_err_t err=adc_oneshot_new_unit(&init,&unit);
    if (err==ESP_OK) err=adc_oneshot_config_channel(unit,ADC_CHANNEL_3,&cfg);
    if (err!=ESP_OK) printf("[B] ADC init failed: %s\n",esp_err_to_name(err));
    unsigned groups=0;
    for (;;) {
        job_t job;
        if (xQueueReceive(adc_q,&job,portMAX_DELAY)!=pdTRUE) continue;
        packet_t evt={.epoch=job.epoch,.job_id=job.id,.sample=-1};
        if (job.epoch!=atomic_load(&live_epoch)) continue;
        vTaskDelay(pdMS_TO_TICKS(200)+1);
        int sum=0;
        bool valid=err==ESP_OK;
        for (int i=0;valid && i<10;i++) {
            int raw;
            if (job.epoch!=atomic_load(&live_epoch) ||
                adc_oneshot_read(unit,ADC_CHANNEL_3,&raw)!=ESP_OK || raw<0 || raw>4095) {
                valid=false;
                break;
            }
            sum+=raw;
            if (i<9) vTaskDelay(pdMS_TO_TICKS(10)?pdMS_TO_TICKS(10):1);
        }
        if (valid) evt.sample=sum/10;
        evt.time_ms=clock_ms();
        if (xQueueSend(ctrl_q,&evt,0)!=pdPASS) atomic_fetch_add(&drops,1);
        printf("[B] id=%" PRIu32 " ADC=%d T=%d groups=%u\n",job.id,evt.sample,LIGHT_THRESHOLD,++groups);
    }
}

static void tft_worker(void *arg)
{
    (void)arg;
    screen_t view;
    for (;;) {
        if (xQueueReceive(screen_q,&view,portMAX_DELAY)!=pdTRUE) continue;
        panel_run(&view);
        printf("[B] %s | %s | %s | %s\n",view.rows[2],view.rows[3],view.rows[6],view.rows[7]);
    }
}

// A31/A33/A34. PREP, VERIFY, STATE and ADC completions are serialized here.
static void sense_ctrl(void *arg)
{
    (void)arg;
    sense_t s={.adc=-1};
    screen_t old={0};
    int64_t next_hb=0;
    unsigned lost=0;
    for (;;) {
        int64_t now=clock_ms();
        uint32_t epoch=atomic_load(&live_epoch);
        if (epoch!=s.epoch) { sense_reset(&s,epoch); next_hb=0; }
        sense_tick(&s,now);
        if (epoch && now>=next_hb) {
            char line[B_LINE];
            snprintf(line,sizeof line,"HB B %" PRIu32 " %" PRId64,epoch,now);
            schedule_packet(line,epoch,now+450);
            next_hb=now+1000;
        }
        s.held=read_key('B',now);
        screen_t view;
        sense_view(&s,&view);
        if (memcmp(&old,&view,sizeof view)!=0) {
            if (xQueueOverwrite(screen_q,&view)!=pdPASS) atomic_fetch_add(&drops,1);
            else {
                old=view;
                printf("[BSTAT] %s %" PRIu32 " %u %u %u %d %d\n","DEMO",s.id,
                       (unsigned)s.verify_count,(unsigned)s.drop_count,(unsigned)(s.stage==COMPLETE),
                       s.adc,LIGHT_THRESHOLD);
            }
        }
        unsigned current=atomic_load(&drops);
        if (current!=lost) { lost=current; printf("[B] dropped=%u\n",lost); }
        packet_t p;
        if (xQueueReceive(ctrl_q,&p,pdMS_TO_TICKS(20))!=pdTRUE) continue;
        if (!epoch || p.epoch!=epoch || atomic_load(&live_epoch)!=epoch) continue;
        char reply[B_LINE]={0};
        now=clock_ms();
        sense_tick(&s,now);
        if (p.job_id) {
            sense_sample(&s,epoch,p.job_id,p.sample,reply);
        } else if (sense_rx(&s,p.line,p.time_ms,now,reply)) {
            job_t job={epoch,s.id};
            if (xQueueSend(adc_q,&job,0)!=pdPASS) {
                atomic_fetch_add(&drops,1);
                sense_sample(&s,epoch,s.id,-1,reply);
            }
        }
        if (*reply && omit_b(&s,reply,read_key('B',clock_ms()))) continue;
        if (*reply) {
            int64_t end=p.time_ms+900;
            if (p.job_id && s.deadline<end) end=s.deadline;
            schedule_packet(reply,epoch,end);
        }
    }
}
void app_main(void)
{
    init_key();
    printf("\n[B] START GPIO4 ADC1_CH3 T=%d TFT=%d\n",LIGHT_THRESHOLD,USE_ILI9341);
    ESP_ERROR_CHECK(nvs_flash_init());
    ctrl_q=xQueueCreate(16,sizeof(packet_t));
    net_tx_q=xQueueCreate(8,sizeof(packet_t));
    link_q=xQueueCreate(1,sizeof(int32_t));
    adc_q=xQueueCreate(1,sizeof(job_t));
    screen_q=xQueueCreate(1,sizeof(screen_t));
    if (!ctrl_q || !net_tx_q || !link_q || !adc_q || !screen_q) abort();
    wifi_start();
    if (xTaskCreate(sense_ctrl,"sense_ctrl",6144,NULL,6,NULL)!=pdPASS) abort();
    if (xTaskCreate(net_io,"net_io",6144,NULL,5,NULL)!=pdPASS) abort();
    if (xTaskCreate(adc_worker,"adc_worker",4096,NULL,4,NULL)!=pdPASS) abort();
    if (xTaskCreate(tft_worker,"tft_worker",5120,NULL,3,NULL)!=pdPASS) abort();
}
