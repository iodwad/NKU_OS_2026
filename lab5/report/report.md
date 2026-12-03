# 操作系统实验报告

## 实验基本信息

| 项目 | 内容 |
|---|---|
| 实验名称 | Lab5:用户程序 |
| 小组成员 | 张宸笛号—2412565、朱泽帅—2411560、马梓涵—2413902 |
| 实验实现完成日期 | 2026-12-03（官方代码迁移及验证） |
| 实验报告更新日期 | 2026-12-03 |

### 小组分工

实验如何分工：

| 成员 | 负责的练习/模块 |
|---|---|
| 朱泽帅—2411560 | 用户态系统调用，包括异常入口、系统调用分发和各个 `sys_*` 处理函数。 |
| 马梓涵—2413902 | 创建加载第一个用户进程，包括 `alloc_proc()`、`kernel_thread()`、`init_main()`、`user_main()`、`kernel_execve()`、`do_execve()`、`load_icode()`、`do_wait()`。 |
| 张宸笛号—2412565 | 复制用户进程；进程退出、让出 CPU 与终止；其余扩展与调试任务，包括 COW 和系统调用的双重 GDB 调试。 |

前置代码迁移、接口对接、工程合并与整体联调由三人合作。

实验报告如何分工：

| 报告部分 | 负责人 |
|---|---|
| 实验基本信息、第一至第三部分 | 马梓涵—2413902 |
| 4.1 系统调用与异常返回 | 朱泽帅—2411560 |
| 4.2 第一个用户进程的创建和加载 | 马梓涵—2413902 |
| 4.3 用户进程复制、4.4 进程退出、让出与终止 | 张宸笛号—2412565 |
| COW 扩展、系统调用调试及其余扩展问题 | 张宸笛号—2412565 |
| 各模块测试记录、知识点总结、全文整合与检查 | 三人合作 |

---

## 一、实验目的

本实验在前面物理内存管理、异常处理和内核线程调度的基础上，进一步运行用户程序，并通过系统调用完成进程管理。具体目标如下：

1. **理解用户态和内核态之间的切换。** 了解用户程序为什么不能直接执行特权操作，掌握 `ecall` 进入内核、`sret` 返回用户态的过程，以及用户栈和内核栈之间的切换。
2. **掌握系统调用的处理流程。** 理解系统调用号、参数和返回值的寄存器约定，完成从用户库封装、异常处理到内核分发的衔接，正确处理非法编号和用户指针。
3. **理解第一个用户进程如何启动。** 将内核线程创建、ELF 装载、用户页表和用户栈建立、Trap Frame 设置连起来，使 CPU 能从用户程序入口开始执行。
4. **掌握用户进程的创建与回收。** 理解 `fork` 复制现场和地址空间、`exec` 替换程序映像、`exit` 退出及 `wait` 回收子进程的关系，维护父子关系、进程状态和资源引用。
5. **理解页面共享与写时复制。** 在基本进程复制的基础上分析 COW，区分普通只读页面和因共享而暂时写保护的页面，理解写缺页、页面复制和引用计数之间的联系。
6. **通过调试检查实际执行过程。** 使用 QEMU 和 GDB 观察系统调用、特权级切换及异常返回，结合运行结果检查寄存器、页表和进程状态是否符合预期。

---

## 二、实验环境

实验使用 Windows 下的 WSL2 Ubuntu 22.04 环境，面向 RISC-V RV64 架构进行交叉编译。主要工具包括 `riscv64-unknown-elf-gcc 10.2.0`、GNU Make、QEMU 6.2.0 和 `gdb-multiarch 12.1`。内核在 QEMU 的 `virt` 机器上运行，使用默认 OpenSBI 固件，页表采用 Sv39 分页模式。代码通过 VS Code 查阅和编辑，使用 Git 和 GitHub 的 `lab5` 分支进行版本管理。

用户程序由交叉工具链编译为 ELF，再作为数据链接到内核镜像中。运行时，内核从镜像中取得程序内容，按照 ELF 程序头建立用户地址空间。本实验不依赖文件系统按路径读取可执行文件。

### 课程原始代码与评分基准

最终提交基于课程发布的 Lab5 原始 ZIP（解压目录 lab5_new），而不是早期用于独立调试的公开 uCore 模板。原始 ZIP SHA-256 为 `4dd863d539fc70eb6df24eaab2b45cda7cbf9c7d47817fbee20bda4926b42ae2`。保留课程 Makefile 的 grade 流程（复制到临时目录、注入测试、编译和评分）及原版 grade.sh、inject.py、test_lab5.c、test_lab5.h；课程原有用户测试源码也保持字节一致。见[校验记录](./validation/official2026/official-source-verification.json)。

迁移中沿用 Lab4 的 DTB 内存发现和物理页分配实现，并按官方接口统一使用 `pgdir`、`boot_pgdir_pa`、`boot_pgdir_va`、`lsatp`。QEMU 启动兼容层只将课程旧式 loader 启动参数转换为本机适用的 -kernel 参数，其他命令行参数直接转发；不读写评分数据。GDB 工具选择允许使用本机 gdb-multiarch。官方断言与评分规则均未修改。

### AI 工具使用情况

| 成员 | AI 编程工具 | 底层模型 | 备注 |
|---|---|---|---|
| 张宸笛号—2412565 | ChatGPT | GPT-6.1 | |
| 朱泽帅—2411560 | ChatGPT | GPT-6.1 | |
| 马梓涵—2413902 | ChatGPT | GPT-6.1 | |

---

## 三、实验整体逻辑分析

### 3.1 本章节的逻辑主线

这次实验是在 Lab4 的基础上，让内核能够运行用户程序，并处理程序运行中提出的系统调用请求。前面的内核线程都运行在 S 态，共享内核地址空间；这次需要为用户程序建立用户地址空间和用户栈，再让 CPU 进入权限受限的 U 态。我们需要弄清楚的主要是三个问题：程序怎样开始运行，运行时怎样使用内核服务，以及结束后怎样回收资源。

用户程序的 ELF 文件在构建时就被链接进内核镜像，随镜像一起放入内存。不过，这时只是内核能读到程序的内容，还没有为它准备好运行环境。接下来要解析 ELF，为可装载段分配页面、建立映射、复制代码和数据，并把 BSS 清零。用户栈和寄存器现场也准备好后，才能通过异常返回进入 U 态，从程序入口开始执行。

实验中的几部分可以按这个过程联系起来：系统调用负责接收用户程序的请求，程序装载负责启动第一个用户程序，进程复制负责创建子进程，退出和等待负责最后的资源回收。这些功能会共同使用 PCB、Trap Frame、页表和调度器，因此实现时还要检查它们之间的配合。例如，子进程退出时需要唤醒等待中的父进程，父进程才能继续完成回收。

