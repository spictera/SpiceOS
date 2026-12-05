# Freestanding C runtime

`string.c` is the shared implementation for the kernel, Workbench (including
browser dependencies), networking.service and standalone MOD player. `string.h`
at the kernel root is its declaration header; application compatibility headers
include it. Each executable links its own compiled object because these images
have separate address spaces. Build with `-fno-builtin` to prevent compiler loop
recognition from creating recursive libc calls. Aligned copies preserve CHERI
capability tags. `make test-libc-string` checks overlap, alignment and string
edge cases on the host; native builds check the purecap ABI.

The allocator is still implemented by the existing Exec-backed adapters:
`apps/browser/runtime.c` and `networking/libc.c`. Networking applies a per-block
limit, while the browser tracks capacity for realloc and caches small blocks.
They share Exec as the underlying allocator but have distinct policies. Never
mix pointers between these adapters or replace them with aliases to AllocMem
and FreeMem: their argument lists and size bookkeeping differ.

The isolated newlib application-runtime feasibility experiment is documented in
[newlib/README.md](newlib/README.md). Run `make probe-newlib-runtime` for a
checksum-pinned cross-build and ABI report; it does not replace these routines.

The experimental newlib `libc-exec.a` adds an explicitly reentrant Exec-backed
allocator without replacing the browser/networking adapters. See
[newlib/README.md](newlib/README.md#exec-allocator-bridge) for its ownership contract
and the tested task-local runtime dispatch/cleanup. DOS stdio, retargetable
locks and loaded-application startup integration remain outstanding.
