# Lab6 验证记录

本次在 WSL Ubuntu 22.04 中使用 RISC-V GCC 10.2.0 和 QEMU 6.2.0 验证。进入 `lab6/code` 执行 `make grade`，课程脚本会检查 RR 和 Stride 两个调度类，再运行 `priority`。

| 验证 | 本次结果 | 输出 |
|---|---|---|
| 课程评分 | 60/60 | [make-grade.log](make-grade.log) |
| RR | `1 1 1 1 1` | [rr-priority.log](rr-priority.log) |
| Stride | `1 2 3 4 4` | [stride-priority.log](stride-priority.log) |

项目默认启用 Stride。单独复现调度输出时，可运行 `make clean`、`make build-priority` 和 `make qemu`。如果要切换到 RR，在本地将 `kern/schedule/sched.c` 的 `sched_init()` 改为选择 `default_sched_class` 后重新构建。两种模式均输出了 `init check memory pass.`，子进程累计执行量会随运行环境波动。
