# Exec memory management

Exec now exports `AllocMem`, `FreeMem`, `AllocVec`, `FreeVec`, `AvailMem`,
`AllocAbs`, `CreateMemList`, `AddMemList`, and `RemMemList`. The interface fields
are appended to `ExecInterface_t`, preserving existing function offsets.
`exec.library` is now version 2, revision 0. Old clients requesting minimum
version 1 continue to work. New clients should open `exec.library` with
`EXEC_MEMORY_LIBRARY_VERSION` (2) before using the appended methods; this fails
cleanly on an older kernel.

```c
#include <exec/execbase.h>
#include <proto/exec.h>

struct Buffer { void *reference; unsigned char data[128]; };
struct Buffer *buffer = AllocVec(sizeof(*buffer), MEMF_PUBLIC | MEMF_CLEAR);
if (buffer) {
    /* The returned capability can load/store data and capabilities. */
    buffer->reference = buffer;
    FreeVec(buffer);
}
```

## Public contract

Declarations and flags are in `exec/memory.h`; ordinary client calls use the
macros in `proto/exec.h` and the current task's Exec interface.

| Function | Contract |
| --- | --- |
| `AllocMem(bytes, flags)` | Allocate nonzero bytes; free with the same original byte count. |
| `FreeMem(pointer, bytes)` | Return 1 on successful release, 0 for an invalid allocation/size. Also releases `AllocAbs` reservations. |
| `AllocVec(bytes, flags)` | Allocate nonzero bytes; track the size in protected side metadata. |
| `FreeVec(pointer)` | Release an `AllocVec` allocation, with no size or accessible prefix header. |
| `AvailMem(flags)` | Sum reusable free pages and free slab slots in matching attached regions. Slab rounding gaps are excluded. |
| `AvailMem(flags \| MEMF_TOTAL)` | Total bytes of matching attached regions, including allocated bytes. |
| `AvailMem(flags \| MEMF_LARGEST)` | Largest single request currently satisfiable, accounting for physical fragmentation and capability alignment. |
| `AllocAbs(bytes, location)` | Reserve contiguous pages at a page-aligned address. `location` must be an unsealed data capability covering the representable allocation extent, with the allocator's data permissions. It cannot be an integer cast, overlap an allocation, or cause authority amplification. |
| `CreateMemList(memory, bytes, attrs, priority, name)` | Define a region inside configured allocatable RAM using a covering capability. Return an opaque, non-dereferenceable handle. Does not attach it. |
| `AddMemList(handle)` | Attach the region, refusing overlaps with all attached regions. Higher signed priority is searched first. |
| `RemMemList(handle)` | Detach only an entirely free region. The same handle may later reattach it. Live allocations cause failure. |

These are native CHERI signatures, not a binary-compatible Amiga memory API.
Free calls return status deliberately. `FreeMem(NULL, ...)` and `FreeVec(NULL)`
succeed. Mixing allocation/free families, passing an interior/narrowed/untagged
capability, an immediate double free, or freeing through a read-only capability
fails without changing allocation state. All memory is zeroed before delegation,
even without `MEMF_CLEAR`, and cleared before recycling. This also clears tags in
the reclaimed memory; it does not revoke copies of capabilities held elsewhere.

Supported allocation flags: `MEMF_ANY`, `MEMF_PUBLIC`, `MEMF_FAST`, `MEMF_CLEAR`.
The default region has `MEMF_PUBLIC | MEMF_FAST`; these are selectors, not an
isolation or DMA policy. Unknown flags and unsupported `MEMF_CHIP` fail. Query
flags `MEMF_TOTAL` and `MEMF_LARGEST` are exclusive and are not allocation flags.
Zero-length, overflowing and unsatisfiable requests return null.

## Physical backend and slabs

```mermaid
flowchart TD
    API[Exec allocation sentry] --> Small[Size-class slab cache]
    API --> Large[Contiguous physical-page run]
    Small --> Pages[4096-byte physical-page allocator]
    Large --> Pages
    Pages --> RAM[Registered RAM capability]
    RAM --> Cap[Bounded, non-executable data capability]
```

Small size classes are 16, 32, 48, 64, 80, 96, 112, 128, 160, 192, 224, 256,
320, 384, 448, 512, 640, 768, 896, 1024, 1280, 1536, 1792, and 2048 bytes.
Requests of similar sizes share fixed-stride slots. A slab owns one 4 KiB page
for classes below 512 bytes and four pages for larger classes. Empty slabs return
their backing pages immediately. Larger requests allocate contiguous page runs.
Only slabs with free slots are kept on the allocation search lists; full slabs
are still indexed by their protected page metadata. Every delegated slot is
cleared, and released pages are cleared before reuse. Creating a slab does not
clear its entire span a second time.
The page allocator searches from a per-region cursor, wrapping to a full scan
when necessary. Adjacent freed pages become available to the next run search
without an extent-node allocator. Absolute reservations still use their requested
address directly.

