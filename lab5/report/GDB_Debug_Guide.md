# Lab5 双重 GDB 调试与答辩指导书

## 1. 调试目标与环境

在同一次 getpid 系统调用中，客体 RV64 GDB 观察用户指令、内核分发和返回；宿主 x86-64 GDB 观察 QEMU 模拟 CPU 处理 U-mode ecall 的代码。两者调试的对象不同，不是在同一远程端口上连接两个 guest GDB。

本机已在最终课程官方源码上重新验证：

- Windows + WSL Ubuntu，GDB / gdb-multiarch 12.1。
- 日常回归：系统 QEMU 6.2.0。
- 双重 GDB：Lab2 已编译的带调试符号 QEMU 4.1.1，路径为 $HOME/os_lab2_qemu_debug/build/riscv64-softmmu/qemu-system-riscv64。
- uCore Makefile 保留 -g；不需要修改任何用户 trapframe 寄存器。
- 参考助教视频：https://nankai.feishu.cn/file/XIsSbYHREoLFCWxVvCEcVYiqnle?from=from_copylink 。本次无法直接访问视频内容；以下流程来自本机实测，并非对视频逐句转录。

## 2. 一键复现

在 PowerShell 中输入 wsl，然后执行：

~~~bash
cd /mnt/d/college_study_materials/junior_year_fall/OS/lab5/lab5/code
bash tests/dual_gdb.sh ../report/validation/official2026/gdb
~~~

脚本默认选择 hello，自动从用户 ELF 反汇编提取 sys_getpid 中的 ecall 地址，启动宿主 GDB、QEMU 和客体 GDB；只记录一次 getpid 路径，最后停止本次调试创建的 QEMU。可以设置 QEMU_DEBUG、QEMU_BIOS_DIR、GDB_PORT 改用自己的调试构建和端口。若切换普通复制/COW 编译选项，应先清理再构建，避免旧对象文件。

实际日志：[宿主日志](./validation/official2026/gdb/host.log)、[客体日志](./validation/official2026/gdb/guest.log)、[反汇编](./validation/official2026/gdb/user_getpid.asm)、[验收状态](./validation/official2026/gdb/status.log)。

## 3. 手工答辩演示

### 准备：WSL 终端 A

~~~bash
cd /mnt/d/college_study_materials/junior_year_fall/OS/lab5/lab5/code
make COW=1 build-hello
riscv64-unknown-elf-objdump -d --disassemble=sys_getpid obj/__user_hello.out
QEMU_DEBUG="$HOME/os_lab2_qemu_debug/build/riscv64-softmmu/qemu-system-riscv64"
QEMU_BIOS_DIR="$HOME/os_lab2_qemu_debug/build/pc-bios"
gdb -nx --args "$QEMU_DEBUG" -L "$QEMU_BIOS_DIR" -machine virt,accel=tcg -smp 1 -m 128M -nographic -bios default -kernel bin/ucore.img -S -gdb tcp:127.0.0.1:12345
~~~

在宿主 GDB 中：

~~~gdb
set pagination off
break riscv_cpu_do_interrupt
condition 1 cs->exception_index == 8 && ((RISCVCPU*)cs)->env.gpr[10] == 18
run
~~~

QEMU 因 -S 暂停，等待客体调试器。不要在此时再启动第二个 QEMU。

### 终端 B：客体 RISC-V GDB

~~~bash
cd /mnt/d/college_study_materials/junior_year_fall/OS/lab5/lab5/code
gdb-multiarch -nx -q bin/kernel
~~~

~~~gdb
set pagination off
set remotetimeout unlimited
show remotetimeout
target remote 127.0.0.1:12345
hbreak *0x800096
continue
x/i $pc
info registers pc a0 a1 a2 a3 a4 a5 sp
~~~

上面的 0x800096 是本次 hello 的实测 ecall 地址；重新编译后必须用 objdump 输出确认，不盲用旧地址。a0=18 对应 SYS_getpid。hbreak 是硬件断点，不需要在尚未映射的用户页中写入断点指令。

