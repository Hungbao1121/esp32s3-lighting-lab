#include "lamp.h"
#include "gateway.h"
#include "sense.h"
#include "demo_policy.h"
#include <assert.h>
bool dropa(lamp_t *s, decision_t d,bool k);
static int writes; static bool led;
static bool apply(bool on,void *ctx){(void)ctx; ++writes;led=on;return true;}
static frame_t frames[100]; static int n,i;
static bool collect(const frame_t *f,void *ctx){(void)ctx;if(f->dst!=PC) frames[n++]=*f; return true;}
int main(void){
 gateway_t g;gw_init(&g,6,0,collect,NULL);
 lamp_t a={.epoch=10};sense_t b={0};sense_reset(&b,13);
 int tests[]={0,2,3,0,4,0,5,6,0,0,6,5,4,3,0};
 for (int j=0;j<(int)(sizeof tests / sizeof tests[0]);j++){
    int test=tests[j],start=3000+j*6000,prior=writes,ap=0,ad=0,bd=0,measures=0;
    bool on=test==4||test==5||test==2||j==0||j==8;
    n=i=0;
    for(int t=start;t<start+5000;t+=10){
      char str[128],reply[B_LINE];
      if(t%1000==0){snprintf(str,128,"HB A 10 %d",t);gw_step(&g,NODE_A,str,t,t);snprintf(str,128,"HB B 13 %d",t);gw_step(&g,NODE_B,str,t,t);}
      if(t==start+100){snprintf(str,128,"REQ 6 %d %s",j+11,on?"ON":"OFF");gw_step(&g,PC,str,t,t);}
      gw_step(&g,TICK,NULL,t,t);
      while(i<n){
        frame_t f=frames[i++];
        if(f.dst==NODE_A){
          decision_t d=lamp_set(&a,f.line,t,apply,NULL,reply);
          assert(reply[0]);++ap;
          if(dropa(&a,d,(test==4||test==6)&&t<start+500)){++ad;continue;}
          gw_step(&g,NODE_A,reply,t,t);
        }else{
          if(sense_rx(&b,f.line,t,t,reply)){
            ++measures;sense_sample(&b,13,b.id,(led && test!=2)?2742:720,reply);
          }
          if(*reply && omit_b(&b,reply,(test==3||test==5)&&t<start+500)){++bd;continue;}
          if(*reply)gw_step(&g,NODE_B,reply,t,t);
        }
      }
    }
    assert(g.phase==(test==2?MISMATCH:test==3?READY_TIMEOUT:test==4?DONE_TIMEOUT:test==5?RESULT_TIMEOUT:OK_LIGHT));
    assert(ap==(test==3?0:(test==4||test==6?2:1)));assert(ad==(test==4?2:test==6?1:0));
    assert(bd==((test==3||test==5)?2:0));
    assert(writes-prior==(test!=3));assert(measures==(test!=3&&test!=4));
    screen_t v;sense_view(&b,&v);
    for(int k=0;k<8;k++)assert(strlen(v.rows[k])<=25);
    if(test)printf("PASS T%d | %s | %s | %s | %s | %s | %s\n",test,v.rows[2],v.rows[3],v.rows[4],v.rows[5],v.rows[6],v.rows[7]);
    if(test==2)assert(led && g.adc==720 && b.adc==720);
    if(test==5)assert(b.adc==2742 && g.adc==-1 && strstr(v.rows[7],"RESULT_TIMEOUT"));
    if(test==6)assert(b.confirmed && !led);
 }
}
