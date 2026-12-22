#include "sense.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(void)
{
    sense_t s={0};
    char out[B_LINE],buf[B_LINE];
    sense_reset(&s,3);
#define RX(msg,ms) (strcpy(buf,msg),sense_rx(&s,buf,ms,ms,out))
    assert(!RX("STATE 2 1 0 IDLE UP UP UNKNOWN NA 0",1));
    assert(!RX("PREP 2 8 ON",5) && !*out);
    assert(!RX("PREP 3 8 ON",8) && !strcmp(out,"READY 3 8"));
    assert(!RX("PREP 3 8 OFF",9) && !*out);
    assert(RX("VERIFY 3 8 ON",15));
    assert(!RX("VERIFY 3 8 ON",16) && !*out);
    sense_sample(&s,3,7,1234,out);
    assert(!*out);
    sense_sample(&s,3,8,2500,out);
    assert(!strcmp(out,"RESULT 3 8 OK ON 2500"));
    assert(!RX("VERIFY 3 8 ON",320) && !strcmp(out,"RESULT 3 8 OK ON 2500"));
    assert(!RX("STATE 2 2 8 OK UP UP ON 2400 1",330) && !s.confirmed);
    assert(!RX("STATE 2 3 8 OK UP UP ON 2500 1",340) && s.confirmed);
    assert(!RX("STATE 2 1 8 OK UP UP ON 2500 1",3250) && s.seen==340);
    sense_tick(&s,3340);
    assert(!s.seen && !s.confirmed);
    assert(!RX("PREP 3 9 OFF",3500) && s.adc<0);
    assert(!RX("PREP 3 9 OFF",4300) && s.deadline==11500);
    assert(!RX("VERIFY 3 9 OFF",11500) && s.stage==EXPIRED);
    assert(!RX("PREP 3 10 OFF",12000));
    assert(RX("VERIFY 3 10 OFF",12100));
    sense_sample(&s,3,10,-1,out);
    assert(!strcmp(out,"RESULT 3 10 SENSOR_ERROR UNKNOWN NA"));
    assert(!RX("PREP 3 11 ON",13000));
    assert(RX("VERIFY 3 11 ON",13100));
    sense_sample(&s,3,11,800,out);
    assert(!strcmp(out,"RESULT 3 11 MISMATCH OFF 800"));
    sense_reset(&s,4);
    assert(!RX("PREP 4 11 OFF",13200) && !*out);
    puts("PASS B sensor logic");
}
