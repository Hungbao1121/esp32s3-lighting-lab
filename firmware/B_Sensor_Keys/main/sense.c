#include "sense.h"
#include <stdio.h>
#include <string.h>
#include <inttypes.h>
_Static_assert(LIGHT_THRESHOLD>0 && LIGHT_THRESHOLD<4095,"Check ADC threshold");
#define EQ(a,b) (strcmp((a),(b))==0)

static int split(char *p,char **v)
{
    if (!*p || *p==' ') return 0;
    int n=1;
    v[0]=p;
    while (*p) {
        if (*p==' ') {
            if (n==10 || !p[1] || p[1]==' ') return 0;
            *p=0; v[n++]=p+1;
        } else if (*p<33 || *p>126) return 0;
        p++;
    }
    return n;
}

static bool number(const char *p,uint64_t limit,uint64_t *out)
{
    uint64_t x=0;
    if (!*p) return false;
    while (*p) {
        unsigned d=(unsigned)(*p++-'0');
        if (d>9 || x>(limit-d)/10) return false;
        x=x*10+d;
    }
    *out=x;
    return true;
}

void sense_reset(sense_t *s,uint32_t epoch)
{
    // Retain the command floor and STATE ordering across a Wi-Fi interruption.
    *s=(sense_t){.epoch=epoch,.id=s->id,.boot=s->boot,.seq=s->seq,.adc=-1};
}

void sense_tick(sense_t *s,int64_t now)
{
    if (s->seen && now-s->seen>=3000) {
        s->seen=0;
        s->confirmed=false;
        if (s->stage==PREPARED || s->stage==SAMPLING) s->stage=EXPIRED;
    }
    if ((s->stage==PREPARED || s->stage==SAMPLING) && now>=s->deadline) s->stage=EXPIRED;
}

static const char *status(const sense_t *s)
{
    if (s->stage!=COMPLETE) {
        static const char *const stages[]={"IDLE","WAIT VERIFY","SAMPLING","","EXPIRED"};
        return stages[s->stage];
    }
    if (s->adc<0) return "SENSOR_ERROR";
    return ((s->adc>=LIGHT_THRESHOLD)==s->on)?"OK":"MISMATCH";
}
static const char *light(const sense_t *s)
{
    return s->adc<0?"UNKNOWN":s->adc>=LIGHT_THRESHOLD?"ON":"OFF";
}
static void read_state(sense_t *s,char **v,int64_t at,int64_t now)
{
    uint64_t boot,seq,id,adc;
    if (!number(v[1],UINT32_MAX,&boot) || !boot || !number(v[2],UINT64_MAX,&seq) ||
        !seq || !number(v[3],UINT32_MAX,&id) || boot<s->boot ||
        (s->boot==boot && seq<=s->seq) || now-at>=3000 ||
        strlen(v[4])>=sizeof s->phase || !(EQ(v[5],"UP")||EQ(v[5],"DOWN")) ||
        !(EQ(v[6],"UP")||EQ(v[6],"DOWN")) || !(EQ(v[9],"0")||EQ(v[9],"1"))) return;
    bool valid=(EQ(v[7],"ON")||EQ(v[7],"OFF")) && number(v[8],4095,&adc);
    if (!valid && !(EQ(v[7],"UNKNOWN")&&EQ(v[8],"NA"))) return;
    if (s->boot && boot!=s->boot) sense_reset(s,s->epoch);
    s->boot=(uint32_t)boot;
    s->seq=seq;
    s->remote_id=(uint32_t)id;
    s->seen=at;
    s->a_up=EQ(v[5],"UP"); s->b_up=EQ(v[6],"UP"); s->sent=EQ(v[9],"1");
    strcpy(s->phase,v[4]);
    s->confirmed=s->stage==COMPLETE && id==s->id && EQ(v[4],status(s)) &&
        EQ(v[7],light(s)) && EQ(v[9],"1") && (valid?(int)adc:-1)==s->adc;
}