| 部分 | 主要接口 | 作用 |
|---|---|---|
| 用户态系统调用 | 用户库封装、`exception_handler()`、`syscall()`、`sys_*` | 传递请求，检查编号和参数，将结果返回用户程序 |
| 用户进程启动 | `init_main()`、`user_main()`、`kernel_execve()` | 从内核线程发起用户程序的执行请求 |
| 程序装载 | `do_execve()`、`load_icode()` | 替换程序映像，建立用户映射、用户栈和首次执行现场 |
| 用户进程复制 | `do_fork()`、`copy_mm()`、`dup_mmap()`、`copy_range()` | 准备子进程现场，复制或按约定共享地址空间 |
| 退出与等待 | `do_exit()`、`do_wait()`、`do_kill()` | 处理退出码、睡眠唤醒、父子关系和资源回收 |
| 调度与切换 | `do_yield()`、`schedule()`、`proc_run()`、`switch_to()` | 让出 CPU，选择并切换到可运行进程 |

### 3.2 第一个用户程序的启动过程

从启动代码往下看，`proc_init()` 先建立 `idleproc`，再创建执行 `init_main()` 的内核线程。`init_main()` 接着创建执行 `user_main()` 的线程，自己等待子进程结束。`user_main()` 通过 `KERNEL_EXECVE` 等宏取得用户 ELF 的起点和大小，然后调用 `kernel_execve()` 发起执行请求。

理解这一步时，我们需要注意，装好程序并不代表 CPU 已经进入用户态。当前框架用带有约定标记的 `ebreak` 触发异常，再通过系统调用分发进入 `do_execve()`。这样在装载完成后，就能沿已有的 Trap 返回代码恢复新的用户现场，最终通过 `sret` 进入 U 态。

```text
proc_init()
  → 创建执行 init_main() 的内核线程
  → init_main() 创建执行 user_main() 的线程
  → 调度执行 user_main()
  → KERNEL_EXECVE / KERNEL_EXECVE2 选择用户 ELF
  → kernel_execve() → ebreak → 异常处理与系统调用分发
  → do_execve() → load_icode()
  → __trapret → RESTORE_ALL → sret
  → 从 ELF 入口开始执行用户程序
```

在 `load_icode()` 中，我们重点检查三个字段：`sp` 要指向用户栈顶，`epc` 要指向 ELF 入口，`status` 要设置为适合返回用户态的状态。其中 SPP 清零，SPIE 置一，恢复现场前 SIE 保持关闭。入口、栈或特权级只要有一项设置错误，即使代码已经复制进内存，用户程序也无法正常开始运行。

### 3.3 用户程序运行后的系统调用

用户程序开始运行后，输出字符、创建子进程和退出等操作都需要内核提供服务。用户库先把这些操作包装成系统调用：按照本工程的约定，将编号放入 `a0`，参数依次放入 `a1` 至 `a5`，再执行 `ecall`。进入内核后，异常入口使用本进程的内核栈保存现场，`syscall()` 再根据编号找到对应的处理函数。

```text
用户库函数 → ecall → __alltraps → trap()
  → exception_handler() → syscall() → sys_* → do_*
  → 将普通返回值写入保存的 a0
  → __trapret → sret → 用户程序继续执行
```

处理完普通系统调用后，内核把结果写入保存的 `a0`，恢复现场，让用户程序继续执行。保存的返回地址还要加 4，跳过刚才那条 `ecall`，否则会反复进入同一次调用。`exec` 和 `exit` 的情况有所不同：成功的 `exec` 改为执行新程序，成功的 `exit` 则不再返回原用户代码。另外，用户传入的指针需要检查整个读写区间，地址非空并不能说明它可以安全访问。

### 3.4 进程复制、退出和资源回收

`fork` 的作用是从当前进程创建子进程，需要准备新的 PCB、内核栈、寄存器现场和用户地址空间。父子进程会从同一次调用后继续执行，但返回值不同：父进程得到子进程 PID，子进程得到 0。在基本复制方式下，子进程的用户页面有自己的副本，所以两边修改数据不会互相覆盖；如果创建标志要求共享地址空间，就要另外处理引用关系。

进程退出后，资源回收要由 `exit` 和 `wait` 配合完成。子进程先放弃自己的用户地址空间引用，必要时回收页面和页表，保存退出码，进入僵尸态，并唤醒正在等待的父进程。它执行退出代码时还在使用自己的内核栈，因此这时不能直接释放内核栈和 PCB。父进程在 `do_wait()` 中找到这个僵尸子进程后，才完成剩余回收。如果有符合条件的子进程，但还没有退出，父进程就睡眠等待；被唤醒后需要重新查找，确认是否已经可以回收。

`yield` 和 `kill` 也要与这套流程配合。`yield` 设置重新调度标记，返回用户态前由内核检查并进行调度；`kill` 为目标进程设置退出标志，必要时将它从可中断等待中唤醒，再由后续执行路径处理退出。因此，检查这些函数时还要看进程状态和等待原因有没有一起更新。

### 3.5 扩展与调试思路

COW 的思路是先共享，等确实需要写入时再复制。`fork` 后，父子进程暂时使用相同的物理页，把原本可写的共享映射改为写保护。某一方写入时触发写缺页，内核再检查共享情况：如果还有其他映射，就复制一页给写入方；如果已经独占，就可以直接恢复写权限。处理完成后要更新引用计数和 TLB，再重试原来的写指令。本来就只读的页面不能因为触发写缺页而变成可写。

调试时，我们按执行顺序逐步检查：先看用户程序能否从正确入口进入 U 态，再看一次系统调用的参数和返回值，最后把 `fork`、`wait`、`exit` 连起来运行。这样出现问题时，比较容易判断是装载、现场恢复还是进程管理出了问题。双重 GDB 调试进一步观察 `ecall` 和 `sret`：一边跟踪 ucore 的处理代码，一边查看 QEMU 怎样模拟指令执行和特权级变化。具体实现和实际测试结果在后续章节中记录。

---

## 四、功能模块实现

### 4.1 系统调用与异常返回

以下描述模块一的实现、历史迭代及最终联调。早期公开模板的记录只用于解释问题来源，最终评分和运行结果以第五部分官方版本验证为准。

**负责人　朱泽帅（2411560）**

#### 4.1.1 跟踪一次 `getpid()`

在 `hello` 的串口输出中，`I am process 2.` 里的 2 来自内核的 `current->pid`。沿着这次调用，可以在保存的 `a0` 中先看到系统调用号 18，再看到返回值 2。

| 执行位置 | 此时发生了什么 |
|---|---|
| 用户库 `getpid() → sys_getpid()` | 将编号 `SYS_getpid`（18）放入 `a0`，执行 `ecall`。本实验约定 `a1` 至 `a5` 传参数，这个调用不需要参数。 |
| 汇编入口 `__alltraps` 和 `trap()` | 在进程内核栈上保存寄存器及 CSR。`trap()` 暂存原来的 `current->tf`，把本次现场挂到该字段，C 分发函数因此能取到用户寄存器。 |
| `exception_handler() → syscall()` | 识别 `CAUSE_USER_ECALL` 后将 `tf->epc` 加 4，跳过这条四字节的 `ecall`。`syscall()` 按保存的 `a0` 查表，调用内核的 `sys_getpid()`，把结果 2 写入 `tf->gpr.a0`。 |
| `__trapret → RESTORE_ALL → sret` | 恢复时将现场里的 2 装回 CPU 的 `a0`，将更新后的地址装入 `sepc`。用户程序从 `ecall` 的下一条指令继续，用户库读出返回值。 |

