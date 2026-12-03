// LAB5 function3 (2412565): fork isolation test
#include <ulib.h>
#include <stdio.h>
static volatile int shared_value = 17;
int main(void) {
    int code = -1;
    int pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        assert(shared_value == 17);
        shared_value = 43;
        assert(shared_value == 43);
        exit(23);
    }
    assert(waitpid(pid, &code) == 0 && code == 23);
    assert(shared_value == 17);
    shared_value = 8;
    assert(waitpid(pid, NULL) != 0);
    cprintf("fork isolation pass.\n");
    return 0;
}
