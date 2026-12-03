#include <proc.h>
#include <kmalloc.h>
#include <string.h>
#include <sync.h>
#include <pmm.h>
#include <error.h>
#include <sched.h>
#include <elf.h>
#include <vmm.h>
#include <trap.h>
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <unistd.h>
#include <sbi.h>

/* ------------- process/thread mechanism design&implementation -------------
(an simplified Linux process/thread mechanism )
introduction:
  ucore implements a simple process/thread mechanism. process contains the independent memory sapce, at least one threads
for execution, the kernel data(for management), processor state (for context switch), files(in lab6), etc. ucore needs to
manage all these details efficiently. In ucore, a thread is just a special kind of process(share process's memory).
------------------------------
process state       :     meaning               -- reason
    PROC_UNINIT     :   uninitialized           -- alloc_proc
    PROC_SLEEPING   :   sleeping                -- try_free_pages, do_wait, do_sleep
    PROC_RUNNABLE   :   runnable(maybe running) -- proc_init, wakeup_proc,
    PROC_ZOMBIE     :   almost dead             -- do_exit

-----------------------------
process state changing:

  alloc_proc                                 RUNNING
      +                                   +--<----<--+
      +                                   + proc_run +
      V                                   +-->---->--+
PROC_UNINIT -- proc_init/wakeup_proc --> PROC_RUNNABLE -- try_free_pages/do_wait/do_sleep --> PROC_SLEEPING --
                                           A      +                                                           +
                                           |      +--- do_exit --> PROC_ZOMBIE                                +
                                           +                                                                  +
                                           -----------------------wakeup_proc----------------------------------
-----------------------------
process relations
parent:           proc->parent  (proc is children)
children:         proc->cptr    (proc is parent)
older sibling:    proc->optr    (proc is younger sibling)
younger sibling:  proc->yptr    (proc is older sibling)
-----------------------------
related syscall for process:
SYS_exit        : process exit,                           -->do_exit
SYS_fork        : create child process, dup mm            -->do_fork-->wakeup_proc
SYS_wait        : wait process                            -->do_wait
SYS_exec        : after fork, process execute a program   -->load a program and refresh the mm
SYS_clone       : create child thread                     -->do_fork-->wakeup_proc
SYS_yield       : process flag itself need resecheduling, -- proc->need_sched=1, then scheduler will rescheule this process
SYS_sleep       : process sleep                           -->do_sleep
SYS_kill        : kill process                            -->do_kill-->proc->flags |= PF_EXITING
                                                                 -->wakeup_proc-->do_wait-->do_exit
SYS_getpid      : get the process's pid

*/

// the process set's list
list_entry_t proc_list;

#define HASH_SHIFT 10
#define HASH_LIST_SIZE (1 << HASH_SHIFT)
#define pid_hashfn(x) (hash32(x, HASH_SHIFT))

// has list for process set based on pid
static list_entry_t hash_list[HASH_LIST_SIZE];

// idle proc
struct proc_struct *idleproc = NULL;
// init proc
struct proc_struct *initproc = NULL;
// current proc
struct proc_struct *current = NULL;

static int nr_process = 0;

void kernel_thread_entry(void);
void forkrets(struct trapframe *tf);
void switch_to(struct context *from, struct context *to);

//lab4 请补充你在lab4中的代码

void
proc_run(struct proc_struct *proc) {
    if (proc != current) {
        bool intr_flag;
        struct proc_struct *prev = current, *next = proc;
        local_intr_save(intr_flag);
        {
            current = proc;
            lsatp(next->pgdir);
            asm volatile("sfence.vma" ::: "memory");
            switch_to(&(prev->context), &(next->context));
        }
        local_intr_restore(intr_flag);
    }
}


//lab5 function2 YOUR CODE update alloc_proc
//LAB5 2413902 : (update LAB4 steps)

/*
 * 申请并初始化一个 PCB（进程控制块），给内核留一份记录进程信息的地方。
 * 以 fork() 为例，do_fork() 拿到这份 PCB 后，才分配内核栈和 PID、
 * 准备执行现场并挂入进程表，最后由 wakeup_proc() 将它设为可运行。
 */
static struct proc_struct *
alloc_proc(void) {
    // 堆里只申请一个 proc_struct 大小的空间。下面把各字段填成初值。
    struct proc_struct *proc = kmalloc(sizeof(struct proc_struct));
    if (proc != NULL) {
        // PCB 刚建好，PID、内核栈和执行现场还未准备，暂时不能被调度。
        proc->state = PROC_UNINIT;
        proc->pid = -1;           // 尚未分配 PID。
        proc->runs = 0;           // 被调度运行的次数从 0 开始。
        proc->kstack = 0;         // 尚未设置内核栈地址。
        proc->need_resched = 0;   // 尚无重新调度请求。
        proc->parent = NULL;     // 暂未设置父进程，fork 时由 do_fork() 填入 current。
        proc->mm = NULL;         // 尚无独立的用户地址空间。

        // context 保存 ra、sp、s0–s11，供 switch_to() 恢复内核执行的位置和栈。
        memset(&(proc->context), 0, sizeof(struct context));
        // tf 指向异常返回现场。通用寄存器、epc 和 status 决定恢复后的寄存器、
        // 执行地址和特权级。新 PCB 先把这个指针设为空。
        proc->tf = NULL;

        // mm 为空时仍有默认的内核映射。boot_pgdir_pa 是启动根页表的物理地址，
        // lsatp() 用它配置 satp。boot_pgdir_va 是内核访问同一页表时用的虚拟地址。
        proc->pgdir = boot_pgdir_pa;
        proc->flags = 0;         // 清除退出请求等进程标志。
        memset(proc->name, 0, sizeof(proc->name));  // 初始进程名为空。

        // Lab5 还要跟踪退出、等待和亲属关系。
        proc->exit_code = 0;     // 退出时才会写入实际退出码。
        // 等待状态和亲属关系不能继承堆内存里的旧值。
        proc->wait_state = 0;    // 目前没有等待原因。
        // cptr 指向最新创建的子进程，optr 指向较年长的兄弟，yptr 指向较年轻的兄弟。
        // 新 PCB 还没有这些关系，等 do_fork() 中的 set_links() 把它接到父进程下面。
        proc->cptr = proc->optr = proc->yptr = NULL;

        // 初始化两个链表节点。进程表和 PID 哈希表都要等后续步骤才会加入这个 PCB。
        list_init(&proc->list_link);
        list_init(&proc->hash_link);
    }
    // 分配成功时返回填写好的 PCB 指针，分配失败时返回 NULL。
    return proc;
}



// set_proc_name - set the name of proc
char *
set_proc_name(struct proc_struct *proc, const char *name) {
    memset(proc->name, 0, sizeof(proc->name));
    size_t n = 0;
    while (n < PROC_NAME_LEN && name[n] != 0) ++n;
    return memcpy(proc->name, name, n);
}

// get_proc_name - get the name of proc
char *
get_proc_name(struct proc_struct *proc)
{
    static char name[PROC_NAME_LEN + 1];
    memset(name, 0, sizeof(name));
    return memcpy(name, proc->name, PROC_NAME_LEN);
}

