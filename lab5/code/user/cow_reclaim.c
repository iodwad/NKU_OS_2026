// LAB5 Challenge (2412565): COW test
#include <ulib.h>
#include <stdio.h>
// 两个页上的测试数组，BSS 初值为零。
static volatile int data[2048] __attribute__((aligned(4096)));
int main(void) {
    // 重复 24 次 fork、写分裂、exit 和 wait，检测反复创建/回收时的隔离与资源回收问题。
    for(int i=0;i<24;i++) {
        data[0]=i;
        int pid=fork(),st; assert(pid>=0);
        if(!pid) { assert(data[0]==i); data[0]=i+100; data[1024]=i+200; exit(i); }
        // 每轮都回收子进程并核对退出码。父页面保留原值；最终资源数量由 init_main 的内存检查验证。
        assert(waitpid(pid,&st)==0 && st==i);
        assert(data[0]==i && data[1024]==0);
    }
    cprintf("cow reclaim pass.\n"); return 0;
}
