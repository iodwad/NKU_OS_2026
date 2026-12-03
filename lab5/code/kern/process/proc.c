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

static struct proc_struct *
alloc_proc(void) {
    struct proc_struct *proc = kmalloc(sizeof(struct proc_struct));
    if (proc != NULL) {
    //LAB4:EXERCISE1 YOUR CODE
    /*
     * below fields in proc_struct need to be initialized
     *       enum proc_state state;                      // Process state
     *       int pid;                                    // Process ID
     *       int runs;                                   // the running times of Proces
     *       uintptr_t kstack;                           // Process kernel stack
     *       volatile bool need_resched;                 // bool value: need to be rescheduled to release CPU?
     *       struct proc_struct *parent;                 // the parent process
     *       struct mm_struct *mm;                       // Process's memory management field
     *       struct context context;                     // Switch here to run process
     *       struct trapframe *tf;                       // Trap frame for current interrupt
     *       uintptr_t pgdir;                              // CR3 register: the base addr of Page Directroy Table(PDT)
     *       uint32_t flags;                             // Process flag
     *       char name[PROC_NAME_LEN + 1];               // Process name
     */
     //LAB5 2413902 : (update LAB4 steps)
    /*
     * below fields(add in LAB5) in proc_struct need to be initialized  
     *       uint32_t wait_state;                        // waiting state
     *       struct proc_struct *cptr, *yptr, *optr;     // relations between processes
     */
        proc->state = PROC_UNINIT;
        proc->pid = -1;
        proc->runs = 0;
        proc->kstack = 0;
        proc->need_resched = 0;
        proc->parent = NULL;
        proc->mm = NULL;
        memset(&(proc->context), 0, sizeof(struct context));
        proc->tf = NULL;
        proc->pgdir = boot_pgdir_pa;
        proc->flags = 0;
        memset(proc->name, 0, sizeof(proc->name));
        proc->exit_code = 0;
        // 等待状态和亲属关系不能继承堆内存里的旧值。
        proc->wait_state = 0;
        proc->cptr = proc->optr = proc->yptr = NULL;
        list_init(&proc->list_link);
        list_init(&proc->hash_link);
    }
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
    list_add(&proc_list, &(proc->list_link));
    proc->yptr = NULL;
    if ((proc->optr = proc->parent->cptr) != NULL)
    {
        proc->optr->yptr = proc;
    }
    proc->parent->cptr = proc;
    nr_process++;
}

// remove_links - clean the relation links of process
static void
remove_links(struct proc_struct *proc)
{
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
    forkrets(current->tf);
}

// hash_proc - add proc into proc hash_list
static void
hash_proc(struct proc_struct *proc)
{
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

int
kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags) {
    // 先准备内核线程的首次返回现场，真正的 PCB 和栈由 do_fork 创建。
    struct trapframe tf;
    memset(&tf, 0, sizeof(tf));
    tf.gpr.s0 = (uintptr_t)fn;
    tf.gpr.s1 = (uintptr_t)arg;
    tf.status = (read_csr(sstatus) | SSTATUS_SPP | SSTATUS_SPIE) & ~SSTATUS_SIE;
    tf.epc = (uintptr_t)kernel_thread_entry;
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
    struct mm_struct *mm, *oldmm = current->mm;

    /* current is a kernel thread */
    if (oldmm == NULL) {
        return 0;
    }
    if (clone_flags & CLONE_VM) {
        mm = oldmm;
        goto good_mm;
    }
    int ret = -E_NO_MEM;
    if ((mm = mm_create()) == NULL) {
        goto bad_mm;
    }
    if ((ret = setup_pgdir(mm)) != 0) {
        goto bad_pgdir_cleanup_mm;
    }
    lock_mm(oldmm);
    {
        ret = dup_mmap(mm, oldmm);
    }
    unlock_mm(oldmm);

    if (ret != 0) {
        goto bad_dup_cleanup_mmap;
    }

good_mm:
    mm_count_inc(mm);
    proc->mm = mm;
    proc->pgdir = PADDR(mm->pgdir);
    return 0;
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
    proc->tf = (struct trapframe *)(proc->kstack + KSTACKSIZE) - 1;
    *(proc->tf) = *tf;

    // Set a0 to 0 so a child process knows it's just forked
    proc->tf->gpr.a0 = 0;
    proc->tf->gpr.sp = (esp == 0) ? (uintptr_t)proc->tf : esp;

    proc->context.ra = (uintptr_t)forkret;
    proc->context.sp = (uintptr_t)(proc->tf);
}




//lab5 function2 YOUR CODE


//lab5 function3 YOUR CODE


//lab5 function4 YOUR CODE


#define __KERNEL_EXECVE(name, binary, size) ({           \
    cprintf("kernel_execve: pid = %d, name = \"%s\".\n", \
            current->pid, name);                         \
    kernel_execve(name, binary, (size_t)(size));         \
})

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

