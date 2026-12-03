#include <unistd.h>
#include <error.h>
#include <proc.h>
#include <syscall.h>
#include <trap.h>
#include <stdio.h>
#include <vmm.h>
#include <pmm.h>

// LAB5 function1 (2411560): syscall handlers and dispatch
/*
 * sys_*() 接收系统调用参数，把它们转成内核接口需要的类型。
 * 例如 exit(10) 经用户库发出 ecall，syscall() 查表调用 sys_exit(arg)，
 * sys_exit() 取出退出码 10，再交给 do_exit(10) 执行。
 *
 * 九个处理函数共用 static int sys_xxx(uint64_t arg[]) 这一签名，才能放在同一张表。
 * static 表示函数仅供本文件使用，int 用于返回结果或错误码。
 * uint64_t 能保留一个 RV64 寄存器的完整值。
 *
 *   寄存器     a0      a1      a2      a3      a4      a5
 *   分发用途   调用号  arg[0]  arg[1]  arg[2]  arg[3]  arg[4]
 *
 * 第一个参数 arg[0] 来自 a1。正常返回时，分发器再把结果写回 a0。
 */

// exit 结束当前进程，并留下父进程可以读取的退出码。
static int
sys_exit(uint64_t arg[]) {
    // 取出退出码并转为 int。调用 exit(10) 时，a0=1，a1=10，arg[0] 就是 10。
    int error_code = (int)arg[0];

    // 把退出请求交给进程管理。do_exit() 放下当前进程对地址空间的引用，
    // 保存退出码并将进程设为 PROC_ZOMBIE，唤醒正在等它的父进程，然后调度。
    // 正常退出后，原用户程序不会继续执行。退出时仍在使用自己的内核栈，
    // 因此内核栈和 PCB 等剩余资源留给父进程在 wait 时回收。
    return do_exit(error_code);
}

// fork 创建子进程。父子各有自己的返回现场，成功后都从 fork() 后面继续。
static int
sys_fork(uint64_t arg[]) {
    // 取得父进程这次系统调用的现场，子进程要复制其中的寄存器、epc 和 status。
    struct trapframe *tf = current->tf;
    // 取出保存下来的用户栈指针，作为子进程启动时的 sp。
    // 此时内核正在用自己的内核栈，所以从 tf 中读取用户 sp。
    uintptr_t stack = tf->gpr.sp;

    // 交给 do_fork() 创建子进程。0 是 clone_flags，普通 fork 不设置 CLONE_VM。
    // 父子有各自的用户地址空间和页表。默认启用 COW（写时复制），允许先共享物理页。
    // 成功时，do_fork() 把子进程的 PID 返回给父进程，syscall() 将它写回父进程的 a0。
    // copy_thread() 则提前把子进程现场的 a0 设为 0。两个返回值来自两份现场。
    // 例如父进程 PID 为 2，若子进程 PID 为 3，父进程读到 3，子进程读到 0。
    return do_fork(0, stack, tf);
}

// wait 等待并回收子进程。子进程退出后仍保留退出码、PCB 和内核栈供父进程回收。
static int
sys_wait(uint64_t arg[]) {
    // 取出要等待的 PID。0 表示任意子进程，具体 PID 表示只等待对应的子进程。
    int pid = (int)arg[0];
    // 取出存放退出码的用户地址。比如 waitpid(7, &code) 传进来的是 &code。
    // store 为 NULL 时，调用者只等待和回收，不取退出码。
    int *store = (int *)arg[1];

    // 交给 do_wait() 等待和回收。子进程未退出时父进程睡眠，醒来后重新检查。
    // store 非空时，do_wait() 用 user_mem_check(..., sizeof(int), 1) 检查用户地址
    // 可写，检查失败则返回 -E_INVAL。找到僵尸子进程后用 copy_to_user() 写回退出码。
    // 成功返回 0，退出码通过 store 带回。没有符合条件的子进程时返回 -E_BAD_PROC。
    return do_wait(pid, store);
}

