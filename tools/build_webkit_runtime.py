#!/usr/bin/env python3
"""Stage reproducible, isolated WTF header patches and compile native memory cases."""
import argparse
import glob
import hashlib
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import struct
from probe_newlib_runtime import ROOT, run
import stage_webkit_emitter as EMITTER

REVISION = '78c26c626da9a882c878c9e055c1a148d093eb3c'
PATCHES = ('purecap-platform.patch','spiceos-platform.patch','purecap-execution-policy.patch',
           'purecap-small-memory.patch','purecap-wtf-ascii-machine-word.patch','purecap-compact-pointer-tuple.patch','purecap-wtf-compact-variant.patch','purecap-atomic-ref.patch','spiceos-wtf-platform-basics.patch','purecap-thread-safe-weak-ptr.patch','purecap-bit-vector-and-hash.patch','purecap-capability-hash.patch','purecap-capability-print.patch','purecap-jsc-api-value-conversion.patch','purecap-jsc-api-frame-and-signal.patch','purecap-jsc-api-managed-backtrace.patch','purecap-jsc-debugger-frame.patch','purecap-jsc-debugger-call-frame.patch','purecap-jsc-layout-assumptions.patch','purecap-jsc-precise-cacheline.patch','spiceos-timing-safe-compare.patch','spiceos-wtf-libc-and-tls.patch','spiceos-wtf-assertion-task-context.patch','spiceos-wtf-file-snapshots.patch','spiceos-wtf-int128-print.patch','purecap-wtf-meta-allocator.patch','spiceos-wtf-entropy.patch','spiceos-wtf-page-size.patch','spiceos-wtf-stack-bounds.patch','purecap-wtf-stack-trace.patch','purecap-wtf-zmij.patch','purecap-wtf-string-impl.patch','spiceos-wtf-icu-locale.patch','spiceos-wtf-os-allocator.patch','spiceos-wtf-cpu-time.patch','spiceos-wtf-filesystem.patch','spiceos-wtf-thread-attachment.patch','spiceos-wtf-thread-creation.patch','purecap-wtf-word-lock.patch','purecap-jsc-value-guard.patch','purecap-jsvalue-consumer-guard.patch','purecap-jsc-strong-block.patch','purecap-jsc-butterfly-layout.patch','purecap-jsc-argument-lists.patch','purecap-jsc-markedvector-guard.patch','purecap-jsc-virtual-register.patch','purecap-jsc-frame-value-access.patch','purecap-jsc-common-slow-paths.patch','purecap-jsc-cyclic-modules.patch','purecap-jsc-property-slot-assertions.patch','purecap-jsc-array-search.patch','purecap-jsc-array-index-of.patch','purecap-jsc-frame-invariants.patch','purecap-jsc-atomics-jit-guard.patch','purecap-wtf-checked-multiply.patch','purecap-jsc-runtime-value-consumers.patch','purecap-jsc-cell-butterfly-alignment.patch','purecap-jsc-object-butterfly-offset.patch','purecap-jsc-gc-memory-operations.patch','purecap-jsc-vm-initialization.patch','purecap-jsc-frame-owner.patch','purecap-jsc-vm-frame-traversal.patch','purecap-jsc-varargs-destination.patch','purecap-jsc-value-profile.patch','purecap-jsc-lazy-profile-in-place.patch','purecap-jsc-metadata-alignment.patch','purecap-jsc-scribble.patch','purecap-jsc-rope-fibers.patch','purecap-jsc-stack-diagnostics.patch','purecap-jsc-layout-budgets.patch','purecap-jsc-property-condition.patch','purecap-jsc-stack-alignment.patch','purecap-jsc-write-barriers.patch','purecap-jsc-encoded-call-interfaces.patch','purecap-jsc-proto-entry.patch','purecap-register-guard.patch','purecap-register-inlines-guard.patch','purecap-callframe-guard.patch','purecap-jsc-bytecode-call-operands.patch','purecap-jsc-ordered-hash.patch','purecap-jsc-slowpath-frame-metadata.patch','purecap-jsc-slowpath-zombie-equality.patch','purecap-jsc-value-diagnostics.patch','purecap-stack-visitor.patch','purecap-cloop-guard.patch','purecap-jsc-codeblock-entry.patch','purecap-cloop-conventional-guard.patch','purecap-jsc-interpreter-entry.patch','purecap-cloop-typed-entry.patch','purecap-jsc-property-access.patch','purecap-jsc-nested-calls.patch','purecap-jsc-computed-read.patch','purecap-jsc-computed-write.patch','purecap-jsc-array-literal.patch','purecap-jsc-array-buffer.patch','purecap-jsc-array-spread.patch','purecap-jsc-call-spread.patch','purecap-jsc-object-literal.patch','purecap-jsc-computed-literal.patch','purecap-jsc-accessors.patch','purecap-jsc-computed-accessors.patch','purecap-jsc-inherited-accessors.patch','purecap-jsc-property-membership.patch','purecap-jsc-property-exceptions.patch','purecap-jsc-typeof.patch','purecap-jsc-regexp.patch','purecap-jsc-strict-equality.patch','purecap-jsc-truthiness.patch','purecap-jsc-relational.patch','purecap-jsc-number-conversion.patch','purecap-jsc-instanceof.patch','purecap-jsc-switch.patch','purecap-jsc-function-declarations.patch','purecap-jsc-callability.patch','purecap-jsc-native-callee-consumers.patch','purecap-jsc-varargs-reservation.patch','purecap-jsc-managed-stack-diagnostics.patch','purecap-jsc-inspector-stack.patch','purecap-jsc-callframe-implementation.patch','purecap-jsc-shadow-stack.patch','purecap-jsc-source-taint-stack.patch','purecap-jsc-runtime-stack-consumers.patch','purecap-jsc-microtask-storage.patch','purecap-jsc-debugger-script-storage.patch','purecap-jsc-managed-exception-search.patch','purecap-jsc-more-interpreter-entries.patch','purecap-jsc-cached-and-microtask-entry.patch','purecap-jsc-native-entry.patch','purecap-jsc-native-executable.patch','purecap-jsc-special-property-cache.patch','purecap-jsc-legacy-companion-guards.patch','purecap-jsc-diagnostic-tools.patch','purecap-jsc-weak-cell-atomic.patch','spiceos-jsc-stack-snapshot.patch','spiceos-wtf-register-snapshot.patch','spiceos-jsc-root-candidates.patch','spiceos-jsc-heap-root-lookup.patch','spiceos-jsc-smoke-link.patch','spiceos-jsc-conductor-stack-span.patch',
           'spiceos-jsc-purecap-call-frame-macro.patch', 'spiceos-wtf-document-paths.patch',
           'spiceos-wtf-document-directory.patch', 'spiceos-wtf-utf8-ownership.patch',
           'spiceos-jsc-scope-in-place.patch', 'spiceos-jsc-program-profile.patch')
