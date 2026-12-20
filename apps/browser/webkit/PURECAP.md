# SpiceOS purecap WTF/JSC boundary

Baseline: WebKit `78c26c626da9a882c878c9e055c1a148d093eb3c`.
The current target has 64-bit integer registers/addresses/size_t and 128-bit,
16-byte-aligned capability pointers. These are separate properties.

## Implemented slice

`make webkit-runtime` stages the repository patches in an isolated build
overlay. It checks each original header against the pinned Git object and does
not modify the ignored WebKit checkout. Include order selects the staged headers
before upstream headers; sources, generated headers and patches are hashed in
`build/runtime/newlib-purecap/webkit-runtime/report.json`.

- PlatformCPU classifies CHERI purecap and capability width separately from
  ADDRESS64/REGISTER64. Unsupported purecap ABIs still fail at preprocessing.
- PlatformOS identifies SpiceOS through the explicit `__SPICEOS__` target define.
  It does not identify the platform as Unix or supply pthreads.
- PlatformEnable forces the interpreter configuration and rejects explicit JIT,
  optimizing-JIT, regexp-JIT and WebAssembly requests. Upstream's RISC-V Wasm
  default is excluded for purecap. This policy is not an implemented interpreter.
- UnalignedAccess's `copySmallMemory` delegates to the shared capability-preserving
  memmove on purecap. The conventional integer-copy implementation is unchanged.
  Valid tags can only survive for complete capability slots aligned at both ends.
- EncodedValueDescriptor rejects ordinary purecap engine builds. An explicit
  `JSC_PURECAP_VALUE_EXPERIMENT` opt-in supplies the capability-preserving value
  record below. A second `JSC_PURECAP_JSVALUE_EXPERIMENT` opt-in selects the
  primitive JSValue subset. A third `JSC_PURECAP_REGISTER_EXPERIMENT` opt-in
  supplies value registers and typed candidate frame storage. A fourth
  `JSC_PURECAP_FRAME_EXPERIMENT` opt-in supplies owned experimental CallFrame and
  managed StackVisitor subsets. RegisterInlines, C-loop entry and concurrent
  decoding remain rejected; this is not an executable JavaScriptCore configuration.

`make test-webkit-runtime` calls the actual patched WTF helper in loaded SpiceOS
images, alongside the existing C++ and runtime acceptance tests. It checks exact
capability tags/bounds/permissions on data, code and integer capabilities,
overlap in both directions, all supported copy lengths, all byte alignments,
and untouched surrounding bytes. The original upstream helper was run first
and failed the exact data-capability check; baseline evidence is retained as
`webkit-runtime/baseline-native.log` and `baseline-native.json` in this build.

Build checks also reject explicit JIT/Wasm requests and disabling C_LOOP, and
compile a real non-capability RISC-V ABI to verify its original classification
and Wasm default. These are compile checks, not a conventional-ABI runtime port.

```
make webkit-runtime
make test-webkit-runtime
make probe-webkit-purecap
```

The last command intentionally returns nonzero at the remaining JSC boundary.
It records a successful patched Platform.h compile, the explicit value guard,
and an independent compile of the original EncodedValueDescriptor that reports
`sizeof(EncodedJSValue) >= sizeof(JSCell*)` as `8 >= 16`. It also verifies the
opt-in record's 32-byte layout and the remaining full-JSValue guard. The old
`make probe-webkit-runtime` remains the unmodified upstream baseline probe.
Neither gate builds WTF or JavaScriptCore libraries.

## Representation audit and next design

| Source boundary | Current assumption | Required purecap work |
| --- | --- | --- |
| PlatformCPU.h | Pointer size selects address/register width | Initial distinction implemented; audit all ADDRESS64 consumers |
| EncodedValueDescriptor.h / JSCJSValue.h | Legacy values encode through int64_t, including cells | Opt-in tagged record implemented; migrate JSValue's encode/decode consumers |
| CompactPointerTuple.h | Pointer plus type bits fit into 64 bits; assumes 48-bit pointers | Purecap uses typed pointer and type fields. Larger consumers still need layout audits. |
| Packed.h / PackedAlignedPtr | Byte-aligned/compressed storage and byte-array swaps | Retain capability alignment and typed copies; audit sentinels |
| HashFunctions.h / StdLibExtras.h | uintptr_t hashing, masks and sized integer traits | Extract addresses only for hashing; preserve pointer provenance in stored values |
| JSC registers, call frames, interpreter operands | Encoded value slots and offsets follow the existing value ABI | Migrate slot size/alignment, generated code and call interfaces together |
| GC root scanning and barriers | Existing word/value encodings | Trace tagged aligned capabilities and preserve metadata through roots/copies |
| Concurrent value updates / capability atomics | Existing single-word value operations | Establish locking/publication before enabling concurrency; no assumed lock-free 128-bit operations |

## Opt-in value representation

`port/PurecapEncodedJSValue.h` now supplies an experimental `JSC::EncodedJSValue`
through the staged EncodedValueDescriptor header. It is a 32-byte, 16-byte-aligned,
trivially copyable record with a discriminant and a union of a real JSCell
capability or a scalar payload. Empty, Deleted, Undefined, Null, Boolean, Int32,
Double and Cell are distinct states. There is no asInt64 alias or integer
conversion, and numeric bits are not interpreted as pointer sentinels.

Typed extraction checks the discriminant and leaves output unchanged on a type
mismatch. Cell construction rejects null, untagged or sealed capabilities, and those
without load permission. It validates representation metadata, not membership in a JS heap.
`cellForTracing()` exposes only Cell payloads; it is an extraction primitive,
not a collector or a write barrier. `sameRepresentation()` compares exact
capability metadata or scalar bits; it is deliberately not JavaScript equality
(e.g. signed zero and NaN bits remain distinct).