// set_links - set the relation links of process
static void
set_links(struct proc_struct *proc)
{
    // 把新 PCB 加入全局进程表，供调度器遍历。再把它插入父进程的子进程链表。
    list_add(&proc_list, &(proc->list_link));
    // 新创建的是最年轻的子进程，没有更年轻的兄弟。optr 接到原来的最新子进程。
    proc->yptr = NULL;
    if ((proc->optr = proc->parent->cptr) != NULL)
    {
        proc->optr->yptr = proc;
    }
    // 让父进程的 cptr 指向新的链表头；只有正式登记进程后才增加全局进程数。
    proc->parent->cptr = proc;
    nr_process++;
}

// remove_links - clean the relation links of process
static void
remove_links(struct proc_struct *proc)
{
    // wait 回收僵尸进程时，先从全局表摘除，再接好两侧兄弟指针。
    list_del(&(proc->list_link));
    if (proc->optr != NULL)
    {
        proc->optr->yptr = proc->yptr;
    }
    if (proc->yptr != NULL)
    {
        proc->yptr->optr = proc->optr;
    }
    else
    {
        // 没有更年轻的兄弟，说明被删除的是父进程 cptr 指向的链表头。
        proc->parent->cptr = proc->optr;
    }
    nr_process--;
}

// get_pid - alloc a unique pid for process
static int
get_pid(void)
{
    static_assert(MAX_PID > MAX_PROCESS);
    struct proc_struct *proc;
    list_entry_t *list = &proc_list, *le;
    static int next_safe = MAX_PID, last_pid = MAX_PID;
    if (++last_pid >= MAX_PID)
    {
        last_pid = 1;
        goto inside;
    }
    if (last_pid >= next_safe)
    {
    inside:
        next_safe = MAX_PID;
    repeat:
        le = list;
        while ((le = list_next(le)) != list)
        {
            proc = le2proc(le, list_link);
            if (proc->pid == last_pid)
            {
                if (++last_pid >= next_safe)
                {
                    if (last_pid >= MAX_PID)
                    {
                        last_pid = 1;
                    }
                    next_safe = MAX_PID;
                    goto repeat;
                }
            }
            else if (proc->pid > last_pid && next_safe > proc->pid)
            {
                next_safe = proc->pid;
            }
        }
    }
    return last_pid;
}






// forkret -- the first kernel entry point of a new thread/process
// NOTE: the addr of forkret is setted in copy_thread function
//       after switch_to, the current proc will execute here.
static void
forkret(void)
{
    // 新进程首次被调度时，从自己的 trapframe 恢复寄存器，再由 sret 进入用户态或内核线程入口。
    forkrets(current->tf);
}

// hash_proc - add proc into proc hash_list
static void
hash_proc(struct proc_struct *proc)
{
    // 按 PID 哈希值插入桶。find_proc() 只需遍历对应桶，并比较真实 PID 来处理哈希冲突。
    list_add(hash_list + pid_hashfn(proc->pid), &(proc->hash_link));
}

// unhash_proc - delete proc from proc hash_list
static void
unhash_proc(struct proc_struct *proc)
{
    list_del(&(proc->hash_link));
}

// find_proc - find proc frome proc hash_list according to pid
struct proc_struct *
find_proc(int pid)
{
    if (0 < pid && pid < MAX_PID)
    {
        list_entry_t *list = hash_list + pid_hashfn(pid), *le = list;
        while ((le = list_next(le)) != list)
        {
            struct proc_struct *proc = le2proc(le, hash_link);
            if (proc->pid == pid)
            {
                return proc;
            }
        }
    }
    return NULL;
}

//lab5 function2 YOUR CODE update kernel_thread

/*
 * fn 是新内核线程要执行的函数，接收一个 void * 参数并返回 int。
 * arg 就是传给 fn 的参数，clone_flags 指定创建时要共享哪些资源。
 * 例如 kernel_thread(init_main, NULL, 0) 准备一个执行 init_main(NULL) 的线程。
 *
 * 首次调度的执行顺序
 *   switch_to() -> forkret() -> forkrets() -> __trapret
 *   -> RESTORE_ALL -> sret -> kernel_thread_entry -> fn(arg)
 *
 * copy_thread() 把 context.ra 设为 forkret()，决定切换到新线程后的内核入口。
 * 之后 sret 读取从 trapframe 恢复的 sepc，跳到 kernel_thread_entry。
 */
int
kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags) {
    // 先准备内核线程的首次返回现场，真正的 PCB 和栈由 do_fork 创建。
    // 新线程还没运行过，先在这里构造一份初始 Trap Frame。
    struct trapframe tf;
    // 将现场清零，再给首次执行需要用到的字段赋值。
    memset(&tf, 0, sizeof(tf));

    // 把函数地址放入保存的 s0。entry.S 中的 jalr s0 会调用这个函数。
    tf.gpr.s0 = (uintptr_t)fn;
    // 把函数参数放入保存的 s1。entry.S 会把它搬到 a0，作为 C 函数的第一个参数。
    tf.gpr.s1 = (uintptr_t)arg;

    // 设置新线程第一次 sret 时使用的 sstatus，未列出的位沿用当前值。
    // SPP=1 让 sret 进入 S 态。装载用户程序时，返回现场中的 SPP 会清零。
    // SPIE=1 让 sret 将 SIE 恢复为 1。提前清零 SIE，使恢复现场时保持中断关闭。
    tf.status = (read_csr(sstatus) | SSTATUS_SPP | SSTATUS_SPIE) & ~SSTATUS_SIE;

    // 指定第一次 sret 后的执行地址。这个汇编入口负责用 s0、s1 调用 fn(arg)。
    tf.epc = (uintptr_t)kernel_thread_entry;

    // 交给 do_fork() 分配 PCB、内核栈、PID，并建立进程关系。
    // CLONE_VM 允许共享父进程已有的 mm。父线程没有用户 mm 时，沿用内核页表。
    // 第二个参数 0 让 copy_thread() 使用新线程的内核栈。
    // &tf 指向临时现场，copy_thread() 会将内容复制到新线程自己的内核栈。
    return do_fork(clone_flags | CLONE_VM, 0, &tf);
}



// setup_kstack - alloc pages with size KSTACKPAGE as process kernel stack
static int
setup_kstack(struct proc_struct *proc)
{
    struct Page *page = alloc_pages(KSTACKPAGE);
    if (page != NULL)
    {
        proc->kstack = (uintptr_t)page2kva(page);
        return 0;
    }
    return -E_NO_MEM;
}

// put_kstack - free the memory space of process kernel stack
static void
put_kstack(struct proc_struct *proc)
{
    free_pages(kva2page((void *)(proc->kstack)), KSTACKPAGE);
}

// setup_pgdir - alloc one page as PDT
static int
setup_pgdir(struct mm_struct *mm)
{
    struct Page *page;
    if ((page = alloc_page()) == NULL)
    {
        return -E_NO_MEM;
    }
    pde_t *pgdir = page2kva(page);
    // 复制启动根页表的内容，保留进入 S 态后仍要使用的内核映射。
    // 这些内核映射不开放给 U 态访问。mm->pgdir 保存根页表的内核虚拟地址。
    memcpy(pgdir, boot_pgdir_va, PGSIZE);

    mm->pgdir = pgdir;
    return 0;
}

// put_pgdir - free the memory space of PDT
static void
put_pgdir(struct mm_struct *mm)
{
    free_page(kva2page(mm->pgdir));
}

