#include "lamp.h"
#define DEMO_LAMP
#include "demo_policy.h"
static experiment_t trial;
bool dropa(lamp_t *s, decision_t d,bool k){return omit_done(&trial,s,d,k);}
