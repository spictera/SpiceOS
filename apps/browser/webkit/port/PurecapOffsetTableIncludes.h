/* Shared include set for the offlineasm offset replay emitter.
 *
 * The purecap layout-extractor branch of LLIntOffsetsExtractor.cpp compiles
 * before the ordinary extractor include block, so it pulls the same headers
 * explicitly. The replay table uses the same aliases as the extractor class;
 * they are declared here so both branches can emit identical offset entries.
 */
#pragma once

#include "ArithProfile.h"
#include "ArrayProfile.h"
#include "BytecodeIndices.h"
#include "BytecodeStructs.h"
#include "CodeBlock.h"
#include "CommonSlowPaths.h"
#include "ControlFlowProfiler.h"
#include "DirectArguments.h"
#include "DirectEvalExecutable.h"
#include "EvalExecutable.h"
#include "Exception.h"
#include "GetByIdMetadata.h"
#include "Heap.h"
#include "IndirectEvalExecutable.h"
#include "Interpreter.h"
#include "JSArray.h"
#include "JSArrayBufferView.h"
#include "JSCPtrTag.h"
#include "JSCast.h"
#include "JSCellInlines.h"
#include "JSFunction.h"
#include "JSGlobalObject.h"
#include "JSInternalFieldObjectImpl.h"
#include "JSLexicalEnvironment.h"
#include "JSModuleRecord.h"
#include "JSObject.h"
#include "JSPropertyNameEnumerator.h"
#include "JSString.h"
#include "JSTypeInfo.h"
#include "JSWebAssemblyArrayInlines.h"
#include "JSWebAssemblyInstance.h"
#include "JumpTable.h"
#include "LLIntData.h"
#include "LLIntOfflineAsmConfig.h"
#include "MarkedSpace.h"
#include "MaxFrameExtentForSlowPathCall.h"
#include "NativeExecutable.h"
#include "PinballCompletion.h"
#include "PinballHandlerContext.h"
#include "PrivateFieldPutKind.h"
#include "ProtoCallFrame.h"
#include "PutByIdFlags.h"
#include "ShadowChicken.h"
#include "Structure.h"
#include "StructureChain.h"
#include "TypeProfiler.h"
#include "TypeProfilerLog.h"
#include "VM.h"
#include "ValueProfile.h"
#include "WasmCallingConvention.h"
#include "WasmIPIntGenerator.h"
#include "WasmIPIntSlowPaths.h"
#include "Watchdog.h"
#include "WebAssemblyBuiltin.h"
#include "WebAssemblyFunction.h"
#include <stdio.h>
#include <wtf/FastTLS.h>
#include <wtf/TZoneMallocInlines.h>
#include <wtf/text/StringImpl.h>

#ifndef OFFLINE_ASM_OFFSETOF
#define OFFLINE_ASM_OFFSETOF(clazz, field) (static_cast<int64_t>(__builtin_offsetof(clazz, field)))
#endif

namespace JSC {
	using ArgumentValueProfileFixedVector = WTF::FixedVector<ArgumentValueProfile>;
	using BinaryArithProfileFixedVector = WTF::FixedVector<BinaryArithProfile>;
	using UnaryArithProfileFixedVector = WTF::FixedVector<UnaryArithProfile>;
	using UnlinkedSimpleJumpTableFixedVector = WTF::FixedVector<UnlinkedSimpleJumpTable>;
	using UnlinkedStringJumpTableFixedVector = WTF::FixedVector<UnlinkedStringJumpTable>;
	using Int32FixedVector = WTF::FixedVector<int32_t>;
	using Int64FixedVector = WTF::FixedVector<uint64_t>;
	using VoidPointerFixedVector = WTF::FixedVector<void*>;
} // namespace JSC