这里沿用了框架的 `CAUSE_USER_ECALL` 分支和 `RESTORE_ALL`。`RESTORE_ALL` 根据保存的 `sstatus.SPP` 判断返回的特权级。返回 U 态时，它先把退栈后的内核栈指针写入 `sscratch`，供下一次从 U 态陷入时使用，最后才恢复用户 `sp`。返回 S 态时跳过保存内核栈指针的步骤，沿用异常入口已清零的 `sscratch`。这一步解释了用户程序有自己的栈时，下一次系统调用仍能找到本进程的内核栈。[异常处理](../code/kern/trap/trap.c) · [汇编入口和返回](../code/kern/trap/trapentry.S)

#### 4.1.2 用户封装和分发器的修改

原用户库用可变参数实现统一入口，每次固定取五个参数。`getpid()` 没有实参，`putc` 只传一个字符，继续调用 `va_arg` 会读取调用者没有传入的参数。原汇编还用 `sd` 把八字节寄存器写入四字节的 `int ret`，写入范围超出了变量。我们把内部入口改为五个固定宽度的参数，由各用户封装将未用位置填零。`a0` 用读写约束 `"+r"` 声明，进入汇编时提供编号，退出时直接取回结果，再转为用户接口约定的 `int`。[用户库实现](../code/user/libs/syscall.c)

内核原来先把 `tf->gpr.a0` 赋给 `int num` 再检查范围。这在 RV64 上会丢掉高 32 位。例如 `(1ULL << 32) | SYS_getpid` 的低位正好是 18，截断后就会误入 `getpid`。现在用 `uintptr_t` 检查完整编号，先判范围，再判对应表项，最后才调用函数指针。表外编号返回 `-E_INVAL`（−3），表内预留但尚未注册的编号也返回 `-E_INVAL`（−3），符合官方注入测试对编号 0 的明确约定。两种错误都经 `a0` 返回，调用者还可以发起下一次请求。[内核分发器](../code/kern/syscall/syscall.c) · [编号定义](../code/libs/unistd.h)

分发器的两次检查顺序如下。先排除表外编号，下一行对 `syscalls[num]` 的访问才有定义。

```c
uintptr_t num = tf->gpr.a0;
if (num >= NUM_SYSCALLS) {
    tf->gpr.a0 = -E_INVAL;
    return;
}
if (syscalls[num] == NULL) {
    tf->gpr.a0 = -E_INVAL;
    return;
}
```

#### 4.1.3 九个处理函数怎样使用参数

下面的 `arg[0]` 至 `arg[4]` 分别来自用户寄存器 `a1` 至 `a5`。加上异常入口和统一分发器，本模块共涉及 11 个函数。

| 内核函数 | 编号 | 参数与处理 |
|---|---:|---|
| `sys_exit` | 1 | 将 `arg[0]` 转成退出码交给 `do_exit()`。正常退出后，调用进程的用户代码不再继续。 |
| `sys_fork` | 2 | 调用 `do_fork(0, tf->gpr.sp, tf)`。保存的 `sp` 指向父进程用户栈，后续由进程层为子进程准备现场和地址空间。 |
| `sys_wait` | 3 | 将 PID 和可选退出码指针交给 `do_wait()`。`wait()` 传 `0, NULL`，表示等待任一子进程；`waitpid()` 可指定 PID。非空指针由 `do_wait()` 在当前地址空间检查一个 `int` 的可写范围。 |
| `sys_exec` | 4 | 接收名称、名称长度、映像地址和大小。内核启动及 U 态请求均由 `do_execve()` 处理；验证名称和 ELF 缓冲区，成功替换进程映像，失败保留旧映像。 |
| `sys_yield` | 10 | `do_yield()` 设置 `need_resched`。返回用户态前由 `trap()` 检查此标志并调用调度器。 |
| `sys_kill` | 12 | 把目标 PID 交给 `do_kill()`。进程层设置退出标志，并在目标处于可中断等待时将其唤醒。 |
| `sys_getpid` | 18 | 读取并返回 `current->pid`。 |
| `sys_putc` | 30 | 对 `arg[0]` 调用一次 `cputchar()`，然后返回 0。用户态 `cprintf()` 格式化出的字符经此路径输出。 |
| `sys_pgdir` | 31 | 遍历当前进程有效用户页表项并打印虚拟地址和权限，成功返回 0。 |

用户态 `exec` 有一个比“地址可读”更严格的条件。早期实现的 `do_execve()` 在调用 `load_icode(binary, size)` 前先切走旧页表，旧地址空间的最后一个引用被释放时还会回收映射。即使在系统调用入口验证过 `binary`，之后也不能再按原用户地址读取 ELF。要支持用户发起的程序替换，装载器需要在旧映射有效期间取得所需内容，或在旧映射仍有效时构建新映像，同时检查 ELF 各段是否落在输入缓冲区内。[进程与装载代码](../code/kern/process/proc.c)

首次启动走另一条入口。此时 `user_main()` 仍是内核线程，传入的是内核镜像中的 ELF。`kernel_execve()` 用 RV64 寄存器传递完整地址，在 `a0` 放 `SYS_exec`，在 `a7` 放断点处理分支识别的标记 10，随后执行 `ebreak`。我们用 `.option norvc` 固定该指令为四字节，与断点分支的 `epc += 4` 一致。因此启动日志里紧跟 `kernel_execve` 的 `Breakpoint` 有明确来源；进入 U 态后，程序通过 `ecall` 发起日常系统调用。

#### 4.1.4 四段式提示词与实现核查

我们沿用 Lab4 的四段式结构，把 AI 辅助实现需要遵守的接口和可检验行为写成提示词。`[PROMPT]` 限定模块一的 11 个函数，`[RELY]` 给出本仓库的寄存器约定和进程层接口，`[GUARANTEE]` 约定编号检查及返回值，`[SPECIFICATION]` 逐个列出调用的输入、结果和边界情况。例如 `wait(0, NULL)` 允许省略退出码，而传入非空退出码指针时必须检查可写性；“空指针一律报错”会破坏已有接口。[按实验规格整理的四段式提示词](./prompts/2411560/Syscall_Implementation_Prompt.md)

初次核对发现，框架已能识别用户态 `ecall`，七个 `sys_*` 也已正确转交请求，因此保留了这些实现。修改集中在分发器、`sys_exec`、`sys_pgdir` 和两处寄存器封装。验证时使用同一个表外编号 32 作前后对照。原分发器停在 `__panic`，修复后用户收到 −3，同一进程继续执行后续检查。这比只观察一次 `hello` 输出更能说明边界处理发生了什么变化。

#### 4.1.5 联调后补齐的系统调用

