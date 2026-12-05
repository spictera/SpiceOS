# Exec Library Function Reference (AmigaOS / MorphOS)

Exec is the central multitasking kernel of AmigaOS and MorphOS. Below is a comprehensive list of standard Exec library functions organized by category, including their common offsets and standard register arguments for classic 68k compatibility.

## Current kernel implementation

This list is an API-design reference, not a claim that the listed classic functions or 68k negative vector offsets are implemented here. The kernel provides statically linked resident libraries. `exec.library` is version 2 (including the native CHERI memory APIs); network.library is version 2; device, virtio, DOS and display libraries remain at version 1. Clients open them with `OpenLibrary`, cast the returned base to the corresponding type from its library header, and release the handle with `CloseLibrary`.

`exec.library` also exports the memory APIs documented in [MEMORY.md](MEMORY.md). Its other exports include `AddTask`, `CreateMsgPort`, `DeleteMsgPort`, `CreateIORequest`, `DeleteIORequest`, `PutMsg`, `GetMsg`, `ReplyMsg`, and `WaitPort`. `device.library` version 2 exports `FindDeviceByDriver` plus device registration, enumeration, lookup, open, and close functions. The device manager initializes at boot and currently registers the fixed QEMU `virt` platform devices and scans its virtio-MMIO slots. The `make run` target attaches the versioned 16 MiB raw virtio block image (`qemu-spicefs-v2.img`) so the disk appears in enumeration. Registered device names must remain valid for the lifetime of the registration.

Message ports and messages are caller-managed. `CreateMsgPort` allocates from a fixed pool of 16 resident ports; it returns null if the pool is full. A `Message_t` must remain valid until its receiver removes it with `GetMsg`. `PutMsg` queues the caller-owned message, `WaitPort` blocks the current task until a message is available, and `ReplyMsg` queues the same message on its optional reply port. `DeleteMsgPort` fails while messages or waiters remain. `GetMsg` is non-blocking and returns null for an empty queue. These functions return simple success/failure values and do not yet provide message allocation, port names, priorities, or signal masks.

`CreateIORequest(reply_port)` allocates a zeroed, fixed-size `IORequest_t` from a resident pool of 16 requests and sets its embedded message's reply port. The request starts with no device, command 0, and zeroed I/O fields. The caller may send `&request->message` through `PutMsg`; it must wait for the reply and dequeue it before calling `DeleteIORequest`. Deletion fails for requests not from this pool or while their message is queued. A live request holds a reference to its reply port, so `DeleteMsgPort` also fails until all requests using that port are deleted.

## 1. Task & Multitasking Control
Functions for creating, controlling, and managing tasks, scheduling, and processor execution.

* **AddTaskId / AddTask** (-282 / -42): Adds a task to the system's ready queue.
* **RemTask** (-288): Removes a task from the system.
* **FindTask** (-294): Finds a task by name or finds the calling task.
* **SetTaskPri** (-300): Changes the execution priority of a task.
* **Switch** (-306): Forces a task switch (internal kernel use).
* **Dispatch** (-312): Dispatches the highest priority ready task.
* **Exception** (-318): Handles task-specific exceptions.

## 2. Memory Management

Implemented native CHERI allocation APIs, slab classes, physical-page backing,
region management, and test commands are documented in [MEMORY.md](MEMORY.md).
The historical API catalogue below is not a statement that all entries exist.

Functions for tracking, allocating, and freeing system RAM pools and blocks.

* **AllocMem** (-198): Allocates a block of memory with specific attributes (e.g., MEMF_CHIP, MEMF_FAST, MEMF_CLEAR).
* **AllocAbs** (-204): Allocates a specific absolute memory address block.
* **FreeMem** (-210): Frees an allocated memory block.
* **AvailMem** (-216): Returns the amount of free memory available.
* **AllocVec** (-684): Allocates memory and automatically tracks its size.
* **FreeVec** (-690): Frees memory allocated via AllocVec.
* **CreatePool** (-702): Creates a private memory pool for fast allocation.
* **DeletePool** (-708): Deletes an entire memory pool.
* **AllocPooled** (-714): Allocates memory from a private pool.
* **FreePooled** (-720): Frees memory back to a private pool.

## 3. Inter-Task Communication (Messages & Ports)
The fundamental mechanism for safe communication between concurrent asynchronous tasks.

* **CreateMsgPort** (-666): Allocates and initializes a new message port.
* **DeleteMsgPort** (-672): Frees a message port.
* **CreateIORequest** (-654): Allocates and initializes an I/O request structure.
* **DeleteIORequest** (-660): Frees an I/O request structure.
* **PutMsg** (-366): Sends a message to a specific message port.
* **GetMsg** (-372): Receives a message from a message port.
* **ReplyMsg** (-378): Sends a message back to its reply port.
* **WaitPort** (-384): Blocks a task until a message arrives at a port.
* **FindPort** (-390): Searches the system public port list by name.

## 4. Signal Handling
Low-level synchronization event flags assigned to individual tasks.

* **AllocSignal** (-330): Allocates a signal bit for a task.
* **FreeSignal** (-336): Frees an allocated signal bit.
* **Signal** (-342): Signals a task, waking it up if it is waiting.
* **Wait** (-348): Suspends the current task until one of the specified signals is received.

## 5. Lists & Nodes (Data Structures)
Exec implements doubly-linked lists used throughout the entire operating system layer.

