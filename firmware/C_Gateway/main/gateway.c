// v2.2 C 板控制器。只有 gateway_ctrl 可呼叫 gw_step，時間均為本地單調毫秒。
#include "gateway.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

static const char *const names[] = {
    "IDLE","WAIT_READY","WAIT_FRESH","WAIT_DONE","WAIT_RESULT",
    "OK","MISMATCH","SENSOR_ERROR","READY_TIMEOUT","FRESH_TIMEOUT",
    "DONE_TIMEOUT","RESULT_TIMEOUT","RESTART","OFFLINE","QUEUE_FULL"
};
static inline bool eq(const char *x, const char *y) { return strcmp(x,y)==0; }
static const char *light(bool on) { return on ? "ON" : "OFF"; }
static bool active(const gateway_t *g) { return g->phase>=WAIT_READY && g->phase<=WAIT_RESULT; }
static bool up(const heartbeat_t *h, int64_t t) { return h->epoch && t-h->seen < 3000; }
static int64_t earlier(int64_t x, int64_t y) { return x<y ? x : y; }

// 嚴格檢查 ASCII、單一空白及無號數值，拒絕溢位或帶符號欄位。
static int split(char *s, char **fields)
{
    int n=1;
    fields[0]=s;
    if (!*s || *s==' ') return 0;
    for (; *s; s++) {
        if (*s==' ') {
            if (!s[1] || s[1]==' ' || n>=6) return 0;
            *s=0;
            fields[n++]=s+1;
        } else if (*s<'!' || *s>'~') return 0;
    }
    return n;
}
static bool number(const char *s, uint64_t limit, uint64_t *out)
{
    uint64_t x=0;
    if (!*s) return false;
    for (;*s;s++) {
        if (*s<'0'||*s>'9') return false;
        unsigned y=*s-'0';
        if (x>(limit-y)/10) return false;
        x=x*10+y;
    }
    *out=x;
    return true;
}

static void publish(gateway_t *g, int64_t now)
{
    frame_t msg={.dst=PC,.expires=now+1000};
    char adc[12]="NA";
    if (g->adc>=0) snprintf(adc,sizeof adc,"%d",g->adc);
    snprintf(msg.line,sizeof msg.line,"STATE %" PRIu32 " %" PRIu64 " %" PRIu32 " %s %s %s %s %s %u",
             g->boot,++g->seq,g->id,names[g->phase],g->a_up?"UP":"DOWN",
             g->b_up?"UP":"DOWN",g->adc<0?"UNKNOWN":light(g->measured),adc,(unsigned)g->sent);
    if (!g->output(&msg,g->context)) g->dropped++;
    msg.dst=NODE_B;
    if (!g->output(&msg,g->context)) g->dropped++;
    g->next_state=now+1000;
}

static void advance(gateway_t *g, phase_t phase, int64_t now)
{
    if (++g->generation==0) ++g->generation;
    g->phase=phase;
    g->started=now;
    g->deadline=now+(phase==WAIT_FRESH?1500:2000);
    g->retry_at=now+1000;
    g->retried=false;
    if (phase!=WAIT_READY && phase!=WAIT_DONE && phase!=WAIT_RESULT) return;
    int64_t end=earlier(g->deadline, earlier(g->a.seen+3000,g->b.seen+3000));
    g->pending=(frame_t){.dst=phase==WAIT_DONE?NODE_A:NODE_B,
                         .generation=g->generation,.expires=end};
    if (phase==WAIT_DONE) {
        g->fresh_until=g->a.seen+500;
        snprintf(g->pending.line,LINE_CAP,"SET %" PRIu32 " %" PRIu32 " %s %" PRIu64,
                 g->a.epoch,g->id,light(g->on),g->a.stamp);
    } else {
        snprintf(g->pending.line,LINE_CAP,"%s %" PRIu32 " %" PRIu32 " %s",
                 phase==WAIT_READY?"PREP":"VERIFY",g->b.epoch,g->id,light(g->on));
    }
    frame_t first=g->pending;
    if (phase==WAIT_DONE) first.expires=earlier(first.expires,g->fresh_until);
    if (!g->output(&first,g->context)) {
        g->dropped++;
        g->phase=QUEUE_FULL;
    } else if (phase==WAIT_DONE) {
        // sent 表示已交付網路任務，無法證明 A 已執行。
        g->sent=true;
        g->guard=now+2000;
    }
}

void gw_init(gateway_t *g,uint32_t boot,int64_t now,output_fn out,void *context)
{
    *g=(gateway_t){.boot=boot,.guard=now+2000,.adc=-1,.generation=1,
                    .output=out,.context=context};
    publish(g,now);
}