#define KERNEL_EXECVE2(x, xstart, xsize) __KERNEL_EXECVE2(x, xstart, xsize)


//lab5 function2 YOUR CODE





// LAB5 function3 (2412565): process duplication
int
do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf) {
    int ret = -E_NO_FREE_PROC;
    struct proc_struct *proc;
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
    if ((proc = alloc_proc()) == NULL) {
        goto fork_out;
    }

    proc->parent = current; //change in lab5, hint: why a process need to know who's its parent?
    assert(current->wait_state == 0);

    if (setup_kstack(proc) != 0) {
        goto bad_fork_cleanup_proc;
    }
    if ((ret = copy_mm(clone_flags, proc)) != 0) {
        goto bad_fork_cleanup_kstack;
    }
    copy_thread(proc, stack, tf);

    bool intr_flag;
    local_intr_save(intr_flag);
    {
        proc->pid = get_pid();
        hash_proc(proc);
        set_links(proc); //change in lab5, hint: why we need process list based on hash(pid)?
    }
    local_intr_restore(intr_flag);

    wakeup_proc(proc);

    ret = proc->pid;
fork_out:
    return ret;

bad_fork_cleanup_kstack:
    put_kstack(proc);
bad_fork_cleanup_proc:
    kfree(proc);
    goto fork_out;
}

// LAB5 function4 (2412565): exit and resource release
int
do_exit(int error_code) {
    if (current == idleproc) {
        panic("idleproc exit.\n");
    }
    if (current == initproc) {
        panic("initproc exit.\n");
    }
    bool intr_flag;
    struct proc_struct *proc;
    local_intr_save(intr_flag);
    struct mm_struct *mm = current->mm;
    if (mm != NULL) {
        lsatp(boot_pgdir_pa);
        asm volatile("sfence.vma" ::: "memory");
        current->pgdir = boot_pgdir_pa;
        current->mm = NULL;
        if (mm_count_dec(mm) == 0) {
            exit_mmap(mm);
            put_pgdir(mm);
            mm_destroy(mm);
        }
    }
    current->exit_code = error_code;
    current->state = PROC_ZOMBIE;
    {
        proc = current->parent;
        if (proc->wait_state == WT_CHILD) {
            wakeup_proc(proc);
        }
        while (current->cptr != NULL) {
            proc = current->cptr;
            current->cptr = proc->optr;
    
            proc->yptr = NULL;
            if ((proc->optr = initproc->cptr) != NULL) {
                initproc->cptr->yptr = proc;
            }
            proc->parent = initproc;
            initproc->cptr = proc;
            if (proc->state == PROC_ZOMBIE) {
                if (initproc->wait_state == WT_CHILD) {
                    wakeup_proc(initproc);
                }
            }
        }
    }
    schedule();
    local_intr_restore(intr_flag);
    panic("do_exit will not return!! %d.\n", current->pid);
}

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

static int
load_icode(unsigned char *binary, size_t size) {

    // 先检查整个 ELF，再分配内存；用 memcpy 读取头部，避免未对齐访问。
    if (binary == NULL || size < sizeof(struct elfhdr)) {
        return -E_INVAL_ELF;
    }
    struct elfhdr elf;
    memcpy(&elf, binary, sizeof(elf));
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
        if ((ph.p_flags & ELF_PF_X) && elf.e_entry >= ph.p_va &&
            elf.e_entry < ph.p_va + ph.p_memsz) {
            entry_valid = 1;
        }
    }
    if (!entry_valid) {
        return -E_INVAL_ELF;
    }

    // 新 mm 完整装好前不挂到 current 上，失败时可统一回收。
    int ret = -E_NO_MEM;
    struct mm_struct *mm = mm_create();
    if (mm == NULL) {
        return ret;
    }
    if (setup_pgdir(mm) != 0) {
        mm_destroy(mm);
        return ret;
    }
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
        if (vm_flags & VM_WRITE) perm |= PTE_R | PTE_W;
        if (vm_flags & VM_EXEC) perm |= PTE_X;
        ret = mm_map(mm, ph.p_va, ph.p_memsz, vm_flags, NULL);
        if (ret != 0) {
            goto bad_cleanup_mmap;
        }

        uintptr_t file_end = ph.p_va + ph.p_filesz;
        uintptr_t mem_end = ph.p_va + ph.p_memsz;
        for (uintptr_t la = ROUNDDOWN(ph.p_va, PGSIZE); la < mem_end; la += PGSIZE) {
            struct Page *page = pgdir_alloc_page(mm->pgdir, la, perm);
            if (page == NULL) {
                ret = -E_NO_MEM;
                goto bad_cleanup_mmap;
            }
            // 整页先清零，BSS、首尾页的空余字节和纯 BSS 段都不会泄露旧数据。
            unsigned char *dest = page2kva(page);
            memset(dest, 0, PGSIZE);
            uintptr_t begin = (la < ph.p_va) ? ph.p_va : la;
            uintptr_t end = (la + PGSIZE < file_end) ? la + PGSIZE : file_end;
            if (begin < end) {
                memcpy(dest + begin - la, binary + ph.p_offset + begin - ph.p_va,
                       end - begin);
            }
        }
    }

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

    /* LAB5:EXERCISE2 2413902
     * 用户 sp 指向栈顶，epc 指向 ELF 入口；SPP=0 让 sret 返回 U 态。
     * SPIE=1 使返回后恢复中断，实际恢复现场前 SIE 保持关闭。
     */
    struct trapframe *tf = current->tf;
    uintptr_t status = tf->status;
    memset(tf, 0, sizeof(*tf));
    tf->gpr.sp = USTACKTOP;
    tf->epc = elf.e_entry;
    tf->status = (status | SSTATUS_SPIE) & ~(SSTATUS_SPP | SSTATUS_SIE);

    bool intr_flag;
    local_intr_save(intr_flag);
    mm_count_inc(mm);
    current->mm = mm;
    current->pgdir = PADDR(mm->pgdir);
    lsatp(current->pgdir);
    asm volatile("sfence.vma\n\tfence.i" ::: "memory");
    local_intr_restore(intr_flag);
    return 0;

