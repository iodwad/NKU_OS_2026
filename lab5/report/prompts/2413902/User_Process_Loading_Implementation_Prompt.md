[PROMPT]

任务：
基于当前 Lab5 工程，完成“模块二：创建加载第一个用户进程”。主要修改 kern/process/proc.c，使内核能创建过渡线程、装入 ELF 用户程序，通过异常返回进入 U 态，并由父进程等待和回收退出的子进程。

操作要求：
1. 必须在项目中修改实际文件。先阅读 proc.c、proc.h、elf.h、memlayout.h、vmm.h、pmm.h、riscv.h，以及 syscall.c、trap.c、trapentry.S 中相关接口，再补全本模块。
2. 本模块涉及八个函数。部分函数已经有实现，应先核对，正确的内容保留，只补充缺失或修正必要逻辑，不要重新覆盖整个文件。
3. 保留原有 LAB2、LAB3、LAB4 注释和学号。本人完成的 LAB5 标记填写 2413902，未完成或不属于本模块的 YOUR CODE 保留。
4. 不修改模块一的系统调用分发和异常处理，不实现模块三的进程复制、模块四的退出与终止，也不实现 COW。跨模块问题单独说明位置、原因和影响。
5. 保持现有函数签名、数据结构布局、宏和用户程序选择方式。允许增加必要的 static 辅助函数。

输出要求：
按照下面的上下文和规格修改代码，添加简短中文注释。说明实际修改、关键设计及验证结果；如果其他模块尚未完成，应明确哪些检查无法进行，不把编译成功当成整个实验运行成功。


[RELY]

一、工程与运行环境

工程根目录为已下载的 lab5/code，目标为 RISC-V RV64、Sv39，基本页大小为 PGSIZE。

本模块的主要执行链：
proc_init
→ kernel_thread(init_main, ...)
→ init_main 创建 user_main
→ user_main 选择镜像中的用户程序
→ kernel_execve
→ 系统调用处理
→ do_execve
→ load_icode
→ __trapret / RESTORE_ALL / sret
→ 用户程序入口。

exec 替换当前进程的程序映像，不另建一个 PID。

二、现有实现需要遵守的约定

1. 当前 proc_struct 中保存根页表物理地址的字段叫 cr3，
   不要沿用 Lab4 版本的 pgdir 字段名。
   mm->pgdir 则是根页表的内核虚拟地址。
   boot_cr3 是启动页表的物理地址。

2. lcr3() 在当前工程中通过写 satp 启用 Sv39：
   MODE 为 8，根页表物理地址右移 RISCV_PGSHIFT 后形成 PPN。
   写 satp 与失效旧 TLB 是两件事，需要核对相关同步。
   当前公共 flush_tlb() 存在旧式 sfence.vm 写法，若与工具链不兼容，
   应指出依赖问题，不静默修改范围之外的公共代码。

3. kernel_thread_entry 从 s0 取得线程函数，从 s1 取得参数。
   copy_thread、do_fork 和调度切换属于现有依赖，需核对其约定。

4. 当前 kernel_execve 已采用 ebreak 路径：
   a0 = SYS_exec；
   a1 = name；
   a2 = 名称长度；
   a3 = binary；
   a4 = size；
   a7 = 10。
   trap.c 的断点处理识别 a7 == 10，前移 epc 后调用 syscall()。
   保留这条已接好的路径，ebreak 必须与处理器约定的 4 字节长度一致。
   不改为直接调用 do_execve，也不使用 S 态 ecall 替代这条启动路径。

5. 当前 sys_exec 允许 mm == NULL 的可信内核启动请求进入 do_execve；
   普通用户态传入 ELF 映像的路径仍返回 -E_UNIMP。
   本任务先完成已有的内核镜像启动路径，不擅自扩展模块一。

三、相关数据

struct proc_struct 中本模块关注：
state、pid、runs、kstack、need_resched、parent、mm、
context、tf、cr3、flags、name、list_link、hash_link、
exit_code、wait_state、cptr、yptr、optr。

其中：
cptr 为子进程链入口；
optr、yptr 为兄弟关系指针。

