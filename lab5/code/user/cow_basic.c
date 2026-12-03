// LAB5 Challenge (2412565): COW test
#include <ulib.h>
#include <stdio.h>
// 数组按页对齐，2048 个 int 占 8192 字节；下标 0 和 1024 位于不同物理页对应的虚拟区间。
static volatile int values[2048] __attribute__((aligned(4096))) = {17, 1};
int main(void) {
    int status=-1, pid=fork(); assert(pid>=0);
    // 子进程先检查继承的初值，再分别写两页，触发写时复制。
    if (!pid) {
        assert(values[0]==17 && values[1024]==0);
        values[0]=41; values[1024]=42;
        assert(values[0]==41 && values[1024]==42);
        exit(23);
    }
    // 父进程也独立写入两页。wait 后分别检查父子的退出码与各自写入结果，不依赖固定调度次序。
    values[0]=19; values[1024]=7;
    assert(waitpid(pid,&status)==0 && status==23);
    assert(values[0]==19 && values[1024]==7);
    cprintf("cow basic pass.\n"); return 0;
}
