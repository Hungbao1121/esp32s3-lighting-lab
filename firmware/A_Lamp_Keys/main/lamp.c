// v2.2 A22–A24. C 的 SET 使用 A 自己最近一次 HB 的毫秒時間，不比較兩板的時鐘。
#include "lamp.h"
#include <stdio.h>
#include <inttypes.h>
#include <string.h>

const char *decision_name(decision_t d)
{
    static const char *const names[]={"APPLY","RESEND","WRONG_SESSION","OLD_ID",
        "CONFLICT","EXPIRED","FUTURE","FORMAT","GPIO_ERROR"};
    return (unsigned)d<sizeof names/sizeof names[0]?names[d]:"INVALID";
}

static bool get_num(const char **p, uint64_t limit, char end, uint64_t *out)
{
    const char *s=*p;
    if (*s<'0'||*s>'9') return false;
    uint64_t n=0;
    while (*s>='0' && *s<='9') {
        unsigned digit=*s++-'0';
        if (n>(limit-digit)/10) return false;
        n=n*10+digit;
    }
    if (*s!=end) return false;
    *p=s+(end!=0);
    *out=n;
    return true;
}

decision_t lamp_set(lamp_t *s,const char *line,uint64_t now,lamp_output_t write_pin,
                    void *ctx,char done[A_LINE])
{
    done[0]=0;
    if (strncmp(line,"SET ",4)) return LAMP_FORMAT;
    const char *p=line+4;
    uint64_t epoch,id,stamp;
    if (!get_num(&p,UINT32_MAX,' ',&epoch) || !epoch ||
        !get_num(&p,UINT32_MAX,' ',&id) || !id) return LAMP_FORMAT;
    bool on;
    if (!strncmp(p,"ON ",3)) { on=true; p+=3; }
    else if (!strncmp(p,"OFF ",4)) { on=false; p+=4; }
    else return LAMP_FORMAT;
    if (!get_num(&p,INT64_MAX,0,&stamp)) return LAMP_FORMAT;
    if (epoch!=s->epoch) return LAMP_WRONG_SESSION;
    if (id<=s->session_floor || id<s->last_id) return LAMP_OLD_ID;
    decision_t result=LAMP_RESEND;
    if (id==s->last_id) {
        // 遺失 DONE 後補回原結果，不再寫入輸出。僅在同一連線代號內成立。
        if (on!=s->on) return LAMP_CONFLICT;
    } else {
        if (stamp>now) return LAMP_FUTURE;
        if (now-stamp>=2000) return LAMP_EXPIRED;
        if (!write_pin(on,ctx)) return LAMP_GPIO_ERROR;
        s->last_id=(uint32_t)id;
        s->on=on;
        s->writes++;
        result=LAMP_APPLY;
    }
    snprintf(done,A_LINE,"DONE %" PRIu32 " %" PRIu32 " %s",
             s->epoch,s->last_id,s->on?"ON":"OFF");
    return result;
}
