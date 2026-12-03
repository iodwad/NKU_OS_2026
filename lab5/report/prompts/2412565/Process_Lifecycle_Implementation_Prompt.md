# OS Lab5 — 功能模块四：进程退出、让出 CPU 与终止

[PROMPT]

在普通 fork 通过验证后完善 do_exit、do_yield、do_kill，形成 exit → zombie → wait 回收、yield → need_resched → schedule、kill → PF_EXITING → 退出的闭环。先审计已有框架，保留模块二 do_wait 和模块三地址空间回收。目标 kern/process/proc.c，必要时检查 trap.c、sched.c、vmm.c、pmm.c。用户异常阻断生命周期时可最小配套修复，单独说明。

Windows: D:\college_study_materials\junior_year_fall\OS\lab5\lab5\code
WSL: /mnt/d/college_study_materials/junior_year_fall/OS/lab5/lab5/code
Git: lab5，https://github.com/iodwad/NKU_OS_2026/tree/lab5
开始前同步并核对工作区。保留其他成员代码、ABI、评分规则及断言；实际编译和 QEMU 验证。记录真实失败，不伪造输出。本轮按阶段交付 diff、测试结果和遗留问题，不擅自覆盖其他分支。

[RELY]

PROC_UNINIT、PROC_SLEEPING、PROC_RUNNABLE、PROC_ZOMBIE；PF_EXITING、WT_CHILD、WT_INTERRUPTED；current、idleproc、initproc、proc_list、nr_process；find_proc、do_wait、wakeup_proc、schedule、unhash_proc、remove_links、put_kstack、kfree。do_wait 在临界区查找僵尸、写回退出码、移除子进程，随后释放栈和 PCB。mm_count_dec、exit_mmap、put_pgdir、mm_destroy、lcr3、boot_cr3；nr_free_pages、kallocated。trap 在用户态返回前检查 PF_EXITING 与 need_resched。检查时钟中断。local_intr_save/restore 适用于本实验单核临界区，不宣称多核同步。

[GUARANTEE]

```c
int do_exit(int error_code);
int do_yield(void);
int do_kill(int pid);
```

保护 idleproc/initproc；正确减少 mm 引用、释放最后一个地址空间；僵尸保存退出码且不再调度；唤醒等待父进程；孤儿由 initproc 接管；父进程回收子 PCB 和内核栈；yield 保持可运行；kill 标记并唤醒可中断等待，不直接释放目标资源；无效、重复、僵尸或受保护 PID 安全处理。所有用户进程结束后资源断言应通过。

[SPECIFICATION]

## do_exit

前置：current 有效。正常进程退出不返回原现场。先切换有效内核页表，同步 mm/cr3，最后一个引用才销毁地址空间。临界区更新 exit_code、PROC_ZOMBIE、父子及兄弟关系；唤醒 WT_CHILD 父进程；把未回收子进程交给 initproc，若接管僵尸则唤醒 initproc。不得释放当前使用的内核栈或 PCB。schedule 后不可恢复执行。检查 init_main 返回后的 kernel_thread_entry 行为，区分正常实验结束与错误，不移除资源断言。

## do_yield

设置 current->need_resched=1 并返回 0，不改变进程状态和地址空间。与 Trap 返回检查协调；没有其他就绪进程时允许继续执行当前进程。

## do_kill

临界区查找目标，拒绝 idle/init、无效 PID、僵尸及重复退出请求；设置 PF_EXITING，只有处于可中断睡眠的非僵尸进程才唤醒。由目标自己的安全退出路径释放资源。覆盖自杀、运行中、等待中与长期占用 CPU 的目标。

## 配套异常处理

用户态无法恢复的非法访问应只终止相关进程；合法缺页进入 do_pgfault；不可恢复的内核错误仍 panic。防止同一故障无限重复。不得吞掉内核错误。

## 验收

make；hello、yield、exit、spin、waitkill、badarg、forktest、forktree、faultread、faultreadkernel、testbss。覆盖正常/错误退出码、父先等与子先退、重复等待、多进程 yield、终止运行和等待中的目标、孤儿收养、非法及重复 PID、循环资源回收。保留 nr_free_pages、kallocated、nr_process 与链表检查。实际运行 make grade；原评分器可能沿用 x86 文本与旧 QEMU 启动方式，应区分功能失败与兼容性问题，不修改预期输出、权重或断言。交付真实日志、状态转换、资源所有权、diff 和未解决问题。


> **最终官方版本接口核对：** 本提示词保留开发阶段的设计和实现记录。最终提交以课程 Lab5 原始 ZIP 为准，页表字段/接口采用 pgdir、boot_pgdir_pa、boot_pgdir_va、lsatp；无效及空系统调用槽返回 -E_INVAL。官方框架不含 swap 后端；评分以原版 make grade 为准，补充测试单独记录。
