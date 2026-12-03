#!/usr/bin/env python3
# LAB5 Challenge (2412565): COW state model
"""Abstract generation/ownership invariants; not an exploit or a Linux reproducer."""
from dataclasses import dataclass

@dataclass
class Mapping:
    generation: int
    writable_vma: bool
    cow: bool
    refs: int

def valid_commit(snapshot, current):
    return (snapshot.generation == current.generation
            and current.writable_vma and current.cow and current.refs >= 1)

a = Mapping(0, True, True, 2)
snapshot = Mapping(**vars(a))
assert valid_commit(snapshot, a)
# A different mapping version is no longer the checked mapping.
replacement = Mapping(1, False, False, 1)
assert not valid_commit(snapshot, replacement)
assert not valid_commit(snapshot, Mapping(0, False, False, 1))
assert not valid_commit(snapshot, Mapping(0, True, True, 0))
print("COW state invariant pass: stale generation, readonly, no-live-ref rejected")
