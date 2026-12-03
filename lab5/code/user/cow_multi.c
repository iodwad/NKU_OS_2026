// LAB5 Challenge (2412565): COW test
#include <ulib.h>
#include <stdio.h>
static volatile int value=5;
int main(void) {
    int pid[6], st;
    for (int i=0;i<6;i++) {
        pid[i]=fork(); assert(pid[i]>=0);
        if (!pid[i]) { assert(value==5); value=100+i; yield(); assert(value==100+i); exit(i); }
    }
    for (int i=0;i<6;i++) { assert(waitpid(pid[i],&st)==0 && st==i); assert(value==5); }
    value=8; assert(value==8);
    cprintf("cow multi pass.\n"); return 0;
}
