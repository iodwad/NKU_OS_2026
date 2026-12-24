#!/usr/bin/env python3
"""Run two independent boots, or validate a saved pair with --logs DIR."""
import argparse
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[1]
POLICIES = ("fifo", "sjf", "srtf", "priority", "hrrn", "RR_scheduler",
            "stride_scheduler", "cfs")
# (release, service ticks, weight) in insertion order
CASES = {
    "mixed": [(0, 12, 2), (0, 6, 1), (0, 3, 3)],
    "late": [(0, 14, 1), (3, 2, 3), (3, 5, 2)],
    "weighted": [(0, 24, 1), (0, 24, 2), (0, 24, 3)],
}


def boot(flags):
    subprocess.run(["make", "clean"], cwd=ROOT, check=True)
    subprocess.run(["make", "-s", "-j8", "DEFS=" + flags], cwd=ROOT,
                   stdout=subprocess.DEVNULL, check=True)
    return subprocess.run(["qemu-system-riscv64", "-machine", "virt",
                           "-nographic", "-bios", "default", "-kernel",
                           "bin/ucore.img"], cwd=ROOT, timeout=45,
                          stdout=subprocess.PIPE, text=True, check=True).stdout


def check(log, user):
    assert "BENCH PASS" in log and "BENCH memory pass." in log
    assert "panic" not in (log + user).lower()
    assert "sched class: cfs" in user and "init check memory pass." in user
    counts = list(map(int, re.findall(r"main: pid \d+, acc (\d+)", user)))
    assert len(counts) == 5 and counts[0] > 4000, counts
    assert all(abs(n / counts[0] - i) < 0.65
               for i, n in enumerate(counts, 1)), counts

    rows = {}
    for line in log.splitlines():
        if not line.startswith("JOB "):
            continue
        _, policy, case, *fields = line.split()
        i, a, service, weight, start, end, share, switches = map(int, fields)
        key = policy, case, i
        assert policy in POLICIES and 0 <= i < 3 and key not in rows, line
        assert (a, service, weight) == CASES[case][i], line
        assert a <= start <= end - service and switches > 0, line
        assert 0 <= share <= service, line
        rows[key] = (start - a, end - a - service, end - a, switches, share)

    assert len(rows) == 72
    for case in CASES:
        print(case, "mean_response mean_wait mean_turnaround switches first24")
        for p in POLICIES:
            group = [rows[p, case, i] for i in range(3)]
            response, wait, turnaround, switches, shares = zip(*group)
            assert len(set(switches)) == 1
            assert sum(shares) == min(24, sum(s for _, s, _ in CASES[case]))
            print(p, *(f"{sum(col)/3:.2f}" for col in (response, wait, turnaround)),
                  switches[0], *shares)
    for p, order in {"fifo": [0, 1, 2], "sjf": [2, 1, 0], "srtf": [2, 1, 0],
                     "priority": [2, 0, 1], "hrrn": [0, 2, 1]}.items():
        assert sorted(range(3), key=lambda i: rows[p, "mixed", i][0]) == order, p
    assert rows["sjf", "late", 1][0] >= 11
    assert rows["srtf", "late", 1][0] <= 1
    assert rows["RR_scheduler", "mixed", 1][0] == 5
    assert rows["stride_scheduler", "weighted", 2][4] > rows["stride_scheduler", "weighted", 0][4]
    for i in range(3):
        assert abs(rows["cfs", "weighted", i][4] - 4 * (i + 1)) <= 1
    print("PASS: 8 policies, 24 groups, 72 jobs, CFS priority", counts)


if __name__ == "__main__":
    if not __debug__:
        raise SystemExit("Enable Python assertions to run these checks")
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--logs", type=Path, help="check saved logs only")
    mode.add_argument("--save", type=Path, help="write new logs to an existing directory")
    args = parser.parse_args()
    names = ("challenge.log", "cfs-priority.log")
    if args.logs:
        check(*[(args.logs / name).read_text(encoding="utf8") for name in names])
    else:
        if args.save and (not args.save.is_dir() or
                          any((args.save / name).exists() for name in names)):
            parser.error("choose an existing directory without previous logs")
        logs = (boot("-DCHALLENGE_BENCH"),
                boot("-DLAB6_POLICY=cfs_sched_class -DDEBUG_GRADE"))
        if args.save:
            for name, data in zip(names, logs):
                with (args.save / name).open("x", encoding="utf8") as f:
                    f.write(data)
        check(*logs)
        subprocess.run(["make", "clean"], cwd=ROOT, check=True)
