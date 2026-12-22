#pragma once
#include <stdint.h>
#include <stdbool.h>

enum { LINE_CAP=128 };
typedef enum { TICK, PC, NODE_A, NODE_B } peer_t;
typedef enum { IDLE, WAIT_READY, WAIT_FRESH, WAIT_DONE, WAIT_RESULT,
    OK_LIGHT, MISMATCH, SENSOR_ERROR, READY_TIMEOUT, FRESH_TIMEOUT,
    DONE_TIMEOUT, RESULT_TIMEOUT, RESTART, OFFLINE, QUEUE_FULL } phase_t;
typedef struct { uint32_t epoch; uint64_t stamp; int64_t seen; } heartbeat_t;
// generation=0 only for STATE. All command packets carry the current phase token.
typedef struct {
    peer_t dst;
    uint32_t generation;
    int64_t expires;
    char line[LINE_CAP];
} frame_t;
typedef bool (*output_fn)(const frame_t *, void *);
typedef struct {
    uint32_t boot, id, generation;
    uint64_t seq;
    heartbeat_t a,b;
    phase_t phase;
    bool on, sent, retried, a_up, b_up;
    int adc;
    bool measured;
    int64_t deadline, retry_at, next_state, guard, fresh_until, started;
    frame_t pending;
    output_fn output;
    void *context;
    unsigned dropped;
} gateway_t;

void gw_init(gateway_t *g, uint32_t boot, int64_t now, output_fn out, void *context);
void gw_step(gateway_t *g, peer_t src, const char *line, int64_t received, int64_t now);
int64_t gw_wait(const gateway_t *g, int64_t now);
int gateway_selftest(void);
