#include "lamp.h"
#include <string.h>
static bool fake(bool on,void *p) { (void)on; ++*(unsigned *)p; return true; }
static bool failed(bool on,void *p) { (void)on; (void)p; return false; }
#define CHECK(x) do { if (!(x)) return __LINE__; } while(0)
#define TEST(line,now) lamp_set(&s,line,now,fake,&count,done)
int lamp_selftest(void)
{
    unsigned count=0;
    lamp_t s={.epoch=7};
    char done[A_LINE];
    CHECK(TEST("SET 7 27 ON 18000",19999)==LAMP_APPLY);
    CHECK(!strcmp(done,"DONE 7 27 ON") && s.on && count==1);
    CHECK(TEST("SET 7 27 ON 18000",20500)==LAMP_RESEND);
    CHECK(!strcmp(done,"DONE 7 27 ON") && count==1);
    CHECK(TEST("SET 7 27 OFF 20000",20500)==LAMP_CONFLICT && !*done);
    CHECK(TEST("SET 7 26 OFF 20000",20500)==LAMP_OLD_ID && !*done);
    CHECK(TEST("SET 6 28 OFF 20000",20500)==LAMP_WRONG_SESSION && !*done);
    CHECK(TEST("SET 7 28 OFF 18500",20500)==LAMP_EXPIRED && !*done);
    CHECK(TEST("SET 7 28 OFF 20501",20500)==LAMP_FUTURE && !*done);
    CHECK(TEST("SET 7 28 OFF 20450 x",20500)==LAMP_FORMAT && !*done);
    CHECK(TEST("SET 7 4294967296 ON 20450",20500)==LAMP_FORMAT && !*done);
    CHECK(lamp_set(&s,"SET 7 28 OFF 20500",20500,failed,NULL,done)==LAMP_GPIO_ERROR);
    CHECK(!*done && s.on && s.last_id==27 && count==1);
    CHECK(TEST("SET 7 28 OFF 20500",20500)==LAMP_APPLY);
    CHECK(!strcmp(done,"DONE 7 28 OFF") && !s.on && s.writes==2 && count==2);
    s.epoch=8; s.session_floor=s.last_id;
    CHECK(TEST("SET 8 28 OFF 20500",20500)==LAMP_OLD_ID && !*done);
    CHECK(TEST("SET 8 29 ON 20500",20500)==LAMP_APPLY && count==3);
    return 0;
}
