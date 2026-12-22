#include "lamp.h"
#include <stdio.h>
int main(void)
{
    int code=lamp_selftest();
    if(code) { fprintf(stderr,"Failure at selftest.c line %d\n",code); return 1; }
    puts("A lamp logic PASS");
    return 0;
}
