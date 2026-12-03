# OS Lab5 — Big Challenge：Copy-on-Write

[PROMPT]

在普通 fork、退出回收及用户 Trap 通过基础验证后，实现 Sv39 COW。普通 fork 创建独立 mm/页表但共享驻留物理页，原可写映射清 W 并设置 COW；写缺页时复制或独占恢复写权限，更新引用与 TLB，重试原指令。参考 https://dirtycow.ninja/ 解释 Dirty COW 一致性风险，在独立的抽象状态模型中验证安全不变量，不复现真实系统攻击。目标 pmm.c/pmm.h/mmu.h、vmm.c/vmm.h、trap.c、proc.c；必要时检查 swap.c、swap_fifo.c。保留普通复制作为对照，默认安全实现。

Windows: D:\college_study_materials\junior_year_fall\OS\lab5\lab5\code
WSL: /mnt/d/college_study_materials/junior_year_fall/OS/lab5/lab5/code
Git: lab5，https://github.com/iodwad/NKU_OS_2026/tree/lab5
开始前同步并核对工作区。保留其他成员代码、ABI、评分规则及断言；实际编译和 QEMU 验证。记录真实失败，不伪造输出。本轮按阶段交付 diff、测试结果和遗留问题，不擅自覆盖其他分支。

[RELY]

Sv39 PTE_V=0x001、R=0x002、W=0x004、X=0x008、U=0x010、A=0x040、D=0x080、PTE_SOFT=0x300。可选软件位 0x100 标记 COW，但需核对冲突，PTE_USER 不含软件位，非有效交换项不能解释为 COW。VMA VM_READ/WRITE/EXEC/STACK 与 PTE 硬件权限不同。alloc_page、free_page、page_ref、page_insert、page_remove、get_pte、pte2page、page2kva、tlb_invalidate；page_insert 已维护引用，禁止重复增减。copy_mm→dup_mmap→copy_range；CLONE_VM 不等于 COW。写缺页 CAUSE_STORE_PAGE_FAULT→pgfault_handler→do_pgfault；成功不推进 epc。检查 copy_to_user、user_mem_check、do_wait 的内核写入路径。现有 swap 为教学自检队列，缺少多映射换页语义，需防止共享页被错误换出并保留 Lab3 自检。单核临界区与 mm 锁须防重入死锁。

[GUARANTEE]

完善 copy_range、dup_mmap、do_pgfault，新增必要 COW 辅助函数、标志、回滚、内核写入与换页保护。父子共享同一驻留物理页，均不可直接写入；真正只读页不得变可写；写入后隔离，多次 fork 引用正确，独占优化、最后引用回收、TLB 更新、分配失败不破坏原映射。CLONE_VM 保持原共享语义。交付源码、测试、有限状态自动机、普通 fork 对照、Dirty COW 原理和安全一致性测试、实际运行记录。明确未支持的换页/多核范围。

[SPECIFICATION]

## 状态与转换

S0 未映射；S1 私有可写(V=1,W=1,COW=0)；S2 共享写保护(V=1,W=0,COW=1)；S3 单所有者写保护(V=1,W=0,COW=1)；S4 真只读(V=1,W=0,COW=0)；S5 交换项；S6 回收。S1→S2 fork；S2→S2 再 fork；S2→S1 写入方获得私有页；其他映射退出可 S2→S3；S3→S1 独占恢复；S4 只读共享，非法写拒绝；最后引用撤销后回收。区分每个 PTE 状态与物理页引用状态。每条转换记录触发、权限、引用、复制、TLB 与失败回滚。

## fork

核对源有效叶子与逻辑写权限。原可写父子映射均清 W 设置 COW；已有 COW 继续共享；真只读保持只读。增加引用，刷新父 TLB；保留空洞，不静默忽略 swap。子页表建立失败清理子映射，并保证父状态仍合法（可保留单所有者 COW）。不得留下可写共享映射。

## 写缺页

检查 mm、VMA、写故障、有效叶子、COW 和逻辑写权限。共享页分配新页并复制；在保护下确认源仍有效，再替换写入方映射，恢复 W 清 COW，旧引用减少，TLB 刷新。独占时原地恢复权限，不分配、不改变引用计数。拒绝普通只读写入，分配失败保留原映射。成功后重试原指令。避免把有效 PTE 误送 swap_in。

## 内核写入与回收

copy_to_user 对跨页合法用户缓冲区遵守 COW，不用直接物理映射绕过权限。waitpid 写退出码要测试；处理锁与缺页重入。退出/exec/撤销映射只减少本方引用；最后引用释放，回收空页表，防止共享页被换出。保留原自检与断言。

## Dirty COW

说明检查与提交之间状态可能变化，必须用同步及重新核对映射、权限和引用保证一致性。以独立抽象模型验证“提交须满足当前映射与所有权”的不变量，明确与真实 Linux 漏洞的区别，不制作宿主漏洞利用或在生产内核保留故意不安全的路径。记录真实测试。

## 验收

新增 cow_basic、cow_multi、cow_readonly、cow_wait、cow_reclaim 等测试：物理页共享证据、父写/子写、多个共享者、独占优化、真只读拒绝、跨页、内核写回、分配失败、退出回收、状态不变量。对照普通 fork 与 COW 的数据页/页表页数量、复制次数、写缺页次数及可测时间，场景为不写、少写、多写；不能凭相同初值证明共享。运行 make、make grade 和所有基础测试，记录工具兼容限制，不更改判分。报告 6.1 状态与设计、6.2 实现和测试、6.3 Dirty COW 分析；测试放 code，材料放 report，不新增顶层 evidence。git diff --check。


> **最终官方版本接口核对：** 本提示词保留开发阶段的设计和实现记录。最终提交以课程 Lab5 原始 ZIP 为准，页表字段/接口采用 pgdir、boot_pgdir_pa、boot_pgdir_va、lsatp；无效及空系统调用槽返回 -E_INVAL。官方框架不含 swap 后端；评分以原版 make grade 为准，补充测试单独记录。