The native tests include all states, Int32 extremes, signed zero, infinity and
NaN payload bits; invalid capability inputs; exact bounded/read-only cell
capabilities; typed copying through the patched WTF helper; vector growth;
overlapping slot copies and extracting only cell roots from mixed slots.
The combined suite has a 300-second host deadline; other runtime targets retain
90 seconds by default. Guest publication/lock barriers allow 120 seconds and the
cleanup observer 300 seconds, so host scheduling delays do not prematurely abort
the functional checks. Completion counts and ownership assertions remain required.
The QEMU evidence records the host timeout.
Cell pointers refer to opaque bounded test allocations and are never dereferenced
as engine objects. This does not instantiate real JSC heap cells or run GC.

Only the value-test translation unit receives the value-record define alone.
A separate primitive-consumer test translation unit receives both experiment
defines. Ordinary engine builds remain rejected at the value boundary; the
primitive JSValue subset is unavailable with only the record define. The raw pinned upstream source still
uses an 8-byte encoded value. The experiment does not change its consumers or
establish an engine/wire ABI.

## Primitive JSValue consumers

`port/PurecapJSValue.h`, selected through the staged JSCJSValue.h with both
experiment defines, now implements the primitive part of the existing interface:
constructors, type predicates, checked extraction, encode/decode, Int32 extraction
and the basic jsNull/jsUndefined/jsBoolean/jsNumber helpers. JSValue and the
encoded record are both 32 bytes with 16-byte alignment. Neither supplies an
integer encoding alias.

Integral inputs in the Int32 range retain that type; larger inputs convert to
Double as in the pinned source. Double construction checks range before casting,
retains negative zero as Double, and only uses Int32 for exactly representable
values. Forced-double construction remains Double. Extraction handles NaN,
infinity and range limits without undefined float-to-integer conversion. The
record scheme can retain all double bit patterns without NaN-box collisions. The
Int52 conversion used by arithmetic profiling checks the signed 52-bit range
before casting and rejects negative zero, fractions, infinities and NaN. The
primitive class also declares the interfaces implemented by upstream
`JSCJSValueCell.h` so consumers can use the existing heap-aware definitions
when the full engine is built. The integer accessors also range-check exact
signed and unsigned 32-bit conversions from the Int52 subset.
The purecap value class implements the numeric fast path for ToNumber
and the ToIntegerOrInfinity conversion. ToLength, ToIndex and
RequireObjectCoercible use the upstream VM-aware definitions, which
still need a linked runtime for end-to-end testing.
Heap BigInt access downcasts the typed cell capability. BigInt coercion
and signed and unsigned 64-bit conversion use upstream VM definitions.
The purecap value class also exposes WebKit's property lookup, writes,
prototype access and string conversion interfaces. The existing helpers
use the typed cell accessor. Live property access still needs VM coverage.
The shared value inlines provide index conversion, property-key conversion,
truthiness and equality helpers for the purecap type. Purecap retains its
typed double constructor, numeric factory, and checked Int32 extraction.
Capability-integer numeric construction is explicitly deleted. A null JSCell
constructor produces Empty, preserving upstream's null-cell sentinel behavior;
nonnull cell construction retains capability metadata and rejects invalid inputs.

`operator bool` tests presence (Empty versus non-Empty), not JavaScript ToBoolean.
`operator==` is storage identity, not strict equality: cell identity compares
addresses, while encode/decode preserve exact bounds and permissions. Heap-aware
string/BigInt equality, coercions, object operations and truthiness are not
implemented. Wrong-type getters abort rather than reading an inactive union.
`decodeConcurrent` is deleted; 32-byte values have no atomic publication contract.

Native tests exercise numeric boundaries and signed zero, sentinel/presence
behavior, forced doubles, invalid integer extraction, cell identity versus exact
capability metadata, container growth, and a noinline encode/decode call boundary
passing and returning the complete value record. They use the same loaded-app
lifecycle and existing runtime regression suite.

The primitive profile also supplies the upstream `JSC::Unknown` type so
`HandleTypes.h` can use the experimental JSValue in its typed cell and
arbitrary-value slots. The loaded test uses the pinned upstream header to read
and overwrite slots. It checks empty handles, signed zero and exact cell
capability metadata, including restricted store permissions. Weak-handle
publication, heap ownership and GC integration remain gated.

The staged upstream `StrongBlock` stores each free-list link in a typed
value payload with a dedicated discriminator. Tracing only reads Cell
payloads. Slot and block address calculations retain the allocation
capability, and the block header occupies whole value slots. The loaded
probe checks null links, restricted link metadata and block recovery.
StrongSet lifecycle and live GC still require the full engine.

NativeFunction, the runtime operation declarations and LLInt thunks take
their return type from the shared EncodedValueDescriptor header. A
purecap compiler probe confirms that the upstream NativeFunction wrapper
returns the 32-byte record. This check covers the C++ call interface.
Interpreter dispatch, heap-dependent value operations and generated
LLInt offsets still need integration before engine calls can run.

Purecap property conditions construct and copy typed union payloads for
property offsets, prototype capabilities, and encoded equivalence values.
Equivalence conditions use JSValue storage identity. Cell identity and
hashing use the address, and reading the stored value retains its original
capability metadata.

The purecap Butterfly indexing header reserves one 32-byte value slot.
The typed-array buffer stays a capability, and the maximum vector length
is derived from the value slot size. Range clearing writes NaN into double
storage and clears value slots through their write barriers. Allocation,
resizing and live heap tracing still need VM integration tests.

