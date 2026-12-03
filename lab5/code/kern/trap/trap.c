#include <defs.h>
#include <mmu.h>
#include <memlayout.h>
#include <clock.h>
#include <trap.h>
#include <riscv.h>
#include <stdio.h>
#include <assert.h>
#include <console.h>
#include <vmm.h>
#include <kdebug.h>
#include <unistd.h>
#include <syscall.h>
#include <error.h>
#include <sched.h>
#include <sync.h>
#include <sbi.h>

#define TICK_NUM 100

static void print_ticks()
{
    cprintf("%d ticks\n", TICK_NUM);
#ifdef DEBUG_GRADE
    cprintf("End of Test.\n");
    panic("EOT: kernel seems ok.");
#endif
}

/* idt_init - initialize IDT to each of the entry points in kern/trap/vectors.S */
void idt_init(void)
{
    extern void __alltraps(void);
    /* Set sscratch register to 0, indicating to exception vector that we are
     * presently executing in the kernel */
    write_csr(sscratch, 0);
    /* Set the exception vector address */
    write_csr(stvec, &__alltraps);
    /* Allow kernel to access user memory */
    set_csr(sstatus, SSTATUS_SUM);
}

/* trap_in_kernel - test if trap happened in kernel */
bool trap_in_kernel(struct trapframe *tf)
{
    return (tf->status & SSTATUS_SPP) != 0;
}

void print_trapframe(struct trapframe *tf)
{
    cprintf("trapframe at %p\n", tf);
    // cprintf("trapframe at 0x%x\n", tf);
    print_regs(&tf->gpr);
    cprintf("  status   0x%08x\n", tf->status);
    cprintf("  epc      0x%08x\n", tf->epc);
    cprintf("  tval 0x%08x\n", tf->tval);
    cprintf("  cause    0x%08x\n", tf->cause);
}

void print_regs(struct pushregs *gpr)
{
    cprintf("  zero     0x%08x\n", gpr->zero);
    cprintf("  ra       0x%08x\n", gpr->ra);
    cprintf("  sp       0x%08x\n", gpr->sp);
    cprintf("  gp       0x%08x\n", gpr->gp);
    cprintf("  tp       0x%08x\n", gpr->tp);
    cprintf("  t0       0x%08x\n", gpr->t0);
    cprintf("  t1       0x%08x\n", gpr->t1);
    cprintf("  t2       0x%08x\n", gpr->t2);
    cprintf("  s0       0x%08x\n", gpr->s0);
    cprintf("  s1       0x%08x\n", gpr->s1);
    cprintf("  a0       0x%08x\n", gpr->a0);
    cprintf("  a1       0x%08x\n", gpr->a1);
    cprintf("  a2       0x%08x\n", gpr->a2);
    cprintf("  a3       0x%08x\n", gpr->a3);
    cprintf("  a4       0x%08x\n", gpr->a4);
    cprintf("  a5       0x%08x\n", gpr->a5);
    cprintf("  a6       0x%08x\n", gpr->a6);
    cprintf("  a7       0x%08x\n", gpr->a7);
    cprintf("  s2       0x%08x\n", gpr->s2);
    cprintf("  s3       0x%08x\n", gpr->s3);
    cprintf("  s4       0x%08x\n", gpr->s4);
    cprintf("  s5       0x%08x\n", gpr->s5);
    cprintf("  s6       0x%08x\n", gpr->s6);
    cprintf("  s7       0x%08x\n", gpr->s7);
    cprintf("  s8       0x%08x\n", gpr->s8);
    cprintf("  s9       0x%08x\n", gpr->s9);
    cprintf("  s10      0x%08x\n", gpr->s10);
    cprintf("  s11      0x%08x\n", gpr->s11);
    cprintf("  t3       0x%08x\n", gpr->t3);
    cprintf("  t4       0x%08x\n", gpr->t4);
    cprintf("  t5       0x%08x\n", gpr->t5);
    cprintf("  t6       0x%08x\n", gpr->t6);
}



//lab3 请补充你在lab3中的代码

static int
pgfault_handler(struct trapframe *tf) {
    if (current == NULL || current->mm == NULL) return -E_INVAL;
    return do_pgfault(current->mm, tf->cause, tf->tval);
}

void interrupt_handler(struct trapframe *tf) {
    intptr_t cause = (tf->cause << 1) >> 1;
    switch (cause) {
        case IRQ_U_SOFT:
            cprintf("User software interrupt\n");
            break;
        case IRQ_S_SOFT:
            cprintf("Supervisor software interrupt\n");
            break;
        case IRQ_H_SOFT:
            cprintf("Hypervisor software interrupt\n");
            break;
        case IRQ_M_SOFT:
            cprintf("Machine software interrupt\n");
            break;
        case IRQ_U_TIMER:
            cprintf("User software interrupt\n");
            break;
        case IRQ_S_TIMER:
            // "All bits besides SSIP and USIP in the sip register are
            // read-only." -- privileged spec1.9.1, 4.1.4, p59
            // In fact, Call sbi_set_timer will clear STIP, or you can clear it
            // directly.
            // clear_csr(sip, SIP_STIP);
            clock_set_next_event();
            if (++ticks % TICK_NUM == 0 && current) {
                // print_ticks();
                current->need_resched = 1;
            }
            break;
        case IRQ_H_TIMER:
            cprintf("Hypervisor software interrupt\n");
            break;
        case IRQ_M_TIMER:
            cprintf("Machine software interrupt\n");
            break;
        case IRQ_U_EXT:
            cprintf("User software interrupt\n");
            break;
        case IRQ_S_EXT:
            cprintf("Supervisor external interrupt\n");
            break;
        case IRQ_H_EXT:
            cprintf("Hypervisor software interrupt\n");
            break;
        case IRQ_M_EXT:
            cprintf("Machine software interrupt\n");
            break;
        default:
            print_trapframe(tf);
            break;
    }
}


