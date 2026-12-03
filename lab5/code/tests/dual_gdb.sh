#!/usr/bin/env bash
# LAB5 GDB branch task (2412565)
# Actual dual GDB: native x86-64 GDB debugs QEMU; guest GDB debugs RV64 uCore.
set -euo pipefail
cd "$(dirname "$0")/.."
out=/tmp/lab5-gdb
if [ "$#" -gt 0 ]; then out="$1"; fi
out="$(realpath -m "$out")"
mkdir -p "$out"
qemu="$HOME/os_lab2_qemu_debug/build/riscv64-softmmu/qemu-system-riscv64"
if [ -v QEMU_DEBUG ]; then qemu="$QEMU_DEBUG"; fi
bios="$(dirname "$(dirname "$qemu")")/pc-bios"
if [ -v QEMU_BIOS_DIR ]; then bios="$QEMU_BIOS_DIR"; fi
port=12345
if [ -v GDB_PORT ]; then port="$GDB_PORT"; fi
test -x "$qemu"
test -d "$bios"
make -j8 COW=1 build-hello > "$out/build.log" 2>&1
user_elf=obj/__user_hello.out
riscv64-unknown-elf-objdump -d --disassemble=sys_getpid "$user_elf" > "$out/user_getpid.asm"
ecall=$(awk '/[[:space:]]ecall([[:space:]]|$)/ {gsub(":","",$1);print "0x"$1;exit}' "$out/user_getpid.asm")
test -n "$ecall"
cat > "$out/host.gdb" <<'GDB'
set pagination off
set confirm off
set debuginfod enabled off
break riscv_cpu_do_interrupt
condition 1 cs->exception_index == 8 && ((RISCVCPU*)cs)->env.gpr[10] == 18
commands 1
silent
printf "HOST U-ECALL: cause=%d pc=0x%lx a0=%ld priv=%ld\n", cs->exception_index, ((RISCVCPU*)cs)->env.pc, ((RISCVCPU*)cs)->env.gpr[10], ((RISCVCPU*)cs)->env.priv
bt 5
disable 1
continue
end
run
GDB
cat > "$out/guest.gdb" <<GDB
set pagination off
set confirm off
set remotetimeout unlimited
show remotetimeout
target remote 127.0.0.1:$port
hbreak *$ecall
continue
printf "GUEST BEFORE ECALL: pc=0x%lx a0=%ld sp=0x%lx\n", (unsigned long)\$pc, (long)\$a0, (unsigned long)\$sp
x/i \$pc
disable 1
hbreak syscall
condition 2 current->tf->gpr.a0 == 18
continue
set \$frame = current->tf
printf "KERNEL DISPATCH: num=%ld epc=0x%lx status=0x%lx\n", (long)\$frame->gpr.a0, (unsigned long)\$frame->epc, (unsigned long)\$frame->status
printf "KERNEL CURRENT PID: %d\n", current->pid
set \$return_pc = \$frame->epc
disable 2
hbreak *\$return_pc
continue
printf "GUEST AFTER SRET: pc=0x%lx a0=%ld sp=0x%lx\n", (unsigned long)\$pc, (long)\$a0, (unsigned long)\$sp
x/i \$pc
monitor quit
GDB
timeout --kill-after=3s 70s gdb -nx -q -batch -x "$out/host.gdb" --args "$qemu" \
    -L "$bios" -machine virt,accel=tcg -smp 1 -m 128M -nographic -bios default \
    -kernel bin/ucore.img -S -gdb "tcp:127.0.0.1:$port" > "$out/host.log" 2>&1 &
hostpid=$!
cleanup() { if kill -0 "$hostpid" 2>/dev/null; then kill "$hostpid" 2>/dev/null || true; fi; wait "$hostpid" 2>/dev/null || true; }
trap cleanup EXIT
for i in $(seq 1 100); do
    if ss -ltnH "sport = :$port" | grep -q .; then break; fi
    kill -0 "$hostpid" || { cat "$out/host.log"; exit 1; }
    sleep 0.1
done
set +e
timeout --kill-after=3s 55s gdb-multiarch -nx -q -batch bin/kernel -x "$out/guest.gdb" > "$out/guest.log" 2>&1
rc=$?
set -e
printf 'guest exit code=%s\n' "$rc" >> "$out/guest.log"
grep -E 'GUEST BEFORE ECALL|KERNEL DISPATCH|KERNEL CURRENT PID|GUEST AFTER SRET|Timeout limit' "$out/guest.log" || true
grep -E 'HOST U-ECALL|riscv_cpu_do_interrupt' "$out/host.log" | tail -8 || true
test "$rc" -eq 0
grep -q 'HOST U-ECALL: cause=8.*a0=18.*priv=0' "$out/host.log"
grep -q 'GUEST BEFORE ECALL:.*a0=18' "$out/guest.log"
grep -q 'KERNEL DISPATCH: num=18' "$out/guest.log"
grep -q 'GUEST AFTER SRET:.*a0=2' "$out/guest.log"
printf 'dual GDB pass.\n' | tee "$out/status.log"