// Returns true exactly once when a new ADC job is required.
bool sense_rx(sense_t *s,char *line,int64_t at,int64_t now,char tx[B_LINE])
{
    tx[0]=0;
    sense_tick(s,now);
    if (!s->epoch || at>now) return false;
    char *v[10];
    int n=split(line,v);
    if (n==10 && EQ(v[0],"STATE")) { read_state(s,v,at,now); return false; }
    uint64_t e,id;
    if (n!=4 || !number(v[1],UINT32_MAX,&e) || e!=s->epoch ||
        !number(v[2],UINT32_MAX,&id) || !id || id<s->id || now-at>=2000 ||
        !(EQ(v[3],"ON")||EQ(v[3],"OFF"))) return false;
    bool on=EQ(v[3],"ON");
    if (id==s->id && (s->stage==EMPTY || s->on!=on || s->stage==EXPIRED)) return false;
    if (EQ(v[0],"PREP")) {
        if (id>s->id) {
            s->verify_count=0; s->drop_count=0; s->ready_count=0; s->test=0;
            s->id=(uint32_t)id; s->on=on; s->confirmed=false; s->adc=-1;
            s->result[0]=0; s->stage=PREPARED; s->deadline=at+8000;
        }
        snprintf(tx,B_LINE,"READY %" PRIu32 " %" PRIu32,s->epoch,s->id);
    } else if (EQ(v[0],"VERIFY") && id==s->id) {
        if (s->verify_count<255) ++s->verify_count;
        if (s->stage==COMPLETE) strcpy(tx,s->result);
        if (s->stage==PREPARED) { s->stage=SAMPLING; s->deadline=at+2000; return true; }
    }
    return false;
}

void sense_sample(sense_t *s,uint32_t epoch,uint32_t id,int value,char tx[B_LINE])
{
    tx[0]=0;
    if (s->stage!=SAMPLING || s->epoch!=epoch || s->id!=id) return;
    s->stage=COMPLETE;
    s->adc=value>=0 && value<=4095?value:-1;
    char reading[12]="NA";
    if (s->adc>=0) snprintf(reading,sizeof reading,"%d",s->adc);
    snprintf(s->result,sizeof s->result,"RESULT %" PRIu32 " %" PRIu32 " %s %s %s",
        epoch,id,status(s),light(s),reading);
    strcpy(tx,s->result);
}

void sense_view(const sense_t *s,screen_t *out)
{
    memset(out,0,sizeof *out);
    char (*r)[26]=out->rows;
    bool current=s->seen && s->id && s->id==s->remote_id && s->stage!=EMPTY;
    snprintf(r[0],26,"B %s   WIFI %s",s->held?"HELD":"KEYS",s->epoch?"UP":"DOWN");
    if (!s->seen) strcpy(r[1],"C STATE MISSING");
    else snprintf(r[1],26,"A %s  B %s  SET %s",s->a_up?"UP":"DOWN",s->b_up?"UP":"DOWN",
                  current?(s->sent?"1":"0"):"NA");
    if (s->stage==EMPTY) strcpy(r[2],"WAIT COMMAND");
    else snprintf(r[2],26,"#%" PRIu32 "  TARGET %s",s->id,s->on?"ON":"OFF");
    snprintf(r[3],26,"LIGHT %s   %s",light(s),s->stage==COMPLETE?"LOCAL":"");
    if (s->adc<0) snprintf(r[4],26,"ADC NA   TH %d",LIGHT_THRESHOLD);
    else snprintf(r[4],26,"ADC %u   TH %d",(unsigned)s->adc%4096,LIGHT_THRESHOLD);
    if (s->test==3)
        snprintf(r[5],26,"T3 READY %u   DROP %u",(unsigned)s->ready_count,(unsigned)s->drop_count);
    else snprintf(r[5],26,"%sVERIFY %u   DROP %u",s->test==5?"T5 ":"",(unsigned)s->verify_count,(unsigned)s->drop_count);
    if (current && (EQ(s->phase,"DONE_TIMEOUT") || EQ(s->phase,"READY_TIMEOUT")))
        strcpy(r[6],"B NO MEASUREMENT");
    else snprintf(r[6],26,"B %s",status(s));
    if (!s->seen) strcpy(r[7],"C NO SIGNAL");
    else if (s->confirmed) strcpy(r[7],"C CONFIRMED");
    else if (s->stage!=EMPTY && !current) strcpy(r[7],"C ID DIFFERENT");
    else if (current && (EQ(s->phase,"OK")||EQ(s->phase,"MISMATCH")||EQ(s->phase,"SENSOR_ERROR")))
        strcpy(r[7],"C UNCONFIRMED");
    else snprintf(r[7],26,"C %.16s",s->phase);
    out->good=s->stage==COMPLETE && EQ(status(s),"OK");
    out->warning=s->stage==EXPIRED || (s->stage==COMPLETE && !out->good);
    out->ack=s->confirmed;
    out->bad=!s->seen || strstr(r[7],"TIMEOUT") || strstr(r[7],"OFFLINE") || strstr(r[7],"UNCONFIRMED") || strstr(r[7],"DIFFERENT");
    out->drop=s->drop_count!=0;
}
