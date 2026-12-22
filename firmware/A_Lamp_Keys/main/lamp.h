#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { A_LINE=96 };
typedef struct {
    uint32_t epoch, last_id, session_floor, writes;
    bool on;
} lamp_t;
typedef enum {
    LAMP_APPLY, LAMP_RESEND, LAMP_WRONG_SESSION, LAMP_OLD_ID, LAMP_CONFLICT,
    LAMP_EXPIRED, LAMP_FUTURE, LAMP_FORMAT, LAMP_GPIO_ERROR
} decision_t;
typedef bool (*lamp_output_t)(bool on,void *ctx);
const char *decision_name(decision_t d);
decision_t lamp_set(lamp_t *s,const char *line,uint64_t now,lamp_output_t write_pin,
                    void *ctx,char done[A_LINE]);
int lamp_selftest(void);