// exec 在同一个 PID 下换程序。成功后从新 ELF 的入口开始运行。
static int
sys_exec(uint64_t arg[]) {
    // 按 do_execve() 需要的类型转交四个参数。
    // arg[0] 是程序名地址，arg[1] 是名称长度。
    // arg[2] 是内存中 ELF 映像的起始地址，arg[3] 是映像的字节数。
    // 这里传入的是已在内存里的 ELF 数据地址，接口无需从文件路径读取程序。
    //
    // 用户 ELF 可能位于旧地址空间。do_execve() 检查并复制它到内核暂存页，
    // load_icode() 成功建立新地址空间、用户栈和入口现场后再切换。
    // 装载失败会保留旧程序。成功时内核返回 0，sret 则按新现场跳到新程序的入口。
    return do_execve((const char *)arg[0], (size_t)arg[1],
                     (unsigned char *)arg[2], (size_t)arg[3]);
}

// yield 请求让出 CPU，无需从 arg[] 读取参数。
static int
sys_yield(uint64_t arg[]) {
    // do_yield() 将 current->need_resched 设为 1，并返回 0。
    // 统一由 trap() 在返回用户态前检查这个标志并调用 schedule()。
    // 进程仍是 PROC_RUNNABLE。如果没有其他可运行进程，调度器可以继续选择它。
    return do_yield();
}

// kill 请求终止指定进程。exit 则由当前进程结束自己。
static int
sys_kill(uint64_t arg[]) {
    // 取出目标进程的 PID。例如 kill(7) 的 arg[0] 是 7。
    int pid = (int)arg[0];

    // 把终止请求交给 do_kill()。它给目标设置 PF_EXITING，必要时唤醒可中断的睡眠进程。
    // 目标进程在返回用户态等路径检查标志后执行 do_exit(-E_KILLED)。
    // 返回 0 表示请求已设置，实际退出和父进程回收可能还没发生。
    // PID 不存在、目标已是僵尸或属于 idleproc/initproc 时返回 -E_INVAL。
    // 目标已经设置 PF_EXITING 时返回 -E_KILLED。
    return do_kill(pid);
}

static int
sys_getpid(uint64_t arg[]) {
    // getpid 不读取参数。arg[] 用来匹配分发表中处理函数的统一签名。
    // 返回当前进程的 PID。
    // current 指向正在运行的进程控制块，pid 是这个控制块中的进程编号。
    return current->pid;
}

// putc 每次输出一个字符。用户态 cprintf() 负责格式化，再逐字符调用 sys_putc()。
static int
sys_putc(uint64_t arg[]) {
    // 取出字符编码。输出 'A' 时，a0=30，a1=65，arg[0] 就是 65。
    int c = (int)arg[0];
    // 把这个字符交给内核控制台输出。
    cputchar(c);
    // 0 表示本次字符输出处理完成。
    return 0;
}

// pgdir 打印当前进程的用户页表映射。current->mm->pgdir 指向 Sv39 三级页表的入口。
static int
sys_pgdir(uint64_t arg[]) {
    // 检查当前进程及其用户地址空间。普通内核线程的 mm 可以为 NULL。
    // || 会短路求值。current 为 NULL 时会直接返回 -E_INVAL，不会访问 current->mm。
    if (current == NULL || current->mm == NULL) return -E_INVAL;
    // 遍历用户虚拟内存区域（VMA），查找有效且允许用户访问的页表项（PTE），
    // 在控制台打印虚拟地址和 u/r/w/x 权限。
    print_pgdir();
    // 0 表示打印完成。页表内容通过控制台展示。
    return 0;
}

/*
 * syscalls 是函数指针数组。每个已注册的槽位指向一个接收 uint64_t 参数数组、
 * 返回 int 的处理函数。[SYS_xxx] 指定数组下标，所以编号可以直接用来查表。
 * 未指定的槽位初始化为 NULL，例如 0 和 SYS_clone（5）。
 */