// LAB5 function3 (2412565): update copy_mm

static int
copy_mm(uint32_t clone_flags, struct proc_struct *proc) {
    // copy_mm 决定新进程使用哪一个地址空间。它不同于 copy_thread，后者只负责执行现场。
    struct mm_struct *mm, *oldmm = current->mm;

    // 父进程没有用户 mm 时，alloc_proc() 已让子进程使用 boot_pgdir_pa；不必创建用户页表。
    /* current is a kernel thread */
    if (oldmm == NULL) {
        return 0;
    }
    // CLONE_VM 表示共享整个 mm：同一个 VMA 链表、同一个根页表，修改映射对双方可见。
    // 普通 fork 即使开启 COW，也有各自的 mm 和页表，只有数据物理页可能暂时共享。
    if (clone_flags & CLONE_VM) {
        mm = oldmm;
        goto good_mm;
    }
    // 普通 fork：先创建独立 mm，再申请根页表；失败时还未把它挂到子进程上。
    int ret = -E_NO_MEM;
    if ((mm = mm_create()) == NULL) {
        goto bad_mm;
    }
    if ((ret = setup_pgdir(mm)) != 0) {
        goto bad_pgdir_cleanup_mm;
    }
    // 复制期间持有父 mm 的锁。dup_mmap() 逐 VMA 建立子进程的虚拟区间和页面映射。
    lock_mm(oldmm);
    {
        ret = dup_mmap(mm, oldmm);
    }
    unlock_mm(oldmm);

    if (ret != 0) {
        goto bad_dup_cleanup_mmap;
    }

// 共享路径和复制路径在这里汇合。一个 PCB 持有 mm 就增加一次地址空间引用。
// 注意 mm_count 统计共享整个地址空间的进程数，page_ref 统计物理页映射等引用，两者不是一回事。
good_mm:
    mm_count_inc(mm);
    proc->mm = mm;
    // mm->pgdir 是供内核访问的虚拟地址，PCB 中的 pgdir 是供 lsatp() 使用的物理地址。
    proc->pgdir = PADDR(mm->pgdir);
    return 0;
// 按实际已申请资源回滚：先解除已建立的用户映射和空的下级页表，再释放根页表、VMA 与 mm。
// COW 复制中若部分父 PTE 已被降为只读，失败不一定立即恢复父 PTE；独占页下次写时可直接恢复。
bad_dup_cleanup_mmap:
    exit_mmap(mm);
    put_pgdir(mm);
bad_pgdir_cleanup_mm:
    mm_destroy(mm);
bad_mm:
    return ret;
}

// LAB5 function3 (2412565): child execution context
static void
copy_thread(struct proc_struct *proc, uintptr_t esp, struct trapframe *tf) {
    // 在新进程的内核栈顶留出 Trap Frame，并复制创建时准备的现场。
    proc->tf = (struct trapframe *)(proc->kstack + KSTACKSIZE) - 1;
    *(proc->tf) = *tf;

    // Set a0 to 0 so a child process knows it's just forked
    // 子进程的返回值必须是 0。父进程的返回值由 syscall() 写为 do_fork() 返回的子 PID。
    // 父子的 epc 都继承已经跳过 ecall 的返回地址，所以子进程不会再执行一次 fork 的 ecall。
    proc->tf->gpr.a0 = 0;
    // kernel_thread() 传入 esp=0，首次恢复 sp 时使用新内核栈上的地址。
    proc->tf->gpr.sp = (esp == 0) ? (uintptr_t)proc->tf : esp;

    // context 用于第一次 switch_to()，ra 指向 forkret，sp 指向子进程内核栈上的 Trap Frame。
    // forkret -> forkrets -> __trapret -> RESTORE_ALL -> sret，与普通异常返回共用恢复路径。
    proc->context.ra = (uintptr_t)forkret;
    proc->context.sp = (uintptr_t)(proc->tf);
}




//lab5 function2 YOUR CODE


//lab5 function3 YOUR CODE


//lab5 function4 YOUR CODE


/*
 * user_main() 从内核镜像里取出编译时嵌入的用户 ELF。
 *
 * hello.c / exit.c / forktest.c
 *   -> 分别编译并与用户库链接，生成 obj/__user_hello.out 等 ELF
 *   -> 内核链接命令用 --format=binary 把这些 ELF 作为二进制数据嵌入内核镜像
 *   -> user_main() 选中一个 ELF，再由 load_icode() 把它装入用户地址空间
 */

// 打印进程号和程序名，再把程序名、ELF 地址、ELF 字节数交给 kernel_execve()。
#define __KERNEL_EXECVE(name, binary, size) ({           \
    cprintf("kernel_execve: pid = %d, name = \"%s\".\n", \
            current->pid, name);                         \
    kernel_execve(name, binary, (size_t)(size));         \
})

/*
 * KERNEL_EXECVE(exit) 用 ## 拼出 _binary_obj___user_exit_out_start 和
 * _binary_obj___user_exit_out_size，并用 #x 把 exit 变成字符串 "exit"。
 * extern 声明让 C 代码可以引用这两个链接器符号。_start 给出 ELF 的起始地址，
 * _size 是绝对符号，转换成 size_t 后取它的数值作为 ELF 的字节数。
 */
#define KERNEL_EXECVE(x) ({                                    \
    extern unsigned char _binary_obj___user_##x##_out_start[], \
        _binary_obj___user_##x##_out_size[];                   \
    __KERNEL_EXECVE(#x, _binary_obj___user_##x##_out_start,    \
                    _binary_obj___user_##x##_out_size);        \
})

#define __KERNEL_EXECVE2(x, xstart, xsize) ({   \
    extern unsigned char xstart[], xsize[];     \
    __KERNEL_EXECVE(#x, xstart, (size_t)xsize); \
})

// 外层先展开 TEST、TESTSTART 和 TESTSIZE，内层再用 #x 得到程序名字符串。
#define KERNEL_EXECVE2(x, xstart, xsize) __KERNEL_EXECVE2(x, xstart, xsize)


//lab5 function2 YOUR CODE





