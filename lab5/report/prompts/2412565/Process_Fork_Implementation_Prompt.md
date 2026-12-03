# OS Lab5 — 功能模块三：复制用户进程

[PROMPT]

完成普通 fork 的 PCB、内核栈、独立地址空间、物理页复制及子进程首次执行现场。先审计已有实现，再最小补全。目标文件：kern/process/proc.c、kern/mm/vmm.c、kern/mm/pmm.c。当前 copy_range 缺少实际复制与映射，exit_range 未释放全部 Sv39 页表。先完成普通 fork，不加入 COW。

Windows: D:\college_study_materials\junior_year_fall\OS\lab5\lab5\code
WSL: /mnt/d/college_study_materials/junior_year_fall/OS/lab5/lab5/code
Git: lab5，https://github.com/iodwad/NKU_OS_2026/tree/lab5
开始前同步并核对工作区。保留其他成员代码、ABI、评分规则及断言；实际编译和 QEMU 验证。记录真实失败，不伪造输出。本轮按阶段交付 diff、测试结果和遗留问题，不擅自覆盖其他分支。

[RELY]

proc_struct、mm_struct、vma_struct、trapframe；alloc_proc、setup_kstack、put_kstack、copy_thread、get_pid、hash_proc、set_links、wakeup_proc；mm_create、setup_pgdir、put_pgdir、mm_count_inc/dec、lock_mm/unlock_mm、vma_create、insert_vma_struct、dup_mmap、exit_mmap；get_pte、alloc_page、free_page、page2kva、pte2page、page_insert、page_remove、page_ref、tlb_invalidate。根据实际 Sv39 宏和 PTE_USER，不使用旧 x86 注释中的编码。CLONE_VM 共享整个 mm，普通 fork 独立；内核线程 mm 可为空。检查非驻留交换页和有效 PTE 的区别。子进程 a0=0，使用父用户 sp；内核线程栈满足 RV64 16 字节对齐。

[GUARANTEE]

完成四个接口：

```c
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf);
static int copy_mm(uint32_t clone_flags, struct proc_struct *proc);
int dup_mmap(struct mm_struct *to, struct mm_struct *from);
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share);
```

父返回子 PID，子返回 0；普通 fork 的 mm、页表和驻留用户物理页独立，初值一致，后续写入隔离；保存权限与空洞；CLONE_VM 和内核线程保持原语义；失败回滚 PCB、栈、VMA、数据页和页表页。不得释放共享内核映射或静默丢失交换页。

[SPECIFICATION]

## do_fork

前置：current、tf 有效。检查进程数量，分配 PCB、设置 parent、分配栈，copy_mm、copy_thread，临界区内分配 PID、登记哈希表与进程树，资源准备完毕才 wakeup。失败逆序回滚，传播错误码，不能让半初始化进程进入调度器。

## copy_mm

前置：子 PCB 已初始化。内核线程保留内核页表；CLONE_VM 增加 mm 引用；普通 fork 创建 mm 和根页表，保护父 mm 并 dup_mmap，成功设置 proc->mm/cr3。失败完整清理包括部分分配的中间页表。不改变父页表权限与数据。

## dup_mmap

复制每段 VMA 的起止和权限，保持区间合法。copy_range 失败时传播错误，明确统一回滚所有已创建 VMA 与映射。覆盖多个不连续区域、空洞、不同权限与分配失败。

## copy_range

页对齐且 USER_ACCESS 合法。逐页查询源 PTE，跳过真实空洞；有效用户叶子页分配新页，通过 page2kva 和 memcpy 复制 PGSIZE，再 page_insert 建立子映射并保留权限。分配/映射失败返回错误并释放未映射页，不能 assert 代替错误处理。非驻留交换页若不支持，明确拒绝并回滚。此阶段不共享普通用户数据页。

## 配套回收

检查 unmap_range、exit_range、exit_mmap、put_pgdir，先撤销数据映射再回收空的末级和中间页表；处理多个 VMA 共用页表、部分分配失败，避免重复释放及内核共享映射释放。保留 init_main 资源断言。

## 验收

make；真实运行 hello、forktest、forktree、exit、badarg、waitkill；增加父子返回值、父子写入隔离、页面权限、多轮创建回收及分配失败测试。记录退出码、物理页与内核分配数量；git diff --check。给出四函数状态、回收修复、实际证据、失败与模块四接口约定。


> **最终官方版本接口核对：** 本提示词保留开发阶段的设计和实现记录。最终提交以课程 Lab5 原始 ZIP 为准，页表字段/接口采用 pgdir、boot_pgdir_pa、boot_pgdir_va、lsatp；无效及空系统调用槽返回 -E_INVAL。官方框架不含 swap 后端；评分以原版 make grade 为准，补充测试单独记录。