~~~gdb
disable 1
hbreak syscall
condition 2 current->tf->gpr.a0 == 18
continue
~~~

此时 QEMU 的原生宿主断点会先命中，客体 GDB 等待远程目标回应。

### 回到终端 A：观察 QEMU 的异常实现

~~~gdb
p cs->exception_index
p/x ((RISCVCPU*)cs)->env.pc
p ((RISCVCPU*)cs)->env.gpr[10]
p ((RISCVCPU*)cs)->env.priv
bt 5
list
disable 1
continue
~~~

本次实际观察：异常原因 8、PC 0x800096、a0=18、priv=0。priv=0 表示 U-mode。断点位置为 QEMU 4.1.1 的 target/riscv/cpu_helper.c，riscv_cpu_do_interrupt()。QEMU 的模拟器代码负责执行 RISC-V 异常进入过程，并不是 uCore 自己直接调用这个宿主 C 函数。

### 回到终端 B：观察内核分发与返回

~~~gdb
p current->pid
p current->tf->gpr.a0
p/x current->tf->epc
p/x current->tf->status
set $return_pc = current->tf->epc
disable 2
hbreak *$return_pc
continue
info registers pc a0 sp
x/i $pc
~~~

在内核分发入口，a0 仍是系统调用号；此时 exception_handler 已将 epc 加 4。最后命中用户返回位置，a0 已成为 PID。

| 观察点 | 本机实测 |
|---|---|
| 客体执行 ecall 前 | pc=0x800096, a0=18, sp=0x7fffffe0 |
| 宿主 QEMU | cause=8, priv=0, pc=0x800096, a0=18 |
| 内核 syscall | num=18, epc=0x80009a, status=0x8000000000046020, current->pid=2 |
| 返回用户态 | pc=0x80009a, a0=2, sp=0x7fffffe0 |

两个 PC 相差 4，说明 ecall 不会被重复执行。sstatus 的 SPP 位为 0，恢复路径使用 sret 回 U-mode。这里没有修改任何被调试程序的寄存器。

退出：客体 GDB 使用 monitor quit 停止该 QEMU，再 quit；宿主 GDB 随后退出。若已断开连接，直接 quit 即可。

## 4. 常见问题

- **Ignoring packet error / 远程包等待超时：** 在连接前运行 set remotetimeout unlimited。本机 GDB 12.1 的 show remotetimeout 已显示 unlimited。宿主 GDB 停住整个 QEMU 时，客体 GDB 正常情况下也会等待；先在宿主 GDB 检查寄存器并 continue。若工具版本不接受 unlimited，可临时使用 set remotetimeout 60。无限等待不是修复所有通信错误的手段；若端口、连接或进程异常，退出并检查后重连。
- **找不到 riscv_cpu_do_interrupt：** 系统 /usr/bin/qemu-system-riscv64 是 stripped 的 6.2.0，必须使用带符号的 QEMU 调试构建。用 file 和 gdb 的 info functions 检查。不要误把两套 GDB 的符号或架构混在一起。
- **进入 OpenSBI 后不启动：** 本机采用 -kernel bin/ucore.img，而非仅用 loader 放置镜像。
- **端口占用：** 使用 ss -ltnp 检查 12345。只退出自己启动的 QEMU，或把 GDB_PORT 改成空闲端口。双方必须一致。
- **断点编号不同：** 用 info breakpoints 获取实际编号，condition/disable 按实际编号设置。
- **源码行无法显示：** 重新用带 -g 的 Makefile 构建 guest；宿主需要原 QEMU 源码与调试符号路径。
- **GDB 卡在 continue：** 先判断宿主 QEMU 是否停在断点，不要反复发送命令。

## 5. 答辩建议

简短演示四个观察点即可：用户 a0=18 的 ecall、QEMU cause=8/priv=0、内核 epc 加 4 且 current PID 为 2、用户返回 a0=2。讲清楚硬件模拟层与 OS 服务层的区别。更多命令和完整输出保留在报告及 validation/official2026/gdb/ 中。