// do_fork 是创建内核线程与用户子进程的公共入口。调用者准备 clone_flags、初始栈和 trapframe。
// 顺序：申请 PCB -> 分配内核栈 -> 复制/共享 mm -> 构造现场 -> 登记 PID 和亲属关系 -> 唤醒。
// 在前四步失败时不应让未完成初始化的进程出现在调度器中。
// LAB5 function3 (2412565): process duplication
int
do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf) {
    int ret = -E_NO_FREE_PROC;
    struct proc_struct *proc;
    // 进程数已经达到上限时直接失败，避免分配新的 PCB。
    if (nr_process >= MAX_PROCESS) {
        goto fork_out;
    }
    ret = -E_NO_MEM;
    //LAB4 YOUR CODE
    /*
     * Some Useful MACROs, Functions and DEFINEs, you can use them in below implementation.
     * MACROs or Functions:
     *   alloc_proc:   create a proc struct and init fields (lab4:exercise1)
     *   setup_kstack: alloc pages with size KSTACKPAGE as process kernel stack
     *   copy_mm:      process "proc" duplicate OR share process "current"'s mm according clone_flags
     *                 if clone_flags & CLONE_VM, then "share" ; else "duplicate"
     *   copy_thread:  setup the trapframe on the  process's kernel stack top and
     *                 setup the kernel entry point and stack of process
     *   hash_proc:    add proc into proc hash_list
     *   get_pid:      alloc a unique pid for process
     *   wakeup_proc:  set proc->state = PROC_RUNNABLE
     * VARIABLES:
     *   proc_list:    the process set's list
     *   nr_process:   the number of process set
     */

    //    1. call alloc_proc to allocate a proc_struct
    //    2. call setup_kstack to allocate a kernel stack for child process
    //    3. call copy_mm to dup OR share mm according clone_flag
    //    4. call copy_thread to setup tf & context in proc_struct
    //    5. insert proc_struct into hash_list && proc_list
    //    6. call wakeup_proc to make the new child process RUNNABLE
    //    7. set ret vaule using child proc's pid

    //LAB5 (update LAB4 steps)
   /* Some Functions
    *    set_links:  set the relation links of process.  ALSO SEE: remove_links:  lean the relation links of process 
    *    -------------------
    *    update step 1: set child proc's parent to current process, make sure current process's wait_state is 0
    *    update step 5: insert proc_struct into hash_list && proc_list, set the relation links of process
    */
    // 1. 分配初始化后的 PCB，此时 state=PROC_UNINIT，尚未被调度。
    if ((proc = alloc_proc()) == NULL) {
        goto fork_out;
    }

    // Lab5 新增父子关系：父进程随后可通过 waitpid() 等待这个子进程；父退出时还要接管孤儿。
    // 当前进程正在执行 fork，不能同时处于等待子进程的睡眠状态。
    proc->parent = current; //change in lab5, hint: why a process need to know who's its parent?
    assert(current->wait_state == 0);

    // 2. 每个进程都需要自己的内核栈，即使是共享用户 mm 的线程也不例外。
    // 申请失败时只需释放前一步创建的 PCB。
    if (setup_kstack(proc) != 0) {
        goto bad_fork_cleanup_proc;
    }
    // 3. 准备地址空间。普通 fork 根据 LAB5_COW 选择直接复制物理页或写时复制。
    // copy_mm 已清理自身失败过程中分配的 mm，do_fork 只需继续回收内核栈与 PCB。
    if ((ret = copy_mm(clone_flags, proc)) != 0) {
        goto bad_fork_cleanup_kstack;
    }
    // 4. 在子进程独立内核栈上构造 Trap Frame 和 context，保证以后能够第一次运行。
    copy_thread(proc, stack, tf);

    bool intr_flag;
    local_intr_save(intr_flag);
    {
        // 5. 在关中断的临界区分配唯一 PID、插入哈希表和全局/亲属链表。
        // 本实验为单核，防止中断引起调度而观察到只登记了一半的进程。
        proc->pid = get_pid();
        hash_proc(proc);
        set_links(proc); //change in lab5, hint: why we need process list based on hash(pid)?
    }
    local_intr_restore(intr_flag);

    // 6. 所有必要资源和管理关系均已建立，才将子进程置为 PROC_RUNNABLE。
    // 7. 向父进程返回子 PID。子进程的 0 由 copy_thread() 预先写入，二者不会共用同一个返回现场。
    wakeup_proc(proc);

    ret = proc->pid;
fork_out:
    return ret;

// 失败路径按申请的逆序回收；PCB 尚未登记时不需要修改 PID 哈希表或进程数。
bad_fork_cleanup_kstack:
    put_kstack(proc);
bad_fork_cleanup_proc:
    kfree(proc);
    goto fork_out;
}

// do_exit 负责当前进程退出，不返回原程序。与 do_wait 的分工是：
// exit 释放用户地址空间、保留退出码并进入僵尸态；wait 负责最后回收 PCB 和内核栈。
// LAB5 function4 (2412565): exit and resource release
int
do_exit(int error_code) {
    // idleproc 是无其他任务时的调度兜底，initproc 负责启动及收养、回收孤儿，二者不能正常退出。
    if (current == idleproc) {
        panic("idleproc exit.\n");
    }
    if (current == initproc) {
        panic("initproc exit.\n");
    }
    bool intr_flag;
    // 退出时会同时修改 mm、进程状态、亲属关系和唤醒状态，单核环境下关中断保护整个过程。
    struct proc_struct *proc;
    local_intr_save(intr_flag);
    struct mm_struct *mm = current->mm;
    // 1. 先切换到启动内核页表，再放弃用户 mm。
    // 否则释放当前正在由 satp 使用的页表后，CPU 继续取指或访问内核栈可能使用失效映射。
    if (mm != NULL) {
        lsatp(boot_pgdir_pa);
        asm volatile("sfence.vma" ::: "memory");
        current->pgdir = boot_pgdir_pa;
        current->mm = NULL;
        // 2. mm_count 减到 0 才销毁地址空间；CLONE_VM 的其他线程仍持有引用时不能释放。
        // exit_mmap 解除数据页映射并清理下级页表。COW 数据页引用归零时才释放物理页。
        // 随后 put_pgdir 释放根页表，mm_destroy 释放 VMA 和 mm 对象。
        if (mm_count_dec(mm) == 0) {
            exit_mmap(mm);
            put_pgdir(mm);
            mm_destroy(mm);
        }
    }
    // 3. 保存退出码供父进程读取，标记僵尸态，不再被作为可运行进程选择。
    // 此时 PCB、PID 和内核栈仍存在，nr_process 也没有减少，必须等父进程 wait。
    current->exit_code = error_code;
    current->state = PROC_ZOMBIE;
    {
        proc = current->parent;
        // 4. 如果父进程正在等待子进程退出，将它唤醒。父进程恢复后重新检查子进程状态。
        if (proc->wait_state == WT_CHILD) {
            wakeup_proc(proc);
        }
        // 5. 当前进程可能还有未退出或已退出但未回收的子进程。逐一从当前子链摘出，交由 initproc 接管。
        while (current->cptr != NULL) {
            proc = current->cptr;
            current->cptr = proc->optr;
    
            // 将被收养的子进程插入 initproc 的子链表头，同时更新 parent、optr、yptr。
            proc->yptr = NULL;
            if ((proc->optr = initproc->cptr) != NULL) {
                initproc->cptr->yptr = proc;
            }
            proc->parent = initproc;
            initproc->cptr = proc;
            // 如果被收养的进程已经是僵尸，且 init 正在等待子进程，需要及时唤醒 init 来回收它。
            if (proc->state == PROC_ZOMBIE) {
                if (initproc->wait_state == WT_CHILD) {
                    wakeup_proc(initproc);
                }
            }
        }
    }
    // 6. 当前正在自己的内核栈上运行，不能在这里 kfree PCB 或 put_kstack。
    // 切换出去后由父进程完成回收。僵尸不应再次被调度，若返回到这里说明调度逻辑出错。
    schedule();
    local_intr_restore(intr_flag);
    panic("do_exit will not return!! %d.\n", current->pid);
}