static bool heartbeat(heartbeat_t *h, char **v, int64_t at)
{
    uint64_t e,t;
    if (!number(v[2],UINT32_MAX,&e) || !e || !number(v[3],INT64_MAX,&t)) return false;
    if (e<h->epoch || (e==h->epoch && t<=h->stamp) || at<h->seen) return false;
    bool changed=h->epoch && e!=h->epoch;
    *h=(heartbeat_t){.epoch=(uint32_t)e,.stamp=t,.seen=at};
    return changed;
}

void gw_step(gateway_t *g,peer_t src,const char *line,int64_t at,int64_t now)
{
    char buf[LINE_CAP], *v[6];
    int n=0;
    if (line && strlen(line)<sizeof buf && at<=now && at>=0) {
        strcpy(buf,line);
        n=split(buf,v);
    }
    phase_t old=g->phase;
    uint32_t old_id=g->id;
    bool changed=false;
    bool gap=active(g) && ((at>=g->a.seen+3000)||(at>=g->b.seen+3000));
    if (n==4 && eq(v[0],"HB")) {
        if (src==NODE_A && eq(v[1],"A")) changed=heartbeat(&g->a,v,at);
        if (src==NODE_B && eq(v[1],"B")) changed=heartbeat(&g->b,v,at);
    }
    bool a=up(&g->a,now), b=up(&g->b,now);
    bool update=(a!=g->a_up || b!=g->b_up);
    g->a_up=a;
    g->b_up=b;

    // 先處理換代、斷線、到期，再接受回覆。嚴格拒絕過去階段的封包。
    uint64_t epoch=0,id=0,raw=0;
    bool valid=n>=3 && number(v[1],UINT32_MAX,&epoch) && number(v[2],UINT32_MAX,&id) && id>0;
    if (active(g) && changed) {
        advance(g,RESTART,now);
    } else if (active(g) && (!a||!b||gap)) {
        advance(g,OFFLINE,now);
    } else if (active(g) && now>=g->deadline) {
        phase_t result=g->phase==WAIT_READY?READY_TIMEOUT:g->phase==WAIT_FRESH?FRESH_TIMEOUT:
                       g->phase==WAIT_DONE?DONE_TIMEOUT:RESULT_TIMEOUT;
        advance(g,result,now);
    } else if (!active(g) && src==PC && n==4 && valid && eq(v[0],"REQ") &&
               epoch==g->boot && id>g->id && (eq(v[3],"ON")||eq(v[3],"OFF")) &&
               at>=g->guard && at>=g->started) {
        g->id=(uint32_t)id;
        g->on=eq(v[3],"ON");
        g->sent=false;
        g->adc=-1;
        advance(g,a&&b?WAIT_READY:OFFLINE,now);
    } else if (g->phase==WAIT_FRESH && now-g->a.seen<500) {
        advance(g,WAIT_DONE,now);
    } else if (active(g) && valid && id==g->id && at>=g->started) {
        if (g->phase==WAIT_READY && src==NODE_B && epoch==g->b.epoch &&
            n==3 && eq(v[0],"READY")) {
            advance(g,now-g->a.seen<500?WAIT_DONE:WAIT_FRESH,now);
        } else if (g->phase==WAIT_DONE && src==NODE_A && epoch==g->a.epoch &&
                   n==4 && eq(v[0],"DONE") && eq(v[3],light(g->on))) {
            advance(g,WAIT_RESULT,now);
        } else if (g->phase==WAIT_RESULT && src==NODE_B && epoch==g->b.epoch &&
                   n==6 && eq(v[0],"RESULT")) {
            if (eq(v[3],"SENSOR_ERROR") && eq(v[4],"UNKNOWN") && eq(v[5],"NA")) {
                advance(g,SENSOR_ERROR,now);
            } else if ((eq(v[4],"ON")||eq(v[4],"OFF")) && number(v[5],4095,&raw)) {
                bool match=eq(v[4],light(g->on));
                if (eq(v[3],match?"OK":"MISMATCH")) {
                    g->measured=eq(v[4],"ON");
                    g->adc=(int)raw;
                    advance(g,match?OK_LIGHT:MISMATCH,now);
                }
            }
        }
    }
    if (active(g) && g->phase!=WAIT_FRESH && !g->retried && now>=g->retry_at) {
        g->retried=true;
        g->pending.expires=earlier(g->deadline,earlier(g->a.seen+3000,g->b.seen+3000));
        if (!g->output(&g->pending,g->context)) g->dropped++;
    }
    if (old!=g->phase || old_id!=g->id || update || now>=g->next_state) publish(g,now);
}

int64_t gw_wait(const gateway_t *g,int64_t now)
{
    int64_t wake=g->next_state;
    if (g->a_up) wake=earlier(wake,g->a.seen+3000);
    if (g->b_up) wake=earlier(wake,g->b.seen+3000);
    if (active(g)) {
        wake=earlier(wake,g->deadline);
        if (!g->retried && g->phase!=WAIT_FRESH) wake=earlier(wake,g->retry_at);
    }
    return wake>now?wake-now:0;
}