struct trapframe：
gpr 保存通用寄存器；
status 对应 sstatus；
epc 对应 sepc；
另有 tval、cause。

ELF 数据：
struct elfhdr：e_magic、e_entry、e_phoff、e_phentsize、e_phnum 等。
struct proghdr：p_type、p_flags、p_offset、p_va、
p_filesz、p_memsz 等。
仅 ELF_PT_LOAD 段需要装载。
ELF_PF_R、ELF_PF_W、ELF_PF_X 表示段权限。

四、可用接口和常量

进程管理：
kmalloc、kfree、do_fork、find_proc、set_proc_name、
set_links、remove_links、hash_proc、unhash_proc、
put_kstack、wakeup_proc、schedule、do_exit。

内存管理：
mm_create、mm_destroy、setup_pgdir、put_pgdir、
mm_map、exit_mmap、pgdir_alloc_page、page2kva、
PADDR、mm_count_inc、mm_count_dec、user_mem_check。

辅助操作：
memset、memcpy、strlen、local_intr_save、local_intr_restore。

主要常量：
PROC_UNINIT、PROC_RUNNABLE、PROC_SLEEPING、PROC_ZOMBIE；
PF_EXITING、WT_CHILD、WT_INTERRUPTED；
CLONE_VM、PROC_NAME_LEN、KSTACKSIZE；
USTACKTOP、USTACKSIZE、PGSIZE；
VM_READ、VM_WRITE、VM_EXEC、VM_STACK；
PTE_U、PTE_V、PTE_R、PTE_W、PTE_X、PTE_USER；
SSTATUS_SPP、SSTATUS_SPIE、SSTATUS_SIE。

KERNEL_EXECVE、KERNEL_EXECVE2 已提供用户程序的镜像符号和大小。
保留 TEST、TESTSTART、TESTSIZE 对应的测试选择方式。


[GUARANTEE]

必须核对并按需补全以下八个接口，全部位于 kern/process/proc.c：

static int init_main(void *arg);

static struct proc_struct *alloc_proc(void);

int kernel_thread(int (*fn)(void *), void *arg,
                  uint32_t clone_flags);

int do_wait(int pid, int *code_store);

static int user_main(void *arg);

static int kernel_execve(const char *name,
                         unsigned char *binary, size_t size);

int do_execve(const char *name, size_t len,
              unsigned char *binary, size_t size);

static int load_icode(unsigned char *binary, size_t size);

setup_pgdir、put_pgdir 等已有辅助函数优先复用，不改变公开接口。


[SPECIFICATION]

1. alloc_proc

Pre-Condition：
内核堆分配器已初始化，进程管理相关全局定义可用。

Post-Condition：
成功返回尚未发布到全局进程结构中的 PCB，各字段处于安全初始状态。

Case 1：分配成功。
状态设为 PROC_UNINIT，PID 尚未分配，运行次数和调度标志清零；
内核栈、父进程、mm 和 tf 尚未绑定；
context、完整名称数组及相关管理字段正确初始化；
cr3 使用 boot_cr3；
exit_code、wait_state 清零；
cptr、yptr、optr 为空，链表节点处于安全状态。

Case 2：分配失败。
返回 NULL，不更新进程计数、链表或进程树。

Requirements：
不能在这里把未完成初始化的 PCB 标记为可运行，
也不在这里为它分配 PID 或创建用户地址空间。


2. kernel_thread

Pre-Condition：
fn 是有效内核线程入口，当前进程及 do_fork 的创建接口可用。

Post-Condition：
成功返回新线程 PID，新线程首次执行时能以 S 态调用 fn(arg)。

Case 1：创建成功。
按 kernel_thread_entry 的真实约定准备函数和参数，
设置内核线程入口及正确的初始特权级、中断恢复状态，
通过现有进程创建接口完成创建。

Case 2：创建失败。
原样返回负错误码，不额外发布不完整线程。

Requirements：
使用清零后的临时 trapframe；
保持 CLONE_VM 约定，不在本函数中重复实现 do_fork 或直接执行 fn。


3. init_main

Pre-Condition：
当前线程为 initproc，进程创建、等待和调度接口可用。