Owned experimental frames keep their arguments in a contiguous array of
encoded values. Purecap ArgList borrows the live range after `this`, and
ProtoCallFrame accepts that read-only view. Local variables still use
Register slots. A borrowed argument list is valid while the frame and its
argument count stay stable. The experimental frame also exposes the pinned
logical bytecode slot numbers to upstream VirtualRegister. The operand
decoder shares those numbers. Converting a virtual register to a physical
frame byte offset remains unavailable on this profile.

Checked frame value access resolves logical locals, arguments, `this`,
and the callee through their typed storage. The bytecode slice and the
LLInt operand helpers share that path for frame values. Constants are
read through the CodeBlock constant pool. Scalar iterator, scope,
instanceof and checkpoint paths use typed reads and writes. Purecap bulk array, string and spread input paths copy checked logical
locals into typed temporary storage. The copy preserves the order for
consumers that walk backward from the first operand. Object and spread varargs stage results in a
GC-rooted argument buffer before replacing typed callee arguments.
Forwarding copies directly between owned frames. The new argument count
is updated after the values are copied, and shrinking clears retired
slots. The experimental frame stack can reserve a callee with spare
argument capacity, then commit or discard it. Value-root walks include
the pending frame while ordinary stack walks still report only active
frames. The VM call entry and exception cleanup still need to adopt
this lifecycle. The purecap C++ frame ownership helpers now retrieve
their CodeBlock, callee object and realm through typed fields. Code-block
updates store the capability directly in the frame header. Scope access uses
the bounds-checked locals, and both setters reject writes during a frame walk.
Owned frames can count and read arguments and retrieve the constructor target
from typed argument storage. Reads used to populate missing formal parameters
return JavaScript `undefined`. Consumers that need a mutable raw argument
span or a flat VM frame still need migration.
The experimental frame uses WebKit's existing call-site index types and
hash traits. Its typed setter writes the frame's 32-bit metadata field
through the same mutation guard used for raw offsets.
A native callee stored in a
purecap frame carries a dedicated tag and a typed capability. The
ordinary operand reader rejects it, and root walks skip it. Native
callee boxing and dispatch outside these frames still need integration. The experimental C-loop can use it for `op_call` when an
embedding probe supplies a host callback. The caller supplies `this`
and arguments from validated locals. The callee is active for root
enumeration, and the interpreter pops it before processing the
callback result or reporting interruption. This path does not call
JavaScript function objects or run generated LLInt code. An embedding probe
can also resolve a callee to another pinned bytecode body. Nested
bodies share the instruction budget and keep every active constant
pool visible at safepoints. This probe allows at most 16 active
frames and unwinds the callee before propagating an error or returning
the result. The `op_throw` instruction propagates the original tagged
value through unwinding. Handler lookup uses the first matching
half-open bytecode range in inner-to-outer table order. The probe can
run `op_catch` when its embedding supplies an opaque exception cell.
The staged LLInt catch slow path shares the checked slot transfer and
uses the real heap Exception's value after clearing the VM trap.
Generated purecap catch entry and live Exception allocation remain
outside the native check.

Purecap C++ value profiling uses a lock per bucket to publish and load the
whole encoded value. Prediction consumes and clears a sample in one
operation so a concurrent writer cannot lose a new sample between those
two steps. The native probe checks complete values and exact capability
metadata under concurrent reads and writes. Generated interpreter
stores still need to use the same publication path.

The purecap heap scribble path uses a dedicated non-cell value tag for
complete aligned slots and byte poisoning for fragments. The interpreter
rejects scribbled operands and root tracing skips the tag.

Purecap rope strings keep the second and third fibers in aligned pointer
fields. Substrings keep their offset in an integer field. Generated
packed-fiber offsets are unavailable on purecap. The first fiber uses
CHERI address operations for its low-bit flags, preserving capability
metadata when the flags change. The tracing path decodes the first fiber
from the same snapshot it used to classify the string. Purecap concurrent readers acquire a capability snapshot. The mutator
owns the flat String in a typed field and publishes its implementation
after initialization, flattening or atom replacement. The native probe
checks the release/acquire handoff and exact capability metadata.
Flattening and GC retention still need verification in the full VM.

Stack-frame diagnostics on purecap use an explicit discriminator for
WasmIndexOrName so a name pointer is never interpreted as a size_t.
The interpreter-only profile still disables WebAssembly execution.

CodeOrigin keeps its bytecode index and inline frame capability in
separate fields on purecap. The optimized-build size ceilings for
StructureRareData, CallSlot, UnlinkedFunctionExecutable, and CodeBlock are
176, 64, 128, and 368 bytes respectively. Allocation sites derive size from
the type. The ProxyObject trap-cache layout check rounds the end of its
cache up to the object's alignment.
WTF rounds purecap byte counts down using `size_t` arithmetic. Resizable
typed-array views use this operation to count bytes in complete elements.
These are layout checks, and the full heap still needs runtime coverage.
Purecap ValueRecovery stores constants in a naturally aligned payload so
copies can preserve capability tags. The numeric OSR poison sentinel is
excluded from purecap diagnostics. Recovery loads saved constants and
displaced values from the typed frame accessor. Native stack alignment
still needs migration.
The purecap ProtoCallFrame keeps typed code-block and callee pointers
and an independent argument count. Argument capacity accounts for formal
parameters without applying the generated interpreter's flat frame padding.
The incoming argument buffer remains borrowed until call entry consumes it.

The JSValue write barrier stores a typed 32-byte value on purecap. Its
slot accessor points to that value directly. Mutation still invokes the
VM write barrier, and the interpreter profile requires stop-the-world
collection and disables concurrent JIT. This does not enable live GC.

The staged Register.h rejects purecap unless the separate register experiment
is enabled. Failure to call the deleted concurrent decoder remains a required
compile check. JIT and Wasm remain disabled.

## Value registers and typed frame storage

