// LAB5 Challenge (2412565): COW test
#include <ulib.h>
#include <stdio.h>
static volatile int data[2048] __attribute__((aligned(4096)));
int main(void) {
    for(int i=0;i<24;i++) {
        data[0]=i;
        int pid=fork(),st; assert(pid>=0);
        if(!pid) { assert(data[0]==i); data[0]=i+100; data[1024]=i+200; exit(i); }
        assert(waitpid(pid,&st)==0 && st==i);
        assert(data[0]==i && data[1024]==0);
    }
    cprintf("cow reclaim pass.\n"); return 0;
}
