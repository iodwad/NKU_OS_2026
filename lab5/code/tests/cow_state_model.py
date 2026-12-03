#!/usr/bin/env python3
# LAB5 Challenge (2412565): COW state model
"""Abstract generation/ownership invariants; not an exploit or a Linux reproducer."""
from dataclasses import dataclass

# 抽象映射状态：generation 代表映射版本，writable_vma 代表逻辑写权限，cow 代表 COW 标志，refs 代表存活引用。
# 该模型用于解释状态一致性条件，不是对 Linux Dirty COW 漏洞的真实复现。
@dataclass
class Mapping:
    generation: int
    writable_vma: bool
    cow: bool
    refs: int

# 提交前重新检查映射是否仍是先前验证过的版本，并且当前状态仍满足可写 VMA、COW 和引用存活。
def valid_commit(snapshot, current):
    return (snapshot.generation == current.generation
            and current.writable_vma and current.cow and current.refs >= 1)

# 初始状态为有效的共享 COW 映射，提交条件通过。
a = Mapping(0, True, True, 2)
snapshot = Mapping(**vars(a))
assert valid_commit(snapshot, a)
# A different mapping version is no longer the checked mapping.
# 映射被替换后，旧快照不可继续使用。随后还分别检查只读状态和引用已归零状态。
replacement = Mapping(1, False, False, 1)
assert not valid_commit(snapshot, replacement)
assert not valid_commit(snapshot, Mapping(0, False, False, 1))
assert not valid_commit(snapshot, Mapping(0, True, True, 0))
print("COW state invariant pass: stale generation, readonly, no-live-ref rejected")