The register test translation unit receives all three experiment defines.
`port/PurecapRegister.h` is selected through the staged upstream Register.h and
implements a 32-byte, 16-byte-aligned value-only Register. It initializes Empty
in release builds, supports typed JSValue/cell/encoded-value assignment and
checked value extraction, and remains trivially copyable. Metadata pointer
assignment, low/high-word aliases and raw Int52/Int64 access are deleted. This
prevents the old half-word frame-header operations from silently targeting the
new value record. The legacy RegisterInlines.h remains guarded because its union
accesses and heap helpers have not been migrated.

`port/PurecapCallFrameStorage.h` defines a candidate 96-byte typed header:

| Field | Byte offset | Storage |
| --- | --- | --- |
| callerFrame | 0 | Pointer to the candidate header |
| returnPC | 16 | Code capability (callable test PC) |
| codeBlock | 32 | Opaque CodeBlock capability |
| callee | 48 | 32-byte value Register |
| argumentCountIncludingThis | 80 | uint32_t |
| callSiteIndex | 84 | uint32_t, initially UINT32_MAX |

Offsets, size and alignment have compile-time assertions. This header is not an
array of Registers, a native prologue layout, or the VM CallFrame ABI. Arguments
and locals are separate caller-owned spans of value Registers; the header and
arrays must stay alive and unmoved while a view exists. The bounded storage view
requires at least the `this` slot, checks argument count against capacity on each
access, distinguishes invalid metadata from a missing argument, and rejects
out-of-range writes without changing metadata. Missing arguments yield Undefined;
invalid header counts yield no value. Local access is independently capacity-checked.
Call-site metadata and argument count never alias pointer or JSValue bytes.
The purecap stack-alignment helpers use the value slot's 16-byte alignment.
Each 32-byte slot already meets it, so argument and local counts need no
rounding. Arity padding counts missing value slots independently of the
typed frame header. The native LLInt prologue remains gated.
VM JavaScript-frame lookup follows owned caller links past native frames.
The managed chain ends at its root. Native VM entry records use a separate
layout and are outside this traversal.
Generating the upstream LLInt offsets table from the purecap settings
object exposes dependencies on the legacy JSValue tags, caller/prologue
offsets, rope fibers, and prototype call-frame fields. Those entries still
require a purecap C-loop layout.




Native tests cover register ABI return/copy, vector growth and overlapping moves,
Empty initialization, typed callee/argument/local slots, count/capacity limits,
SIZE_MAX indices, external count corruption and unchanged spare slots. Header
copies retain exact caller, code-block, callee and return-PC capabilities; the
copied test PC is callable. Changing call-site/count fields leaves capability
metadata intact. These pointers are opaque test allocations and C++ callbacks,
not live JSC CodeBlocks or executable interpreter frames.

CallFrame.h remains guarded under the register-only profile; its legacy VM
methods and native prologue assumptions have not been ported. The additional
frame profile below selects a managed subset instead. Build checks still require
the RegisterInlines guard and rejection of the deleted lowWord alias.

## Owned frames and managed-chain walking

`port/PurecapFrameStack.h` now supplies the experimental CallFrame subset through
the staged upstream CallFrame.h when all four profiles are enabled. A
PurecapFrameStack owns a LIFO chain of frames; each frame owns separate argument
and local Register arrays. Frame addresses stay stable until pop. Local slots
initialize Empty, inputs copy as typed values, invalid sizes are rejected before
allocation, and recoverable allocation failure leaves the existing top unchanged.
Push links the typed header to its actual owned parent only after construction
succeeds. Pop and stack destruction release frames iteratively, avoiding recursive
parent-chain destruction. Borrowed frame pointers must not outlive their frame;
the stack itself cannot be copied or moved.

`port/PurecapStackVisitor.h`, selected through staged StackVisitor.h, walks that
owned chain. It compares each header's caller capability with the owned parent
before following ownership links and validates argument-count bounds. A forged
header link is never dereferenced. Walk results distinguish completion, requested
early stop, invalid metadata and reentrancy. Push/pop and public frame mutators
are rejected during callbacks; the walk flag is restored on every exit. Callbacks
must not bypass const access or destroy the stack. This is one-task ownership,
not a thread-safe publication protocol or a native stack unwinder.

`visitValueCells` enumerates tagged cells in the callee, active `this`/arguments,
and locals, preserving exact capabilities. It skips scalar/Empty values and
inactive argument capacity. Results include frame depth, slot category and index.
CodeBlock metadata, VM roots and other collector-specific objects are explicitly
not covered. A failed walk can have delivered earlier callbacks; clients must
check the final status. This enumeration is not collector registration, a write
barrier, a moving-GC update API or a live engine collection.

The builder compiles the opt-in purecap branch of `LLIntOffsetsExtractor.cpp`.
It extracts named compiler-derived layout entries from the target object and
writes `webkit-runtime/frame-layout.json` and `PurecapFrameLayout.h`. The
entries cover managed frame fields, register stride and alignment, and the
encoded value discriminant and payload. The loaded probe checks that the
generated offsets locate signed zero and a tagged cell capability with its
original bounds and permissions. The stock offlineasm prologue still requires
a typed interpreter entry.

The experimental C-loop also accepts a staged `ProtoCallFrame` and a typed
bytecode function. It checks the actual argument span's alignment, bounds,
and capability-load permission before copying it into an owned root frame.
The actual argument count remains distinct from the producer's padded count.
Missing arguments read as Undefined. Managed frames reserve capacity for
the larger of the supplied and formal argument counts, while tracing and
argument-count queries use the supplied count. The entry carries the
code owner, callee, and `this` through typed slots. The isolated host entry uses the
same validation and ownership path, calls a typed callback with the live
frame, and clears the published frame when the callback returns. VM host
functions still require GC and reentry integration.