// 装载失败时回收新地址空间里已经分配的用户页、各级用户页表和 VMA。
static void
load_icode_cleanup(struct mm_struct *mm) {
    uintptr_t root_span = (uintptr_t)PGSIZE * NPTEENTRY * NPTEENTRY;
    for (uintptr_t base = ROUNDDOWN(USERBASE, root_span); base < USERTOP; base += root_span) {
        pde_t *root = &mm->pgdir[PDX1(base)];
        if (!(*root & PTE_V)) {
            continue;
        }
        pde_t *middle = KADDR(PDE_ADDR(*root));
        for (size_t i = 0; i < NPTEENTRY; i++) {
            if (!(middle[i] & PTE_V)) {
                continue;
            }
            pte_t *leaf = KADDR(PDE_ADDR(middle[i]));
            for (size_t j = 0; j < NPTEENTRY; j++) {
                if (leaf[j] & PTE_V) {
                    uintptr_t addr = base + i * PTSIZE + j * PGSIZE;
                    page_remove(mm->pgdir, addr);
                }
            }
            free_page(pde2page(middle[i]));
            middle[i] = 0;
        }
        free_page(pde2page(*root));
        *root = 0;
    }
    put_pgdir(mm);
    mm_destroy(mm);
}

/*
 * 从内存中的 ELF 构造用户程序的运行环境。
 * ELF 头给出文件格式和入口，程序头表描述各段装到哪里、占多少内存和有哪些权限。
 * 文件保存代码和已初始化的数据。BSS 所需的零字节由装载时补齐。
 */
static int
load_icode(unsigned char *binary, size_t size) {

    // 1. 检查 ELF 头和程序头表，再逐段验证装载范围。
    // 先检查整个 ELF，再分配内存；用 memcpy 读取头部，避免未对齐访问。
    if (binary == NULL || size < sizeof(struct elfhdr)) {
        return -E_INVAL_ELF;
    }
    struct elfhdr elf;
    memcpy(&elf, binary, sizeof(elf));
    // 验证文件是小端的 RV64 可执行 ELF，检查头部尺寸及程序头表是否完整落在文件内。
    if (elf.e_magic != ELF_MAGIC || elf.e_elf[0] != 2 || elf.e_elf[1] != 1 ||
        elf.e_type != 2 || elf.e_machine != 243 || elf.e_version != 1 ||
        elf.e_ehsize != sizeof(elf) || elf.e_phentsize != sizeof(struct proghdr) ||
        elf.e_phnum == 0 || elf.e_phoff > size ||
        elf.e_phnum > (size - elf.e_phoff) / sizeof(struct proghdr)) {
        return -E_INVAL_ELF;
    }

    bool entry_valid = 0;
    for (size_t i = 0; i < elf.e_phnum; i++) {
        struct proghdr ph;
        memcpy(&ph, binary + elf.e_phoff + i * sizeof(ph), sizeof(ph));
        if (ph.p_type != ELF_PT_LOAD) {
            continue;
        }
        // 检查文件数据在 ELF 内、文件字节数不超过内存字节数，且虚拟地址计算不溢出。
        if (ph.p_filesz > ph.p_memsz || ph.p_offset > size ||
            ph.p_filesz > size - ph.p_offset ||
            ph.p_memsz > (uintptr_t)-1 - ph.p_va) {
            return -E_INVAL_ELF;
        }
        if (ph.p_memsz == 0) {
            continue;
        }
        uintptr_t end = ph.p_va + ph.p_memsz;
        if (end > (uintptr_t)-1 - (PGSIZE - 1)) {
            return -E_INVAL_ELF;
        }
        uintptr_t start = ROUNDDOWN(ph.p_va, PGSIZE);
        end = ROUNDUP(end, PGSIZE);
        // 段按页映射后仍须落在用户区，避开栈区，并满足至少一种访问权限和对齐要求。
        if (!USER_ACCESS(start, end) || end > USTACKTOP - USTACKSIZE ||
            !(ph.p_flags & (ELF_PF_R | ELF_PF_W | ELF_PF_X)) ||
            (ph.p_align > 1 && ((ph.p_align & (ph.p_align - 1)) != 0 ||
             (ph.p_va & (ph.p_align - 1)) != (ph.p_offset & (ph.p_align - 1))))) {
            return -E_INVAL_ELF;
        }
        // 当前静态用户程序的各 LOAD 段按页分离，拒绝重叠映射以免覆盖已有数据。
        for (size_t j = 0; j < i; j++) {
            struct proghdr prev;
            memcpy(&prev, binary + elf.e_phoff + j * sizeof(prev), sizeof(prev));
            if (prev.p_type == ELF_PT_LOAD && prev.p_memsz != 0 &&
                start < ROUNDUP(prev.p_va + prev.p_memsz, PGSIZE) &&
                ROUNDDOWN(prev.p_va, PGSIZE) < end) {
                return -E_INVAL_ELF;
            }
        }
        // 入口必须位于某个可执行的 LOAD 段内，才能从那里开始取指。
        if ((ph.p_flags & ELF_PF_X) && elf.e_entry >= ph.p_va &&
            elf.e_entry < ph.p_va + ph.p_memsz) {
            entry_valid = 1;
        }
    }
    if (!entry_valid) {
        return -E_INVAL_ELF;
    }

    // 2. 创建独立的地址空间和根页表。
    // 新 mm 完整装好前不挂到 current 上，失败时可统一回收。
    // mm 管理整个用户地址空间。它的 VMA 链表描述区间及权限，页表记录实际的物理映射。
    int ret = -E_NO_MEM;
    struct mm_struct *mm = mm_create();
    if (mm == NULL) {
        return ret;
    }
    if (setup_pgdir(mm) != 0) {
        mm_destroy(mm);
        return ret;
    }

    // 3. 给每个非空 LOAD 段登记 VMA，并把 ELF 权限转换成 VMA 和 PTE 权限。
    // p_va 是用户虚拟地址，p_offset 是文件偏移，p_filesz/p_memsz 分别是文件/内存字节数。
    for (size_t i = 0; i < elf.e_phnum; i++) {
        struct proghdr ph;
        memcpy(&ph, binary + elf.e_phoff + i * sizeof(ph), sizeof(ph));
        if (ph.p_type != ELF_PT_LOAD || ph.p_memsz == 0) {
            continue;
        }
        uint32_t vm_flags = 0, perm = PTE_U | PTE_V;
        if (ph.p_flags & ELF_PF_R) vm_flags |= VM_READ;
        if (ph.p_flags & ELF_PF_W) vm_flags |= VM_WRITE;
        if (ph.p_flags & ELF_PF_X) vm_flags |= VM_EXEC;
        if (vm_flags & VM_READ) perm |= PTE_R;
        // Sv39 的 PTE 设置写权限时也要设读权限。W=1、R=0 是保留组合。
        if (vm_flags & VM_WRITE) perm |= PTE_R | PTE_W;
        if (vm_flags & VM_EXEC) perm |= PTE_X;
        // 先登记虚拟区间。后面的 pgdir_alloc_page() 才分配物理页并建立映射。
        ret = mm_map(mm, ph.p_va, ph.p_memsz, vm_flags, NULL);
        if (ret != 0) {
            goto bad_cleanup_mmap;
        }

        // 4. 逐页装载。file_end 是有文件内容的末尾，mem_end 是整个内存段的末尾。
        // 例如一个页对齐的段若有 3000 字节文件数据、需要 6000 字节内存，
        // 就会分配两页，复制前 3000 字节，段内其余 3000 字节保留为零。
        uintptr_t file_end = ph.p_va + ph.p_filesz;
        uintptr_t mem_end = ph.p_va + ph.p_memsz;
        for (uintptr_t la = ROUNDDOWN(ph.p_va, PGSIZE); la < mem_end; la += PGSIZE) {
            struct Page *page = pgdir_alloc_page(mm->pgdir, la, perm);
            if (page == NULL) {
                ret = -E_NO_MEM;
                goto bad_cleanup_mmap;
            }
            // 整页先清零，BSS、首尾页的空余字节和纯 BSS 段都不会泄露旧数据。
            // 新页表尚未启用。page2kva() 给出这个物理页的内核虚拟地址，供内核直接写入。
            unsigned char *dest = page2kva(page);
            memset(dest, 0, PGSIZE);
            // 只复制本页与 ELF 文件数据重叠的区间。没有文件数据的字节继续保持为零。
            uintptr_t begin = (la < ph.p_va) ? ph.p_va : la;
            uintptr_t end = (la + PGSIZE < file_end) ? la + PGSIZE : file_end;
            if (begin < end) {
                memcpy(dest + begin - la, binary + ph.p_offset + begin - ph.p_va,
                       end - begin);
            }
        }
    }

    // 5. 在 [0x7ff00000, 0x80000000) 预留 1 MiB 用户栈（256 页）。
    // 初始只映射栈顶四页。最低一页是保护页，其余合法的栈页可由缺页处理按需分配。
    ret = mm_map(mm, USTACKTOP - USTACKSIZE, USTACKSIZE,
                 VM_READ | VM_WRITE | VM_STACK, NULL);
    if (ret != 0) {
        goto bad_cleanup_mmap;
    }
    // 按框架预分配栈顶四页，栈可读写但不可执行。
    for (size_t i = 1; i <= 4; i++) {
        struct Page *page = pgdir_alloc_page(mm->pgdir, USTACKTOP - i * PGSIZE,
                                           PTE_U | PTE_V | PTE_R | PTE_W);
        if (page == NULL) {
            ret = -E_NO_MEM;
            goto bad_cleanup_mmap;
        }
        memset(page2kva(page), 0, PGSIZE);
    }

    // 6. 写好新程序的返回现场，再把新页表切换成当前页表。
    /* LAB5:EXERCISE2 2413902
     * 用户 sp 指向栈顶，epc 指向 ELF 入口；SPP=0 让 sret 返回 U 态。
     * SPIE=1 使返回后恢复中断，实际恢复现场前 SIE 保持关闭。
     */
    struct trapframe *tf = current->tf;
    uintptr_t status = tf->status;
    memset(tf, 0, sizeof(*tf));
    tf->gpr.sp = USTACKTOP;  // 用户栈从 0x80000000 向低地址使用。
    tf->epc = elf.e_entry;   // sret 按这个地址进入新程序。用户链接脚本设置入口为 _start。
    tf->status = (status | SSTATUS_SPIE) & ~(SSTATUS_SPP | SSTATUS_SIE);

    bool intr_flag;
    local_intr_save(intr_flag);
    mm_count_inc(mm);
    // 将新地址空间和页表挂到现有的 PCB 上，current 和 PID 保持原值。
    current->mm = mm;
    current->pgdir = PADDR(mm->pgdir);
    // 用新根页表的物理地址设置 satp。
    lsatp(current->pgdir);
    // sfence.vma 同步地址转换，fence.i 同步取指，使 CPU 看见刚写入的程序指令。
    asm volatile("sfence.vma\n\tfence.i" ::: "memory");
    local_intr_restore(intr_flag);
    // RESTORE_ALL 和 sret 随后按新现场返回 U 态，执行 _start -> umain() -> main()。
    return 0;

bad_cleanup_mmap:
    // 新映像未装完整。只清理这次创建的地址空间，保留原来的程序。
    load_icode_cleanup(mm);
    return ret;
}