bad_cleanup_mmap:
    load_icode_cleanup(mm);
    return ret;
}

int
do_execve(const char *name, size_t len, unsigned char *binary, size_t size) {
    struct mm_struct *old = current->mm;
    if (name == NULL || binary == NULL || len == 0 || size == 0 ||
        len > (uintptr_t)-1 - (uintptr_t)name ||
        size > (uintptr_t)-1 - (uintptr_t)binary ||
        !user_mem_check(old, (uintptr_t)name, len, 0)) return -E_INVAL;
    char local_name[PROC_NAME_LEN+1];
    memset(local_name, 0, sizeof(local_name));
    if (len > PROC_NAME_LEN) len = PROC_NAME_LEN;
    if (!copy_from_user(old, local_name, name, len, 0)) return -E_INVAL;
    // Stage user ELF in kernel-owned pages before replacing its address space.
    struct Page *staging = NULL;
    size_t npages = 0;
    if (old != NULL) {
        if (!user_mem_check(old, (uintptr_t)binary, size, 0)) return -E_INVAL;
        npages = (size - 1) / PGSIZE + 1;
        if (npages > nr_free_pages()) return -E_NO_MEM;
        staging = alloc_pages(npages);
        if (staging == NULL) return -E_NO_MEM;
        unsigned char *buf = page2kva(staging);
        if (!copy_from_user(old, buf, binary, size, 0)) {
            free_pages(staging, npages);
            return -E_INVAL;
        }
        binary = buf;
    } else if (!KERN_ACCESS((uintptr_t)binary, (uintptr_t)binary+size)) {
        return -E_INVAL;
    }
    // load_icode commits the new mm and trapframe only after full success.
    int ret = load_icode(binary, size);
    if (staging != NULL) free_pages(staging, npages);
    if (ret != 0) return ret;
    if (old != NULL && mm_count_dec(old) == 0) {
        exit_mmap(old);
        put_pgdir(old);
        mm_destroy(old);
    }
    set_proc_name(current, local_name);
    return 0;
}

// LAB5 function4 (2412565): yield
int
do_yield(void) {
    current->need_resched = 1;
    return 0;
}

int
do_wait(int pid, int *code_store) {
    struct mm_struct *mm = current->mm;
    if (code_store != NULL &&
        !user_mem_check(mm, (uintptr_t)code_store, sizeof(int), 1)) {
        return -E_INVAL;
    }
    for (;;) {
        bool intr_flag, haskid = 0;
        struct proc_struct *proc = NULL;
        // 查找子进程到设置睡眠状态之间不能被打断，避免错过子进程的退出唤醒。
        local_intr_save(intr_flag);
        if (current->flags & PF_EXITING) {
            local_intr_restore(intr_flag);
            do_exit(-E_KILLED);
        }
        if (pid != 0) {
            proc = find_proc(pid);
            if (proc != NULL && proc->parent == current) {
                haskid = 1;
                if (proc->state != PROC_ZOMBIE) proc = NULL;
            }
            else {
                proc = NULL;
            }
        }
        else {
            for (proc = current->cptr; proc != NULL; proc = proc->optr) {
                haskid = 1;
                if (proc->state == PROC_ZOMBIE) break;
            }
        }
        if (proc != NULL) {
            if (proc == idleproc || proc == initproc) {
                panic("wait idleproc or initproc.\n");
            }
            int exit_code = proc->exit_code;
            if (code_store != NULL &&
                !copy_to_user(mm, code_store, &exit_code, sizeof(exit_code))) {
                local_intr_restore(intr_flag);
                return -E_INVAL;
            }
            unhash_proc(proc);
            remove_links(proc);
            local_intr_restore(intr_flag);
            // 子进程已停止执行，父进程此时才可以释放其内核栈和 PCB。
            put_kstack(proc);
            kfree(proc);
            return 0;
        }
        if (!haskid) {
            local_intr_restore(intr_flag);
            return -E_BAD_PROC;
        }
        current->state = PROC_SLEEPING;
        current->wait_state = WT_CHILD;
        schedule();
        local_intr_restore(intr_flag);
        // 唤醒只表示条件可能变化，重新查找，不能直接假定子进程已退出。
    }
}