The opt-in CodeBlock adapter borrows the instruction bytes, reads constants
through their write barriers, and supplies sorted out-of-line jumps and
ordered exception handlers to the typed entry. The embedding caller owns
the CodeBlock lifetime during dispatch.

The opt-in VM entry requires the API lock and an idle VM inside a VM entry
scope. It publishes committed managed frames in `VM::topCallFrame`, clears
that slot on exit, and defers collection while managed frames are live.
Trap requests interrupt at interpreter safepoints. Under the experiment
flag, programs, ordinary JavaScript calls, constructors, module programs,
and top-level eval route through this entry. The result bridge returns
values directly, publishes uncaught
throws through the VM throw scope after frame cleanup, and turns an
unsupported dispatch result into an error with the bytecode offset.
Purecap callee records preserve typed JavaScript and native capabilities.
Cached-call lookup uses the typed prototype accessor. Optimizing-inline
frame offsets compile only on conventional targets. The interpreter
uses pending owned frames for varargs sizing and typed storage for spread
buffer destinations. Stack traces and catch-clause diagnostics walk
committed managed frames, and dispatch records the current bytecode offset
for those visits. Exception-handler lookup searches managed callers
using each recorded bytecode offset and skips handlers for VM termination.
The lookup also supplies the debugger's catch hint. Native unwinding,
debugger unwind notifications, and LLInt call setup still require migration.
LLInt slow paths record checked bytecode offsets in the managed frame.
Repatching installs a prepared CodeBlock through the typed frame setter.
The slow-path trace prints a value's typed kind and inspects return
capabilities directly.
The zombie-frame transition retains the code owner and zombie callee,
clears retired argument and local slots, and leaves an Undefined structural
`this` slot so managed walking remains valid. LLInt loose equality uses the
upstream coercion routine with typed values.

The staged `Interpreter.cpp` compiles to a CHERI RISC-V object with the
interpreter experiment flags. Arithmetic, comparisons, string concatenation,
primitive conversion and computed property access can invoke JavaScript
methods such as `valueOf` and `toString` synchronously. When accessor lookup
converts an object key, ordinary access reuses the converted key so that
user code runs once. A conversion exception reaches the bytecode handler
before any result is written. The active caller grants entry only on its own published
stack. The callee shares the caller's remaining instruction budget, the
16-frame limit and the chain of constant roots. Returning or throwing
pops the callee and republishes the caller. Other nested VM entries stay
gated. Collection remains deferred during execution.

The bytecode generator and checkpoint operands use the logical `this` slot
as the argument base. The generator's constant-pool key keeps the typed
encoded value and its source representation. A cell key hashes by address.
The stored value retains the original capability metadata.

Map and Set normalize signed zero, integral doubles, and NaN before
hashing typed scalar keys. Object keys hash by address. Strings and heap
BigInts keep their content hashes. Ordered-table indices and counters use
typed Int32 slots with the original unsigned bits, and table offsets use
the encoded-value stride.

Native tests cover owned creation and invalid-size rejection, stable parents,
LIFO restoration, initialized locals, deep iterative teardown, managed order,
visitor stop/reentrancy, mutation blocking, corrupted-link/count rejection and
value-cell enumeration with exact read-only/bounded capabilities. Reducing an
argument count removes inactive cells from enumeration. The existing loaded-app,
register/value/C++ and kernel regressions remain required.

With the frame profile, `JSC_PURECAP_CLOOP_OPERAND_EXPERIMENT` exposes typed
operand access through staged LLIntCLoop.h. It decodes upstream narrow,
wide16 and wide32 register operands into locals, arguments or constant-pool
indices, independent of the managed frame's byte layout. Frame header
operands and constant writes are rejected. Loaded tests verify exact
capabilities through frame slots and the constant pool.

