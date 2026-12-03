set pagination off
set confirm off
set remotetimeout unlimited
show remotetimeout
target remote 127.0.0.1:12345
hbreak *0x800096
continue
printf "GUEST BEFORE ECALL: pc=0x%lx a0=%ld sp=0x%lx\n", (unsigned long)$pc, (long)$a0, (unsigned long)$sp
x/i $pc
disable 1
hbreak syscall
condition 2 current->tf->gpr.a0 == 18
continue
set $frame = current->tf
printf "KERNEL DISPATCH: num=%ld epc=0x%lx status=0x%lx\n", (long)$frame->gpr.a0, (unsigned long)$frame->epc, (unsigned long)$frame->status
printf "KERNEL CURRENT PID: %d\n", current->pid
set $return_pc = $frame->epc
disable 2
hbreak *$return_pc
continue
printf "GUEST AFTER SRET: pc=0x%lx a0=%ld sp=0x%lx\n", (unsigned long)$pc, (long)$a0, (unsigned long)$sp
x/i $pc
monitor quit