SOURCES = ('Source/JavaScriptCore/runtime/CodeCache.cpp', 'Source/JavaScriptCore/parser/Parser.h', 'Source/WTF/wtf/simdutf/simdutf_impl.h',
           'Source/WTF/wtf/PlatformCPU.h','Source/WTF/wtf/Assertions.cpp','Source/WTF/wtf/PlatformOS.h',
           'Source/WTF/wtf/PlatformEnable.h','Source/WTF/wtf/UnalignedAccess.h','Source/WTF/wtf/Atomics.h','Source/WTF/wtf/CompactPointerTuple.h','Source/WTF/wtf/CompactVariant.h',
           'Source/WTF/wtf/ThreadingPrimitives.h','Source/WTF/wtf/Threading.h','Source/WTF/wtf/PlatformRegisters.h','Source/WTF/wtf/Hasher.h',
           'Source/WTF/wtf/ThreadSafeWeakPtr.h',
           'Source/WTF/wtf/BitVector.h','Source/WTF/wtf/BitVector.cpp','Source/WTF/wtf/FixedBitVector.h','Source/WTF/wtf/HashFunctions.h','Source/WTF/wtf/MathExtras.h',
           'Source/WTF/wtf/CryptographicUtilities.h','Source/WTF/wtf/StdLibExtras.h','Source/WTF/wtf/CheckedArithmetic.h','Source/WTF/wtf/ThreadSpecific.h',
           'Source/WTF/wtf/FileSystem.cpp','Source/WTF/wtf/text/ASCIIFastPath.h','Source/WTF/wtf/MappedFileData.h','Source/WTF/wtf/PlatformHave.h',
           'Source/WTF/wtf/posix/MappedFileDataPOSIX.cpp','Source/WTF/wtf/posix/FileHandlePOSIX.cpp','Source/WTF/wtf/posix/OSAllocatorPOSIX.cpp','Source/WTF/wtf/posix/CPUTimePOSIX.cpp','Source/WTF/wtf/posix/ThreadingPOSIX.cpp','Source/WTF/wtf/WTFConfig.cpp','Source/WTF/wtf/WordLock.cpp','Source/WTF/wtf/posix/FileSystemPOSIX.cpp','Source/WTF/wtf/unix/UniStdExtrasUnix.cpp',
           'Source/WTF/wtf/Int128.h','Source/WTF/wtf/Int128.cpp','Source/WTF/wtf/PrintStream.cpp','Source/WTF/wtf/HexNumber.h',
           'Source/WTF/wtf/zmij/zmij.cc.h','Source/WTF/wtf/text/StringImpl.cpp','Source/WTF/wtf/StackBounds.cpp','Source/WTF/wtf/StackTrace.h','Source/WTF/wtf/StackTrace.cpp','Source/WTF/wtf/SafeStrerror.cpp','Source/WTF/wtf/PageBlock.cpp','Source/WTF/wtf/RandomDevice.h','Source/WTF/wtf/RandomDevice.cpp',
           'Source/WTF/wtf/unix/LanguageUnix.cpp','Source/WTF/wtf/text/unix/TextBreakIteratorInternalICUUnix.cpp',
           'Source/WTF/wtf/MetaAllocator.h','Source/WTF/wtf/MetaAllocator.cpp','Source/WTF/wtf/PtrTag.h','Source/WTF/wtf/RedBlackTree.h',
           'Source/JavaScriptCore/heap/HandleTypes.h','Source/JavaScriptCore/heap/WeakImpl.h','Source/JavaScriptCore/jit/JITCode.h','Source/JavaScriptCore/wasm/WasmIndexOrName.h','Source/JavaScriptCore/wasm/WasmIndexOrName.cpp','Source/JavaScriptCore/heap/StrongBlock.h','Source/JavaScriptCore/heap/MachineStackMarker.cpp','Source/JavaScriptCore/heap/ConservativeRoots.cpp','Source/JavaScriptCore/runtime/JSCell.h','Source/JavaScriptCore/runtime/JSObject.h','Source/JavaScriptCore/runtime/NativeExecutable.cpp','Source/JavaScriptCore/runtime/StructureRareDataInlines.h','Source/JavaScriptCore/runtime/StructureRareData.cpp','Source/JavaScriptCore/heap/PreciseAllocation.h','Source/JavaScriptCore/heap/PreciseAllocation.cpp','Source/JavaScriptCore/heap/MarkedBlock.h','Source/JavaScriptCore/runtime/MarkedVector.cpp',
           'Source/JavaScriptCore/bytecompiler/BytecodeGenerator.h','Source/JavaScriptCore/bytecompiler/BytecodeGenerator.cpp','Source/JavaScriptCore/bytecompiler/NodesCodegen.cpp','Source/JavaScriptCore/bytecode/BytecodeOperandsForCheckpoint.h','Source/JavaScriptCore/bytecode/BytecodeConventions.h','Source/JavaScriptCore/bytecode/VirtualRegister.h','Source/JavaScriptCore/bytecode/CallLinkInfoBase.h','Source/JavaScriptCore/bytecode/CodeOrigin.h','Source/JavaScriptCore/bytecode/CodeBlock.h','Source/JavaScriptCore/bytecode/RepatchInlines.h','Source/JavaScriptCore/bytecode/UnlinkedCodeBlock.h','Source/JavaScriptCore/bytecode/CodeOrigin.cpp','Source/JavaScriptCore/bytecode/PropertyCondition.h','Source/JavaScriptCore/bytecode/ValueRecovery.h','Source/JavaScriptCore/bytecode/ValueRecovery.cpp','Source/JavaScriptCore/bytecode/BytecodeIndex.h','Source/JavaScriptCore/bytecode/UnlinkedFunctionExecutable.h','Source/JavaScriptCore/bytecode/ValueProfile.h','Source/JavaScriptCore/bytecode/LazyValueProfile.cpp','Source/JavaScriptCore/bytecode/UnlinkedMetadataTable.h','Source/JavaScriptCore/bytecode/UnlinkedMetadataTable.cpp','Source/JavaScriptCore/tools/HeapVerifier.cpp','Source/JavaScriptCore/tools/JSDollarVM.cpp','Source/JavaScriptCore/runtime/JSGlobalObject.h','Source/JavaScriptCore/tools/Integrity.cpp','Source/JavaScriptCore/tools/VMInspector.cpp','Source/JavaScriptCore/runtime/EncodedValueDescriptor.h','Source/JavaScriptCore/runtime/JSCJSValue.h','Source/JavaScriptCore/runtime/HashMapHelper.h','Source/JavaScriptCore/runtime/JSOrderedHashTableHelper.h','Source/JavaScriptCore/runtime/VMInlines.h','Source/JavaScriptCore/runtime/StackAlignment.h','Source/JavaScriptCore/runtime/CommonSlowPaths.h','Source/JavaScriptCore/runtime/CommonSlowPaths.cpp','Source/JavaScriptCore/runtime/CyclicModuleRecord.cpp','Source/JavaScriptCore/runtime/JSObjectInlines.h','Source/JavaScriptCore/runtime/JSArray.cpp','Source/JavaScriptCore/runtime/ArrayPrototype.cpp','Source/JavaScriptCore/runtime/AssertInvariants.cpp','Source/JavaScriptCore/runtime/AtomicsObject.cpp','Source/JavaScriptCore/runtime/AtomicsObject.h','Source/JavaScriptCore/runtime/ScopedArguments.cpp','Source/JavaScriptCore/runtime/JSIteratorPrototype.cpp','Source/JavaScriptCore/runtime/SetPrototype.cpp','Source/JavaScriptCore/runtime/JSCellButterfly.h','Source/JavaScriptCore/runtime/JSCellButterfly.cpp','Source/JavaScriptCore/runtime/JSArrayInlines.h','Source/JavaScriptCore/heap/GCMemoryOperations.h','Source/JavaScriptCore/runtime/VM.cpp','Source/JavaScriptCore/runtime/JSCJSValue.cpp','Source/JavaScriptCore/runtime/JSCJSValueBigInt.h','Source/JavaScriptCore/runtime/JSCJSValueInlines.h','Source/JavaScriptCore/runtime/JSExportMacros.h','Source/JavaScriptCore/runtime/NativeFunction.h','Source/JavaScriptCore/runtime/Scribble.h','Source/JavaScriptCore/runtime/JSString.h','Source/JavaScriptCore/runtime/StructureRareData.h','Source/JavaScriptCore/runtime/ProxyObject.h','Source/JavaScriptCore/runtime/WriteBarrier.h','Source/JavaScriptCore/runtime/WriteBarrierInlines.h','Source/JavaScriptCore/runtime/Options.cpp','Source/JavaScriptCore/runtime/JSString.cpp','Source/JavaScriptCore/runtime/JSStringInlines.h','Source/JavaScriptCore/runtime/IndexingHeader.h','Source/JavaScriptCore/runtime/ArgList.h','Source/JavaScriptCore/interpreter/ProtoCallFrame.h','Source/JavaScriptCore/interpreter/ProtoCallFrameInlines.h','Source/JavaScriptCore/runtime/ButterflyInlines.h','Source/JavaScriptCore/runtime/Operations.h','Source/JavaScriptCore/interpreter/Register.h','Source/JavaScriptCore/interpreter/RegisterInlines.h','Source/JavaScriptCore/interpreter/CallFrame.h','Source/JavaScriptCore/interpreter/CallFrameInlines.h','Source/JavaScriptCore/interpreter/Interpreter.cpp','Source/JavaScriptCore/llint/LLIntCLoop.cpp','Source/JavaScriptCore/llint/LLIntThunks.cpp','Source/JavaScriptCore/jit/PolymorphicCallStubRoutine.cpp','Source/JavaScriptCore/interpreter/InterpreterInlines.h','Source/JavaScriptCore/interpreter/CalleeBits.h','Source/JavaScriptCore/interpreter/CachedCall.h','Source/JavaScriptCore/bytecode/InlineCallFrame.h','Source/JavaScriptCore/llint/LLIntSlowPaths.cpp','Source/JavaScriptCore/interpreter/StackVisitor.h','Source/JavaScriptCore/interpreter/StackVisitor.cpp','Source/JavaScriptCore/llint/LLIntCLoop.h','Source/JavaScriptCore/llint/LowLevelInterpreter.cpp','Source/JavaScriptCore/API/APICast.h','Source/JavaScriptCore/API/JSValueRef.cpp','Source/JavaScriptCore/API/APICallbackFunction.h','Source/JavaScriptCore/API/JSCallbackObjectFunctions.h','Source/JavaScriptCore/API/JSBase.cpp','Source/JavaScriptCore/API/JSContextRef.cpp','Source/JavaScriptCore/runtime/MarkedVector.h','Source/JavaScriptCore/debugger/Debugger.cpp','Source/JavaScriptCore/debugger/DebuggerCallFrame.cpp','Source/JavaScriptCore/inspector/ScriptCallStackFactory.cpp','Source/JavaScriptCore/inspector/agents/InspectorDebuggerAgent.cpp','Source/JavaScriptCore/inspector/agents/InspectorDebuggerAgent.h','Source/JavaScriptCore/interpreter/CLoopStack.h','Source/JavaScriptCore/interpreter/CLoopStack.cpp','Source/JavaScriptCore/interpreter/CallFrame.cpp','Source/JavaScriptCore/interpreter/ShadowChicken.cpp','Source/JavaScriptCore/parser/SourceTaintedness.cpp','Source/JavaScriptCore/runtime/Microtask.h','Source/JavaScriptCore/runtime/JSMicrotask.cpp','Source/JavaScriptCore/runtime/MicrotaskQueue.h','Source/JavaScriptCore/runtime/MicrotaskQueueInlines.h','Source/JavaScriptCore/runtime/JSGlobalObjectFunctions.cpp','Source/JavaScriptCore/runtime/JSGlobalObject.cpp','Source/JavaScriptCore/runtime/ClonedArguments.cpp','Source/JavaScriptCore/runtime/FunctionPrototype.cpp','Source/JavaScriptCore/runtime/Error.cpp','Source/JavaScriptCore/runtime/JSONCache.h','Source/JavaScriptCore/runtime/WeakMapImpl.h','Source/JavaScriptCore/runtime/WeakMapImpl.cpp','Source/JavaScriptCore/runtime/WeakMapImplInlines.h','Source/JavaScriptCore/heap/Heap.cpp','Source/JavaScriptCore/llint/LLIntThunks.h')