* **AddHead** (-240): Inserts a node at the head of a list.
* **AddTail** (-246): Inserts a node at the tail of a list.
* **Remove** (-252): Removes a specific node from wherever it is in a list.
* **RemHead** (-258): Removes and returns the node at the head of a list.
* **RemTail** (-264): Removes and returns the node at the tail of a list.
* **Enqueue** (-270): Inserts a node into a prioritized list based on its ln_Pri value.
* **Insert** (-276): Inserts a node after a specific existing node.

## 6. Libraries & Devices
Functions for loading, opening, and querying software libraries and device drivers.

* **OpenLibrary** (-408): Opens a registered library by name and minimum version. The current kernel only opens statically linked resident libraries; disk loading is not implemented.
* **CloseLibrary** (-414): Closes an open system library.
* **AddLibrary** (-396): Adds a library to the system public library list.
* **RemLibrary** (-402): Removes a library from the system list.
* **SumLibrary** (-420): Computes the checksum of a library to ensure integrity.
* **OpenDevice** (-444): Opens a device driver for I/O operations.
* **CloseDevice** (-450): Closes an open device driver.
* **DoIO** (-456): Performs a synchronous (blocking) I/O request.
* **SendIO** (-462): Performs an asynchronous (non-blocking) I/O request.
* **CheckIO** (-468): Checks the current status of an ongoing I/O request.
* **WaitIO** (-474): Blocks until an asynchronous I/O request completes.
* **AbortIO** (-480): Attempts to cancel an ongoing I/O request.

## 7. Interrupts & Semaphores
Low-level hardware interrupt handling and high-level mutual exclusion primitives.

* **AddIntServer** (-168): Adds an interrupt server to a system interrupt chain.
* **RemIntServer** (-174): Removes an interrupt server from a chain.
* **Cause** (-180): Triggers a software interrupt (software interrupt handler processing).
* **InitSemaphore** (-558): Initializes a signal semaphore structure.
* **ObtainSemaphore** (-564): Exclusively locks a semaphore, blocking if busy.
* **ReleaseSemaphore** (-570): Unlocks a semaphore, waking up waiting tasks.
* **AttemptSemaphore** (-576): Tries to lock a semaphore without blocking (returns immediate success/failure).
* **ObtainSemaphoreShared** (-678): Locks a semaphore for multiple concurrent readers.

## Task storage (Exec version 3)

The main interface appends GetTaskStorage, SetTaskStorage and ReleaseTaskStorage.
The public Task_t layout and existing interface offsets are unchanged. Each key
identifies an image-owned resource in the calling task; resources are not
inherited by child tasks. Set rejects null keys/values and duplicate keys.
Release runs the registered callback exactly once and keeps the value available
to Get during the callback. Recursive release of the same key is rejected.

Normal task return closes storage against new registrations and runs callbacks
in reverse registration order before removing the task. Callbacks run outside
scheduler/storage locks, so they can use existing task resources. Initialize a
runtime before resources whose destructors need it. Keys, callback code and data
must remain resident until release or task exit. These APIs are for task context,
not interrupts. Storage records are private to Exec, and no newlib types or
runtime context switches are introduced into the scheduler.


## Address waits (Exec version 4)

The main interface appends WaitWord and WakeWord; earlier interface offsets and
Task_t layout are unchanged. WaitWord compares an aligned 32-bit word and enters
TASK_WAITING atomically with respect to WakeWord. A mismatched value returns
immediately. WakeWord selects at most the requested number of waiters for the
same address, including capabilities with different bounds. Store the updated
predicate before waking, and always recheck it after return; unrelated wakeups
may be spurious.

Wait records live on blocked task stacks and require no heap allocation. A short
private lock serializes registration and wakeups, with local timer preemption
disabled and scheduler queue locks acquired afterward. Records are removed
before the wait function returns, including after unrelated kernel wakeups.
Call only from task context. The word, task and containing image must stay alive
until all waits return. There is no timeout, cancellation, fairness guarantee or
forced task-removal protocol. This is a synchronization primitive, not a complete
pthread implementation.


## Joinable AddTask wrappers (Exec version 5)

The interface appends GetCurrentTask, PrepareTaskJoin, CancelTaskJoin and JoinTask.
Creation still goes through AddTask and its existing scheduler, credential and
current-directory inheritance. Prepare opts a caller-owned Task_t into join
bookkeeping before AddTask; cancel unwinds preparation if AddTask fails. Join
has one consumer, rejects self/unstarted/untracked tasks, and releases its private
bookkeeping after completion. The caller then owns reclamation of Task_t and
its stack. Task_t layout and previous interface slots are unchanged.

Normal task return still runs all task-storage cleanups through task_exit.
TASK_FINISHED alone is insufficient for stack reclamation: trap handling still
uses the outgoing stack. Schedule remembers a finished outgoing task; trap.S
switches to the incoming stack and replaces mscratchc before the retirement hook
publishes completion and wakes the joiner. No later trap code accesses the old
task/context/stack. Credentials and stale message-receiver references are
released at this boundary, including for untracked ordinary tasks.

The optional newlib pthread adapter wraps these services. It does not introduce
a second scheduler, Linux task model, fork semantics, or compiler TLS. There is
no detached-task reaper, cancellation, timeout, forced exit, or general cycle
detection. Prepared task controls/stacks and their images must remain resident
until successful join; unjoined workers retain their resources.