static int (*syscalls[])(uint64_t arg[]) = {
    [SYS_exit]              sys_exit,    // 1，退出进程。
    [SYS_fork]              sys_fork,    // 2，创建子进程。
    [SYS_wait]              sys_wait,    // 3，等待并回收子进程。
    [SYS_exec]              sys_exec,    // 4，加载并替换进程映像。
    [SYS_yield]             sys_yield,   // 10，主动请求重新调度。
    [SYS_kill]              sys_kill,    // 12，请求终止指定进程。
    [SYS_getpid]            sys_getpid,  // 18，获取当前进程的 PID。
    [SYS_putc]              sys_putc,    // 30，输出一个字符。
    [SYS_pgdir]             sys_pgdir,   // 31，打印页表。
};

/*
 * syscalls[] 分发表展开（部分）
 *
 *    0 -> NULL
 *    1 -> sys_exit
 *    2 -> sys_fork
 *    3 -> sys_wait
 *    4 -> sys_exec
 *    5 -> NULL
 *   10 -> sys_yield
 *   12 -> sys_kill
 *   18 -> sys_getpid
 *   30 -> sys_putc
 *   31 -> sys_pgdir
 *
 * 例如，getpid() 传入编号 18，syscalls[18] 就指向 sys_getpid()。
 * 编号 5 已定义为 SYS_clone，但没有注册处理函数，所以该槽位是 NULL。
 */

// 数组总字节数除以单个槽位的字节数。最大下标是 31，所以共有 32 个槽位。
#define NUM_SYSCALLS        ((sizeof(syscalls)) / (sizeof(syscalls[0])))

/*
 * 模块一调用链（从 getpid() 走一遍）
 *
 * getpid() -> 用户库 sys_getpid() -> ecall，触发 U 态到 S 态的 Trap。
 * 进入内核后依次经过 __alltraps -> SAVE_ALL -> trap() -> trap_dispatch()。
 *
 * 1. exception_handler() 识别 CAUSE_USER_ECALL，将 epc 加 4。
 * 2. syscall() 从现场的 a0 取编号，从 a1–a5 取参数，按编号查表分发。
 * 3. 内核 sys_*() 将参数转换成对应内核接口所需的类型。
 * 4. 内核执行具体服务。sys_getpid() 读取 current->pid，fork 和 exit 则由
 *    do_fork()、do_exit() 等进程管理函数执行。
 *
 * 正常返回时，结果写回 trapframe 的 a0 -> RESTORE_ALL -> sret -> 用户库读取 a0。
 */
void
syscall(void) {
    // 1. 取得当前进程的异常现场。
    // current 指向当前进程的 PCB。trap() 在调用 trap_dispatch() 前把本次现场
    // 挂到 current->tf，分发结束后再将原指针 otf 恢复。
    struct trapframe *tf = current->tf;

    // 2. 从 a0 取得系统调用号。
    // uintptr_t 保留 RV64 寄存器的全部 64 位。若先转成 int，高 32 位会被截断，
    // 超范围编号就可能被误当成有效的小编号。
    uintptr_t num = tf->gpr.a0;

    // 3. 检查编号有没有超出分发表。
    // 先检查，再用 num 作数组下标。32 或以全 1 传入的 -1 都会越界。
    if (num >= NUM_SYSCALLS) {
        tf->gpr.a0 = -E_INVAL;  // 把错误码放入 a0，供用户态读取。
        return;                // 结束分发，避免用越界编号查表。
    }
    // 检查这个编号有没有对应的函数。
    // 例如 0 和 5 在范围内，但对应的指针是 NULL。
    if (syscalls[num] == NULL) {
        tf->gpr.a0 = -E_INVAL;  // 当前实现对表内空槽同样返回 -E_INVAL。
        return;                // 结束分发，避免通过空函数指针调用。
    }

    // 4. 把 a1 到 a5 里的参数放进数组。
    // 按顺序放入 arg[0] 到 arg[4]，供处理函数使用。
    uint64_t arg[] = {tf->gpr.a1, tf->gpr.a2, tf->gpr.a3, tf->gpr.a4, tf->gpr.a5};

    // 5. 调用对应的函数，把返回值写回 a0。
    // 处理函数正常返回后，汇编会从现场恢复 a0，把结果带回用户态。
    // 双重 GDB 实测中，编号 18 选中 sys_getpid()，sret 后用户态读到 PID 2。
    tf->gpr.a0 = syscalls[num](arg);
}

