#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "settings.h"
#ifndef SENSOR_DEMO
#define SENSOR_DEMO 0
#endif
enum { B_LINE=128 };
typedef enum { EMPTY, PREPARED, SAMPLING, COMPLETE, EXPIRED } stage_t;
typedef struct {
    uint32_t epoch,id,boot,remote_id;
    uint64_t seq;
    int64_t seen,deadline;
    stage_t stage;
    int adc;
    bool on,confirmed,a_up,b_up,sent;
    uint8_t verify_count,drop_count,ready_count,test;
    bool held;
    char result[80],phase[20];
} sense_t;
typedef struct {
    char rows[8][26];
    bool good,warning,ack,bad,drop;
} screen_t;
void panel_run(const screen_t *view);
void sense_reset(sense_t *s, uint32_t epoch);
void sense_tick(sense_t *s,int64_t now);
bool sense_rx(sense_t *s,char *line,int64_t at,int64_t now,char tx[B_LINE]);
void sense_sample(sense_t *s,uint32_t epoch,uint32_t id,int value,char tx[B_LINE]);
void sense_view(const sense_t *s,screen_t *out);
