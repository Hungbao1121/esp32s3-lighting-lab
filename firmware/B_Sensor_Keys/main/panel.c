// Write-only ILI9341, 320 x 240 landscape. Only tft_worker may call this driver.
#include "sense.h"
#if USE_ILI9341
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_attr.h"

static spi_device_handle_t lcd;
static DMA_ATTR uint16_t stripe[2][320];
enum { DC_PIN=9, RESET_PIN=8 };
static bool send_bytes(int data,const void *buf,int len)
{
    spi_transaction_t x={.length=(size_t)len*8,.tx_buffer=buf};
    return gpio_set_level(DC_PIN,data)==ESP_OK && spi_device_polling_transmit(lcd,&x)==ESP_OK;
}
static bool cmd(uint8_t op,const uint8_t *data,int n)
{
    return send_bytes(0,&op,1) && (!n || send_bytes(1,data,n));
}
static bool init_panel(void)
{
    gpio_config_t ctrl={.pin_bit_mask=(1ULL<<DC_PIN)|(1ULL<<RESET_PIN),.mode=GPIO_MODE_OUTPUT};
    spi_bus_config_t bus={.mosi_io_num=11,.miso_io_num=-1,.sclk_io_num=12,
        .quadwp_io_num=-1,.quadhd_io_num=-1,.data4_io_num=-1,.data5_io_num=-1,
        .data6_io_num=-1,.data7_io_num=-1,.max_transfer_sz=sizeof stripe};
    spi_device_interface_config_t dev={.clock_speed_hz=16000000,.mode=0,.spics_io_num=10,.queue_size=1};
    if (gpio_config(&ctrl)!=ESP_OK ||
        spi_bus_initialize(SPI2_HOST,&bus,SPI_DMA_CH_AUTO)!=ESP_OK ||
        spi_bus_add_device(SPI2_HOST,&dev,&lcd)!=ESP_OK) return false;
    if (gpio_set_level(RESET_PIN,0)!=ESP_OK) return false;
    vTaskDelay(pdMS_TO_TICKS(30));
    if (gpio_set_level(RESET_PIN,1)!=ESP_OK) return false;
    vTaskDelay(pdMS_TO_TICKS(150));
    if (!cmd(0x01,NULL,0)) return false;
    vTaskDelay(pdMS_TO_TICKS(150));
    if (!cmd(0xc0,(uint8_t[]){0x23},1) || !cmd(0xc1,(uint8_t[]){0x10},1) ||
        !cmd(0xc5,(uint8_t[]){0x3e,0x28},2) || !cmd(0xc7,(uint8_t[]){0x86},1) ||
        !cmd(0x36,(uint8_t[]){0x28},1) || !cmd(0x3a,(uint8_t[]){0x55},1) ||
        !cmd(0xb1,(uint8_t[]){0,0x18},2) || !cmd(0x11,NULL,0)) return false;
    vTaskDelay(pdMS_TO_TICKS(150));
    return cmd(0x29,NULL,0);
}

// Compact 5x7 alphabet. Bit 4 is the left pixel.
static const uint8_t glyph[96][7]={
 ['#']={10,31,10,10,31,10,10},['_']={0,0,0,0,0,0,31},
 ['0']={14,17,19,21,25,17,14},['1']={4,12,4,4,4,4,14},['2']={14,17,1,2,4,8,31},
 ['3']={30,1,1,14,1,1,30},['4']={2,6,10,18,31,2,2},['5']={31,16,16,30,1,1,30},
 ['6']={6,8,16,30,17,17,14},['7']={31,1,2,4,8,8,8},['8']={14,17,17,14,17,17,14},
 ['9']={14,17,17,15,1,2,12},['A']={14,17,17,31,17,17,17},['B']={30,17,17,30,17,17,30},
 ['C']={15,16,16,16,16,16,15},['D']={30,17,17,17,17,17,30},['E']={31,16,16,30,16,16,31},
 ['F']={31,16,16,30,16,16,16},['G']={14,17,16,23,17,17,14},['H']={17,17,17,31,17,17,17},
 ['I']={14,4,4,4,4,4,14},['J']={7,2,2,2,2,18,12},['K']={17,18,20,24,20,18,17},
 ['L']={16,16,16,16,16,16,31},['M']={17,27,21,21,17,17,17},['N']={17,25,21,19,17,17,17},
 ['O']={14,17,17,17,17,17,14},['P']={30,17,17,30,16,16,16},['Q']={14,17,17,17,21,18,13},
 ['R']={30,17,17,30,20,18,17},['S']={15,16,16,14,1,1,30},['T']={31,4,4,4,4,4,4},
 ['U']={17,17,17,17,17,17,14},['V']={17,17,17,17,17,10,4},['W']={17,17,17,21,21,21,10},
 ['X']={17,17,10,4,10,17,17},['Y']={17,17,10,4,4,4,4},['Z']={31,1,2,4,8,16,31}
};
static uint16_t background(int i) {return i==0?0x126a:i==7?0x1126:0x08e5;}
static uint16_t foreground(int i,const screen_t *v)
{
    if (i==0) return SENSOR_DEMO?0xff8c:0xffff;
    if (i==6) return v->good?0x5fb6:v->warning?0xfba8:0xff8c;
    if (i==7) return v->bad?0xfc09:v->ack?0x5fb6:0xff8c;
    if (i==5 && v->drop) return 0xfc09;
    if (i==4) return 0x67df;
    return i==1||i==5?0xb67b:0xffff;
}
static bool row(int i,const char *text,uint16_t color)
{
    int len=(int)strlen(text);
    int scale=len>17?2:3;
    int base=i*30;
    if (!cmd(0x2a,(uint8_t[]){0,0,1,63},4) ||
        !cmd(0x2b,(uint8_t[]){0,base,0,base+29},4) || !cmd(0x2c,NULL,0)) return false;
    for (int y=0;y<30;y+=2) {
        for (int j=0;j<2;j++) {
            int dy=y+j-(30-7*scale)/2;
            for (int x=0;x<320;x++) {
                uint16_t pixel=background(i);
                if (x>=7 && dy>=0 && dy<7*scale) {
                    int col=(x-7)/scale;
                    int k=col/6;
                    unsigned ch=k<len?(unsigned char)text[k]:0;
                    if (ch<96 && col%6<5 && (glyph[ch][dy/scale]&(16>>(col%6)))) pixel=color;
                }
                stripe[j][x]=__builtin_bswap16(pixel);
            }
        }
        if (!send_bytes(1,stripe,sizeof stripe)) return false;
    }
    return true;
}
void panel_run(const screen_t *v)
{
    static bool initialized,failed;
    static screen_t prev;
    if (failed) return;
    if (!initialized && !init_panel()) failed=true;
    for (int i=0;i<8 && !failed;i++) {
        if (initialized && strcmp(prev.rows[i],v->rows[i])==0 && foreground(i,&prev)==foreground(i,v)) continue;
        uint16_t fg=foreground(i,v);
        if (!row(i,v->rows[i],fg)) failed=true;
    }
    if (failed) puts("[B] TFT driver failed. Using serial output.");
    prev=*v;
    initialized=true;
}
#else
void panel_run(const screen_t *v) { (void)v; }
#endif
