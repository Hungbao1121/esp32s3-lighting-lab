#pragma once
#include "driver/gpio.h"
#include "esp_err.h"
// Standard BOOT is active-low. Never drive this strapping pin.
static void init_key(void)
{
    const gpio_config_t pin = {
        .pin_bit_mask=1ULL << GPIO_NUM_0, .mode=GPIO_MODE_INPUT,
        .pull_up_en=GPIO_PULLUP_ENABLE, .pull_down_en=GPIO_PULLDOWN_DISABLE,
        .intr_type=GPIO_INTR_DISABLE
    };
    ESP_ERROR_CHECK(gpio_config(&pin));
}
static bool read_key(char role,int64_t now)
{
    static int previous=-1, announced=-1;
    static int64_t since, next;
    int down=gpio_get_level(GPIO_NUM_0)==0;
    if (down!=previous) {previous=down; since=now;}
    bool held=down && now-since>=100;
    if ((int)held!=announced || now>=next) {
        printf("[KEY-%c] %u\n",role,(unsigned)held);
        announced=(int)held;
        next=now+1000;
    }
    return held;
}
