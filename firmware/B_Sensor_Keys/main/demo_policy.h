#pragma once
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
// Executed only in the board's controller task. Same (epoch, id) retains its
// original mode even if the user releases BOOT during a retransmission.
typedef struct {
    uint32_t epoch, id;
    unsigned test, received, writes, skipped;
} experiment_t;

#ifdef DEMO_LAMP
static bool omit_done(experiment_t *e, const lamp_t *s, decision_t action, bool held)
{
    if (action != LAMP_APPLY && action != LAMP_RESEND) return false;
    if (s->epoch != e->epoch || s->last_id != e->id)
        *e = (experiment_t){.epoch=s->epoch, .id=s->last_id,
                             .test=held ? (s->on ? 4 : 6) : 0};
    ++e->received;
    if (action == LAMP_APPLY) ++e->writes;
    bool omit = e->test == 4 || (e->test == 6 && e->received == 1);
    if (omit) ++e->skipped;
    printf("[ASTAT] %" PRIu32 " %u %u %u %u %s %s\n", e->id, e->test,
           e->received, e->writes, e->skipped, decision_name(action), omit?"DROP":"ALLOW");
    return omit;
}
#else
static bool omit_b(sense_t *s, const char *reply, bool held)
{
    bool ready = strncmp(reply,"READY ",6)==0;
    bool result = strncmp(reply,"RESULT ",7)==0;
    if (ready && !s->ready_count) s->test=held ? (s->on ? 5 : 3) : 0;
    if (ready && s->ready_count<255) ++s->ready_count;
    bool omit = (ready && s->test==3) || (result && s->test==5 && s->adc>=0);
    if (omit && s->drop_count<255) ++s->drop_count;
    if (omit) printf("[DEMO] DROP %s\n",reply);
    return omit;
}
#endif
