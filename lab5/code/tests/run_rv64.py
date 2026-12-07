#!/usr/bin/env python3
"""Independent RV64 QEMU regression. Does not change the original grader."""
import argparse, os, pathlib, re, select, subprocess, time
p=argparse.ArgumentParser()
p.add_argument("cases", nargs="+")
p.add_argument("--out", required=True)
p.add_argument("--timeout", type=float, default=12)
p.add_argument("--cow", choices=["0","1"], default="0")
args=p.parse_args()
root=pathlib.Path(__file__).resolve().parents[1]
out=pathlib.Path(args.out).resolve(); out.mkdir(parents=True,exist_ok=True)
os.chdir(root)
template = root / ".gdb.in"
template_bytes = template.read_bytes() if template.exists() else None
subprocess.run(["make", "clean"], check=True, stdout=subprocess.DEVNULL)
if template_bytes is not None: template.write_bytes(template_bytes)
markers={
 "hello":["hello pass."],"yield":["yield pass."],"badarg":["badarg pass."],
 "exit":["exit pass."],"spin":["spin may pass."],"waitkill":["kill parent ok.","kill child1 ok."],
 "forktest":["forktest pass."],"forktree":["I am '"+format(i, "0"+str(n)+"b")+"'" for n in range(1,5) for i in range(2**n)]+["I am ''"],
 "pgdir":["Sv39 user page table","pgdir pass."],
 "faultread":["killed by kernel."],"faultreadkernel":["killed by kernel."],
 "testbss":["testbss may pass.","killed by kernel."],
 "fork_isolation":["fork isolation pass."],"exec_image":["exec image pass."],
 "cow_basic":["cow basic pass."],"cow_multi":["cow multi pass."],
 "cow_readonly":["cow readonly pass."],"cow_wait":["cow wait pass."],
 "cow_reclaim":["cow reclaim pass."],"cow_boundary":["cow boundary pass."],
}
results=[]
for case in args.cases:
    with (out/(case+".build.log")).open("wb") as f:
        rc=subprocess.run(["make","-j8","COW="+args.cow,"build-"+case],stdout=f,stderr=subprocess.STDOUT).returncode
    if rc:
        results.append((case,"BUILD_FAIL",str(rc))); print(*results[-1],flush=True); continue
    cmd=["qemu-system-riscv64","-machine","virt","-smp","1","-nographic","-bios","default","-kernel","bin/ucore.img"]
    proc=subprocess.Popen(cmd,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,start_new_session=True)
    data=b""; start=time.monotonic()
    while time.monotonic()-start<args.timeout:
        if select.select([proc.stdout],[],[],0.2)[0]:
            chunk=os.read(proc.stdout.fileno(),65536)
            if not chunk: break
            data+=chunk
        if b"init check memory pass." in data: break
        if b"kernel panic at" in data and proc.poll() is not None: break
        if proc.poll() is not None: break
    if proc.poll() is None: proc.terminate()
    try: more=proc.communicate(timeout=2)[0]
    except subprocess.TimeoutExpired:
        proc.kill(); more=proc.communicate()[0]
    data+=more
    (out/(case+".serial.log")).write_bytes(data)
    t=data.decode("utf-8","replace")
    checks=markers.get(case,[])
    missing=[x for x in checks+["check_alloc_page() succeeded!","check_pgdir() succeeded!","check_boot_pgdir() succeeded!","check_vma_struct() succeeded!","check_vmm() succeeded.","init check memory pass."] if x not in t]
    bad="kernel panic at" in t or "user panic at" in t
    if args.cow=="1" and "COW selftest pass: identity refs OOM readonly kernel-write reclaim" not in t: missing.append("COW selftest")
    if args.cow=="1" and "COW stale mapping selftest pass: replaced revoked unmapped reclaim" not in t: missing.append("COW stale mapping selftest")
    status="PASS" if not missing and not bad else "FAIL"
    detail="missing="+",".join(missing) if missing else ""
    if bad: detail+=" panic"
    results.append((case,status,detail.strip()))
    print(*results[-1],flush=True)
(out/"status.tsv").write_text("\n".join("\t".join(row) for row in results)+"\n")
raise SystemExit(any(row[1]!="PASS" for row in results))