Post-Condition：
创建运行 user_main 的线程，并等待用户进程链路结束后完成收尾检查。

Case 1：线程创建成功。
等待并回收自己的子进程，必要时让出 CPU，
直到没有可等待的子进程。

Case 2：线程创建失败。
按框架方式报告错误，不使用无效 PID 继续执行。

Requirements：
保留现有输出和进程树、进程计数、链表检查。
不能仅凭打印信息声称内存无泄漏；如需使用已有内存统计，
应说明检查是否依赖其他模块全部完成。


4. user_main

Pre-Condition：
当前执行流仍是内核线程，目标 ELF 已通过构建系统嵌入内核镜像。

Post-Condition：
选择指定用户程序，发起当前进程映像替换；
成功后执行流进入用户程序，不继续执行原 user_main 的后续逻辑。

Case 1：启用 TEST。
通过 KERNEL_EXECVE2 使用 TEST、TESTSTART、TESTSIZE 指定的程序。

Case 2：未启用 TEST。
保留框架默认的 KERNEL_EXECVE(exit) 选择方式。

Case 3：执行请求返回。
按框架报告启动失败，不能把正常返回当成已进入用户态。

Requirements：
不引入磁盘文件加载，不更改已有镜像符号命名规则。


5. kernel_execve

Pre-Condition：
在 S 态内核线程中调用，当前内核栈和 Trap 入口有效；
name、binary、size 来自可信且在加载期间持续有效的内核内存；
现有断点系统调用入口能够处理本请求。

Post-Condition：
通过已有 ebreak 机制进入系统调用及通用 Trap 返回路径。
成功时从新用户程序入口进入 U 态；失败且能返回时提供错误码。

Case 1：加载成功。
使用 do_execve/load_icode 更新的 Trap Frame，
在异常返回时进入用户程序，不再回到旧内核线程的调用点。

Case 2：请求失败。
遵守现有返回寄存器约定；若 do_execve 已终止当前进程，
不得假定还能返回原调用点。

Requirements：
与当前 a0～a4、a7 的传参和标记保持一致；
正确声明内联汇编的输入、输出和内存影响；
保留四字节 ebreak 约束；
不得仅调用 do_execve 后普通 return 来代替特权级切换。


6. do_execve

Pre-Condition：
current、current->tf 有效；
参数指针符合当前调用来源的访问约定；
binary 在回收旧 mm 后仍然可访问。
本模块首先支持内核镜像中的可信 ELF。

Post-Condition：
成功时当前进程使用新程序的地址空间和初始用户现场，
进程名称更新，PID 与父子关系保持不变。

Case 1：名称等参数不合法。
在破坏旧地址空间前返回错误。
名称长度按 PROC_NAME_LEN 限制，并保证结尾为零。

Case 2：存在旧 mm。
先保存仍需使用的名称，切换到安全的内核页表，
减少旧 mm 引用；最后一个引用消失时回收旧映射、页表和 mm。
随后使当前进程处于可加载新映像的状态。

Case 3：没有旧 mm。
支持过渡内核线程首次装载用户程序，不误回收启动页表。

Case 4：装载失败。
若旧映像已被销毁，按框架进入退出路径，
不能返回旧用户现场继续运行，也不能留下悬空的页表地址。

Requirements：
保留 mm 引用计数语义，不能无条件销毁共享 mm。
不能释放旧地址空间后继续读取其中的名称或 ELF 数据。
普通用户态 ELF 参数的安全暂存涉及模块一，应明确接口依赖，
不通过删除检查或扩大权限来绕过。


7. load_icode

Pre-Condition：
current->mm 为空，当前 Trap Frame 有效；
binary 指向可读取的 ELF 缓冲区，size 为其实际长度；
物理页、页表和虚拟内存管理接口已经可用。

Post-Condition：
成功返回 0；当前进程拥有新的 mm、用户页映射和用户栈，
cr3 与 mm->pgdir 相符，Trap Frame 已准备好进入 ELF 入口。
失败返回负错误码，释放本次创建且不再使用的资源。