// 替换当前进程的程序。先准备好新程序，装载成功后才放下旧地址空间。
int
do_execve(const char *name, size_t len, unsigned char *binary, size_t size) {
    // 1. 记住旧地址空间，保留它直到新程序装载成功。
    struct mm_struct *old = current->mm;
    // 检查空指针和零长度。用最大地址减去起始地址，检查计算区间末端会不会溢出。
    // user_mem_check() 的最后一个参数为 0，表示检查程序名所在区间的读权限。
    // old 为 NULL 时，这个辅助函数改用 KERN_ACCESS() 检查内核地址范围。
    if (name == NULL || binary == NULL || len == 0 || size == 0 ||
        len > (uintptr_t)-1 - (uintptr_t)name ||
        size > (uintptr_t)-1 - (uintptr_t)binary ||
        !user_mem_check(old, (uintptr_t)name, len, 0)) return -E_INVAL;
    // 先把程序名存到内核栈上的缓冲区。名字过长时截断，末尾留一个 '\0'。
    char local_name[PROC_NAME_LEN+1];
    memset(local_name, 0, sizeof(local_name));
    if (len > PROC_NAME_LEN) len = PROC_NAME_LEN;
    if (!copy_from_user(old, local_name, name, len, 0)) return -E_INVAL;

    // 2. 用户进程传来的 ELF 位于旧地址空间。先复制到内核页，切换页表后仍能读取。
    // Stage user ELF in kernel-owned pages before replacing its address space.
    struct Page *staging = NULL;
    size_t npages = 0;
    if (old != NULL) {
        // 检查整个 ELF 缓冲区是否可读，再按 4 KiB 一页向上取整计算所需页数。
        if (!user_mem_check(old, (uintptr_t)binary, size, 0)) return -E_INVAL;
        npages = (size - 1) / PGSIZE + 1;
        if (npages > nr_free_pages()) return -E_NO_MEM;
        staging = alloc_pages(npages);
        if (staging == NULL) return -E_NO_MEM;
        // 取得暂存页的内核虚拟地址，再从旧用户地址空间复制 ELF 字节。
        unsigned char *buf = page2kva(staging);
        if (!copy_from_user(old, buf, binary, size, 0)) {
            // 复制失败就归还暂存页，旧程序仍保持原样。
            free_pages(staging, npages);
            return -E_INVAL;
        }
        // 接下来让装载器读内核暂存区里的副本。
        binary = buf;
    } else if (!KERN_ACCESS((uintptr_t)binary, (uintptr_t)binary+size)) {
        // 首次启动使用内核镜像中的原始 ELF。地址超出内核范围就返回错误。
        return -E_INVAL;
    }

    // 3. 构造并装入新程序。只有装载完成才切换页表和返回现场。
    // load_icode commits the new mm and trapframe only after full success.
    int ret = load_icode(binary, size);
    // 装载器已经读取完 ELF。无论成功或失败，这里都归还用过的暂存页。
    if (staging != NULL) free_pages(staging, npages);
    // 失败时返回错误码，当前进程仍使用原来的程序和地址空间。
    if (ret != 0) return ret;
    // 成功后放下对旧 mm 的引用。只有最后一个引用释放时才销毁旧地址空间。
    if (old != NULL && mm_count_dec(old) == 0) {
        exit_mmap(old);   // 解除旧用户映射并回收相关页表。
        put_pgdir(old);   // 释放旧的根页表。
        mm_destroy(old);  // 释放旧的 VMA 和 mm 管理结构。
    }
    // 更新 PCB 中的进程名。PID 不变，sret 后从新 ELF 的入口执行。
    set_proc_name(current, local_name);
    return 0;
}

