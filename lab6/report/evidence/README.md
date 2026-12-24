# Lab6 验证记录

本次在 WSL Ubuntu 22.04 中使用 RISC-V GCC 10.2.0 和 QEMU 6.2.0 验证。进入 `lab6/code` 执行 `make grade`，课程脚本会检查 RR 和 Stride 两个调度类，再运行 `priority`。

| 验证 | 本次结果 | 输出 |
|---|---|---|
| 课程评分 | 60/60 | [make-grade.log](make-grade.log) |
| RR | `1 1 1 1 1` | [rr-priority.log](rr-priority.log) |
| Stride | `1 2 3 4 4` | [stride-priority.log](stride-priority.log) |

## Challenge 复现

默认构建仍使用 Stride。以下命令从 `lab6/code` 执行，切换编译参数前先清理旧目标文件。

```sh
# 仅检查已归档的两份扩展日志
python3 tools/check_challenge.py --logs ../report/evidence
# 从源码构建并分别启动基准和 CFS 用户程序，成功后清理构建产物
python3 tools/check_challenge.py
# 课程评分单独运行
make grade
```

要保留本次新日志，可用 `--save` 指向已有的空目录。脚本拒绝覆盖同名日志。单独切换策略时，先执行 `make clean`，再执行 `make DEFS=-DLAB6_POLICY=cfs_sched_class` 和 `make qemu`。RR 对应 `default_sched_class`，其他可选名称见 [challenge.h](../../code/kern/schedule/challenge.h)。普通构建默认启动 `priority`。非抢占算法需要任务主动退出、阻塞或让出，已知作业时长的对比使用专门的基准。

| 文件 | 内容 |
|---|---|
| [challenge.log](challenge.log) | 八种策略、三种负载，每组 3 个线程，最后检查物理页和内核堆 |
| [cfs-priority.log](cfs-priority.log) | 单独启动 CFS，五个用户进程的归一化计数为 `1 2 3 4 5` |
| [challenge-grade.log](challenge-grade.log) | 合入扩展后的课程评分为 60/60，环境缺少交叉 GDB 时 Makefile 回退到 gdb-multiarch |

每行 `JOB` 的字段依次为策略、负载、作业编号、到达 tick、实际消耗 tick、权重、首次运行 tick、完成 tick、前 24 个工作线程 tick 中的份额和整组切换总数。最后一列在三行中重复，统计时每组只取一次。原始循环计数会随运行环境波动。
