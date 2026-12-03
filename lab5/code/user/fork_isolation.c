// LAB5 function3 (2412565): fork isolation test
#include <ulib.h>
#include <stdio.h>
// 普通 fork/COW 都必须保证父子拥有独立的逻辑数据。volatile 让测试真正读写内存。
static volatile int shared_value = 17;
int main(void) {
    int code = -1;
    int pid = fork();
    assert(pid >= 0);
    // 子进程继承初值 17，修改自己的副本为 43，再以 23 退出。
    if (pid == 0) {
        assert(shared_value == 17);
        shared_value = 43;
        assert(shared_value == 43);
        exit(23);
    }
    // 父进程回收子进程，验证退出码与父数据不受子进程写入影响；重复 wait 必须失败。
    assert(waitpid(pid, &code) == 0 && code == 23);
    assert(shared_value == 17);
    shared_value = 8;
    assert(waitpid(pid, NULL) != 0);
    cprintf("fork isolation pass.\n");
    return 0;
}