// 主动让出 CPU：只设置重新调度请求，不进入睡眠，也不改变资源归属。
// 外层 trap() 在返回用户态前看到 need_resched 后调用 schedule()。
// LAB5 function4 (2412565): yield
int
do_yield(void) {
    // 当前进程仍可运行；如果没有其他可运行进程，调度器仍可能选择当前进程。
    current->need_resched = 1;
    return 0;
}

/*
 * 等待并回收一个直属子进程。
 *   找到僵尸子进程   -> 写回可选的退出码，释放资源，返回 0
 *   找到子进程但未退出 -> 父进程睡眠，被唤醒后重新查找
 *   找不到符合条件的子进程 -> 返回 -E_BAD_PROC
 */
int
do_wait(int pid, int *code_store) {
    struct mm_struct *mm = current->mm;
    // 1. 检查退出码地址。NULL 表示调用者不取退出码。
    // 有地址时，最后一个参数 1 要求这段内存允许写入一个 int。
    if (code_store != NULL &&
        !user_mem_check(mm, (uintptr_t)code_store, sizeof(int), 1)) {
        return -E_INVAL;
    }
    for (;;) {
        // haskid 记录有没有匹配的子进程。查找结束后，proc 只保留可回收的僵尸子进程。
        bool intr_flag, haskid = 0;
        struct proc_struct *proc = NULL;
        // 查找子进程到设置睡眠状态之间不能被打断，避免错过子进程的退出唤醒。
        local_intr_save(intr_flag);
        if (current->flags & PF_EXITING) {
            // 等待期间自己收到终止请求，就结束等待并退出。
            local_intr_restore(intr_flag);
            do_exit(-E_KILLED);
        }

        // 2. 找符合要求的子进程。指定 PID 时，还必须确认目标的父进程就是 current。
        if (pid != 0) {
            proc = find_proc(pid);
            if (proc != NULL && proc->parent == current) {
                haskid = 1;
                // 找到了，但还没退出时只能继续等，暂时没有可以回收的进程。
                if (proc->state != PROC_ZOMBIE) proc = NULL;
            }
            else {
                proc = NULL;
            }
        }
        else {
            // PID 为 0 时，从最新子进程 cptr 沿 optr 向较年长的兄弟查找第一个僵尸。
            for (proc = current->cptr; proc != NULL; proc = proc->optr) {
                haskid = 1;
                if (proc->state == PROC_ZOMBIE) break;
            }
        }

        // 3. 找到僵尸后，先处理退出码，再移除进程管理关系并释放资源。
        if (proc != NULL) {
            if (proc == idleproc || proc == initproc) {
                panic("wait idleproc or initproc.\n");
            }
            int exit_code = proc->exit_code;
            // copy_to_user() 写回退出码。写入失败时进程仍留在子进程链表里，之后可以重试。
            if (code_store != NULL &&
                !copy_to_user(mm, code_store, &exit_code, sizeof(exit_code))) {
                local_intr_restore(intr_flag);
                return -E_INVAL;
            }
            unhash_proc(proc);  // 从 PID 哈希表摘除。
            remove_links(proc); // 从进程表和父子链表摘除。
            local_intr_restore(intr_flag);
            // 子进程已停止执行，父进程此时才可以释放其内核栈和 PCB。
            put_kstack(proc);
            kfree(proc);
            return 0;
        }

        // 4. 没有匹配的子进程就返回错误。有匹配项但尚未退出时，进入睡眠。
        if (!haskid) {
            local_intr_restore(intr_flag);
            return -E_BAD_PROC;
        }
        // 本地中断仍关闭。先记录等待状态再让出 CPU，do_exit() 才能找到并唤醒父进程。
        current->state = PROC_SLEEPING;
        current->wait_state = WT_CHILD;
        schedule();
        local_intr_restore(intr_flag);
        // 唤醒只表示条件可能变化，重新查找，不能直接假定子进程已退出。
    }
}

// kill(pid) 不是直接销毁目标，而是向目标发出退出请求。目标在合适的内核路径执行 do_exit。
// 与 exit 的区别：exit 主动结束自己；kill 可以请求其他有效进程退出。
// LAB5 function4 (2412565): terminate process
int
do_kill(int pid) {
    bool intr_flag;
    local_intr_save(intr_flag);
    // 关中断后按 PID 查找目标，防止查找、检查状态及设置标志期间被调度打断。默认返回非法参数。
    struct proc_struct *proc = find_proc(pid);
    int ret = -E_INVAL;
    // 只有存在且不是受保护的 idle/init、也尚未成为僵尸的进程才能接受新的终止请求。
    if (proc != NULL && proc != idleproc && proc != initproc &&
        proc->state != PROC_ZOMBIE) {
        // 已经收到退出请求时返回 -E_KILLED，避免重复提交。
        if (proc->flags & PF_EXITING) ret = -E_KILLED;
        else {
            // PF_EXITING 是标志位，不等于已经进入 PROC_ZOMBIE。
            // 目标若处于可中断睡眠，先唤醒，使其有机会检查退出请求；不可中断等待不能强行唤醒。
            proc->flags |= PF_EXITING;
            if (proc->state == PROC_SLEEPING && (proc->wait_state & WT_INTERRUPTED))
                wakeup_proc(proc);
            // 0 表示终止请求已接受，不保证目标此刻已退出或被父进程回收。
            // trap() 的用户返回检查与 do_wait() 的等待循环均会处理 PF_EXITING。
            ret = 0;
        }
    }
    local_intr_restore(intr_flag);
    return ret;
}

/*
 * 启动第一个用户程序时，PID 2 仍是一个 S 态内核线程。
 * S 态执行 ecall 的异常原因是 CAUSE_SUPERVISOR_ECALL，与 U 态 ecall 的原因不同。
 * 本实验给内核启动路径约定了一个带标记的断点入口，两个入口共用模块一的分发器。
 *
 *   用户调用   U 态 ecall  -> CAUSE_USER_ECALL
 *   内核启动   S 态 ebreak -> CAUSE_BREAKPOINT（a7=10）
 *   两路汇合   exception_handler() -> syscall()
 *   装载程序   SYS_exec -> sys_exec() -> do_execve() -> load_icode()
 *
 * ebreak 是断点指令。只有断点来自 S 态且 a7=10，trap.c 才把它当成内部装载请求。
 * a7=10 是这个 uCore 实验的约定，调用号仍放在 a0。
 */