// LAB5 function4 (2412565): terminate process
int
do_kill(int pid) {
    bool intr_flag;
    local_intr_save(intr_flag);
    struct proc_struct *proc = find_proc(pid);
    int ret = -E_INVAL;
    if (proc != NULL && proc != idleproc && proc != initproc &&
        proc->state != PROC_ZOMBIE) {
        if (proc->flags & PF_EXITING) ret = -E_KILLED;
        else {
            proc->flags |= PF_EXITING;
            if (proc->state == PROC_SLEEPING && (proc->wait_state & WT_INTERRUPTED))
                wakeup_proc(proc);
            ret = 0;
        }
    }
    local_intr_restore(intr_flag);
    return ret;
}

static int
kernel_execve(const char *name, unsigned char *binary, size_t size) {
    size_t len = strlen(name);
    register uintptr_t a0 asm("a0") = SYS_exec;
    register uintptr_t a1 asm("a1") = (uintptr_t)name;
    register uintptr_t a2 asm("a2") = len;
    register uintptr_t a3 asm("a3") = (uintptr_t)binary;
    register uintptr_t a4 asm("a4") = size;
    register uintptr_t a7 asm("a7") = 10;

    // S 态通过四字节 ebreak 借用系统调用返回链；a7=10 是现有入口的识别标记。
    asm volatile (".option push\n"
                  ".option norvc\n"
                  "ebreak\n"
                  ".option pop"
                  : "+r"(a0)
                  : "r"(a1), "r"(a2), "r"(a3), "r"(a4), "r"(a7) : "memory");
    int ret = (int)a0;
    cprintf("ret = %d\n", ret);
    return ret;
}

static int
user_main(void *arg) {
    // 从已链接进内核镜像的用户程序中选择目标，成功后不再返回这里。
#ifdef TEST
    KERNEL_EXECVE2(TEST, TESTSTART, TESTSIZE);
#else
    KERNEL_EXECVE(exit);
#endif
    panic("user_main execve failed.\n");
}

static int
init_main(void *arg) {
    cow_selftest();
    size_t nr_free_pages_store = nr_free_pages();
    size_t kernel_allocated_store = kallocated();

    int pid = kernel_thread(user_main, NULL, 0);
    if (pid <= 0) {
        panic("create user_main failed.\n");
    }

    // 等待自己的子进程及被收养的孤儿进程，逐个回收僵尸对象。
    int ret;
    while ((ret = do_wait(0, NULL)) == 0) {
        schedule();
    }

    assert(ret == -E_BAD_PROC);
    cprintf("all user-mode processes have quit.\n");
    assert(initproc->cptr == NULL && initproc->yptr == NULL && initproc->optr == NULL);
    assert(nr_process == 2);
    assert(list_next(&proc_list) == &(initproc->list_link));
    assert(list_prev(&proc_list) == &(initproc->list_link));

    // 真实比较前后资源数量，不能只打印一条“检查通过”。
    assert(nr_free_pages_store == nr_free_pages());
    assert(kernel_allocated_store == kallocated());
    cprintf("init check memory pass.\n");
#ifdef DEBUG_GRADE
    sbi_shutdown();
#endif
    // All user processes are reaped. Keep the protected init thread alive.
    for (;;) {
        bool intr_flag;
        local_intr_save(intr_flag);
        current->state = PROC_SLEEPING;
        current->wait_state = WT_CHILD;
        schedule();
        local_intr_restore(intr_flag);
    }
}

void
proc_init(void) {
    int i;

    list_init(&proc_list);
    for (i = 0; i < HASH_LIST_SIZE; i ++) {
        list_init(hash_list + i);
    }

    if ((idleproc = alloc_proc()) == NULL) {
        panic("cannot alloc idleproc.\n");
    }

    idleproc->pid = 0;
    idleproc->state = PROC_RUNNABLE;
    idleproc->kstack = (uintptr_t)bootstack;
    idleproc->need_resched = 1;
    set_proc_name(idleproc, "idle");
    nr_process ++;

    current = idleproc;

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
