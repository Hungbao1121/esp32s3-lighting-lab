#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "gateway.h"

static bool drop_commands(const frame_t *f,void *ctx)
{
    (void)ctx;
    return f->generation==0;
}
int main(void)
{
    int result=gateway_selftest();
    if (result) { fprintf(stderr,"failed at line %d\n",result);return 1; }
    gateway_t g;
    gw_init(&g,3,0,drop_commands,NULL);
    assert(gw_wait(&g,0)==1000);
    gw_step(&g,NODE_B,"HB A 3 77",1,1);
    assert(!g.a_up);
    gw_step(&g,NODE_B,"HB B 3 77",100,100);
    gw_step(&g,NODE_A,"HB A 1 100",101,101);
    gw_step(&g,PC,"REQ 3 27 ON",1999,1999);
    assert(!g.id);
    gw_step(&g,PC,"REQ 2 27 ON",2000,2000);
    gw_step(&g,PC,"REQ 3 4294967296 ON",2000,2000);
    gw_step(&g,PC,"REQ 3 27 ON extra",2000,2000);
    assert(!g.id);
    gw_step(&g,PC,"REQ 3 27 ON",2100,2100);
    assert(g.dropped==1 && !g.sent && g.phase==QUEUE_FULL);
    puts("Host gateway tests PASS");
    return 0;
}