The returned capability bounds cover the requested size rounded to CHERI's
representable length, not the complete slot or page run. The allocator chooses
alignment using CHERI representability builtins and refuses a failed exact bounds
operation. Representability padding is reserved within the same allocation, so
bounds never encompass a neighbouring slot. Physical addresses are derived from
the owning RAM capability; integers are never cast into allocation capabilities.
Returned permissions exclude execute, seal, unseal, invoke and system-register
access, while allowing tagged pointer fields and local capability stores.

All page records, region descriptors, slab links, requested sizes and allocation
kinds remain in kernel static storage outside allocatable RAM. In particular,
a recycled data page cannot turn into a slab metadata page accessible through an
old allocation capability. Free looks up side metadata rather than subtracting a
header address from the user's bounded pointer.

Limits are 262,144 managed pages (1 GiB), 16 defined region handles, and 4,096
simultaneously active slab descriptors. If slab descriptors run out, or a region
cannot fit the preferred slab span, a request can fall back to a page allocation.
Region handles are never recycled, avoiding accidental reuse of old handles;
detaching retains the definition, name, authority and handle. Page/slab metadata
costs 12.375 MiB of kernel BSS for the page and slab arrays on CHERI.

Each hart remembers one slab index per size class. An atomic reservation
matches the region and class before pinning the descriptor. A cached allocation
can then claim a bitmap bit without taking a lock. A free on any hart claims
the slot exactly once using its page number, allocation kind and requested
size. Scrubbing precedes publication of the free bit. Occupied slots and
operations in progress each hold a reservation until they release the bit.

The class lock protects the partial list, including full and empty transitions.
Growth acquires the page lock before the class lock. Retirement unpublishes
the slab under the class lock and drops that lock before returning the pages.
The page lock also protects region changes and page runs. Large page runs
stay reserved while being cleared outside the lock. The allocator as a whole
has no bounded latency guarantee for interrupt handlers.

## Platform and CheriOS boundary

The boot allocator uses the linker's `_heap_start` through `_heap_end`: currently
`0x81d00000`–`0xc0000000` (995 MiB on the fixed 1 GiB QEMU platform). Kernel
text/data/stacks, boot modules and the Workbench load slot are excluded. Linker
assertions catch kernel growth into boot-module storage and heap overlap with
Workbench. Memory-list creation accepts only subregions of this configured RAM,
not MMIO or arbitrary addresses. Additional physical banks or RAM sizes require
platform discovery/configuration before they can be registered. The initial
region covers the entire heap; partition it by detaching it and attaching
non-overlapping subregions while no allocations are live.

The physical mapper in `memory_physical.c` derives bounded capabilities within
registered RAM in the kernel's existing identity mapping. This kernel runs in
RISC-V M-mode and has no virtual-memory manager. No `satp` mapping, page-table
permission change or TLB-based revocation is implied by allocating/freeing RAM.
This API does not introduce new virtual aliases.

The design follows the useful size-segregation and capability-derivation aspects
of a CHERI single-address-space allocator. It does **not** implement CheriOS's
reservation objects, nanokernel uniqueness guarantees, fresh virtual addresses,
or capability revocation. Freed pointers must no longer be used: a stale copy may
still access a subsequently reused data block. Region administration is an
explicit delegation of RAM authority to the trusted kernel, not CheriOS's
mutually distrustful OS/application reservation protocol. See the
[CheriOS repository](https://github.com/CTSRD-CHERI/cherios) and
[Esswood's CheriOS design report](https://www.cl.cam.ac.uk/techreports/UCAM-CL-TR-961.pdf).

The existing LVGL module retains its own local allocator; it can adopt this Exec
API separately. Message-port and IO-request fixed pools also remain unchanged.

## Tests

```sh
make -j8 kernel.elf workbench.bin
make test-exec-memory-host
make test-exec-memory
```

Host tests run the same allocator algorithms across eight pthread workers and
48,000 allocations/frees, checking data preservation and full reclamation. Host
tests do not simulate CHERI bounds or tags. To run ASan/UBSan here (LeakSanitizer
cannot run under this environment's tracing):

```sh
ASAN_OPTIONS=detect_leaks=0 make test-exec-memory-host HOST_CC='cc -fsanitize=address,undefined'
```

`kernel-memory-test.elf` recompiles the demo entry with test hooks while leaving
the normal kernel's entry untouched. Its tests exercise the actual exported
sentries, compressed bounds, permission stripping, invalid pointer rejection,
absolute reservations, priorities, fragmentation, exhaustion, region lifecycle,
capability-preserving kernel memcpy/memmove, and 12,000 allocation/free cycles
on each of the two harts. The QEMU runner then requires successful
LVGL and DOS startup. It uses a temporary disk copy and never modifies the source
disk. Preserve evidence with:

```sh
python3 tools/test_exec_memory_qemu.py --output /tmp/exec-memory-check
```
