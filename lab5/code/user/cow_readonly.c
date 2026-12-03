// LAB5 Challenge (2412565): COW test
#include <ulib.h>
#include <stdio.h>
#include <error.h>
// 真正只读的常量页，与原本可写但被 COW 保护的页面不同。
static const int ro __attribute__((aligned(4096))) = 123;
int main(void) {
    int pid=fork(), st=0; assert(pid>=0);
    if (!pid) {
        // 直接执行 RISC-V store 指令测试硬件写保护，而非通过 C 语言给 const 对象赋值。
        asm volatile("sw zero, 0(%0)"::"r"(&ro):"memory");
        panic("write to readonly page unexpectedly returned");
    }
    // 写只读页的子进程应被终止。父进程确认退出原因，且只读数据仍为 123。
    assert(waitpid(pid,&st)==0 && st==-E_KILLED);
    assert(*(const volatile int *)&ro==123);
    cprintf("cow readonly pass.\n"); return 0;
}
