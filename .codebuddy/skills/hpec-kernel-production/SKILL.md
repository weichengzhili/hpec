---
name: hpec-kernel-production
description: Use this skill when implementing, reviewing, or validating kernel and driver code in the hpec repository. It applies to C11 kernel modules under kernel/, driver/, and platform/, especially lock, irq, workqueue, mm, dma, device-model, platform-driver, char-device, block-device, net-device, scheduler, debug, realtime, and security. Trigger it for production-grade requirements, multi-module batches, platform hook design, unified integration tests, and context-preserving long-running implementation work.
---

# HPEC Kernel Production

## Purpose

Implement kernel and driver functionality for the hpec repository to production standards, not demo standards. Preserve enough project context to continue long-running work without re-reading the whole repository, and use strict verification only after a complete functional batch.

## Operating Rules

1. Treat every module as production code.
   - No placeholder TODO implementations.
   - No silent success on missing hardware hooks.
   - No unbounded allocation, unchecked pointer, unchecked index, or hidden failure.
   - No fake physical addresses or fake IOMMU behavior presented as production behavior.

2. Implement in functional batches.
   - Read the module document and header, plus direct dependencies.
   - Implement all related modules and update their documents.
   - Run one unified compile and integrated test at the end of the batch.
   - Do not build or test after every small function.
   - If a batch must be split, split by dependency boundary, not by individual function.

3. Preserve context explicitly.
   - Before coding, read `references/project-context.md`.
   - After each completed batch, update `references/project-context.md` with implemented modules, key symbols, test status, and remaining gaps.
   - Record only durable facts, not full file dumps.
   - Use `rg`/targeted reads; do not load the whole tree.

4. Keep token use efficient without lowering rigor.
   - Read only the relevant module doc, header, implementation, and test.
   - Use `references/validation.md` for commands instead of rediscovering them.
   - Use `scripts/run_kernel_integration.ps1` for the unified kernel test.
   - Prefer symbol/path lists over pasting whole files.
   - State exact command outcomes; never claim a test passed when it was rejected, timed out, or not run.

## Production Module Pattern

Use this structure for every new kernel module:

```text
kernel/<module>/
������ include/<module>.h
������ include/src/<module>.c
������ tests/test_l0_*.c
������ tests/test_l1_*.c
������ <module>.md
```

Required design elements:

- Explicit status/error enum, never bare success/failure ambiguity.
- Static pools or caller-provided storage; no hidden malloc in kernel paths.
- Weak platform hooks for arch, MMU, IRQ controller, cache, scheduler, panic.
- Strong-symbol override pattern for production platforms.
- `kernel/lock` for shared state; `irqsave` when shared with interrupt context.
- Validate null pointers, ranges, alignment, widths, and state transitions.
- Keep work out of lock-held regions; never call sleeping functions under spinlock.
- Make failure paths deterministic and auditable.
- Document mandatory platform hooks and the difference between host test hooks and production hooks.

## Batch Workflow

1. Read:
   - `references/project-context.md`
   - target module `.md`
   - target module `include/*.h`
   - direct dependency headers only.

2. Design:
   - define public ABI, status codes, ownership, context, locking, platform hooks;
   - check for name conflicts with existing headers;
   - define host-test fake hooks before implementation.

3. Implement:
   - headers first;
   - implementation;
   - module tests;
   - integrated test extension;
   - docs update.

4. Validate once per batch:
   - strict compile with `-Werror`;
   - run unified integration test;
   - update `references/project-context.md` with results.

5. Report honestly:
   - implemented files;
   - exact test result;
   - unverified platform behavior;
   - next dependency-ordered module.

## Anti-Demo Checklist

Reject or fix code that has any of these:

- empty function body marked as implementation;
- `return 0` on unsupported hardware path;
- no error path for allocation/map/register;
- interrupt handler doing unbounded work;
- spinlock held while calling a callback that may sleep;
- missing double-free or underflow detection;
- unchecked arithmetic on sizes/offsets;
- duplicate public symbols across headers;
- tests that only print and never assert;
- claims of production readiness without target integration.

## References

- `references/project-context.md`: current implemented kernel state, symbols, tests, and next modules.
- `references/validation.md`: strict compile flags, unified integration test, CMake presets, and known host constraints.
- `scripts/run_kernel_integration.ps1`: compile and run the current kernel integration suite once.