def digest(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()


def stage_bmalloc(source, staged_source):
    upstream = source/'Source/bmalloc'
    staged = staged_source/'bmalloc'
    if staged.is_symlink() and staged.resolve() == upstream:
        staged.unlink()
    staged.mkdir(exist_ok=True)
    headers = staged/'bmalloc'
    headers.mkdir(exist_ok=True)
    for original, destination in ((upstream, staged), (upstream/'bmalloc', headers)):
        for entry in original.iterdir():
            target = destination/entry.name
            if not target.exists() and entry.name not in ('CMakeLists.txt', 'BPlatform.h', 'Algorithm.h'):
                target.symlink_to(entry, target_is_directory=entry.is_dir())

    replacements = {
        'CMakeLists.txt': ('WEBKIT_FRAMEWORK_DECLARE(bmalloc)',
            'if (CMAKE_SYSTEM_NAME STREQUAL "SPICEOS")\n'
            '    set(bmalloc_SOURCES bmalloc/SpiceOSBmalloc.cpp)\n'
            '    set(bmalloc_C_SOURCES "")\n'
            '    remove_definitions(-DPAS_BMALLOC=1)\n'
            'endif ()\n\nWEBKIT_FRAMEWORK_DECLARE(bmalloc)'),
        'bmalloc/BPlatform.h': ('#if __SIZEOF_POINTER__ == 8\n#define BCPU_ADDRESS64 1',
            '#if defined(__SPICEOS__) && defined(__CHERI_PURE_CAPABILITY__) && __CHERI_ADDRESS_BITS__ == 64\n'
            '#define BCPU_ADDRESS64 1\n#elif __SIZEOF_POINTER__ == 8\n#define BCPU_ADDRESS64 1'),
        'bmalloc/Algorithm.h': ('    static_assert(sizeof(T) == sizeof(uintptr_t), "sizeof(T) must be equal to sizeof(uintptr_t).");\n'
                                '    return static_cast<T>(static_cast<uintptr_t>(value) & mask);',
            '#if defined(__SPICEOS__) && defined(__CHERI_PURE_CAPABILITY__)\n'
            '    static_assert(std::is_integral_v<T>);\n'
            '    return static_cast<T>(static_cast<uint64_t>(value) & static_cast<uint64_t>(mask));\n'
            '#else\n'
            '    static_assert(sizeof(T) == sizeof(uintptr_t), "sizeof(T) must be equal to sizeof(uintptr_t).");\n'
            '    return static_cast<T>(static_cast<uintptr_t>(value) & mask);\n'
            '#endif'),
    }
    for name, (anchor, replacement) in replacements.items():
        path = f'Source/bmalloc/{name}'
        pinned = subprocess.check_output(['git', '-C', source, 'show', f'{REVISION}:{path}'])
        original = (upstream/name).read_bytes()
        if original != pinned or original.decode().count(anchor) != 1:
            raise RuntimeError(f'{path} differs from the expected pinned upstream')
        updated = original.decode().replace(anchor, replacement)
        if name == 'bmalloc/Algorithm.h':
            rounding = (
                '    static_assert(sizeof(T) == sizeof(uintptr_t), "sizeof(T) must be equal to sizeof(uintptr_t).");\n'
                '    return static_cast<T>((static_cast<uintptr_t>(x) + (divisor - 1)) & ~(divisor - 1));')
            if updated.count(rounding) != 1:
                raise RuntimeError('Pinned bmalloc rounding implementation changed')
            updated = updated.replace(rounding,
                '#if defined(__SPICEOS__) && defined(__CHERI_PURE_CAPABILITY__)\n'
                '    static_assert(std::is_integral_v<T>);\n'
                '    return static_cast<T>((static_cast<uint64_t>(x) + (divisor - 1)) & ~(divisor - 1));\n'
                '#else\n'+rounding+'\n#endif')
        (staged/name).write_text(updated)
    adapter = ROOT/'apps/browser/webkit/port/SpiceOSBmalloc.cpp'
    shutil.copyfile(adapter, headers/adapter.name)
    return [adapter, *(staged/name for name in replacements)]


def generate_bytecode_headers(source, out, inputs):
    jsc = source/'Source/JavaScriptCore'
    generator = jsc/'generator'
    bytecodes = jsc/'bytecode/BytecodeList.rb'
    wasm = jsc/'wasm/wasm.json'
    local_ruby = ROOT/'build/host-tools/bin/ruby'
    ruby = local_ruby if local_ruby.is_file() else shutil.which('ruby')
    if not ruby:
        raise SystemExit('Ruby is required to generate pinned JavaScriptCore bytecodes')
    for path in (*generator.rglob('*.rb'), bytecodes, wasm):
        pinned = subprocess.check_output(['git', '-C', source, 'show', f'{REVISION}:{path.relative_to(source)}'])
        if path.read_bytes() != pinned:
            raise SystemExit(f'bytecode generator input differs from pinned source: {path}')
        inputs[str(path)] = digest(path)
    inputs[str(Path(ruby).resolve())] = digest(Path(ruby))
    derived = out/'bytecode-generated'
    derived.mkdir(exist_ok=True)
    result = run([ruby, generator/'main.rb',
                  '--bytecodes_h', derived/'Bytecodes.h',
                  '--init_bytecodes_asm', derived/'InitBytecodes.asm',
                  '--bytecode_structs_h', derived/'BytecodeStructs.h',
                  '--bytecode_indices_h', derived/'BytecodeIndices.h',
                  bytecodes, '--wasm_json', wasm,
                  '--bytecode_dumper', derived/'BytecodeDumperGenerated.cpp'],
                 out/'bytecode-generator.log')
    if not result['passed']:
        raise SystemExit(f'bytecode generation failed: {result["log"]}')
    inputs[str(derived/'Bytecodes.h')] = digest(derived/'Bytecodes.h')
    return derived


def extractor_include_dirs(build):
    """Include dirs ninja uses for LLIntOffsetsExtractor, so the layout
    compiler sees the same header set (config.h, ArithProfile.h, ...)."""
    if not build.is_dir():
        return []
    import shlex, subprocess
    target = 'Source/JavaScriptCore/CMakeFiles/LLIntOffsetsExtractor.dir/llint/LLIntOffsetsExtractor.cpp.obj'
    cmd = subprocess.run(['ninja', '-t', 'commands', target], cwd=build,
                         capture_output=True, text=True).stdout
    # the last clang++ invocation is the real compile of the extractor
    compiles = [l for l in cmd.split('\n') if 'clang++' in l]
    parts = shlex.split(compiles[-1] if compiles else cmd)
    inc = []
    i = 0
    while i < len(parts):
        if parts[i] == '-I':
            inc.append(parts[i + 1]); i += 2
        elif parts[i].startswith('-I'):
            inc.append(parts[i][2:]); i += 1
        elif parts[i] in ('-isystem', '-iquote') and i + 1 < len(parts):
            inc.append(parts[i + 1]); i += 2
        else:
            i += 1
    # The VFS overlay maps the upstream source tree onto the patched overlay
    # copies, so -I entries under Source/ would resolve the same headers a
    # second time through a different inode and #pragma once would not dedup
    # them. Keep only build directories (DerivedSources etc.), which the VFS
    # does not cover.
    flags = []
    seen = set()
    for d in inc:
        if d.endswith('.hmap') or d in seen or not os.path.isdir(d):
            continue
        if '/WebKit/Source/' in d:
            # Generated headers include JSC headers by basename; the VFS does
            # not map these dirs, so add the source copy explicitly.
            src = os.path.join(os.path.dirname(d), 'Source', 'JavaScriptCore')
            flags += ['-I', os.path.join(src, 'bytecode'), '-I', os.path.join(src, 'bytecode', 'loops'),
                      '-I', os.path.join(src, 'runtime'), '-I', os.path.join(src, 'llint')]
            continue
        seen.add(d)
        flags += ['-I', d]
    return flags
    return flags


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--candidate',type=Path,default=ROOT/'build/runtime/newlib-purecap')
    p.add_argument('--webkit',type=Path,default=ROOT/'WebKit')
    args=p.parse_args()
    candidate,source=args.candidate.resolve(),args.webkit.resolve()
    # Prefer the pinned isolated build's generated headers. If they do not exist
    # yet, fall back to the older staged build and record that choice: the layout
    # probe needs a configure product, and configure needs this overlay check.
    # Pick the newest overlay snapshot, not the last name in sort order: a
    # later configure may leave an older snapshot sorting after the current
    # one and the layout probe would then read stale staged headers.
    def newest_snapshot(root):
        return (sorted(root.glob('source-vfs-[0-9a-f]*.json'), key=os.path.getmtime)
                if root.is_dir() else [])
    generated_root = candidate/'webkit-jsc-isolated'
    vfs_files = newest_snapshot(generated_root)
    if vfs_files and (generated_root/'build').is_dir():
        vfs_path = vfs_files[-1]
        generated_build = generated_root/'build'
        generated_source = 'isolated'
    else:
        legacy = candidate/'webkit-cmake'
        vfs_files = newest_snapshot(legacy)
        if not vfs_files:
            raise SystemExit('no configured WebKit build found; run configure_webkit_spiceos.py first')
        vfs_path = vfs_files[-1]
        generated_build = legacy/'build'
        generated_source = 'legacy-bootstrap'
    # The configure driver names its own log, so it marks a build in progress
    # next to the snapshot it just staged. Reading a newer snapshot now would
    # describe a build that is still running; keep the last measured evidence.
    previous = candidate/'webkit-runtime/report.json'
    if (generated_root/'configure-in-progress').exists() and previous.is_file():
        print('skipped: WebKit configure is running; evidence left unchanged', flush=True)
        raise SystemExit(0)
    cxx=candidate/'cxx/report.json'
    if not cxx.exists():p.error('run make newlib-cxx first')
    foundation=json.loads(cxx.read_text())
    if not foundation['passed']:p.error('C++ foundation did not pass')
    rev=subprocess.check_output(['git','-C',source,'rev-parse','HEAD'],text=True).strip()
    if rev!=REVISION:p.error('WebKit revision differs from the recorded baseline')
    out=candidate/'webkit-runtime';out.mkdir(exist_ok=True)
    overlay=out/'overlay';inputs={};patches={}
    # The runtime overlay is staged in place. Do not regenerate it while a CMake
    # build is reading it; the configure helper records its digest for this.
    if overlay.exists():shutil.rmtree(overlay)
    for name in SOURCES:
        original=source/name
        pinned=subprocess.check_output(['git','-C',source,'show',f'{REVISION}:{name}'])
        # Some managed checkouts materialize only part of the tree. Their
        # working file may be absent; the pinned Git object is still the source.
        if original.exists() and original.read_bytes()!=pinned:p.error(f'upstream file modified: {name}')
        target=overlay/name;target.parent.mkdir(parents=True,exist_ok=True)
        target.write_bytes(pinned)
        # Record the pinned object, not the working file: configure compares
        # against `git show REVISION:` so a partial checkout cannot trip it.
        # A file that only exists at the pinned revision is recorded at the
        # path configure will read, because there is no working copy to hash.
        inputs[str(original if original.exists() else target)]=hashlib.sha256(pinned).hexdigest()
    # Order matters: the managed emitter first, then everything that rewrites
    # its neighbourhood, then patches anchored on the upstream line numbers.
    for name in PATCHES:
        patch=ROOT/'apps/browser/webkit/patches'/name
        check=run(['patch','-p1','--batch','--forward','-i',patch],out/f'{name}.log',cwd=overlay)
        if not check['passed']:raise SystemExit(f'patch staging failed: {check["log"]}')
        patches[str(patch)]=digest(patch)
    # --forward keeps a rejected hunk's predecessor as *.orig next to the file;
    # such leftovers must never reach the overlay or the VFS mappings.
    for stale in [*overlay.rglob('*.orig'), *overlay.rglob('*.rej')]:
        stale.unlink()
    # The LLInt offset-table emitter is generated, not patched: it appends the
    # layout section and the replayed table to the pinned translation unit. One
    # generator keeps the probe and the CMake build byte-identical.
    emitter = overlay/EMITTER.RELATIVE
    emitter.parent.mkdir(parents=True, exist_ok=True)
    emitter.write_text(EMITTER.source(source), encoding='utf-8')
    inputs[str(emitter)] = digest(emitter)
    value_header=ROOT/'apps/browser/webkit/port/PurecapEncodedJSValue.h'
    staged_value=overlay/'Source/JavaScriptCore/runtime/PurecapEncodedJSValue.h'
    shutil.copyfile(value_header,staged_value);inputs[str(value_header)]=digest(value_header)
    profile_bucket=ROOT/'apps/browser/webkit/port/PurecapValueProfileBucket.h'
    shutil.copyfile(profile_bucket,overlay/'Source/JavaScriptCore/bytecode'/profile_bucket.name)
    inputs[str(profile_bucket)]=digest(profile_bucket)
    rope_header=ROOT/'apps/browser/webkit/port/RopeStringFibers.h'
    shutil.copyfile(rope_header,overlay/'Source/JavaScriptCore/runtime'/rope_header.name)
    inputs[str(rope_header)]=digest(rope_header)
    primitive_header=ROOT/'apps/browser/webkit/port/PurecapJSValue.h'
    shutil.copyfile(primitive_header,overlay/'Source/JavaScriptCore/runtime/PurecapJSValue.h')
    inputs[str(primitive_header)]=digest(primitive_header)
    for name in ('PurecapRegister.h','PurecapCallFrameStorage.h','PurecapFrameStack.h','PurecapStackVisitor.h','PurecapBytecodeOperand.h','PurecapPagePoll.h','PurecapCodeProfile.h','PurecapCLoopSlice.h'):
        port_header=ROOT/'apps/browser/webkit/port'/name
        shutil.copyfile(port_header,overlay/'Source/JavaScriptCore/interpreter'/name)
        inputs[str(port_header)]=digest(port_header)
    for name,sub in (('SpiceOSWeakBlock.h','heap'),('SpiceOSWeakBlock.cpp','heap')):
        port_header = ROOT/'apps/browser/webkit/port'/name
        shutil.copyfile(port_header, overlay/'Source/JavaScriptCore'/sub/name.replace('SpiceOS',''))
        inputs[str(port_header)] = digest(port_header)
    for name in ('SpiceOSAtomicRef.h', 'SpiceOSThreadingPrimitivesInlines.h',
                 'SpiceOSWeakRefState.h', 'SpiceOSThreadSafeWeakRefCounted.h', 'SpiceOSMetaAllocatorCapabilities.h',
                 'SpiceOSStackBounds.h', 'SpiceOSStackSnapshot.h', 'SpiceOSRootCandidates.h', 'SpiceOSHeapBlockLookup.h'):
        port_header = ROOT/'apps/browser/webkit/port'/name
        shutil.copyfile(port_header, overlay/'Source/WTF/wtf'/name)
        inputs[str(port_header)] = digest(port_header)
    command=[*foundation['command'],'-DNDEBUG','-D__SPICEOS__=1','-I',str(overlay/'Source/WTF'),'-I',str(source/'Source/WTF'),'-I',str(overlay/'Source/JavaScriptCore/runtime')]
    for item in stage_bmalloc(source, out):
        inputs[str(item)] = digest(item)
    allocator_command = [*command, '-DUSE_SYSTEM_MALLOC=1', '-I', out/'bmalloc']
    allocator_checks = {}
    for target, name in (('os-allocator', 'posix/OSAllocatorPOSIX.cpp'), ('page-block', 'PageBlock.cpp')):
        allocator_checks[target] = run(
            [*allocator_command, '-I', source/'Source/WTF', '-c', overlay/'Source/WTF/wtf'/name,
             '-o', out/f'{target}.o'], out/f'{target}.log')
    test=ROOT/'tools/test_webkit_memory.cpp'
    check=run([*allocator_command,'-c',test,'-o',out/'acceptance.o'],out/'acceptance.log')
    inputs[str(test)]=digest(test)
    if check['passed']:
        dep=out/'acceptance.d'
        for token in shlex.split(dep.read_text().replace('\\\n',' '))[1:]:
            path=Path(token)
            if path.is_file():inputs[str(path.resolve())]=digest(path)
    value_command=[*command,'-DJSC_PURECAP_VALUE_EXPERIMENT=1',
                   '-I',overlay/'Source/JavaScriptCore/runtime','-I',source/'Source/JavaScriptCore/runtime']
    value_test=ROOT/'tools/test_webkit_values.cpp'
    value_check=run([*value_command,'-c',value_test,'-o',out/'value-acceptance.o'],out/'value-acceptance.log')
    inputs[str(value_test)]=digest(value_test)
    if value_check['passed']:
        for token in shlex.split((out/'value-acceptance.d').read_text().replace('\\\n',' '))[1:]:
            path=Path(token)
            if path.is_file():inputs[str(path.resolve())]=digest(path)
    primitive_test=ROOT/'tools/test_webkit_jsvalue.cpp'
    # HandleTypes uses the framework-style include paths normally produced by CMake.
    private_headers=overlay/'private-headers/JavaScriptCore'
    private_headers.mkdir(parents=True)
    block_size_header=ROOT/'apps/browser/webkit/port/HeapBlockSize.h'
    heap_overlay=overlay/'Source/JavaScriptCore/heap'
    heap_overlay.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(block_size_header, heap_overlay/block_size_header.name)
    inputs[str(block_size_header)]=digest(block_size_header)
    for directory, name in (('runtime', 'JSCJSValue.h'), ('runtime', 'JSExportMacros.h'),
                            ('runtime', 'EncodedValueDescriptor.h'), ('runtime', 'StackAlignment.h'),
                            ('heap', 'HandleTypes.h'), ('heap', 'StrongBlock.h'),
                            ('interpreter', 'CallFrame.h'), ('bytecode', 'BytecodeConventions.h'),
                            ('bytecode', 'CodeOrigin.h'), ('bytecode', 'BytecodeIndex.h')):
        (private_headers/name).symlink_to(overlay/'Source/JavaScriptCore'/directory/name)
    primitive_command=[*value_command,'-DJSC_PURECAP_JSVALUE_EXPERIMENT=1','-I',private_headers.parent,'-I',heap_overlay,'-I',overlay/'Source/JavaScriptCore/bytecode','-I',out/'bmalloc','-DUSE_SYSTEM_MALLOC=1']
    primitive_check=run([*primitive_command,'-c',primitive_test,'-o',out/'primitive-acceptance.o'],out/'primitive-acceptance.log')
    inputs[str(primitive_test)]=digest(primitive_test)
    if primitive_check['passed']:
        for token in shlex.split((out/'primitive-acceptance.d').read_text().replace('\\\n',' '))[1:]:
            path=Path(token)
            if path.is_file():inputs[str(path.resolve())]=digest(path)
    register_command=[*primitive_command,'-DJSC_PURECAP_REGISTER_EXPERIMENT=1',
                      '-I',overlay/'Source/JavaScriptCore/interpreter','-I',source/'Source/JavaScriptCore/interpreter']
    register_test=ROOT/'tools/test_webkit_registers.cpp'
    register_check=run([*register_command,'-c',register_test,'-o',out/'register-acceptance.o'],out/'register-acceptance.log')
    inputs[str(register_test)]=digest(register_test)
    if register_check['passed']:
        for token in shlex.split((out/'register-acceptance.d').read_text().replace('\\\n',' '))[1:]:
            path=Path(token)
            if path.is_file():inputs[str(path.resolve())]=digest(path)
    frame_command=[*register_command,'-DJSC_PURECAP_FRAME_EXPERIMENT=1','-I',out,'-I',overlay/'Source/JavaScriptCore/bytecode']
    layout = overlay/'Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp'
    (out/'layout-flags.json').write_text(__import__('json').dumps([str(x) for x in frame_command]))
    if generated_build.is_dir():
        # Point private exports at the same staged files as the VFS. This
        # preserves #pragma once identity and avoids writing into the checkout
        # through export symlinks.
        private = generated_build/'JavaScriptCore/PrivateHeaders'
        for staged in overlay.rglob('*.h'):
            for candidate_private in (private/'JavaScriptCore', private/'WTF'):
                counterpart = candidate_private/staged.name
                if counterpart.is_file() or counterpart.is_symlink():
                    if counterpart.is_symlink() and counterpart.resolve() == staged.resolve():
                        continue
                    counterpart.unlink()
                    counterpart.symlink_to(staged.resolve())
    # Match the generated headers and the VFS paths to the same source tree.
    # The pinned checkout used to restage the overlay may live elsewhere.
    layout_source = generated_build.parent/'source'
    layout_command = [
        layout_source / Path(arg).relative_to(source)
        if Path(arg).is_relative_to(source) else arg
        for arg in frame_command
    ]
    layout_check = run([*layout_command, '-DJSC_PURECAP_LAYOUT_EXTRACTOR_EXPERIMENT=1',
        '-DJSC_PURECAP_CLOOP_OPERAND_EXPERIMENT=1',
        # The probe only extracts the frame-layout section; the emitter skips
        # the replayed table (and its symbolic values) under this macro.
        '-DSPICEOS_LAYOUT_PROBE_ONLY=1',
        '-c', layout, '-o', out/'layout.o',
        '-ivfsoverlay', str(vfs_path),
        *extractor_include_dirs(generated_build.resolve())], out/'layout.log') if generated_build.is_dir() else codex_skip_layout()
    if not layout_check['passed']:
        raise SystemExit('purecap LLInt layout compile failed; inspect layout.log')
    sdk=Path(foundation['command'][0]).parent
    subprocess.run([sdk/'llvm-objcopy','--dump-section',f'.spiceos_frame_layout={out/"layout.bin"}',out/'layout.o'],check=True)
    sizes = {}
    for name_bytes, value in struct.iter_unpack('<40sQ', (out/'layout.bin').read_bytes()):
        name = name_bytes.split(b'\0', 1)[0].decode('ascii')
        if not name.isidentifier() or not name.isupper() or name in sizes:
            raise SystemExit(f'invalid or duplicate purecap LLInt layout entry: {name!r}')
        sizes[name] = value
    (out/'frame-layout.json').write_text(json.dumps(sizes,indent=2)+'\n')
    generated=out/'PurecapFrameLayout.h'
    generated.write_text('/* Compiler-derived layout for the managed purecap interpreter. */\n#pragma once\n'+''.join(f'#define SPICEOS_EXP_{name} {value}u\n' for name,value in sizes.items()))
    inputs[str(layout)]=digest(layout);inputs[str(generated)]=digest(generated)
    bytecode_headers = generate_bytecode_headers(source, out, inputs)
    frame_test=ROOT/'tools/test_webkit_frames.cpp'
    frame_check=run([*frame_command,'-DJSC_PURECAP_CLOOP_OPERAND_EXPERIMENT=1',
                     '-DJSC_PURECAP_CLOOP_DISPATCH_EXPERIMENT=1','-I',bytecode_headers,
                     '-I',overlay/'Source/JavaScriptCore/llint','-c',frame_test,'-o',out/'frame-acceptance.o'],out/'frame-acceptance.log')
    inputs[str(frame_test)]=digest(frame_test)
    if frame_check['passed']:
        for token in shlex.split((out/'frame-acceptance.d').read_text().replace('\\\n',' '))[1:]:
            path=Path(token)
            if path.is_file():inputs[str(path.resolve())]=digest(path)
    policies={}
    policy=out/'policy.cpp'
    policy.write_text('#include <wtf/Platform.h>\n')
    for name,flags,message in (
        ('jit',['-DENABLE_JIT=1'],'Purecap JIT and WebAssembly are not supported'),
        ('wasm',['-DENABLE_WEBASSEMBLY=1'],'Purecap JIT and WebAssembly are not supported'),
        ('c_loop',['-DENABLE_C_LOOP=0'],'Purecap requires the C-loop interpreter configuration')):
        negative=run([*command,*flags,'-c',policy,'-o',out/f'policy-{name}.o'],out/f'policy-{name}.log')
        policies[name]={'expected_rejection':not negative['passed'] and message in Path(negative['log']).read_text(),
                        'compile':negative}
    control=out/'conventional.cpp'
    control.write_text('#include <wtf/Platform.h>\n'
                       '#if CPU(CHERI_PURECAP) || !CPU(ADDRESS64) || !CPU(REGISTER64) || !ENABLE(WEBASSEMBLY)\n'
                       '#error Conventional RISC-V policy changed\n#endif\nstatic_assert(sizeof(void*)==8);\n')
    conventional=run([*command,'-march=rv64gc','-mabi=lp64d','-c',control,'-o',out/'conventional.o'],out/'conventional.log')
    encoded=out/'encoded.cpp'
    encoded.write_text('#include <EncodedValueDescriptor.h>\n')
    rejection=run([*command,'-I',overlay/'Source/JavaScriptCore/runtime',
                   '-I',source/'Source/JavaScriptCore/runtime','-c',encoded,'-o',out/'encoded.o'],out/'encoded.log')
    jsc_guard=not rejection['passed'] and 'Purecap JSC value representation is not implemented' in Path(rejection['log']).read_text()
    consumer=out/'consumer.cpp'
    consumer.write_text('#include <JSCJSValue.h>\n')
    consumer_check=run([*value_command,'-c',consumer,'-o',out/'consumer.o'],out/'consumer.log')
    consumer_guard=not consumer_check['passed'] and 'Purecap JSValue consumers and interpreter slots are not migrated' in Path(consumer_check['log']).read_text()
    slots=out/'slots.cpp'
    slots.write_text('#include <Register.h>\n')
    slot_check=run([*primitive_command,'-I',overlay/'Source/JavaScriptCore/interpreter',
                    '-I',source/'Source/JavaScriptCore/interpreter','-c',slots,'-o',out/'slots.o'],out/'slots.log')
    slot_guard=not slot_check['passed'] and 'Purecap interpreter Register and CallFrame slots are not migrated' in Path(slot_check['log']).read_text()
    concurrent=out/'concurrent.cpp'
    concurrent.write_text('#include <JSCJSValue.h>\nvoid f(){JSC::JSValue::decodeConcurrent(nullptr); }\n')
    concurrent_check=run([*primitive_command,'-c',concurrent,'-o',out/'concurrent.o'],out/'concurrent.log')
    concurrent_guard=not concurrent_check['passed'] and 'deleted' in Path(concurrent_check['log']).read_text() and 'decodeConcurrent' in Path(concurrent_check['log']).read_text()
    remaining={}
    for name,text,marker in (
        ('frame','#include <CallFrame.h>\n','Purecap CallFrame VM and stack-walker consumers are not migrated'),
        ('inlines','#include <RegisterInlines.h>\n','Purecap RegisterInlines interpreter consumers are not migrated'),
        ('word_alias','#include <Register.h>\nvoid f(){JSC::Register r;r.lowWord()=1;}\n','deleted')):
        path=out/f'register-{name}.cpp';path.write_text(text)
        result=run([*register_command,'-c',path,'-o',out/f'register-{name}.o'],out/f'register-{name}.log')
        remaining[name]={'expected_rejection':not result['passed'] and marker in Path(result['log']).read_text(),'compile':result}
    cloop=out/'cloop.cpp';cloop.write_text('#include <LLIntCLoop.h>\n')
    cloop_check=run([*frame_command,'-D__CHERI_PURE_CAPABILITY__=1',
                     '-DJSC_PURECAP_CLOOP_OPERAND_EXPERIMENT=1','-DJSC_PURECAP_CLOOP_DISPATCH_EXPERIMENT=1',
                     '-DJSC_PURECAP_FRAME_EXPERIMENT=1','-DJSC_PURECAP_REGISTER_EXPERIMENT=1',
                     '-DJSC_PURECAP_JSVALUE_EXPERIMENT=1','-DJSC_PURECAP_VALUE_EXPERIMENT=1',
                     '-I',bytecode_headers,
                     '-I',overlay/'Source/JavaScriptCore/llint','-I',source/'Source/JavaScriptCore/llint',
                     '-c',cloop,'-o',out/'cloop.o'],out/'cloop.log')
    # The typed entry is now the only accepted purecap path. Requiring the old
    # blanket #error would make a working entry look like a regression.
    cloop_entry = cloop_check['passed']
    cloop_unmigrated = out/'cloop-unmigrated.cpp'
    cloop_unmigrated.write_text('#include <LLIntCLoop.h>\n')
    cloop_unmigrated_check=run([*frame_command,'-UJSC_PURECAP_CLOOP_OPERAND_EXPERIMENT',
                     '-I',overlay/'Source/JavaScriptCore/llint','-I',source/'Source/JavaScriptCore/llint',
                     '-c',cloop_unmigrated,'-o',out/'cloop-unmigrated.o'],out/'cloop-unmigrated.log')
    cloop_guard=not cloop_unmigrated_check['passed'] and 'Purecap C-loop operands and entry ABI are not migrated' in Path(cloop_unmigrated_check['log']).read_text()
    passed=all(c['passed'] for c in allocator_checks.values()) and frame_check['passed'] and cloop_entry and cloop_guard and register_check['passed'] and all(c['expected_rejection'] for c in remaining.values()) and slot_guard and concurrent_guard and primitive_check['passed'] and value_check['passed'] and consumer_guard and check['passed'] and conventional['passed'] and jsc_guard and all(x['expected_rejection'] for x in policies.values())
    report={'passed':passed,'revision':rev,'patches':patches,'inputs':inputs,
            'configure_artifacts': generated_source,'configure_build': str(generated_build),
            'foundation_report_sha256':digest(cxx),'command':list(map(str,command)),
            'check':check,'allocator_checks':allocator_checks,'frame_experiment':frame_check,'frame_layout':sizes,'cloop_guard':{'entry_compiles':cloop_entry,'unmigrated_rejection':cloop_guard,'compile':cloop_check,'unmigrated_compile':cloop_unmigrated_check},'register_experiment':register_check,'remaining_register_guards':remaining,'slot_guard':{'expected_rejection':slot_guard,'compile':slot_check},
            'concurrent_guard':{'expected_rejection':concurrent_guard,'compile':concurrent_check},'primitive_experiment':primitive_check,'value_experiment':value_check,'consumer_guard':{'expected_rejection':consumer_guard,'compile':consumer_check},
            'execution_policy_rejections':policies,'conventional_riscv':conventional,
            'jsc_guard':{'expected_rejection':jsc_guard,'compile':rejection},'native_tested':False,'ready_for_javascriptcore':False,
            'scope':'Opt-in WTF/value/primitive/Register and candidate frame storage; owned frames, managed walking and isolated C-loop dispatch; VM integration, native unwinding and GC remain.'}
    (out/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    print(('PASS' if passed else 'FAIL')+': staged WTF purecap header/memory build')
    print(f'Evidence: {out/"report.json"}')
    raise SystemExit(0 if passed else 1)


if __name__=='__main__':main()