原先用户态 exec 仅检查参数并返回 -E_UNIMP，页表打印也未实现。最终版本补齐了两者。`sys_exec()` 将完整参数交给 `do_execve()`。它先检查用户名称和 ELF 缓冲区的完整范围，再将用户 ELF 复制到内核拥有的连续物理页；在新地址空间成功建立前保留旧 mm 和 trapframe，失败返回错误且原程序仍可继续。成功时切换到新页表、恢复新程序现场，再清理暂存缓冲区与旧 mm 的最后一个引用。用户库新增 `exec()` 与 `sys_exec()`，保持 a0–a5 的原调用约定。

`sys_pgdir()` 调用新增的 Sv39 用户页表打印函数，按当前进程 VMA 遍历实际有效用户 PTE，显示虚拟地址及 u/r/w/x 权限。它不输出内核映射。最终 `exec_image` 测试验证无效 ELF 不破坏原程序，并由父进程确认子进程成功替换映像后的退出码为 42；`pgdir` 测试同时要求出现真实的 Sv39 页表输出和通过标志。

### 4.2 第一个用户进程的创建和加载

**负责人：马梓涵 2413902**

#### 4.2.1 从内核线程到用户程序

这一部分要解决的是：用户 ELF 已经随内核镜像放进内存，内核怎样为它建立运行环境，并第一次进入 U 态。我们从 `hello` 的启动过程检查这条路径：先由 `init_main()` 创建执行 `user_main()` 的内核线程，再装入选中的程序，最后沿异常返回路径进入用户入口。本节代码对应 [proc.c](../code/kern/process/proc.c)，涉及八个函数。

| 函数 | 在启动和回收中的作用 |
|---|---|
| `alloc_proc()` | 分配 PCB，初始化状态、现场、名称、退出码、等待状态和亲属关系。 |
| `kernel_thread()` | 准备内核线程首次运行的 Trap Frame，再调用 `do_fork()` 创建线程。 |
| `init_main()` | 创建执行 `user_main()` 的线程，等待子进程结束，并检查收尾状态。 |
| `user_main()` | 通过 `KERNEL_EXECVE` 或 `KERNEL_EXECVE2` 选择镜像中的用户 ELF。 |
| `kernel_execve()` | 按现有寄存器约定触发 `ebreak`，让执行请求进入系统调用和 Trap 返回路径。 |
| `do_execve()` | 检查参数、保存名称，先构造新映像，再切换并回收旧地址空间。 |
| `load_icode()` | 检查 ELF，建立用户地址空间，装入各段、准备用户栈和用户态返回现场。 |
| `do_wait()` | 等待指定或任意子进程，取得退出码并回收僵尸进程的剩余资源。 |

`alloc_proc()` 和 `kernel_thread()` 沿用了框架已有的主要逻辑。核对时，我们补齐了 `exit_code` 和两个链表节点的初始化，并将名称清零范围改为 `sizeof(proc->name)`，包含末尾的结束字符位置。新 PCB 仍保持 `PROC_UNINIT`，等待后续创建流程准备好栈、现场和管理关系后，再变为可运行状态。

内核线程首次执行时，`kernel_thread_entry` 从 `s0` 取得函数地址、从 `s1` 取得参数，因此 `kernel_thread()` 要按这个约定填写临时 Trap Frame。此时目标仍是内核线程，SPP 应为 1；后面 `load_icode()` 准备用户程序时，才将返回特权级改为 U 态。

完整启动过程如下。中间的线程必须经过调度才能执行，创建完成不代表已经占用 CPU。

```text
proc_init() 创建执行 init_main() 的内核线程
  → init_main() 创建执行 user_main() 的线程，并等待子进程
  → 调度执行 user_main()
  → KERNEL_EXECVE / KERNEL_EXECVE2 取得用户 ELF
  → kernel_execve() → ebreak → syscall() → sys_exec()
  → do_execve() → load_icode()
  → __trapret → RESTORE_ALL → sret
  → 用户程序入口 → 用户库初始化 → main()
```

这里保留了当前工程的四字节 `ebreak` 入口：`a0` 放 `SYS_exec`，`a1` 至 `a4` 放名称、名称长度、映像地址和大小，`a7=10` 供断点处理分支识别。这样，装载器更新的 Trap Frame 能被通用返回代码恢复。成功执行新程序后，原来的 `user_main()` 不再继续；如果调用返回到它后面的 `panic`，就说明启动失败。

#### 4.2.2 ELF 装载、用户栈与首次返回现场

`do_execve()` 首先检查参数，并将进程名称保存到内核局部数组中。最终实现先保存名称并完整构造新地址空间，提交时通过 `lsatp()` 切换页表并更新 `current->pgdir`，最后释放旧地址空间的引用，避免使用已释放页表。如果旧 `mm` 还有其他引用，只减少引用；最后一个引用消失时，才调用原有接口回收地址空间。

程序映像本身也必须在旧地址空间释放后仍然有效。内核 ELF 镜像可直接使用；用户缓冲区形式的 ELF 则先复制到内核私有暂存页中，再装载新映像。无效输入或装载失败不会提前破坏旧映像。`exec` 替换的是当前进程的程序映像，不分配新的 PID。

`load_icode()` 先检查输入，再创建新的 `mm` 和页表。检查包括 ELF64 小端格式、RISC-V 架构、程序头表范围、段内容范围，以及 `p_filesz <= p_memsz` 等条件。计算地址和长度时还要防止溢出，入口必须位于可执行的可装载段内。本装载器面向课程中的静态用户 ELF，拒绝按页重叠的 LOAD 段，并为用户栈保留独立区间。

装载时只处理 `ELF_PT_LOAD` 程序段。`p_offset` 指明内容在 ELF 中的位置，`p_va` 指明目标虚拟地址，`p_filesz` 是需要复制的文件字节数，`p_memsz` 是该段运行时需要的内存大小。我们逐页分配并清零，再复制当前页与文件内容相交的部分：

```c
unsigned char *dest = page2kva(page);
memset(dest, 0, PGSIZE);
uintptr_t begin = (la < ph.p_va) ? ph.p_va : la;
uintptr_t end = (la + PGSIZE < file_end) ? la + PGSIZE : file_end;
if (begin < end) {
    memcpy(dest + begin - la, binary + ph.p_offset + begin - ph.p_va,
           end - begin);
}
```

先整页清零后，BSS、首尾页的空余字节，以及 `p_filesz=0` 的纯 BSS 段都能得到确定的初值，也避免把物理页中的旧数据带入用户空间。段权限由 ELF 标志转换为 VMA 和 PTE 权限；RISC-V 中可写页面同时设置读权限，避免出现仅 W 的非法组合。

用户栈先通过 `mm_map()` 登记地址区间，再按框架预分配栈顶四页。栈页设置为用户可读写、不可执行，并清零。分配失败时返回错误并回收已申请资源，替换了原来直接用 `assert` 检查分配结果的做法。

最后设置首次用户现场：

```c
struct trapframe *tf = current->tf;
uintptr_t status = tf->status;
memset(tf, 0, sizeof(*tf));
tf->gpr.sp = USTACKTOP;
tf->epc = elf.e_entry;
tf->status = (status | SSTATUS_SPIE) & ~(SSTATUS_SPP | SSTATUS_SIE);
```