With the operand profile, `JSC_PURECAP_CLOOP_DISPATCH_EXPERIMENT` exposes
an isolated entry that creates an owned frame and executes the upstream
`op_enter`, `op_mov`, `op_add`, `op_sub`, `op_mul`, `op_div`, `op_mod`, `op_pow`, `op_inc`,
`op_dec`, `op_negate`, `op_to_number`, `op_to_numeric`, `op_not`, `op_stricteq`, `op_nstricteq`, `op_nop`,
`op_jmp`, `op_jtrue`, `op_jfalse`, numeric relational comparisons and branches,
`op_loop_hint`, `op_check_traps`, and `op_ret` formats. The entry
initializes declared variables to Undefined and keeps unused temporaries empty.
Increment and decrement update a writable frame slot in place.
The argument count and indexed argument bytecodes read from the active
typed frame. The count excludes `this`, index zero selects `this`, and a
missing argument produces Undefined. Indexed reads preserve cell capabilities.
Arithmetic and the numeric conversion bytecodes accept Number, Boolean,
Null, and Undefined. Boolean values become 0 or 1, Null becomes 0, and
Undefined becomes NaN. With a linked VM, `op_to_number` delegates cell
conversion to JavaScriptCore and requires a Number result.
`op_to_numeric` also accepts a BigInt when the VM confirms the cell type.
The interpreter preserves the returned capability without reading heap
metadata itself. The frame probe uses opaque cells and a mock type check.
For cell operands, increment, decrement, negation and bitwise NOT use
JavaScriptCore coercion and accept Numbers or VM-verified BigInts.
Increment and decrement replace the original slot only after success.
Unsigned conversion uses JavaScriptCore's ToUInt32 and requires a Number.
Cell addition uses JavaScriptCore's addition rules, including string concatenation.
When either operand is a cell, subtraction, multiplication, division,
remainder, exponentiation, binary bitwise operations and shifts use
JavaScriptCore's helpers in source operand order. They require a Number
or VM-verified BigInt result. Unsigned right shift accepts only Number
results. Primitive pairs still use the local numeric path.
These operations check the destination before invoking user code and route
conversion exceptions through the active bytecode handler.
Arithmetic preserves signed zero, infinities, and
NaN. Remainder uses newlib's floating-point remainder and preserves the
sign of the dividend, including negative zero. Exponentiation uses newlib's
power function and returns NaN for NaN exponents and for bases of ±1 raised
to an infinite exponent. Results outside the Int32
representation are stored as Double. Bitwise
NOT, AND, OR, XOR, and the three shifts use JavaScript's 32-bit integer
conversion. Shift counts use their low five bits. Unsigned right shift
can return a Double for results above the signed Int32 maximum. The standalone
unsigned conversion uses the same 32-bit wrapping and representation.
Logical negation, strict equality, and loose equality operate on Number, Boolean,
Null, and Undefined. Loose equality and its branch forms equate Null with
Undefined and coerce a Boolean when comparing it with a Number.
Strict equality branches use the same primitive comparison as the result
bytecodes. They preserve type distinctions, equate signed zeros, and
treat NaN as unequal. The nullish predicate and its two branch forms test
only for Null and Undefined. They also accept cells because the test
examines the value tag and leaves the heap untouched.
Boolean and Number predicates use the stored value tag, so NaN and
infinity are Numbers and cells match neither predicate. The Empty-slot
predicate distinguishes uninitialized slots from Undefined without
making Empty available to ordinary value operations.
The primitive `typeof` predicates distinguish Undefined and Null.
Object, callable, and constructor predicates return false for primitives.
Linked frames use JavaScriptCore's object, callable and constructor
predicates for cell operands. Calls check the target after argument
evaluation and before reserving a callee frame. A non-callable target
raises a JavaScript TypeError at the call instruction. The caller's
handler also receives exceptions raised during function preparation.
A preparation failure without a pending exception remains CallFailed.
The `op_call_ignore_result` instruction has no destination register.
It discards successful return values and preserves side effects and
exception handling.
Linked `op_new_func` and `op_new_func_exp` create ordinary JavaScript
functions using the declaration and expression tables respectively.
The interpreter validates the destination and lexical scope before
allocation. Each evaluation creates a function bound to the current
scope, so closures from separate calls retain independent state.
The bytecode generator determines when hoisted declarations are created.

Linked `instanceof` uses JavaScriptCore's `JSObject::hasInstance` for
prototype-chain checks and custom `Symbol.hasInstance` methods. The
interpreter validates the destination, both operands and the checkpoint
temporary before user code can run. The synchronous helper handles both
lookups internally, so the temporary stays untouched. A non-object right
operand raises TypeError. Exceptions from custom methods reach the active
bytecode handler.
Relational operations accept Numbers, Boolean, Null, and Undefined. Boolean
values become 0 or 1, Null becomes 0, and Undefined is unordered. The
value-producing forms write a Boolean to the destination slot. The branch
forms preserve the distinction between a negated comparison and its opposite
when either operand is NaN. The internal unsigned comparison and branch
bytecodes require Int32 operands and compare their payloads as unsigned
32-bit integers. Loop hints consume instruction budget without
running VM tiering logic.
Linked `switch` instructions use the CodeBlock's integer, character and
string jump tables. Dense and sparse numeric tables match only integral
Numbers in the Int32 range. Character tables require a single UTF-16
code unit. String tables compare string contents, including ropes.
Other input types take the default branch without coercion. Each table
supplies a complete relative offset, so zero means a self-loop. The
interpreter validates the target and polls back edges just as it does
for ordinary branches.

Taken branches use signed offsets relative to the start of the instruction,
including its width prefix, and check that targets fall on instruction
boundaries. A zero field resolves through an optional sorted table of
instruction offsets and signed displacements, matching the upstream
CodeBlock convention. A taken branch with a missing table entry fails.
Back edges and self-loops run under an instruction budget that defaults to
100,000 instructions. The loaded probe checks jumps beyond the narrow signed
range in both directions.
An optional synchronous safepoint callback runs before the first instruction,
at explicit trap checks, and before resuming at a taken back edge or self-loop. It can walk the
managed frame values and constant pool through a read-only root view, with
the original capability metadata intact. A callback can interrupt execution.
The view is valid only during the callback. The loaded probe uses opaque test
cells. VM roots, live heap collection, and updating roots for relocation remain
outside this interface.
VM profiling and heap-dependent conversions remain outside this slice. The
runtime build uses Ruby and WebKit's
pinned bytecode generator for the opcode IDs and operand counts. The
loaded probe runs a mixed-width instruction stream and checks the exact
capability returned through the frame. The full C-loop entry, VM-managed
frames, and JavaScript source execution remain gated.

Known limits also remain in the application runtime: no complete pthread layer,
full libc++abi, capability-integer stdio format ABI, or full libc object-copy
audit. The remaining StdLibExtras provenance warning and unported pointer
packing are visible in compile logs; successful tests cover only this slice.

### Upstream JSCOnly cross-configuration evidence

`make configure-webkit-spiceos` now attempts the pinned upstream JSCOnly CMake
configuration with a generated SpiceOS toolchain. It first builds C and C++ link
probes and independently checks generic Threads, the SpiceOS pthread adapter,
and ICU. Reports and complete
logs are under `build/runtime/newlib-purecap/webkit-cmake/`. Failed configuration
returns nonzero; WTF is built only if configuration completes. These link probes
are not loader-ready applications and are not executed in SPICEOS.

The source staging directory symlinks unchanged upstream files and copies its
CMake modules. The staged OS detection recognizes SpiceOS explicitly without
implying Unix services; the ignored WebKit checkout is unchanged. A compiler VFS
maps existing purecap header patches into this configuration. Target include,
library and package searches stay inside the sysroot; host programs remain
available. Compiler/dependency probes link executables rather than assuming
success from static-library compilation.

