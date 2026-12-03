// LAB5 Challenge (2412565): COW test
#include <ulib.h>
#include <stdio.h>
// 用同一个初始变量测试多个子进程的 COW 隔离。
static volatile int value=5;
int main(void) {
    int pid[6], st;
    // 连续创建六个子进程，每个子进程只应看到自己的修改，并用 i 作为退出码。
    for (int i=0;i<6;i++) {
        pid[i]=fork(); assert(pid[i]>=0);
        if (!pid[i]) { assert(value==5); value=100+i; yield(); assert(value==100+i); exit(i); }
    }
    // 逐一回收并检查退出码。所有子进程的修改都不能改变父进程保留的初值 5。
    for (int i=0;i<6;i++) { assert(waitpid(pid[i],&st)==0 && st==i); assert(value==5); }
    value=8; assert(value==8);
    cprintf("cow multi pass.\n"); return 0;
}