// LAB5 function1 (2411560): exception_handler

// tf 指向汇编入口保存的异常现场。本函数识别异常类型。
// 遇到系统调用时，由 syscall() 决定调用哪个服务。
void exception_handler(struct trapframe *tf) {
    // 保存缺页处理的返回值，0 表示处理成功。
    int ret;
    // 读取 trapframe 中保存的 scause，按异常原因选择处理分支。
    switch (tf->cause) {
        // 这个原因码表示用户程序在 U 态执行了 ecall。
        case CAUSE_USER_ECALL:
            /*
             * 将保存的返回地址向后移 4 字节，正常返回时从 ecall 的下一条指令继续。
             * ecall 长 4 字节。Trap 发生时，sepc 指向 ecall 本身，
             * SAVE_ALL 将该地址存入 tf->epc。返回时，RESTORE_ALL 将更新后的
             * tf->epc 写回 sepc。
             *
             * Lab5 双重 GDB 的 hello/getpid() 实测中，ecall 位于 0x800096。
             * epc 加 4 后，syscall() 入口的 epc 和 sret 后的 PC 都是 0x80009a，
             * 用户态从下一条 sext.w a0, a0 继续执行。
             * 按返回路径推导，若保持 epc 原值，sret 会回到 0x800096，再次执行 ecall。
             * 实测记录见 report/GDB_Debug_Guide.md。地址可能随构建改变。
             */
            tf->epc += 4;
            // 进入内核分发器。syscall() 读取保存的 a0，按编号查找并调用对应服务。
            syscall();
            // 结束本次异常处理，由外层 trap() 和汇编返回路径接着处理。
            return;
        // 由 ebreak 引起的断点异常。
        case CAUSE_BREAKPOINT:
            // S 态且 a7 为 10 时，识别为 kernel_execve() 使用的内部入口。
            if (trap_in_kernel(tf) && tf->gpr.a7 == 10) {
                // 输出一条断点诊断，便于在串口日志中定位内核入口。
                cprintf("Breakpoint\n");
                // 跳过 kernel_execve() 发出的 4 字节 ebreak。
                tf->epc += 4;
                // 复用系统调用分发器处理寄存器中的 SYS_exec 请求。
                syscall();
                // 处理完内部断点后，将控制交回外层 Trap 路径。
                return;
            }
            // 普通断点离开 switch，进入下方的未处理异常路径。
            break;
        // 三个 case 共用同一个缺页处理入口。
        case CAUSE_FETCH_PAGE_FAULT:  // 取指时缺页。
        case CAUSE_LOAD_PAGE_FAULT:   // 读内存时缺页。
        case CAUSE_STORE_PAGE_FAULT:  // 写内存或原子操作时缺页。
            // pgfault_handler() 返回 0 就结束处理。正常恢复后从原 epc 重试指令。
            if ((ret = pgfault_handler(tf)) == 0) return;
            // 缺页处理失败，进入下方的未处理异常路径。
            break;
        default:  // 其余异常。
            break;  // 离开 switch，由下方的统一路径处理。
    }
    // 输出异常现场，供排查原因、出错地址和寄存器状态。
    print_trapframe(tf);
    // 异常来自 U 态且当前进程有用户地址空间时，终止当前进程。
    if (!trap_in_kernel(tf) && current != NULL && current->mm != NULL) {
        // 在控制台记录当前进程被内核终止。
        cprintf("killed by kernel.\n");
        // 以 -E_KILLED 退出，do_exit() 接管后续调度。
        do_exit(-E_KILLED);
    }
    // 无法按用户进程异常处置时，报告原因码和出错指令地址并停止内核。
    panic("unhandled kernel exception: cause=%lx epc=%lx\n", tf->cause, tf->epc);
}



static inline void trap_dispatch(struct trapframe *tf)
{
    if ((intptr_t)tf->cause < 0)
    {
        // interrupts
        interrupt_handler(tf);
    }
    else
    {
        // exceptions
        exception_handler(tf);
    }
}

/*
 * trap() 分发异常或中断。有当前进程时，分发期间将本次现场挂到 current->tf，
 * 供 syscall() 读参数和写结果。trap() 返回后，汇编恢复现场并执行 sret。
 */
void trap(struct trapframe *tf)
{
    // dispatch based on what type of trap occurred
    //    cputs("some trap");
    if (current == NULL)
    {
        trap_dispatch(tf);
    }
    else
    {
        // 先保存当前进程原来的异常现场指针，分发结束后还要恢复它。
        struct trapframe *otf = current->tf;
        // 把本次异常现场挂到当前进程上，syscall() 就能通过 current->tf 读到它。
        current->tf = tf;

        bool in_kernel = trap_in_kernel(tf);

        // 分发本次 Trap。遇到用户态 ecall，最终会进入 syscall()。
        trap_dispatch(tf);

        // 恢复原指针。本次现场中的返回值仍保存在 tf 里，供汇编恢复。
        current->tf = otf;
        if (!in_kernel)
        {
            // 用户态返回前检查退出请求。kill 只设置 PF_EXITING，这里让目标进程自己进入 do_exit。
            if (current->flags & PF_EXITING)
            {
                do_exit(-E_KILLED);
            }
            // yield 或时钟中断设置 need_resched；这里在返回用户态前统一调用 schedule，切换或继续当前可运行进程。
            if (current->need_resched)
            {
                schedule();
            }
        }
    }
}