CMake 3.24 or later (`--fresh`), Ninja, Python, Perl and Ruby are host prerequisites.
On this Ubuntu amd64 host Ruby can be staged without installing system packages:

```
mkdir -p build/host-tools/ruby-packages
(cd build/host-tools/ruby-packages && apt-get download ruby3.3 libruby3.3 rubygems-integration)
python3 tools/prepare_webkit_ruby.py
make configure-webkit-spiceos
```

The extraction helper is specific to Ubuntu amd64 Ruby 3.3 packages. It records
package versions and SHA256 hashes and checks the real interpreter with JSON.
The configure helper automatically uses this local launcher, or accepts
`--ruby /path/to/interpreter`.

The staged SpiceOS configuration uses a C++ link check for Exec-backed
thread lifecycle, keys, once, mutexes and condition variables. The
`Threads::Threads` target includes the opt-in SpiceOS pthread header for
its consumers. An independent CMake target verifies that usage requirement.
The generic Threads check still requires APIs such as `pthread_atfork`.

JSCOnly now finds all three target ICU components. `make newlib-icu`
verifies the ICU 78.3 release tarball, builds the static common and
i18n archives, and stages them with the public headers and purecap
`libicudata.a`. Use `make newlib-icu-data` for the headers and data
archive alone. The archive path defaults to
`build/runtime/icu-source/icu4c-78.3-sources.tgz` and accepts an override
through `ICU_SOURCE_ARCHIVE`. A target link probe verifies the data symbol,
and the CMake probe links Unicode conversion, collation, and data loading.
The static build uses the linked data image and the `en_US_POSIX`
default locale. ICU's mutex source
cross-compiles with the Exec-backed libc++ synchronization profile.
`make probe-newlib-icu` verifies that ICU's `Locale` and unified cache
compile with the target RTTI profile and the capability-sized
`Locale` storage patch. The same patched header is installed in the
sysroot for consumers.

JSCOnly configures successfully and builds the static WTF archive. The SpiceOS
configuration builds bmalloc's system-allocation interface over the
existing Exec-backed libc allocator. Its large allocations are eagerly
backed and page-aligned. The decommit hook clears the range in place.

WTF uses the SpiceOS atomic reference implementation when the target
libc++ lacks `std::atomic_ref`. It uses native scalar atomics and
compares the full capability representation for pointer CAS.
The loaded test checks scalar contention and distinguishes
same-address capabilities with different permissions.

WTF mutexes, condition variables, and thread-specific keys use the
Exec pthread adapter on SPICEOS. Pointer hashing uses the address bits,
matching pointer equality on this target. The register header uses
WTF's stack-pointer-only fallback. Capturing a suspended task's
registers still requires a SpiceOS implementation.

SpiceOS `ThreadSafeWeakPtr` keeps a typed control-block capability apart
from its strong count and destruction flag. Exec-backed mutexes protect
publication and weak-pointer storage. The loaded runtime test exercises
concurrent publication of the state, including transfer of the live
strong count and preservation of the winning capability.

On purecap, `BitVector` and `FixedBitVector` use 64-bit bit words.
`BitVector` keeps its out-of-line storage in a separate typed capability.
Pointer hashing uses the address, so pointers that compare equal hash
the same even when their capabilities have different permissions.

WTF uses the existing newlib `timingsafe_bcmp` and `memmem` symbols
in strict C++ builds. SpiceOS `ThreadSpecific` uses the Exec pthread
key implementation. The loaded probe checks per-task isolation and
access to the value from its destructor.

On SpiceOS, `FileHandle::map(Private, Read)` returns an owned file
snapshot and preserves the handle's offset. The snapshot stays valid
after the handle closes. Shared and writable mappings return failure.
The target libc++ profile disables `std::filesystem`, so the SpiceOS
build skips WTF's implementation based on that library.

SpiceOS uses WTF's `PrintStream` for signed and unsigned 128-bit decimal
output. Memory dumps and hexadecimal formatting use the 64-bit address
value of capability-sized integers.

Purecap `MetaAllocator` tracks page indices as scalar values, derives
callback pointers from an existing capability, and coalesces only
ranges with matching capability authority. Its red-black tree stores
the parent capability and node color separately.

WTF obtains strong random bytes through newlib’s `getentropy`, backed by
the Exec VirtIO entropy device. WTF splits larger requests into 256-byte
chunks and fails closed if the device cannot fill a request.

WTF uses Exec’s 4 KiB allocation page size. The kernel and newlib page
allocator share the same definition, and WTF checks it against its
compile-time page-size ceiling.

WTF derives current-thread stack bounds from the live CHERI stack
capability. The lower endpoint and one-past-top origin retain the stack
capability’s authority on loaded application tasks and Exec pthreads.

WTF’s atomic optimizer barrier keeps pointers and capability-sized
integers in capability registers, preserving their tags, bounds, and
permissions.

Purecap stack traces own a typed array of frame capabilities. SpiceOS
currently returns an empty trace because it has no backtrace provider.

The purecap `StringImpl` size check includes the padding required by
capability alignment. On SpiceOS, WTF gets its default language and text
break locale from ICU. The preferred-language fallback for ICU's
`en_US_POSIX` default is `en-US`.

WTF page reservations use zeroed, aligned Exec-backed allocations on SPICEOS.
Exec backs the entire reservation immediately, and decommit clears the
requested range in place. The allocator rejects guard pages, executable and
read-only reservations, address hints, and protection changes to nonempty
ranges. The loaded acceptance test checks alignment, zeroing, partial
decommit, and rejection of unsupported requests.

WTF reads the current task's CPU clock through newlib's
`CLOCK_THREAD_CPUTIME_ID` on Exec v10. The clock measures time spent
dispatched on the task's hart. Sleeping or ready-but-unscheduled time is
excluded. The optional process-wide CPU usage query reports unavailable.