`sp` 决定用户栈位置，`epc` 决定从哪里取指，SPP 为 0 则决定 `sret` 返回 U 态。SPIE 置一，并在恢复前保持 SIE 关闭，使返回时的中断状态符合约定。新地址空间完整建立后，才在中断保护下更新 `current->mm`、`current->pgdir` 和 `satp`，随后执行 `sfence.vma` 和 `fence.i`，分别同步地址转换和新装入的指令内容。

装载失败时，新增的内部辅助函数 `load_icode_cleanup()` 只回收本装载器创建的用户映射、末级与中间级页表、根页表和 `mm`，保留共享的内核映射。它也处理“中间页表已分配，但目标数据页尚未成功映射”的情况，避免只遍历有效数据映射而漏掉页表页。最终事务式实现仅在新映像成功建立后才提交切换，装载失败时旧映像和返回现场仍有效。

#### 4.2.3 等待子进程与启动收尾

`init_main()` 创建子进程后反复调用 `do_wait(0, NULL)`，逐个等待并回收子进程。`pid=0` 表示等待任意子进程，非零 PID 只匹配自己的指定子进程。`code_store=NULL` 表示不需要退出码；非空时，先检查一个 `int` 的可写范围，找到僵尸子进程后再通过 `copy_to_user()` 写回退出码。

有符合条件的子进程但还未退出时，父进程要设置 `PROC_SLEEPING` 和 `WT_CHILD` 后调用调度器。代码将子进程状态检查、设置睡眠状态和进入调度的过程放在中断保护下，避免在检查完条件后、真正睡眠前错过子进程的唤醒。返回后恢复原中断状态，再重新检查子进程；如果当前进程已被设置 `PF_EXITING`，则进入退出路径。

找到僵尸子进程后，父进程才将它从 PID 哈希表、进程链表和亲属关系中移除，并释放其内核栈和 PCB。用户地址空间由退出路径处理，`do_wait()` 不重复回收。没有符合条件的子进程时返回 `-E_BAD_PROC`，所以重复等待同一个已回收的子进程也会得到错误返回。

`init_main()` 在等待结束后检查子进程关系、进程数量和链表，并比较创建前后的空闲物理页数量。最终版本还比较真实的 kallocated 活跃分配字节数，结合空闲物理页统计检查资源是否回归初值。

#### 4.2.4 四段式提示词与实现核查

提示词将这八个函数放在一起，因为它们共同完成从过渡内核线程到用户程序运行、再到父进程等待的过程。`[PROMPT]` 限定修改范围，要求保留其他函数和已有实现；`[RELY]` 给出实际字段、寄存器约定及可用接口；`[GUARANTEE]` 列出八个函数签名；`[SPECIFICATION]` 分别说明各函数的前置条件、完成后的状态和异常情况。[四段式提示词](./prompts/2413902/User_Process_Loading_Implementation_Prompt.md)

写 SPEC 时，我们重点把正常路径之外的情况也列出来。例如，程序头越过输入缓冲区时要拒绝装载；栈页分配失败时要回收此前分配的内容；没有子进程和存在尚未退出的子进程，要分别返回错误和睡眠等待；退出码指针为空时仍允许等待。这样检查生成结果时，可以逐项对照，而不只是看能否编译。

核对现有代码后，有几处容易忽略的问题需要处理：

| 问题 | 本次处理 |
|---|---|
| PCB 的名称数组只清零 `PROC_NAME_LEN` 字节，退出码和链表节点未完整初始化 | 按真实字段补齐初始化，避免新进程使用堆中的旧值。 |
| `load_icode()` 清零 Trap Frame 后，首次用户现场仍未填写 | 设置用户栈、ELF 入口和返回状态，继续复用现有异常返回路径。 |
| 原装载逻辑对 ELF 大小检查不足，栈页分配失败直接触发断言 | 先检查文件和地址边界，再进行分配；失败时返回错误并统一清理。 |
| 多级分配中途失败可能只留下页表页 | 单独遍历本次创建的用户页表，清理已分配的各级页面。 |
| 等待条件检查与睡眠之间存在被打断的窗口 | 在中断保护下完成条件检查、状态设置和调度，唤醒后重新检查。 |

原有 `kernel_execve()` 的 ebreak 传参方式、用户程序选择宏和内核线程入口约定可以继续使用，因此保留主要实现，补充了对应说明和 `2413902` 标记。修改后还按文件和函数检查差异，确认未改动其他负责部分。

#### 4.2.5 本次验证结果与后续对接

本节为早期公开模板的阶段性验证记录，不代表最终官方版本状态。完整工程可以编译、链接，`proc.c` 也通过了 `-Wall -Werror` 的独立 RV64 编译。隔离测试从实际函数体提取代码，检查非页对齐段、跨页复制、纯 BSS、页面权限、用户栈和 Trap Frame；对 18 个内存分配位置分别注入失败，确认回收后没有遗留模拟资源。等待测试覆盖指定 PID、任意子进程、重复等待、睡眠唤醒和退出码。这些测试启用了 AddressSanitizer 和 UndefinedBehaviorSanitizer，但特权操作使用模拟接口，首次进入 U 态仍需要 QEMU 验证。

在独立测试目录选择 `hello` 后，以 `-kernel bin/ucore.img` 启动 QEMU，没有通过 GDB 手工填写用户现场，得到以下输出：

```text
kernel_execve: pid = 2, name = "hello".
Breakpoint
Hello world!!.
I am process 2.
hello pass.
all user-mode processes have quit.
```

这说明程序装载、首次进入 U 态和基本退出等待路径已经运行。但这次启动随后停在空闲物理页数量比较的断言上，尚不能认为资源检查全部通过。检查发现，现有公共 `exit_range()` 直接释放根项指向的中间页表，没有逐个回收 Sv39 末级页表，这部分需要继续对接；本节的失败清理辅助函数只用于装载失败，不替代正常退出的公共回收接口。

默认的 `exit` 用例可以打印父子进程信息，但在 fork 后出现加载页故障和取指页故障。当时 `copy_range()` 仍留有未补齐的复制位置，需要完成进程复制部分后继续检查。因而本次结果是第一个用户程序已能独立启动，完整的复制、退出及物理页回收仍需合并后联调。

#### 4.2.6 联调后状态

4.2.5 是模块二独立交付的阶段结果。最终联调修复公共三级页表释放和 SLOB 后备页回收后，hello 可以从 QEMU 正常启动，不依赖 GDB 注入寄存器，且打印 init check memory pass.；用户缓冲区形式的 exec 也由 4.1.5 的事务式装载路径补齐。模块二原有 ELF 边界、段权限、BSS 和用户栈设置保留。

### 4.3 用户进程复制

**负责人（原小组分工）：2412565**

#### 4.3.1 模块功能和调用链

用户调用 fork 后，系统调用层将当前 trapframe 与保存的用户栈指针传给 do_fork。子进程先取得 PCB 和内核栈，再建立地址空间与寄存器现场，最后才登记 PID、父子关系并成为可运行进程。