static int
kernel_execve(const char *name, unsigned char *binary, size_t size) {
    // 给分发器准备 SYS_exec 调用号和 ELF 参数。启动第一个用户程序时，PID 2 仍在 S 态。
    // 计算程序名的字节数，不含末尾的 '\0'。
    size_t len = strlen(name);
    register uintptr_t a0 asm("a0") = SYS_exec;            // 调用号 4。
    register uintptr_t a1 asm("a1") = (uintptr_t)name;      // 程序名地址。
    register uintptr_t a2 asm("a2") = len;                 // 程序名长度。
    register uintptr_t a3 asm("a3") = (uintptr_t)binary;    // 内存中 ELF 的起始地址。
    register uintptr_t a4 asm("a4") = size;                // ELF 的字节数。
    register uintptr_t a7 asm("a7") = 10;                  // 内核断点入口的标记。这里使用 a7=10 作为约定标记

    // S 态通过四字节 ebreak 借用系统调用返回链；a7=10 是现有入口的识别标记。
    // push/pop 只在这一段临时改变汇编选项。norvc 禁止压缩，确保 ebreak 为 4 字节，
    // 与 CAUSE_BREAKPOINT 分支里的 epc += 4 对应。
    // "+r" 让 a0 同时作为输入和输出。其余寄存器作为输入，"memory" 提醒编译器
    // 异常处理可能读写内存。
    asm volatile (".option push\n"
                  ".option norvc\n"
                  "ebreak\n"
                  ".option pop"
                  : "+r"(a0)
                  : "r"(a1), "r"(a2), "r"(a3), "r"(a4), "r"(a7) : "memory");
    // exec 失败时才会回到这里，从 a0 取错误码并交回 user_main()。
    // 成功时 load_icode() 已换好现场，sret 会让 PID 2 从 ELF 入口进入 U 态。
    int ret = (int)a0;
    cprintf("ret = %d\n", ret);
    return ret;
}

static int
user_main(void *arg) {
    // PID 2 初次运行时的内核线程入口。下面会通过 kernel_execve() 装载用户程序。
    // 从已链接进内核镜像的用户程序中选择目标，成功后不再返回这里。
#ifdef TEST
    // 测试构建通过编译宏指定程序。例如 make build-hello 传入 hello 的名称和链接符号。
    KERNEL_EXECVE2(TEST, TESTSTART, TESTSIZE);
#else
    // 普通构建默认装载 exit 用户程序的 ELF。
    KERNEL_EXECVE(exit);
#endif
    // 成功时 sret 会让 PID 2 从新 ELF 的入口进入用户态。
    // 执行到这里说明 exec 失败，内核仍在运行原来的 user_main()。
    panic("user_main execve failed.\n");
}

// PID 1 的入口。启动第一个用户程序，等待子进程退出并核对资源是否归还。
static int
init_main(void *arg) {
    // 先运行 Challenge 的 COW 自检，再记录启动用户程序前的资源数量。
    cow_selftest();
    // 记下空闲物理页数。用户页、页表和内核栈都会占用物理页。
    size_t nr_free_pages_store = nr_free_pages();
    // 记下内核堆已分配的字节数，退出后用它检查 PCB 等堆对象是否归还。
    size_t kernel_allocated_store = kallocated();

    // initproc（PID 1）创建过渡内核线程（PID 2），让它在 S 态执行 user_main()。
    int pid = kernel_thread(user_main, NULL, 0);
    // 创建成功应返回正 PID。否则无法继续启动用户程序。
    if (pid <= 0) {
        panic("create user_main failed.\n");
    }

    // 等待自己的子进程及被收养的孤儿进程，逐个回收僵尸对象。
    // 父进程提前退出时，do_exit() 会把它还没回收的子进程交给 initproc。
    int ret;
    // 0 表示等待任意子进程，NULL 表示不取退出码。每返回一次 0 就回收了一个。
    while ((ret = do_wait(0, NULL)) == 0) {
        // 让其他可运行的进程有机会继续执行，然后再等下一个子进程。
        schedule();
    }

    // -E_BAD_PROC 表示已经没有可等待的子进程。这是循环正常结束的原因。
    assert(ret == -E_BAD_PROC);
    cprintf("all user-mode processes have quit.\n");
    // 确认亲属链已清理，全系统只剩 idleproc（PID 0）和 initproc（PID 1）。
    assert(initproc->cptr == NULL && initproc->yptr == NULL && initproc->optr == NULL);
    assert(nr_process == 2);
    // idleproc 未加入 proc_list，所以全局进程链表中只剩 initproc 一个节点。
    assert(list_next(&proc_list) == &(initproc->list_link));
    assert(list_prev(&proc_list) == &(initproc->list_link));

    // 真实比较前后资源数量，不能只打印一条“检查通过”。
    // 空闲页数和内核堆占用都要回到启动用户程序前的基线。
    assert(nr_free_pages_store == nr_free_pages());
    assert(kernel_allocated_store == kallocated());
    // 两项资源检查都通过后，才会出现这条输出。
    cprintf("init check memory pass.\n");
#ifdef DEBUG_GRADE
    // 评分构建在检查通过后调用 SBI 关机，结束本次测试。
    sbi_shutdown();
#endif
    // All user processes are reaped. Keep the protected init thread alive.
    // 普通构建保留 PID 1。它睡眠等待，调度器可以切换到 idleproc。
    for (;;) {
        bool intr_flag;
        local_intr_save(intr_flag);
        current->state = PROC_SLEEPING;
        current->wait_state = WT_CHILD;
        schedule();
        local_intr_restore(intr_flag);
    }
}

/*
 * 第一个用户进程的启动顺序
 *
 * proc_init() 初始化进程管理
 *   |
 *   v
 * idleproc（PID 0，S 态）沿用启动时的内核栈
 *   | kernel_thread(init_main, NULL, 0)
 *   v
 * initproc（PID 1，S 态）执行 init_main()
 *   | kernel_thread(user_main, NULL, 0)
 *   v
 * 过渡内核线程（PID 2，S 态）执行 user_main()
 *   | kernel_execve() -> ebreak -> 异常处理 -> syscall() -> sys_exec()
 *   v
 * do_execve() -> load_icode() 创建用户地址空间、装载 ELF，
 * 建立用户栈并设置 Trap Frame。epc 指向 ELF 入口，SPP 清为 0。
 *   | RESTORE_ALL -> sret
 *   v
 * 第一个用户进程（仍是 PID 2，U 态）从 ELF 入口执行。
 *
 * 创建 PCB 和分配 PID 发生在 kernel_thread(user_main, NULL, 0)。
 * exec 沿用这个 PCB 和 PID，给它装上用户地址空间和用户态的返回现场。
 * 模块二借用模块一的 sys_exec() 和 Trap 返回路径，完成 S 态到 U 态的转换。
 */
void
proc_init(void) {
    int i;

    // 初始化全局进程链表和按 PID 查询的哈希表。
    list_init(&proc_list);
    for (i = 0; i < HASH_LIST_SIZE; i ++) {
        list_init(hash_list + i);
    }

    // 为最初的 idleproc 创建 PCB。它使用 PID 0 和现有的启动栈。
    if ((idleproc = alloc_proc()) == NULL) {
        panic("cannot alloc idleproc.\n");
    }

    idleproc->pid = 0;
    idleproc->state = PROC_RUNNABLE;
    idleproc->kstack = (uintptr_t)bootstack;
    idleproc->need_resched = 1;
    set_proc_name(idleproc, "idle");
    nr_process ++;

    // 当前正在运行的启动代码归入 idleproc。
    current = idleproc;

    // 创建 initproc（PID 1）。调度到它时，才开始在 S 态运行 init_main()。
    int pid = kernel_thread(init_main, NULL, 0);
    if (pid <= 0) {
        panic("create init_main failed.\n");
    }

    initproc = find_proc(pid);
    set_proc_name(initproc, "init");

    assert(idleproc != NULL && idleproc->pid == 0);
    assert(initproc != NULL && initproc->pid == 1);
}

void
cpu_idle(void) {
    while (1) {
        if (current->need_resched) {
            schedule();
        }
    }
}
