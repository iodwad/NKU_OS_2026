// LAB5 Challenge (2412565): COW test
#include <ulib.h>
#include <stdio.h>
// 父进程的退出码缓冲区本身可能位于 COW 共享页上。
static volatile int status=-7;
int main(void) {
    int a=fork(); assert(a>=0);
    if (!a) exit(37);
    // 创建第二个子进程，让它继承 status=-7，以检测内核写回退出码是否破坏共享页隔离。
    int b=fork(); assert(b>=0);
    if (!b) { for(int i=0;i<5;i++)yield(); assert(status==-7); exit(12); }
    // waitpid 通过 copy_to_user 写父进程的 status，必要时先处理 COW；第二个子进程必须仍看到 -7。
    assert(waitpid(a,(int *)&status)==0 && status==37);
    // 回收第二个子进程，确认其隔离检查通过，同时父进程 status 保持 37。
    int code=0; assert(waitpid(b,&code)==0 && code==12 && status==37);
    cprintf("cow wait pass.\n"); return 0;
}
