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
