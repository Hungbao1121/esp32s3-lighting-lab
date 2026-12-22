// 純記憶體測試。此處的回覆不進入實體 socket 或 UART。
#include "gateway.h"
#include <stdio.h>
#include <string.h>

typedef struct { unsigned commands; char cmd[LINE_CAP], state[LINE_CAP]; } capture_t;
static bool capture(const frame_t *f, void *ctx)
{
    capture_t *c=ctx;
    if(f->generation) { c->commands++; strcpy(c->cmd,f->line); }
    else if (f->dst==PC) strcpy(c->state,f->line);
    return true;
}
#define STEP(t,s,x) gw_step(&g,s,x,t,t)
#define REQUIRE(test) do { if (!(test)) return __LINE__; } while(0)
#define START() do { c=(capture_t){0};gw_init(&g,3,0,capture,&c); \
    STEP(2100,NODE_A,"HB A 7 18000");STEP(2110,NODE_B,"HB B 9 16000"); \
    STEP(2200,PC,"REQ 3 27 ON"); } while(0)
#define READY() STEP(2250,NODE_B,"READY 9 27")
#define DONE() STEP(2300,NODE_A,"DONE 7 27 ON")
int gateway_selftest(void)
{
    gateway_t g;
    capture_t c={0};
    gw_init(&g,3,0,capture,&c);
    STEP(2100,PC,"REQ 3 1 ON");
    REQUIRE(g.phase==OFFLINE && !g.sent && !c.commands);
    START();
    REQUIRE(g.phase==WAIT_READY && !strcmp(c.cmd,"PREP 9 27 ON"));
    STEP(2210,NODE_B,"READY 8 27");STEP(2220,NODE_B,"READY 9 26");
    REQUIRE(g.phase==WAIT_READY && !g.sent);
    READY();
    REQUIRE(g.phase==WAIT_DONE && g.sent && !strcmp(c.cmd,"SET 7 27 ON 18000"));
    STEP(2260,NODE_B,"READY 9 27");STEP(2270,NODE_A,"DONE 7 27 OFF");
    REQUIRE(c.commands==2 && g.phase==WAIT_DONE);
    DONE();
    REQUIRE(!strcmp(c.cmd,"VERIFY 9 27 ON"));
    STEP(2400,NODE_B,"RESULT 9 27 OK OFF 20");
    STEP(2500,NODE_B,"RESULT 9 27 OK ON 4096");
    REQUIRE(g.phase==WAIT_RESULT);
    STEP(2600,NODE_B,"RESULT 9 27 OK ON 2480");
    REQUIRE(g.phase==OK_LIGHT && g.adc==2480 && strstr(c.state," 27 OK UP UP ON 2480 1"));
    START();READY();DONE();STEP(2600,NODE_B,"RESULT 9 27 MISMATCH OFF 650");
    REQUIRE(g.phase==MISMATCH && g.adc==650);
    START();READY();DONE();STEP(2600,NODE_B,"RESULT 9 27 SENSOR_ERROR UNKNOWN NA");
    REQUIRE(g.phase==SENSOR_ERROR && g.adc<0);
    START(); STEP(3200,TICK,NULL); STEP(4100,TICK,NULL); STEP(4200,NODE_B,"READY 9 27");
    REQUIRE(c.commands==2 && !g.sent && g.phase==READY_TIMEOUT);
    START();READY();STEP(3100,NODE_A,"HB A 7 19000");STEP(3250,TICK,NULL);
    REQUIRE(!strcmp(c.cmd,"SET 7 27 ON 18000") && c.commands==3);
    STEP(4250,TICK,NULL); REQUIRE(g.sent && g.phase==DONE_TIMEOUT);
    START();READY();DONE();STEP(3300,TICK,NULL);STEP(4300,TICK,NULL);
    REQUIRE(g.phase==RESULT_TIMEOUT && c.commands==4 && g.sent);
    START();STEP(2600,NODE_B,"READY 9 27");REQUIRE(g.phase==WAIT_FRESH);
    STEP(3000,NODE_A,"HB A 7 19000"); REQUIRE(g.phase==WAIT_DONE && g.sent);
    START();STEP(2600,NODE_B,"READY 9 27");STEP(4100,TICK,NULL);
    REQUIRE(g.phase==FRESH_TIMEOUT && !g.sent);
    START();READY();STEP(2270,NODE_A,"HB A 8 100"); REQUIRE(g.phase==RESTART && g.sent);
    STEP(2300,PC,"REQ 3 28 OFF"); REQUIRE(g.id==27);
    START();STEP(3100,NODE_A,"HB A 7 18000");STEP(5100,TICK,NULL);
    REQUIRE(!g.a_up);
    return 0;
}
