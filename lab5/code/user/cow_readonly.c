// LAB5 Challenge (2412565): COW test
#include <ulib.h>
#include <stdio.h>
#include <error.h>
static const int ro __attribute__((aligned(4096))) = 123;
int main(void) {
    int pid=fork(), st=0; assert(pid>=0);
    if (!pid) {
        asm volatile("sw zero, 0(%0)"::"r"(&ro):"memory");
        panic("write to readonly page unexpectedly returned");
    }
    assert(waitpid(pid,&st)==0 && st==-E_KILLED);
    assert(*(const volatile int *)&ro==123);
    cprintf("cow readonly pass.\n"); return 0;
}
