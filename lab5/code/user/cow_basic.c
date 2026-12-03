// LAB5 Challenge (2412565): COW test
#include <ulib.h>
#include <stdio.h>
static volatile int values[2048] __attribute__((aligned(4096))) = {17, 1};
int main(void) {
    int status=-1, pid=fork(); assert(pid>=0);
    if (!pid) {
        assert(values[0]==17 && values[1024]==0);
        values[0]=41; values[1024]=42;
        assert(values[0]==41 && values[1024]==42);
        exit(23);
    }
    values[0]=19; values[1024]=7;
    assert(waitpid(pid,&status)==0 && status==23);
    assert(values[0]==19 && values[1024]==7);
    cprintf("cow basic pass.\n"); return 0;
}
