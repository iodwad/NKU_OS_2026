#!/usr/bin/env python3
"""Host QEMU boot-option compatibility only; no grading or output handling."""
import os
import sys

args = sys.argv[1:]
out = []
i = 0
while i < len(args):
    if args[i:i+2] == ["-device", "loader,file=bin/ucore.img,addr=0x80200000"]:
        out += ["-kernel", "bin/ucore.img"]
        i += 2
    else:
        out.append(args[i])
        i += 1
os.execvp("qemu-system-riscv64", ["qemu-system-riscv64", *out])