Case 1：ELF 无效。
在解引用前检查必要的头部、程序头表及段内容边界；
拒绝错误魔数、越界或溢出、p_filesz 大于 p_memsz、
非法用户地址区间和不合约定的入口。
错误处理不能读取缓冲区之外的数据。

Case 2：正常装载。
按 ELF_PT_LOAD 程序段建立 VMA 和物理页映射，
复制文件中的代码、数据，并将段内剩余内存区域清零；
正确处理非页对齐、跨页以及仅有 BSS 的段。
权限来自段标志，用户页具备 PTE_U；
RISC-V 可写页必须同时具备读权限，不能生成仅 W 的非法组合。

Case 3：建立用户栈。
在框架规定的用户栈区间建立可读写 VMA，
按现有约定预分配栈顶四页；
栈页分配失败走错误清理，不用 assert 代替资源不足处理。

Case 4：构造首次用户现场。
用户 sp 指向 USTACKTOP，epc 指向 ELF 的 e_entry；
清除 SPP，使 sret 返回 U 态；
设置 SPIE，并在恢复前保持 SIE 关闭；
保留其余必要且合理的状态位，不把 status 无条件清零。
清除旧通用寄存器现场，不把旧内核执行状态带入用户程序。

Case 5：中途资源不足或映射失败。
撤销已建立的映射，回收页表与 mm，保持引用计数正确；
不重复释放，不让 current 指向已释放资源。

Requirements：
复用框架的 ELF 装载结构和错误清理路径。
在新地址空间完整可用后再提交到 current；
如果提交后失败，先切回安全页表再清理。
核对页表切换后的 TLB 同步和写入代码后的指令可见性，
按 RISC-V 约定完成必要同步。
不扩展动态链接、文件系统加载或 COW。


8. do_wait

Pre-Condition：
current 是有效父进程，进程树和退出唤醒接口遵守现有约定；
code_store 非空时，指向可写的退出码存储位置。

Post-Condition：
成功回收一个符合条件的僵尸子进程，按需写回退出码并返回 0；
没有符合条件的子进程时返回 -E_BAD_PROC。

Case 1：pid 非零。
只等待指定 PID 且 parent 为 current 的子进程，
不能回收其他进程的子进程。

Case 2：pid 为零。
沿子进程链查找任意一个可回收的僵尸子进程。

Case 3：找到僵尸子进程。
写回退出码，从 PID 哈希表、进程链表和父子关系中移除，
正确更新计数，再释放子进程内核栈与 PCB。
用户地址空间按 do_exit 的责任划分处理，不重复回收。

Case 4：有目标子进程，但尚未退出。
设置 PROC_SLEEPING 和 WT_CHILD 后交给调度器；
唤醒后重新检查条件。
若等待期间收到 PF_EXITING，按现有约定退出。

Case 5：退出码指针不可写。
返回 -E_INVAL，不回收目标子进程。

Requirements：
修改全局进程关系时使用适当的中断保护；
协调条件检查、睡眠和退出唤醒，避免丢失唤醒。
不忙等，不回收 idleproc 或 initproc，
不释放仍在运行的线程所使用的内核栈。


模块验证要求：

1. 检查八个函数是否符合真实框架，重点确认 PCB 新增字段、
   ELF/BSS 装载、用户栈以及 sp/epc/status 的设置。
2. 在依赖齐全后验证首次进入 U 态，确认执行地址、栈指针和特权级；
   之后再结合 exit 用户程序验证等待、退出码和最终回收。
3. 检查无子进程、重复等待、非法指针、非法 ELF 和内存不足等路径。
4. 若 do_fork、do_exit、页表接口或 Trap 返回尚未完成，
   分别报告本模块已验证的内容和剩余联调依赖，不修改其他模块来掩盖问题。


> **最终官方版本接口核对：** 本提示词保留开发阶段的设计和实现记录。最终提交以课程 Lab5 原始 ZIP 为准，页表字段/接口采用 pgdir、boot_pgdir_pa、boot_pgdir_va、lsatp；无效及空系统调用槽返回 -E_INVAL。官方框架不含 swap 后端；评分以原版 make grade 为准，补充测试单独记录。