WTF opens, sizes, and deletes regular files through the SpiceOS newlib DOS
adapter. DOS applies its native access rules, and WTF rejects requested
file locks and paths with embedded NULs. Temporary file creation requires
private creation permissions that the adapter cannot guarantee. Volume
block-size and device-ID queries report unavailable. Unix descriptor
helpers compile only on Unix targets.

WTF can attach a running Exec task using newlib's pthread key storage.
Attachment reads stack bounds from the task itself and registers the thread
with WTF. The existing two-pass TLS destructor keeps the thread available
while client data is destroyed, then removes it from the registry.
WTF configuration skips Unix signal-handler setup on SPICEOS.

WTF creates, joins, and detaches workers through the Exec pthread adapter.
The default worker stack is 512 KiB. Requested sizes round up to the Exec
page size and respect the adapter's limits. Caller-provided stacks and
nondefault native scheduling policies are rejected, and QoS remains a
WTF hint. Purecap WordLock publishes each wait-queue head with that
waiter's capability, preserving its tag and bounds.

The SpiceOS machine-stack snapshot path validates the registered bounds,
rounds the saved stack pointer down to a complete capability slot, and
copies aligned slots through the capability-preserving newlib memmove.
The loaded test covers tagged data and code capabilities, bounds and
permission rejection, and overlapping copies.

WTF's SpiceOS `PlatformRegisters` uses Exec's root snapshot layout. It
contains the saved stack pointer and 27 capability-sized general-purpose
slots. Exec copies those slots from a stable trap context and excludes
control registers and floating-point state. A QEMU trap test checks exact
stack, data, and local capability metadata and an untagged scalar slot.

Exec now supports cooperative parking for kernel callers. The target
enters the park explicitly, and the trap publishes its register snapshot
after switching away from the target's stack. The scheduler skips the
parked task until its controller resumes it, even if an ordinary wakeup
targets that task.

The staged JSC conservative root scanner walks native snapshots as aligned
capability slots. It emits tagged candidates with their original bounds
and permissions, including restricted capabilities, and skips scalars
and nulls. The staged collector uses numeric addresses to search for
precise allocations and to look up blocks in the heap registry. It uses
the registered block's capability for block metadata and cell alignment.
The loaded lookup probe uses test blocks. Live heap collection remains
behind the purecap engine gates.

The WTF suspension bridge, remaining filesystem operations, and
JavaScriptCore's C-loop and GC integration remain open.


The next threading foundation adds allocation-free Exec version 4 address waits
and routes contended newlib retargetable locks through them. Short ownership
gates still spin; mutex contention sleeps. `make test-newlib-sleeping-locks`
checks the real two-hart scheduler and libc lock ownership. This wait/wake layer alone does not provide pthread_create/join. The adapter
below adds the joinable lifecycle; full Threads/ICU availability remains blocked.

The WebKit runtime acceptance target also requires the native sleeping-lock and
wait-word markers. Set `WEBKIT_RUNTIME_TEST_OUTPUT` to a new directory to retain
its QEMU logs and the manifest of tested kernel/application hashes.

During the expanded regression run the VirtIO block driver exhausted its fixed
poll budget on reads and flushes. Its request wait now uses a 30-second deadline
on the existing QEMU virt 10 MHz timebase. The timeout/reset path remains; the
bound no longer depends on guest CPU instruction throughput.


The joinable thread increment adds an explicit newlib pthread compatibility
header, backed by AddTask, task storage, address waits and Exec version 5 join
bookkeeping. Exec publishes retirement only after trap handling switches away
from the finished task's stack; the wrapper then reclaims its resources.
Creation keeps the native Exec scheduling and inheritance model. The loaded
WebKit runtime acceptance application now exercises these wrappers, including
competing joins and capability-valued returns. No complete pthread feature
profile, detached lifecycle, cancellation or ICU is supplied, and no complete WTF/JavaScriptCore build is implied.


The synchronization increment adds private pthread mutexes and untimed condition
variables over the existing Exec task identity and wait/wake services, with no
scheduler change. Numeric newlib handles reference typed metadata. Condition
registration precedes mutex release; per-waiter notification words preserve
signals delivered before native sleeping. Active calls pin objects until waiters
reacquire their mutexes, and busy destruction is rejected. The native loaded
acceptance app tests contention, ownership, signal/broadcast, dynamic binding,
static initialization and capability results. Exec v6 also supplies the
deadline wait used by `pthread_cond_timedwait` with realtime and monotonic
condition clocks and by `pthread_mutex_timedlock` with realtime deadlines.
The loaded test covers lock and condition timeouts, mutex reacquisition,
and signal/broadcast while timed waits are active.


Thread-specific key values now use the existing Exec-backed newlib task context.
Cleanup runs bounded destructor passes before libc reclamation and preserves
capability values and worker identities. Once initialization uses Exec address
waits, publishes completion after initializer return, and resets pending nested
controls when an initializer calls pthread_exit. The loaded acceptance app covers
isolation, destructor reinstallation/deletion, concurrent once publication and
initializer-exit retry. This adds no scheduler or compiler TLS model, and does
not establish complete pthread availability or a complete WTF/JavaScriptCore
build. Exec v7 adds `pthread_timedjoin_np`, which waits for final task
retirement with a realtime deadline and leaves the worker joinable after
timeout. Exec v8 supports detached creation and `pthread_detach` and
reclaims the worker after task-local cleanup and final retirement.
Worker cancellation is deferred to `pthread_testcancel`, condition waits,
joins, and `nanosleep`/`clock_nanosleep`. Exec v9 wakes these blocked calls through a
second wait word. Other blocking cancellation points, asynchronous
cancellation and ICU remain outstanding.
