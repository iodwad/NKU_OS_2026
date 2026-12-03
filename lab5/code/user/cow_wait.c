// LAB5 Challenge (2412565): COW test
#include <ulib.h>
#include <stdio.h>
static volatile int status=-7;
int main(void) {
    int a=fork(); assert(a>=0);
    if (!a) exit(37);
    int b=fork(); assert(b>=0);
    if (!b) { for(int i=0;i<5;i++)yield(); assert(status==-7); exit(12); }
    assert(waitpid(a,(int *)&status)==0 && status==37);
    int code=0; assert(waitpid(b,&code)==0 && code==12 && status==37);
    cprintf("cow wait pass.\n"); return 0;
}