~~~text
sys_fork → do_fork → alloc_proc → setup_kstack
                    → copy_mm → dup_mmap → copy_range
                    → copy_thread → hash_proc / set_links → wakeup_proc
~~~

| 函数 | 实现要点 |
|---|---|
| `do_fork()` | 分配 PCB、栈、地址空间和现场；失败逆序回收；在临界区分配 PID 与登记关系后才唤醒。父进程得到子 PID。 |
| `copy_mm()` | 内核线程沿用启动页表；CLONE_VM 增加已有 mm 引用；普通 fork 创建独立 mm 与根页表，调用 dup_mmap。 |
| `dup_mmap()` | 复制 VMA 起止与权限，逐区域调用 copy_range，并传播实际错误码。 |
| `copy_range()` | 普通模式复制已驻留的物理页内容，建立子页表映射；COW 模式见第六部分。未映射地址保持空洞，非驻留交换项明确拒绝。 |

`copy_thread()` 将 trapframe 放在独立内核栈上，子进程 a0=0，用户 sp 继承父现场；内核线程使用对齐后的初始栈。调度切换 satp 后显式执行 sfence.vma，避免地址转换缓存保留旧进程映射。

#### 4.3.2 普通复制和三级页表回收

普通复制的核心是 alloc_page → memcpy(PGSIZE) → page_insert。page_insert 管理页引用；若映射失败，释放尚未进入页表的新物理页，已经完成的映射由 copy_mm 失败清理路径处理。普通复制用 COW=0 作为对照模式。

原来的 exit_range 只释放根项指向的中间页表，遗漏 Sv39 的末级页表。修复后先由 unmap_range 撤销各 VMA 的数据页映射，再检查用户根项下的末级页表是否为空。空末级页表可以释放并清除中间项，整张中间页表为空时再释放它；不释放启动页表中的共享内核映射。这也覆盖 get_pte 部分建立页表后失败的情况。

#### 4.3.3 提示词与实现迭代

[四段式实现提示词](./prompts/2412565/Process_Fork_Implementation_Prompt.md)。SPEC 将正常复制、内核线程、CLONE_VM、页面权限、非驻留项和失败回滚分开，并将父子变量写入隔离与页表回收列入验收。

首次测试 fork_isolation 和 exec_image 已通过，但 32 子进程的 forktest、31 节点的 forktree 在打印用户输出后仍触发资源断言。进一步检查发现旧 SLOB 不归还完全空闲的后备页，kallocated 也固定返回 0。我们修正同页合并和整页归还、连续页申请的向上取整，并记录真实的活跃分配大小。复测两个用例和 init 的资源数量断言均通过。没有删除内存检查。

[普通复制、进程树与等待复测](./validation/official2026/baseline/status.tsv)；[父子独立性测试源码](../code/user/fork_isolation.c)。

### 4.4 进程退出、让出与终止

**负责人（原小组分工）：2412565**

#### 4.4.1 状态及资源所有权

| 操作 | 关键状态变化 | 资源处理 |
|---|---|---|
| do_exit | RUNNABLE → ZOMBIE | 先切换到内核页表并同步 pgdir/mm；最后一个 mm 引用才回收地址空间；保存退出码，唤醒父进程。 |
| do_yield | RUNNABLE 保持不变 | 设置 need_resched，在 Trap 返回前由 schedule 选择下一进程。 |
| do_kill | 设置 PF_EXITING | 在临界区查找目标，拒绝无效、受保护和僵尸进程；可中断睡眠者被唤醒，目标自行进入退出路径。 |
| do_wait | 有活子进程时 SLEEPING，唤醒后重新检查 | 找到僵尸才写回退出码、移除关系和哈希项，最后释放其 PCB 和内核栈。 |

退出时父进程若在 WT_CHILD 等待则唤醒；退出进程的子进程交给 initproc，已成僵尸的被收养子进程可通知 initproc。当前运行进程不能自行释放正在使用的内核栈，因此 do_exit 与 do_wait 的职责不能混淆。idleproc 和 initproc 不允许被普通 kill 销毁。所有子进程结束后，init 先完成内存与链表断言；普通运行保留为等待中的系统进程，官方 DEBUG_GRADE 模式在断言通过并输出内存检查标记后调用 SBI shutdown，结束本次模拟器运行。

#### 4.4.2 异常处理与同步

本实验为单 hart。关中断保护退出状态与父子关系的更新、目标查找及退出标志；不把这种保护外推为多核锁方案。Trap 返回用户态前检查 PF_EXITING 和 need_resched，时钟中断给长期运行的进程重新调度机会。对用户态非法取指、加载、写入和其他不可恢复异常，退出相应进程；内核不可恢复异常仍 panic。合法缺页进入 do_pgfault，不将有效但权限不满足的 PTE 当作交换项处理。内核 copy_to_user/copy_from_user 按页检查映射，避免直接使用无效用户指针。

#### 4.4.3 提示词与验证

[四段式实现提示词](./prompts/2412565/Process_Lifecycle_Implementation_Prompt.md)。初次 waitkill 在 10 秒内只打印 kill parent ok.；时钟重调度间隔使多次 yield 的路径需要更长的真实观察窗口。将独立测试限时设为 35 秒，不改变调度时间片，复测得到 kill parent ok.、kill child1 ok. 和 init check memory pass.。exit、spin、badarg、forktest、forktree 也在最终回归中通过。原有资源检查断言保留。


## 五、测试与验证

### 5.1 课程官方评分（最终验收）

在最终 `lab5/code` 下执行：

~~~bash
make
make grade
~~~

课程 grade 目标创建 /tmp/lab5_grade 临时副本，调用原始 inject.py 将进程创建、系统调用、进程控制测试注入课程规定位置，随后由原始 grade.sh 逐个构建和运行用户测试。13 个用例均有两项检查：用户程序运行结果（7 分）与公共内核输出及注入测试（3 分）。

| 官方用例 | check result | check output | 得分 |
|---|---|---|---:|
| badsegment | OK | OK | 10/10 |
| divzero | OK | OK | 10/10 |
| softint | OK | OK | 10/10 |
| faultread | OK | OK | 10/10 |
| faultreadkernel | OK | OK | 10/10 |
| hello | OK | OK | 10/10 |
| testbss | OK | OK | 10/10 |
| pgdir | OK | OK | 10/10 |
| yield | OK | OK | 10/10 |
| badarg | OK | OK | 10/10 |
| exit | OK | OK | 10/10 |
| spin | OK | OK | 10/10 |
| forktest | OK | OK | 10/10 |
| **总计** | **13/13** | **13/13** | **130/130** |

实际评分终端末尾：

~~~text
Total Score: 130/130
GRADE_EXIT=0
~~~

完整原始输出：[official-grade.log](./validation/official2026/official-grade.log)，[退出码](./validation/official2026/grade-exit.txt)，[官方文件 SHA-256 校验](./validation/official2026/official-source-verification.json)。130/130 是课程评分器真实输出，不是将补充测试数量换算成成绩。

### 5.2 前置功能与官方注入测试

官方 check output 要求实际串口包含物理内存管理、页表、VMA 和时钟初始化成功标记，并包含三组注入测试通过标记。13 项公共检查均通过。编号 0 由官方 syscall 测试检查，必须返回 -E_INVAL；进程控制检查无子进程时 wait 返回 -E_BAD_PROC、无效 PID 的 kill 返回 -E_INVAL，以及 yield 调度标志。本次按原始断言实现，未更改判分条件。

### 5.3 独立回归测试（补充，不计入官方分数）

在官方源树上使用 [run_rv64.py](../code/tests/run_rv64.py) 实际启动 QEMU。每项检查对应用户输出、官方初始化自检与资源回收标记，并拒绝意外 kernel/user panic。测试代码未向客体注入寄存器。

~~~bash
python3 tests/run_rv64.py --cow 0 --out ../report/validation/official2026/baseline --timeout 25 fork_isolation exec_image forktest forktree hello waitkill
python3 tests/run_rv64.py --cow 1 --out ../report/validation/official2026/cow --timeout 25 cow_basic cow_multi cow_readonly cow_wait cow_reclaim hello fork_isolation exec_image forktest forktree exit waitkill spin badarg yield pgdir faultread faultreadkernel testbss
~~~

普通复制 6/6 通过（[结果](./validation/official2026/baseline/status.tsv)）；COW 模式 19/19 通过（[结果](./validation/official2026/cow/status.tsv)），包括 5 项 COW 专项测试、用户映像替换、地址空间隔离、进程树与等待终止。COW 模式同时要求真实内核 COW 自检标记。各用例构建日志和串口日志同目录保存。

### 5.4 早期框架与最终官方版本的区别

早期曾在公开 uCore 模板中做过独立调试，出现过 x86 风格评分规则、启动不匹配和手工补齐首次用户现场的问题。这些历史记录不是课程官方成绩。最终代码以课程下载的 ZIP 为基准迁移，删除公开模板多出的 swap 等不匹配子系统，保持官方评分源码和用户用例不变。QEMU 参数转换和 GDB 工具选择仅属于宿主环境兼容，实际程序、断言、输出匹配与权重由官方脚本执行。

### 5.5 双重 GDB 调试分支任务

在最终官方源码上重新运行 [双重 GDB 自动复现脚本](../code/tests/dual_gdb.sh)，实际记录了同一次 getpid 系统调用的宿主和客体路径，脚本退出码 0。宿主 GDB 调试 QEMU 4.1.1 的 riscv_cpu_do_interrupt，客体 gdb-multiarch 调试 uCore。

| 观察点 | 实测 |
|---|---|
| 客体 ecall 前 | pc=0x800096，a0=18，sp=0x7fffffe0 |
| 宿主 QEMU | cause=8，priv=0，pc=0x800096，a0=18 |
| 内核 syscall | num=18，epc=0x80009a，current PID=2 |
| sret 返回用户态 | pc=0x80009a，a0=2，sp=0x7fffffe0 |

说明：U-mode ecall 进入异常处理，epc 前移 4 字节；返回时 a0 从调用号变为实际 PID，用户栈指针保持不变。没有修改寄存器来制造执行结果。GDB 12.1 实测支持 `set remotetimeout unlimited`，在宿主断点暂停 QEMU 时客体 GDB 可以继续等待。见[宿主日志](./validation/official2026/gdb/host.log)、[客体日志](./validation/official2026/gdb/guest.log)、[验收状态](./validation/official2026/gdb/status.log)及[答辩指导书](./GDB_Debug_Guide.md)。保留课程助教视频链接，但未直接读取视频内容。

## 六、扩展练习 Challenge：Copy-on-Write

### 6.1 设计与状态转换

以下是最终实现的 COW 设计。要区分两类信息：VMA 记录该段是否允许用户写入，页表项记录 CPU 此刻能否直接写入。可以给原本可写、暂时受保护的映射设置软件标志 `COW`。原本只读的代码页则保留只读权限，写入时不能转为可写。

| 当前状态 | 事件与条件 | 下一状态和内核操作 |
|---|---|---|
| 私有可写 | 普通 `fork` 成功 | 父子映射指向同一物理页，两侧都清除写权限并设置 COW 标志。增加映射引用，刷新父进程旧的可写 TLB 项。 |
| COW 共享 | 任一进程读取，或再次 `fork` | 读取沿用原映射；再次复制进程时给新增映射增加引用，现有各方保持写保护。 |
| COW 共享 | 发生写缺页，VMA 允许写入，仍有其他映射 | 分配并复制一页，只替换写入方的映射、恢复它的写权限并清除其 COW 标志。更新引用和 TLB 后，重试原写指令。 |
| COW 保护、仅余一个所有者 | 发生写缺页，VMA 允许写入，内核已确认物理页独占 | 原地恢复写权限并清除 COW 标志，刷新映射后重试；无需复制。 |
| COW 保护 | 一个进程退出或撤销映射 | 撤销本方映射并减少引用。仍有所有者时保留物理页，最后一个引用消失后才回收。 |
| 普通只读 | 对只读代码或数据执行写入 | 进入访问权限错误路径，页表保持只读。 |

处理写缺页时应在保护映射及其引用的临界区内重新核对当前页表项。复制新页失败时，旧映射和引用仍须有效。实现后可让父子先读取同一初值，再分别写入不同值并交换执行顺序，核对两侧可见值。另用独立用例检查真正的只读段始终拒绝写入。

### 6.2 实现和测试

#### 6.2.1 实现路径

[四段式 COW 提示词](./prompts/2412565/COW_Implementation_Prompt.md)。在 mmu.h 中使用 PTE_SOFT 的 0x100 位作为 PTE_COW，仅解释有效叶子项。COW=1 为默认编译模式，COW=0 保留 eager copy 对照；切换模式先清理构建文件。

fork 时 dup_mmap 仍创建独立的 VMA 和页表。copy_range 把驻留物理页映射给子进程，page_insert 增加引用；原可写的父子 PTE 清 W 并置 COW，刷新父进程 TLB。已是 COW 的页继续共享，真正只读页不设置 COW。写页故障由 do_pgfault 检查 VMA 的逻辑权限，再由 cow_resolve_write 在单 hart 临界区核对当前 PTE 和引用数：多引用时分配新页并复制，page_insert 替换写入方映射；独占时原地恢复 W。成功不推进 epc，原写指令重新执行。内核 copy_to_user 也逐页确保可写权限后才向对应物理页写入。分配失败保留旧映射；退出只解除自己的引用，最后引用才释放物理页。

本实现只支持驻留用户页面的 COW。官方 Lab5 原始框架没有 swap 子系统，因此不将早期公开模板中的 FIFO swap 测试或实现作为本次课程验收要求。非驻留的非零页表项明确拒绝；未宣称通用交换或多 hart 同步。

#### 6.2.2 实际状态转换与计数验证

内核 cow_selftest 建立三个临时 mm，各有独立页表；直接检查物理页标识、权限、引用数及数据内容。它比较两张驻留数据页（一个原可写、一个只读）的 eager copy 与 COW；通过测试专用的显式参数注入一次分配失败，检查 PTE、引用和空闲页数量不变，再执行内核向用户地址写入的分裂路径。原只读映射的写请求被拒绝。其他共享者解除映射后，剩余 COW 页原地恢复写权限。

| 操作 | 实际新增物理页 |
|---|---:|
| eager copy 两个数据页 | 4（2 数据页 + 2 页表页） |
| COW 建立同样的子映射 | 2（仅页表页） |
| 多引用 COW 写分裂 | 1（数据页） |
| 独占 COW 恢复写权限 | 0 |

实际串口：`COW page accounting: eager=4 shared=2 split=1 sole=0`；`COW selftest pass: identity refs OOM readonly kernel-write reclaim`。临时页全部释放后，空闲页数量恢复。该结果证明物理共享及独占优化，而不仅是初始变量相等。没有测量可靠的 fork 耗时，故不作速度提升的数值声明。

| 用户测试 | 验证内容 | 结果 |
|---|---|---|
| cow_basic | 父子分别写入两页，检查初值和写后隔离 | PASS |
| cow_multi | 六个子进程独立修改数据，多次共享与等待 | PASS |
| cow_readonly | 子进程对真正只读页写入被终止，父数据不变 | PASS |
| cow_wait | waitpid 写回用户退出码不破坏另一个进程的副本 | PASS |
| cow_reclaim | 24 轮 fork、写入、退出、等待，资源回归初值 | PASS |

每个测试使用真实 U-mode 指令运行，均出现 init check memory pass.，并执行同一内核自检。参见 [cow_basic 串口](./validation/official2026/cow/cow_basic.serial.log)、[cow_multi 串口](./validation/official2026/cow/cow_multi.serial.log)、[cow_readonly 串口](./validation/official2026/cow/cow_readonly.serial.log)、[cow_wait 串口](./validation/official2026/cow/cow_wait.serial.log)、[cow_reclaim 串口](./validation/official2026/cow/cow_reclaim.serial.log)。基础测试回归见 5.4。

### 6.3 Dirty COW 竞态风险与修复

Dirty COW（CVE-2016-5195）是 Linux 内存子系统的 COW 竞态，错误地允许原本只读的映射被写入。参考课程指定 [Dirty COW FAQ](https://dirtycow.ninja/) 和 [Red Hat 安全公告](https://access.redhat.com/security/vulnerabilities/DirtyCow)。它提醒我们，写权限与映射所有权不能只在某个早期时刻检查一次；提交页表修改之前仍须保证检查对象有效。

本实验没有 Linux 的完整文件映射、GUP 等路径，也仅验证单 hart，所以不声称复现了真实 CVE。我们使用独立 [COW 状态模型](../code/tests/cow_state_model.py) 验证提交条件：同一映射代际、可写 VMA、COW 状态以及存活引用缺一不可。原检查记录对应旧映射时，重新验证必须拒绝提交；模型也检查只读与零引用状态。运行结果为 `COW state invariant pass: stale generation, readonly, no-live-ref rejected`。模型没有构造真实 Linux 漏洞利用；属于抽象一致性验证。

实际 uCore 的修复策略是在单 hart 中断保护下读取 PTE、确认逻辑写权限和引用数，复制后重新核对 PTE，再使用统一映射接口提交修改。内核自检实际验证非法只读写入和分配失败不会破坏旧映射，并检查多引用写入隔离、独占恢复、最后回收。这是安全不变量的真实测试；尚未实现对真实 CVE 的内核级错误复现和多核竞态压力测试。


## 七、实验问题与总结

### 7.1 用户程序何时被预先加载到内存中？与常用操作系统有何区别？

用户 ELF 的字节随内核镜像一起进入物理内存。构建时，Makefile 先使用 `tools/user.ld` 链接每个用户程序，随后在链接 `bin/kernel` 时用 `--format=binary $(USER_BINS) --format=default` 把这些 ELF 作为数据嵌入内核，再由 `objcopy` 生成 `bin/ucore.img`。QEMU 将镜像放入内存时，用户 ELF 已经可由内核寻址。此时还没有为它建立用户栈，也没有 CPU 正在执行它的入口。[构建规则](../code/Makefile) · [用户链接脚本](../code/tools/user.ld)

把 ELF 装入具体进程发生在后面。默认的 `user_main()` 调用 `KERNEL_EXECVE(exit)`，通过链接器符号取得 `exit` 映像的起点和长度。`load_icode()` 按 ELF 程序头为可装载段建立用户映射、复制文件内容、将段尾需要补齐的区域清零，并准备用户栈。首次进入 U 态还需要有效的 `sp`、`sepc` 和 `sstatus`。早期调试中这三个字段尚未填写时曾出现取指缺页；最终官方代码已经由 load_icode 建立它们，无需 GDB 人工修改寄存器。[程序选择和 ELF 装载](../code/kern/process/proc.c)

以 Linux 上从文件系统启动普通 ELF 为例，shell 启动外部程序时可以通过 `execve()` 指定可执行文件的路径。内核在执行请求到来时建立该程序的地址空间，文件映射的页面通常可以在首次访问时按需调入，因此安装或更换普通应用无须重新链接内核。Lab5 将测试程序预先嵌入镜像，使第一个用户进程可以在还没有可执行文件路径查找和文件装载接口的阶段启动；更换嵌入的程序内容则需要重新构建镜像。[Linux execve(2)](https://man7.org/linux/man-pages/man2/execve.2.html) · [Linux 内核内存管理文档](https://docs.kernel.org/admin-guide/mm/concepts.html)

### 7.2 本实验列出了多少个目标函数？

按题面四个基础模块逐项计数，模块一有 11 个（异常处理 1 个、分发器 1 个、处理函数 9 个），模块二有 8 个，模块三有 4 个，模块四有 3 个，共 **26 个不同的 C 函数**。例如模块一的 `sys_exit()` 接收系统调用参数，模块四的 `do_exit()` 管理退出时的进程状态，两者分别计数。另有一项点名要求的汇编宏 `RESTORE_ALL`。Lab2/3/4 的迁移和 COW 扩展没有列出固定的新增函数个数；COW 会复用模块三的页表复制路径，并增加对写缺页的处理。


### 7.3 实验总结与收获

本实验把 Lab4 的内核线程现场扩展为双向用户态/内核态异常返回，并以系统调用接口连接用户库、Trap 和进程管理。最需要区分的是“程序已经装载”“用户指令已经执行”“进程资源已经回收”这三个验证层次：hello 的打印无法证明页表释放正确，forktest 的通过标记也不能替代 init 的资源断言。COW 则进一步把 VMA 逻辑权限、PTE 硬件权限与物理页引用分开。四段式提示词帮助明确接口依赖与失败条件，验证过程中应通过真实编译、QEMU 串口和 GDB 观察纠正实现，而非只检查生成代码的表面结构。
