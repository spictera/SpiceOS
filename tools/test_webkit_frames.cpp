#include <JavaScriptCore/StackAlignment.h>
#include <CallFrame.h>
#include <CalleeBits.h>
#include <StackVisitor.h>
#include <PurecapFrameLayout.h>
#include <LLIntCLoop.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
using namespace JSC;
// The slice's host-call helpers instantiate WTF containers whose destructor
// releases through WTF::fastFree; the runtime harness links no WTF allocator.
namespace WTF { void fastFree(void* pointer) { std::free(pointer); } }
#define CHECK(c) do{if(!(c)){std::fprintf(stderr,"newlib check failed: owned frame %s\n",#c);return 0;}}while(0)
static void PC(){}
static int TestBytecodeOperands(JSCell* cell, JSCell* restricted)
{
    using Operand = PurecapBytecodeOperand;
    using Width = Operand::Width;
    static_assert(CallFrame::thisArgumentOffset() == 5);
    static_assert(CallFrame::argumentOffset(0) == 6 && CallFrame::argumentOffset(2) == 8);
    CHECK(VirtualRegister(CallFrameSlot::callee).isHeader());
    const auto thisRegister = virtualRegisterForArgumentIncludingThis(0);
    const auto argumentRegister = virtualRegisterForArgumentIncludingThis(1);
    CHECK(!thisRegister.isHeader() && thisRegister.offset() == 5 && thisRegister.toArgument() == 0);
    CHECK(argumentRegister.offset() == 6 && argumentRegister.toArgument() == 1);
    CHECK(virtualRegisterForLocal(0).offset() == -1 && virtualRegisterForLocal(2).toLocal() == 2);
    CHECK(VirtualRegister(FirstConstantRegisterIndex + 2).toConstantIndex() == 2);

    const std::array args { JSValue(cell), JSValue(6) };
    const std::array constants { Register(JSValue(restricted)), Register::withInt(42) };
    PurecapFrameStack stack;
    CHECK(stack.push(jsUndefined(), args, 2));
    auto& frame = *stack.top();
    const auto calleeSlot = static_cast<int>(CallFrameSlot::callee);
    const auto codeBlockSlot = static_cast<int>(CallFrameSlot::codeBlock);
    CHECK(frame.readValueRegister(calleeSlot)->isUndefined());
    CHECK(frame.writeValueRegister(calleeSlot, JSValue(restricted)));
    CHECK(__builtin_cheri_equal_exact(frame.guaranteedJSValueCallee().asCell(), restricted));
    CHECK(!frame.readValueRegister(codeBlockSlot) && !frame.writeValueRegister(codeBlockSlot, jsUndefined()));
    CHECK(!frame.readValueRegister(FirstConstantRegisterIndex) && !frame.writeValueRegister(FirstConstantRegisterIndex, jsUndefined()));
    CHECK(!frame.writeCatchRegisters(-1, FirstConstantRegisterIndex, JSValue(cell), JSValue(restricted)));
    CHECK(frame.readValueRegister(-1)->isEmpty());
    CHECK(!frame.writeCatchRegisters(-1, -2, jsUndefined(), JSValue(restricted)));
    CHECK(frame.writeCatchRegisters(-1, -2, JSValue(cell), JSValue(restricted)));
    CHECK(__builtin_cheri_equal_exact(frame.readValueRegister(-1)->asCell(), cell));
    CHECK(__builtin_cheri_equal_exact(frame.readValueRegister(-2)->asCell(), restricted));
    CHECK(frame.writeValueRegister(-1, JSValue(restricted)));
    CHECK(frame.writeValueRegister(-2, jsBoolean(true)));
    std::array<JSValue, 2> values;
    CHECK(frame.copyDescendingValues(-1, std::span<JSValue>(values)));
    CHECK(values[0].isTrue() && __builtin_cheri_equal_exact(values[1].asCell(), restricted));
    std::array<Register, 2> registers;
    CHECK(frame.copyDescendingValues(-1, std::span<Register>(registers)));
    CHECK(registers[0].jsValue().isTrue() && __builtin_cheri_equal_exact(registers[1].unboxedCell(), restricted));
    CHECK(!frame.copyDescendingValues(-2, std::span<JSValue>(values)));
    CHECK(!frame.copyDescendingValues(thisRegister.offset(), std::span<JSValue>(values)));
    CHECK(values[0].isTrue() && __builtin_cheri_equal_exact(values[1].asCell(), restricted));
    CHECK(frame.copyDescendingValues(0, std::span<JSValue>()));
    CHECK(frame.writeValueRegister(-1, JSValue()));

    auto local = Operand::decode(std::array<uint8_t, 1> { 0xff }, Width::Narrow);
    auto secondLocal = Operand::decode(std::array<uint8_t, 2> { 0xfe, 0xff }, Width::Wide16);
    auto thisValue = Operand::decode(std::array<uint8_t, 1> { 5 }, Width::Narrow);
    auto argument = Operand::decode(std::array<uint8_t, 1> { 6 }, Width::Narrow);
    auto missing = Operand::decode(std::array<uint8_t, 1> { 7 }, Width::Narrow);
    auto constant = Operand::decode(std::array<uint8_t, 1> { 16 }, Width::Narrow);
    auto constant16 = Operand::decode(std::array<uint8_t, 2> { 65, 0 }, Width::Wide16);
    auto constant32 = Operand::decode(std::array<uint8_t, 4> { 0, 0, 0, 0x40 }, Width::Wide32);
    CHECK(local && secondLocal && thisValue && argument && missing && constant && constant16 && constant32);
    CHECK(local->read(frame, constants)->isEmpty());
    CHECK(thisValue->write(frame, JSValue(restricted)));
    CHECK(argument->write(frame, JSValue(7)) && argument->read(frame, constants)->asInt32() == 7);
    CHECK(missing->read(frame, constants)->isUndefined() && !missing->write(frame, JSValue(9)));
    CHECK(local->write(frame, *thisValue->read(frame, constants)));
    CHECK(__builtin_cheri_equal_exact(local->read(frame, constants)->asCell(), restricted));
    CHECK(secondLocal->write(frame, *constant32->read(frame, constants)));
    CHECK(__builtin_cheri_equal_exact(secondLocal->read(frame, constants)->asCell(), restricted));
    CHECK(!constant->write(frame, JSValue(3)));
    CHECK(__builtin_cheri_equal_exact(constant->read(frame, constants)->asCell(), restricted));
    CHECK(constant16->read(frame, constants)->asInt32() == 42);
    CHECK(!constant16->read(frame, {}));
    CHECK(!Operand::decode(std::array<uint8_t, 1> { 4 }, Width::Narrow));
    CHECK(!Operand::decode(std::array<uint8_t, 1> { 0 }, Width::Wide16));
    CHECK(!Operand::decode(std::array<uint8_t, 4> { 0xff, 0xff, 0xff, 0x3f }, Width::Wide32));
    auto distantLocal = Operand::decode(std::array<uint8_t, 4> { 0, 0, 0, 0x80 }, Width::Wide32);
    CHECK(distantLocal && !distantLocal->read(frame, constants) && !distantLocal->write(frame, JSValue(9)));
    CHECK(stack.walk([&](const CallFrame&, size_t) {
        return !thisValue->write(frame, JSValue(cell)) && !frame.writeValueRegister(calleeSlot, JSValue(cell));
    }) == PurecapWalkResult::Complete);
    std::puts("newlib JSC bytecode operands resolve typed frame slots");
    return 1;
}

static int TestVarargsDestination(JSCell* restricted)
{
    PurecapFrameStack stack;
    const std::array sourceValues { JSValue(11), JSValue(restricted), JSValue(27) };
    CHECK(stack.push(jsUndefined(), sourceValues, 0));
    const auto* source = stack.top();

    const std::array destinationValues { JSValue(19), JSValue(2), JSValue(3) };
    CHECK(stack.push(jsUndefined(), destinationValues, 0));
    auto* destination = stack.top();
    CHECK(destination->replaceForwardedArguments(*source));
    CHECK(destination->argumentCountIncludingThis() == 3 && destination->thisValue().asInt32() == 19);
    CHECK(__builtin_cheri_equal_exact(destination->argument(0).asCell(), restricted));
    CHECK(destination->argument(1).asInt32() == 27 && source->thisValue().asInt32() == 11);

    const std::array replacement { JSValue(restricted) };
    CHECK(destination->replaceArguments(replacement));
    CHECK(destination->argumentCountIncludingThis() == 2 && destination->argument(1).isUndefined());
    CHECK(destination->setArgumentCountIncludingThis(3) && destination->argument(1).isEmpty());
    CHECK(!destination->replaceArguments(sourceValues));
    CHECK(destination->argumentCountIncludingThis() == 3 && destination->argument(1).isEmpty());
    CHECK(stack.walk([&](const CallFrame&, size_t) {
        return !destination->replaceArguments(replacement) && !destination->replaceForwardedArguments(*source);
    }) == PurecapWalkResult::Complete);
    CHECK(destination->replaceArguments({}) && destination->argumentCountIncludingThis() == 1);
    CHECK(destination->thisValue().asInt32() == 19);

    std::puts("newlib JSC varargs destinations preserve typed arguments");
    return 1;
}

static int TestCalleeReservation(JSCell* restricted)
{
    CallFrame* publishedTop = nullptr;
    PurecapFrameStack stack(&publishedTop);
    CHECK(!stack.reserveCallee(jsUndefined(), 1, 0));
    const std::array parentArguments { JSValue(19) };
    CHECK(stack.push(jsUndefined(), parentArguments, 0));
    const auto* parent = stack.top();
    CHECK(!stack.reserveCallee(jsUndefined(), 0, 0));
    CHECK(!stack.reserveCallee(jsUndefined(), SIZE_MAX, 0));
    CHECK(stack.top() == parent && stack.size() == 1);

    auto* pending = stack.reserveCallee(jsUndefined(), 3, 1, PC, nullptr, 17);
    CHECK(pending && pending->argumentCapacityIncludingThis() == 3);
    CHECK(!stack.top()->reserveVarargsCallee(3));
    CHECK(pending->argumentCountIncludingThis() == 1 && pending->thisValue().isUndefined());
    CHECK(stack.top() == parent && publishedTop == parent && stack.size() == 1 && !pending->callerFrame());
    CHECK(!stack.reserveCallee(jsUndefined(), 1, 0) && !stack.pop());
    CHECK(!stack.push(jsUndefined(), parentArguments, 0));

    const std::array pendingArguments { JSValue(restricted), JSValue(27) };
    CHECK(pending->replaceArguments(pendingArguments));
    unsigned liveFrames = 0;
    CHECK(stack.walk([&](const CallFrame& frame, size_t depth) {
        ++liveFrames;
        return &frame == parent && depth == 0;
    }) == PurecapWalkResult::Complete);
    CHECK(liveFrames == 1);
    unsigned pendingRoots = 0;
    CHECK(StackVisitor::visitValueCells(stack, [&](JSCell* value, const CallFrame& frame,
        size_t depth, StackVisitor::ValueSlot slot, size_t index) {
        ++pendingRoots;
        return &frame == pending && depth == 1 && slot == StackVisitor::ValueSlot::Argument
            && index == 0 && __builtin_cheri_equal_exact(value, restricted)
            && !stack.commitCallee() && !stack.discardCallee();
    }) == PurecapWalkResult::Complete);
    CHECK(pendingRoots == 1 && stack.discardCallee());
    CHECK(stack.top() == parent && stack.size() == 1 && !stack.commitCallee());

    auto* varargs = stack.top()->reserveVarargsCallee(3);
    CHECK(varargs && varargs->argumentCapacityIncludingThis() == 3);
    CHECK(__builtin_cheri_equal_exact(stack.top()->reserveVarargsCallee(3), varargs));
    CHECK(!stack.top()->reserveVarargsCallee(2) && !varargs->reserveVarargsCallee(3));
    CHECK(__builtin_cheri_equal_exact(publishedTop, parent) && stack.discardCallee());

    pending = stack.reserveCallee(jsUndefined(), 3, 0, PC, nullptr, 17);
    CHECK(pending && pending->replaceArguments(pendingArguments));
    CHECK(stack.commitCallee() && stack.top() == pending && stack.size() == 2);
    CHECK(__builtin_cheri_equal_exact(publishedTop, pending));
    CHECK(!pending->callerFrame()->reserveVarargsCallee(3));
    CHECK(pending->callerFrame() == parent && pending->callSiteAsRawBits() == 17);
    CHECK(__builtin_cheri_equal_exact(pending->argument(0).asCell(), restricted));
    CHECK(stack.pop() && stack.top() == parent && stack.size() == 1);
    CHECK(__builtin_cheri_equal_exact(publishedTop, parent));
    CHECK(stack.pop() && !publishedTop);
    std::puts("newlib JSC pending callee frames support commit discard and root tracing");
    return 1;
}

static int TestCLoopHostCall(JSCell* restricted)
{
    using namespace JSC::LLInt;
    using Status = PurecapExecutionStatus;
    constexpr auto byte = [](PurecapOpcode opcode) { return static_cast<uint8_t>(opcode); };
    auto code = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_mov), 0xfe, 5,
        byte(PurecapOpcode::op_mov), 0xff, 6,
        byte(PurecapOpcode::op_call), 0xfd, FirstConstantRegisterIndex8, 2, 7, 0, 0,
        byte(PurecapOpcode::op_ret), 0xfd
    });
    const std::array arguments { JSValue(19), JSValue(restricted) };
    const std::array constants { Register(JSValue(restricted)) };
    struct State {
        JSCell* expected;
        unsigned calls { 0 };
        bool fail { false };
    } state { restricted };
    PurecapHostCall entry {
        [](void* context, const CallFrame& callee) -> std::optional<JSValue> {
            auto& state = *static_cast<State*>(context);
            ++state.calls;
            if (state.fail || !callee.callerFrame() || callee.argumentCountIncludingThis() != 2
                || !callee.thisValue().isInt32() || callee.thisValue().asInt32() != 19
                || !__builtin_cheri_equal_exact(callee.callee().asCell(), state.expected)
                || !__builtin_cheri_equal_exact(callee.argument(0).asCell(), state.expected))
                return std::nullopt;
            return callee.argument(0);
        }, &state
    };
    auto run = [&](PurecapSafepoint safepoint = {}) {
        return executePurecapSlice(code, arguments, 3, constants, 0, 100, {}, safepoint, entry);
    };
    auto result = run();
    CHECK(result.status == Status::Returned && result.value && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), restricted) && state.calls == 1);
    PurecapSafepoint stopBeforeCall {
        [](void*, size_t offset, const PurecapExecutionRoots&) { return offset != 6; }
    };
    CHECK(run(stopBeforeCall).status == Status::Interrupted && state.calls == 1);
    state.fail = true;
    CHECK(run().status == Status::CallFailed && state.calls == 2);
    code[7] = FirstConstantRegisterIndex8;
    CHECK(run().status == Status::InvalidOperand && state.calls == 2);
    code[7] = 0xfd;
    code[9] = 3;
    CHECK(run().status == Status::InvalidOperand && state.calls == 2);
    CHECK(executePurecapSlice(code, arguments, 3, constants).status == Status::UnsupportedOpcode);
    auto statement = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_mov), 0xfe, 5,
        byte(PurecapOpcode::op_mov), 0xff, 6,
        byte(PurecapOpcode::op_call_ignore_result), FirstConstantRegisterIndex8, 2, 7, 0,
        byte(PurecapOpcode::op_ret), 0xfe
    });
    state.fail = false;
    result = executePurecapSlice(statement, arguments, 2, constants, 0, 100, {}, {}, entry);
    CHECK(result.status == Status::Returned && result.value && result.value->asInt32() == 19 && state.calls == 3);
    statement[8] = 0;
    CHECK(executePurecapSlice(statement, arguments, 2, constants, 0, 100, {}, {}, entry).status == Status::InvalidOperand);
    CHECK(state.calls == 3);
    std::puts("newlib JSC C-loop host calls activate and release typed callee frames");
    return 1;
}

static int TestCLoopBytecodeCall(JSCell* callee, JSCell* calleeConstant)
{
    using namespace JSC::LLInt;
    using Status = PurecapExecutionStatus;
    constexpr auto byte = [](PurecapOpcode opcode) { return static_cast<uint8_t>(opcode); };
    constexpr auto caller = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_mov), 0xfe, 5,
        byte(PurecapOpcode::op_mov), 0xff, 6,
        byte(PurecapOpcode::op_call), 0xfd, FirstConstantRegisterIndex8, 2, 7, 0, 0,
        byte(PurecapOpcode::op_ret), 0xfd
    });
    constexpr auto body = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_add), 0xff, 6, FirstConstantRegisterIndex8 + 1, 0, 0,
        byte(PurecapOpcode::op_ret), 0xff
    });
    const std::array arguments { JSValue(19), JSValue(4) };
    const std::array callerConstants { Register(JSValue(callee)) };
    const std::array calleeConstants { Register(JSValue(calleeConstant)), Register(JSValue(7)) };
    struct State {
        JSCell* callee;
        JSCell* calleeConstant;
        PurecapBytecodeFunction function;
        bool sawBothPools { false };
    } state { callee, calleeConstant, { body, calleeConstants, {}, 1, 0 } };
    PurecapBytecodeCalls resolver {
        [](void* opaque, JSCell* cell) -> const PurecapBytecodeFunction* {
            auto& state = *static_cast<State*>(opaque);
            return __builtin_cheri_equal_exact(cell, state.callee) ? &state.function : nullptr;
        }, &state
    };
    PurecapSafepoint safepoint {
        [](void* opaque, size_t, const PurecapExecutionRoots& roots) {
            auto& state = *static_cast<State*>(opaque);
            unsigned callerRoots = 0;
            unsigned calleeRoots = 0;
            auto result = roots.visit([&](JSCell* cell) {
                callerRoots += __builtin_cheri_equal_exact(cell, state.callee);
                calleeRoots += __builtin_cheri_equal_exact(cell, state.calleeConstant);
                return true;
            });
            if (calleeRoots)
                state.sawBothPools = callerRoots >= 2;
            return result == PurecapWalkResult::Complete;
        }, &state
    };
    auto run = [&](size_t budget) {
        return executePurecapSlice(caller, arguments, 3, callerConstants, 0, budget, {}, safepoint, {}, resolver);
    };
    auto result = run(100);
    CHECK(result.status == Status::Returned && result.value && result.value->asInt32() == 11);
    CHECK(state.sawBothPools);
    CHECK(run(4).status == Status::InstructionLimit);
    const std::array<uint8_t, 2> readMissingArgument { byte(PurecapOpcode::op_ret), 7 };
    state.function.formalParametersIncludingThis = 6;
    state.function.code = readMissingArgument;
    result = run(100);
    CHECK(result.status == Status::Returned && result.value->isUndefined());
    state.function.code = std::span(body).first(2);
    CHECK(run(100).status == Status::Truncated);
    constexpr auto unsupportedBody = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_strcat), 0xff, 0xff, 1
    });
    state.function.code = unsupportedBody;
    result = run(100);
    CHECK(result.status == Status::UnsupportedOpcode && result.offset == 0);
    CHECK(result.unsupportedOpcode == PurecapOpcode::op_strcat);
    auto savedResolver = resolver;
    resolver.resolve = nullptr;
    resolver.prepare = [](void* opaque, JSCell* cell, PurecapLinkedCode& linked, const PurecapBytecodeFunction*& target) {
        auto& state = *static_cast<State*>(opaque);
        if (!__builtin_cheri_equal_exact(cell, state.callee))
            return false;
        linked.function = state.function;
        target = &linked.function;
        return true;
    };
    result = run(100);
    CHECK(result.status == Status::UnsupportedOpcode && result.offset == 0);
    CHECK(result.unsupportedOpcode == PurecapOpcode::op_strcat);
    state.function = { body, calleeConstants, {}, 1, 0 };
    result = run(100);
    CHECK(result.status == Status::Returned && result.value && result.value->asInt32() == 11);
    resolver = savedResolver;
    std::puts("newlib JSC prepared calls preserve child opcode diagnostics");

    auto computedRead = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_get_by_val), 0xff, FirstConstantRegisterIndex8, 6, 0, 0,
        byte(PurecapOpcode::op_ret), 0xff
    });
    PurecapPropertyAccess properties {
        &state, 0, nullptr,
        [](void* context, size_t offset, PurecapOpcode opcode, JSValue base, JSValue key) -> JSValue {
            auto& state = *static_cast<State*>(context);
            if (offset || opcode != PurecapOpcode::op_get_by_val || !base.isCell()
                || !__builtin_cheri_equal_exact(base.asCell(), state.calleeConstant)
                || !key.isInt32() || key.asInt32() != 4)
                return { };
            return base;
        }
    };
    state.function = { computedRead, calleeConstants, {}, 1, 0, {}, 0, &properties };
    result = run(100);
    CHECK(result.status == Status::Returned && result.value && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), calleeConstant));
    computedRead[3] = FirstConstantRegisterIndex8 + 2;
    CHECK(run(100).status == Status::InvalidOperand);
    std::puts("newlib JSC computed reads validate keys and preserve capabilities");

    auto computedWrite = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_put_by_val), FirstConstantRegisterIndex8, 6, 5, 0, 0,
        byte(PurecapOpcode::op_ret), 5
    });
    state.function.code = computedWrite;
    result = run(100);
    CHECK(result.status == Status::UnsupportedOpcode && result.unsupportedOpcode == PurecapOpcode::op_put_by_val);
    struct WriteState {
        JSCell* expectedBase;
        unsigned writes { 0 };
        PurecapOpcode expectedOpcode { PurecapOpcode::op_put_by_val };
    } writeState { calleeConstant };
    properties.context = &writeState;
    properties.putByVal = [](void* context, size_t offset, PurecapOpcode opcode, JSValue base, JSValue key, JSValue value) {
        auto& state = *static_cast<WriteState*>(context);
        ++state.writes;
        return !offset && opcode == state.expectedOpcode && base.isCell() && __builtin_cheri_equal_exact(base.asCell(), state.expectedBase)
            && key.isInt32() && key.asInt32() == 4 && value.isInt32() && value.asInt32() == 19;
    };
    result = run(100);
    CHECK(result.status == Status::Returned && result.value && result.value->asInt32() == 19);
    for (unsigned index = 1; index <= 3; ++index) {
        auto original = computedWrite[index];
        computedWrite[index] = FirstConstantRegisterIndex8 + 2;
        CHECK(run(100).status == Status::InvalidOperand);
        computedWrite[index] = original;
    }
    CHECK(writeState.writes == 1);
    computedWrite[3] = 6;
    CHECK(run(100).status == Status::CallFailed && writeState.writes == 2);
    std::puts("newlib JSC computed writes validate operands before dispatch");

    computedWrite[0] = byte(PurecapOpcode::op_put_by_val_direct);
    computedWrite[3] = 5;
    writeState.expectedOpcode = PurecapOpcode::op_put_by_val_direct;
    CHECK(run(100).status == Status::Returned && writeState.writes == 3);
    computedWrite[2] = FirstConstantRegisterIndex8 + 2;
    CHECK(run(100).status == Status::InvalidOperand && writeState.writes == 3);
    auto keyBody = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_to_property_key), 0xff, 6,
        byte(PurecapOpcode::op_ret), 0xff
    });
    state.function.code = keyBody;
    properties.access = [](void* context, size_t offset, PurecapOpcode opcode, JSValue input, JSValue) -> JSValue {
        if (offset || !input.isInt32() || input.asInt32() != 4)
            return { };
        if (opcode == PurecapOpcode::op_to_property_key)
            return JSValue(static_cast<WriteState*>(context)->expectedBase);
        return opcode == PurecapOpcode::op_to_property_key_or_number ? input : JSValue();
    };
    result = run(100);
    CHECK(result.status == Status::Returned && result.value && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), calleeConstant));
    keyBody[0] = byte(PurecapOpcode::op_to_property_key_or_number);
    result = run(100);
    CHECK(result.status == Status::Returned && result.value && result.value->isInt32() && result.value->asInt32() == 4);
    std::puts("newlib JSC computed literal keys use direct property definitions");

    auto arrayBody = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_mov), 0xff, 5,
        byte(PurecapOpcode::op_mov), 0xfe, 6,
        byte(PurecapOpcode::op_new_array), 0xff, 0xff, 2, 0, 0,
        byte(PurecapOpcode::op_ret), 0xff
    });
    state.function = { arrayBody, calleeConstants, {}, 2, 0, {}, 0, &properties };
    result = run(100);
    CHECK(result.status == Status::UnsupportedOpcode && result.unsupportedOpcode == PurecapOpcode::op_new_array);
    properties.context = &state;
    properties.newArray = [](void* context, size_t offset, const CallFrame& frame, size_t first, unsigned count) -> JSValue {
        auto& state = *static_cast<State*>(context);
        if (offset != 6 || first || (count && count != 2))
            return { };
        if (count) {
            auto a = frame.local(first);
            auto b = frame.local(first + 1);
            if (!a || !a->isInt32() || a->asInt32() != 19 || !b || !b->isInt32() || b->asInt32() != 4)
                return { };
        }
        return JSValue(state.calleeConstant);
    };
    result = run(100);
    CHECK(result.status == Status::Returned && result.value && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), calleeConstant));
    arrayBody[9] = 3;
    CHECK(run(100).status == Status::InvalidOperand);
    arrayBody[8] = 0;
    arrayBody[9] = 1;
    CHECK(run(100).status == Status::InvalidOperand);
    arrayBody[9] = 0;
    CHECK(run(100).status == Status::Returned);
    std::puts("newlib JSC array literals validate local ranges and preserve element order");

    auto bufferedBody = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_mov), 0xff, FirstConstantRegisterIndex8,
        byte(PurecapOpcode::op_new_array_buffer), 0xff, FirstConstantRegisterIndex8, 0, 0,
        byte(PurecapOpcode::op_ret), 0xff
    });
    properties.access = [](void* context, size_t offset, PurecapOpcode opcode, JSValue buffer, JSValue) -> JSValue {
        auto& state = *static_cast<State*>(context);
        if (offset != 3 || opcode != PurecapOpcode::op_new_array_buffer || !buffer.isCell()
            || !__builtin_cheri_equal_exact(buffer.asCell(), state.calleeConstant))
            return { };
        return JSValue(state.callee);
    };
    state.function.code = bufferedBody;
    result = run(100);
    CHECK(result.status == Status::Returned && result.value && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), callee));
    // A local holding the same cell is not a valid immutable constant operand.
    bufferedBody[5] = 0xff;
    CHECK(run(100).status == Status::InvalidOperand);
    bufferedBody[5] = FirstConstantRegisterIndex8 + 1;
    CHECK(run(100).status == Status::InvalidOperand);
    bufferedBody[5] = FirstConstantRegisterIndex8 + 2;
    CHECK(run(100).status == Status::InvalidOperand);
    std::puts("newlib JSC buffered arrays require constant cell operands");

    auto spreadBody = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_spread), 0xff, FirstConstantRegisterIndex8,
        byte(PurecapOpcode::op_new_array_with_spread), 0xff, 0xff, 1, 0,
        byte(PurecapOpcode::op_ret), 0xff
    });
    state.function.code = spreadBody;
    properties.access = [](void* context, size_t offset, PurecapOpcode opcode, JSValue input, JSValue) -> JSValue {
        auto& state = *static_cast<State*>(context);
        if (offset || opcode != PurecapOpcode::op_spread || !input.isCell()
            || !__builtin_cheri_equal_exact(input.asCell(), state.calleeConstant))
            return { };
        return JSValue(state.callee);
    };
    result = run(100);
    CHECK(result.status == Status::UnsupportedOpcode && result.unsupportedOpcode == PurecapOpcode::op_new_array_with_spread);
    properties.newArrayWithSpread = [](void* context, size_t offset, const CallFrame& frame, size_t first, unsigned count) -> JSValue {
        auto& state = *static_cast<State*>(context);
        auto buffer = frame.local(first);
        if (offset != 3 || first || count != 1 || !buffer || !buffer->isCell()
            || !__builtin_cheri_equal_exact(buffer->asCell(), state.callee))
            return { };
        return JSValue(state.calleeConstant);
    };
    result = run(100);
    CHECK(result.status == Status::Returned && result.value && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), calleeConstant));
    spreadBody[6] = 0;
    CHECK(run(100).status == Status::InvalidOperand);
    spreadBody[6] = 3;
    CHECK(run(100).status == Status::InvalidOperand);
    std::puts("newlib JSC spread preserves the buffer and checks source ranges");

    auto singleCall = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_call_varargs), 0xff, FirstConstantRegisterIndex8, 5, FirstConstantRegisterIndex8, 0xfe, 0, 0, 0,
        byte(PurecapOpcode::op_ret), 0xff
    });
    state.function.code = singleCall;
    PurecapHostCall spreadHost {
        [](void* context, const CallFrame& child) -> std::optional<JSValue> {
            auto& state = *static_cast<State*>(context);
            if (child.argumentCountIncludingThis() != 3 || !child.thisValue().isInt32() || child.thisValue().asInt32() != 19
                || !child.argument(0).isInt32() || child.argument(0).asInt32() != 4 || !child.argument(1).isCell()
                || !__builtin_cheri_equal_exact(child.argument(1).asCell(), state.callee))
                return std::nullopt;
            return child.argument(1);
        }, &state
    };
    auto runSpread = [&] {
        return executePurecapSlice(caller, arguments, 3, callerConstants, 0, 100, {}, safepoint, spreadHost, resolver);
    };
    CHECK(runSpread().status == Status::UnsupportedOpcode);
    properties.spreadArguments = [](void* context, size_t offset, const CallFrame& frame, size_t first,
        unsigned count, JSValue buffer, Vector<JSValue, 8>& values) {
        auto& state = *static_cast<State*>(context);
        if (count) {
            auto local = frame.local(first);
            if (offset != 3 || first || count != 1 || !local || !local->isInt32() || local->asInt32() != 4)
                return false;
        } else if (offset || !buffer.isCell() || !__builtin_cheri_equal_exact(buffer.asCell(), state.calleeConstant))
            return false;
        values = Vector<JSValue, 8> { JSValue(4), JSValue(state.callee) };
        return true;
    };
    CHECK(runSpread().status == Status::Returned);
    singleCall[6] = 1;
    CHECK(runSpread().status == Status::InvalidOperand);
    auto mixedCall = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_mov), 0xff, 6,
        byte(PurecapOpcode::op_call_varargs_with_spread), 0xff, FirstConstantRegisterIndex8, 5, 0xfe, 0xff, 1, 0, 0, 0,
        byte(PurecapOpcode::op_ret), 0xff
    });
    state.function.code = mixedCall;
    CHECK(runSpread().status == Status::Returned);
    mixedCall[9] = 3;
    CHECK(runSpread().status == Status::InvalidOperand);
    std::puts("newlib JSC spread calls preserve receivers and argument capabilities");

    auto objectBody = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_new_object), 0xff, 2, 0,
        byte(PurecapOpcode::op_ret), 0xff
    });
    state.function.code = objectBody;
    state.function.properties = nullptr;
    result = run(100);
    CHECK(result.status == Status::UnsupportedOpcode && result.unsupportedOpcode == PurecapOpcode::op_new_object);
    struct ObjectState {
        JSCell* object;
        unsigned allocations { 0 };
    } objectState { calleeConstant };
    PurecapPropertyAccess objectAccess {
        &objectState, 0, nullptr,
        [](void* context, size_t offset, PurecapOpcode opcode, JSValue base, JSValue value) -> JSValue {
            auto& state = *static_cast<ObjectState*>(context);
            ++state.allocations;
            if (offset || opcode != PurecapOpcode::op_new_object || !base.isUndefined() || !value.isUndefined())
                return { };
            return state.object ? JSValue(state.object) : jsUndefined();
        }
    };
    state.function.properties = &objectAccess;
    result = run(100);
    CHECK(result.status == Status::Returned && result.value && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), calleeConstant));
    objectBody[1] = FirstConstantRegisterIndex8;
    CHECK(run(100).status == Status::InvalidOperand && objectState.allocations == 1);
    objectBody[1] = 0xff;
    objectState.object = nullptr;
    CHECK(run(100).status == Status::CallFailed && objectState.allocations == 2);
    std::puts("newlib JSC object literals validate destinations before allocation");

    // The receiver and the resolved function must retain distinct capabilities.
    const std::array accessorConstants { Register(JSValue(calleeConstant)), Register(JSValue(7)), Register(JSValue(callee)) };
    constexpr uint8_t receiverIndex = FirstConstantRegisterIndex8 + 2;
    state.function.constants = accessorConstants;
    struct FunctionState {
        JSCell* scope;
        JSCell* function;
        PurecapOpcode expected;
        unsigned calls { 0 };
    } creation { callee, calleeConstant, PurecapOpcode::op_new_func };
    PurecapPropertyAccess functionAccess {
        &creation, 0, nullptr,
        [](void* context, size_t offset, PurecapOpcode opcode, JSValue scope, JSValue) -> JSValue {
            auto& creation = *static_cast<FunctionState*>(context);
            ++creation.calls;
            if (offset || opcode != creation.expected || !scope.isCell()
                || !__builtin_cheri_equal_exact(scope.asCell(), creation.scope))
                return { };
            return creation.function ? JSValue(creation.function) : jsUndefined();
        }
    };
    auto functionBody = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_new_func), 0xff, receiverIndex, 0,
        byte(PurecapOpcode::op_ret), 0xff
    });
    state.function.properties = &functionAccess;
    state.function.code = functionBody;
    for (auto opcode : { PurecapOpcode::op_new_func, PurecapOpcode::op_new_func_exp }) {
        creation.expected = opcode;
        functionBody[0] = byte(opcode);
        result = run(100);
        CHECK(result.status == Status::Returned && result.value && result.value->isCell());
        CHECK(__builtin_cheri_equal_exact(result.value->asCell(), calleeConstant));
    }
    functionBody[0] = byte(PurecapOpcode::op_new_func);
    creation.expected = PurecapOpcode::op_new_func;
    functionBody[1] = FirstConstantRegisterIndex8;
    CHECK(run(100).status == Status::InvalidOperand);
    functionBody[1] = 0xff;
    functionBody[2] = FirstConstantRegisterIndex8 + 1;
    CHECK(run(100).status == Status::InvalidOperand);
    functionBody[2] = receiverIndex;
    state.function.code = std::span(functionBody).first(3);
    CHECK(run(100).status == Status::Truncated && creation.calls == 2);
    state.function.code = functionBody;
    creation.function = nullptr;
    CHECK(run(100).status == Status::CallFailed && creation.calls == 3);
    state.function.properties = nullptr;
    CHECK(run(100).status == Status::UnsupportedOpcode);
    std::puts("newlib JSC function declarations and expressions preserve lexical scope capabilities");

    auto typeBody = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_typeof), 0xff, receiverIndex,
        byte(PurecapOpcode::op_ret), 0xff
    });
    state.function.code = typeBody;
    PurecapPropertyAccess typeAccess {
        &state, 0, nullptr,
        [](void* context, size_t offset, PurecapOpcode opcode, JSValue base, JSValue) -> JSValue {
            auto& state = *static_cast<State*>(context);
            if (offset || !base.isCell() || !__builtin_cheri_equal_exact(base.asCell(), state.callee))
                return { };
            if (opcode == PurecapOpcode::op_typeof)
                return JSValue(state.calleeConstant);
            return jsBoolean(opcode == PurecapOpcode::op_typeof_is_function
                || opcode == PurecapOpcode::op_is_cell_with_type
                || opcode == PurecapOpcode::op_is_object || opcode == PurecapOpcode::op_is_callable);
        }
    };
    state.function.properties = &typeAccess;
    result = run(100);
    CHECK(result.status == Status::Returned && result.value && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), calleeConstant));
    for (auto opcode : { PurecapOpcode::op_typeof_is_function, PurecapOpcode::op_typeof_is_object,
             PurecapOpcode::op_typeof_is_undefined, PurecapOpcode::op_is_object,
             PurecapOpcode::op_is_callable, PurecapOpcode::op_is_constructor }) {
        typeBody[0] = byte(opcode);
        result = run(100);
        CHECK(result.status == Status::Returned && result.value && result.value->isBoolean());
        CHECK(result.value->asBoolean() == (opcode == PurecapOpcode::op_typeof_is_function
            || opcode == PurecapOpcode::op_is_object || opcode == PurecapOpcode::op_is_callable));
    }
    typeBody[1] = FirstConstantRegisterIndex8;
    CHECK(run(100).status == Status::InvalidOperand);
    auto cellTypeBody = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_is_cell_with_type), 0xff, receiverIndex, 0,
        byte(PurecapOpcode::op_ret), 0xff
    });
    state.function.code = std::span(cellTypeBody).first(3);
    CHECK(run(100).status == Status::Truncated);
    state.function.code = cellTypeBody;
    result = run(100);
    CHECK(result.status == Status::Returned && result.value && result.value->isBoolean() && result.value->asBoolean());
    cellTypeBody[2] = receiverIndex + 1;
    CHECK(run(100).status == Status::InvalidOperand);
    cellTypeBody[2] = receiverIndex;
    state.function.properties = nullptr;
    CHECK(run(100).status == Status::UnsupportedOpcode);
    std::puts("newlib JSC cell type checks validate operands before linked dispatch");
    auto regexpBody = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_new_reg_exp), 0xff, receiverIndex,
        byte(PurecapOpcode::op_ret), 0xff
    });
    state.function.code = regexpBody;
    CHECK(run(100).status == Status::UnsupportedOpcode);
    ObjectState regexpState { calleeConstant };
    PurecapPropertyAccess regexpAccess {
        &regexpState, 0, nullptr,
        [](void* context, size_t offset, PurecapOpcode opcode, JSValue pattern, JSValue) -> JSValue {
            auto& factory = *static_cast<ObjectState*>(context);
            ++factory.allocations;
            if (offset || opcode != PurecapOpcode::op_new_reg_exp || !pattern.isCell())
                return { };
            return factory.object ? JSValue(factory.object) : jsUndefined();
        }
    };
    state.function.properties = &regexpAccess;
    regexpBody[1] = FirstConstantRegisterIndex8;
    CHECK(run(100).status == Status::InvalidOperand);
    regexpBody[1] = 0xff;
    regexpBody[2] = FirstConstantRegisterIndex8 + 1;
    CHECK(run(100).status == Status::InvalidOperand && !regexpState.allocations);
    regexpBody[2] = receiverIndex;
    result = run(100);
    CHECK(result.status == Status::Returned && result.value && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), calleeConstant));
    regexpState.object = nullptr;
    CHECK(run(100).status == Status::CallFailed && regexpState.allocations == 2);
    std::puts("newlib JSC regexp literals validate constants and allocation results");
    // These capabilities share an address but have different permissions.
    JSValue comparison = jsBoolean(true);
    PurecapPropertyAccess equalityAccess {
        &comparison, 0, nullptr,
        [](void* context, size_t offset, PurecapOpcode opcode, JSValue left, JSValue right) -> JSValue {
            if (offset || opcode != PurecapOpcode::op_stricteq || !left.isCell() || !right.isCell()
                || __builtin_cheri_equal_exact(left.asCell(), right.asCell()))
                return { };
            return *static_cast<JSValue*>(context);
        }
    };
    state.function.properties = &equalityAccess;
    auto equalityBody = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_stricteq), 0xff, receiverIndex, FirstConstantRegisterIndex8,
        byte(PurecapOpcode::op_ret), 0xff
    });
    state.function.code = equalityBody;
    result = run(100);
    CHECK(result.status == Status::Returned && result.value && result.value->isBoolean() && result.value->asBoolean());
    equalityBody[0] = byte(PurecapOpcode::op_nstricteq);
    result = run(100);
    CHECK(result.status == Status::Returned && result.value && result.value->isBoolean() && !result.value->asBoolean());
    comparison = jsUndefined();
    CHECK(run(100).status == Status::CallFailed);
    auto equalityJump = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_jstricteq), receiverIndex, FirstConstantRegisterIndex8, 6,
        byte(PurecapOpcode::op_ret), receiverIndex,
        byte(PurecapOpcode::op_ret), FirstConstantRegisterIndex8
    });
    state.function.code = equalityJump;
    CHECK(run(100).status == Status::CallFailed);
    comparison = jsBoolean(false);
    result = run(100);
    CHECK(result.status == Status::Returned && result.value && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), callee));
    equalityJump[0] = byte(PurecapOpcode::op_jnstricteq);
    result = run(100);
    CHECK(result.status == Status::Returned && result.value && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), calleeConstant));
    std::puts("newlib JSC linked strict equality handles cell results and branches");
    equalityAccess.access = [](void*, size_t offset, PurecapOpcode opcode, JSValue left, JSValue right) -> JSValue {
        if (offset || opcode != PurecapOpcode::op_eq || !left.isCell())
            return { };
        if (right.isNull())
            return jsBoolean(false);
        if (right.isInt32() && right.asInt32() == 7)
            return jsBoolean(true);
        return { };
    };
    equalityBody[0] = byte(PurecapOpcode::op_eq);
    equalityBody[3] = FirstConstantRegisterIndex8 + 1;
    state.function.code = equalityBody;
    result = run(100);
    CHECK(result.status == Status::Returned && result.value && result.value->isBoolean() && result.value->asBoolean());
    equalityBody[0] = byte(PurecapOpcode::op_neq);
    result = run(100);
    CHECK(result.status == Status::Returned && result.value && result.value->isBoolean() && !result.value->asBoolean());
    equalityJump[0] = byte(PurecapOpcode::op_jeq);
    equalityJump[2] = FirstConstantRegisterIndex8 + 1;
    state.function.code = equalityJump;
    result = run(100);
    CHECK(result.status == Status::Returned && result.value && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), calleeConstant));
    auto nullBody = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_neq_null), 0xff, receiverIndex,
        byte(PurecapOpcode::op_ret), 0xff
    });
    state.function.code = nullBody;
    result = run(100);
    CHECK(result.status == Status::Returned && result.value && result.value->isBoolean() && result.value->asBoolean());
    equalityAccess.access = nullptr;
    CHECK(run(100).status == Status::UnsupportedValueType);
    std::puts("newlib JSC abstract equality dispatches cell and null comparisons");
    // Use the two distinct capabilities as stand-ins for truthy and falsy cells.
    PurecapPropertyAccess truthAccess { &state, 0, nullptr, nullptr };
    auto negateCell = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_not), 0xff, receiverIndex,
        byte(PurecapOpcode::op_ret), 0xff
    });
    state.function.properties = &truthAccess;
    state.function.code = negateCell;
    CHECK(run(100).status == Status::UnsupportedValueType);
    truthAccess.cellToBoolean = [](void* context, JSValue value) -> bool {
        return value.isCell() && __builtin_cheri_equal_exact(value.asCell(), static_cast<State*>(context)->callee);
    };
    result = run(100);
    CHECK(result.status == Status::Returned && result.value && result.value->isFalse());
    negateCell[2] = FirstConstantRegisterIndex8;
    result = run(100);
    CHECK(result.status == Status::Returned && result.value && result.value->isTrue());
    auto truthJump = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_jtrue), receiverIndex, 5,
        byte(PurecapOpcode::op_ret), receiverIndex,
        byte(PurecapOpcode::op_ret), FirstConstantRegisterIndex8
    });
    state.function.code = truthJump;
    for (auto opcode : { PurecapOpcode::op_jtrue, PurecapOpcode::op_jfalse }) {
        truthJump[0] = byte(opcode);
        for (auto source : { receiverIndex, static_cast<uint8_t>(FirstConstantRegisterIndex8) }) {
            truthJump[1] = source;
            result = run(100);
            bool taken = (opcode == PurecapOpcode::op_jtrue) == (source == receiverIndex);
            CHECK(result.status == Status::Returned && result.value && result.value->isCell());
            CHECK(__builtin_cheri_equal_exact(result.value->asCell(), taken ? calleeConstant : callee));
        }
    }
    std::puts("newlib JSC linked cell truthiness drives negation and conditional jumps");
    struct RelationalState {
        State* owner;
        PurecapOpcode expectedOp;
        JSValue result;
        JSCell* thrown { nullptr };
        size_t calls { 0 };
        JSCell* left { nullptr };
        JSCell* right { nullptr };
    } relState { &state, PurecapOpcode::op_less, jsBoolean(true), nullptr, 0, callee, calleeConstant };
    PurecapPropertyAccess relAccess {
        &relState, 0, nullptr,
        [](void* context, size_t offset, PurecapOpcode opcode, JSValue left, JSValue right) -> JSValue {
            auto& s = *static_cast<RelationalState*>(context);
            ++s.calls;
            if (offset || opcode != s.expectedOp || !left.isCell() || !right.isCell()
                || !__builtin_cheri_equal_exact(left.asCell(), s.left)
                || !__builtin_cheri_equal_exact(right.asCell(), s.right))
                return { };
            return s.result;
        }
    };
    state.function.properties = &relAccess;
    auto relBody = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_less), 0xff, receiverIndex, FirstConstantRegisterIndex8,
        byte(PurecapOpcode::op_ret), 0xff
    });
    state.function.code = relBody;
    for (auto opcode : { PurecapOpcode::op_less, PurecapOpcode::op_lesseq, PurecapOpcode::op_greater, PurecapOpcode::op_greatereq }) {
        relBody[0] = byte(opcode);
        relState.expectedOp = opcode;
        relState.result = jsBoolean(true);
        result = run(100);
        CHECK(result.status == Status::Returned && result.value && result.value->isTrue());
        relState.result = jsBoolean(false);
        result = run(100);
        CHECK(result.status == Status::Returned && result.value && result.value->isFalse());
    }
    relState.expectedOp = PurecapOpcode::op_less;
    relState.result = jsUndefined();
    relBody[0] = byte(PurecapOpcode::op_less);
    CHECK(run(100).status == Status::CallFailed);
    auto relJump = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_jless), receiverIndex, FirstConstantRegisterIndex8, 6,
        byte(PurecapOpcode::op_ret), receiverIndex,
        byte(PurecapOpcode::op_ret), FirstConstantRegisterIndex8
    });
    state.function.code = relJump;
    const struct { PurecapOpcode op; PurecapOpcode expected; bool negated; } relCases[] = {
        { PurecapOpcode::op_jless, PurecapOpcode::op_less, false },
        { PurecapOpcode::op_jnless, PurecapOpcode::op_less, true },
        { PurecapOpcode::op_jlesseq, PurecapOpcode::op_lesseq, false },
        { PurecapOpcode::op_jnlesseq, PurecapOpcode::op_lesseq, true },
        { PurecapOpcode::op_jgreater, PurecapOpcode::op_greater, false },
        { PurecapOpcode::op_jngreater, PurecapOpcode::op_greater, true },
        { PurecapOpcode::op_jgreatereq, PurecapOpcode::op_greatereq, false },
        { PurecapOpcode::op_jngreatereq, PurecapOpcode::op_greatereq, true },
    };
    for (const auto& tc : relCases) {
        relJump[0] = byte(tc.op);
        relState.expectedOp = tc.expected;
        for (bool ordered : { false, true }) {
            relState.result = jsBoolean(ordered);
            result = run(100);
            bool taken = tc.negated ? !ordered : ordered;
            CHECK(result.status == Status::Returned && result.value && result.value->isCell());
            CHECK(__builtin_cheri_equal_exact(result.value->asCell(), taken ? calleeConstant : callee));
        }
    }
    auto instanceBody = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_instanceof), 0xff, receiverIndex, FirstConstantRegisterIndex8, 0xfe, 0, 0, 0,
        byte(PurecapOpcode::op_ret), 0xff,
        byte(PurecapOpcode::op_catch), 0xff, 0xfe, 0,
        byte(PurecapOpcode::op_ret), 0xfe
    });
    state.function.code = instanceBody;
    state.function.locals = 2;
    relState.expectedOp = PurecapOpcode::op_instanceof;
    for (bool matches : { false, true }) {
        relState.result = jsBoolean(matches);
        result = run(100);
        CHECK(result.status == Status::Returned && result.value && result.value->isBoolean());
        CHECK(result.value->asBoolean() == matches);
    }
    relState.result = JSValue(1);
    CHECK(run(100).status == Status::CallFailed);
    auto instanceCalls = relState.calls;
    for (unsigned index : { 1u, 3u, 4u }) {
        auto saved = instanceBody[index];
        instanceBody[index] = index == 3 ? FirstConstantRegisterIndex8 + 3 : receiverIndex;
        CHECK(run(100).status == Status::InvalidOperand && relState.calls == instanceCalls);
        instanceBody[index] = saved;
    }
    state.function.code = std::span(instanceBody).first(7);
    CHECK(run(100).status == Status::Truncated && relState.calls == instanceCalls);
    state.function.code = relJump;
    state.function.locals = 1;
    // Missing callback returns UnsupportedValueType for cell relational ops.
    relAccess.access = nullptr;
    CHECK(run(100).status == Status::UnsupportedValueType);
    // Pending exception routes to op_catch on negated relational branches.
    relAccess.access = [](void* context, size_t, PurecapOpcode, JSValue, JSValue) -> JSValue {
        auto& s = *static_cast<RelationalState*>(context);
        s.thrown = s.right;
        return { };
    };
    auto relCatch = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_jnless), receiverIndex, FirstConstantRegisterIndex8, 6,
        byte(PurecapOpcode::op_ret), receiverIndex,
        byte(PurecapOpcode::op_catch), 0xff, 0xfe, 0,
        byte(PurecapOpcode::op_ret), 0xfe
    });
    const auto relHandlers = std::to_array<PurecapExceptionHandler>({ { 0, 6, 6 } });
    state.function.code = relCatch;
    state.function.handlers = relHandlers;
    state.function.locals = 2;
    PurecapBytecodeCalls relResolver {
        [](void* context, JSCell* cell) -> const PurecapBytecodeFunction* {
            auto* owner = static_cast<RelationalState*>(context)->owner;
            return __builtin_cheri_equal_exact(cell, owner->callee) ? &owner->function : nullptr;
        },
        &relState,
        [](void* context, JSValue& value) -> JSCell* {
            auto* thrown = static_cast<RelationalState*>(context)->thrown;
            static_cast<RelationalState*>(context)->thrown = nullptr;
            value = JSValue(thrown);
            return thrown;
        },
        nullptr,
        [](void* context) -> std::optional<JSValue> {
            auto* thrown = static_cast<RelationalState*>(context)->thrown;
            return thrown ? std::optional<JSValue>(JSValue(thrown)) : std::nullopt;
        },
        nullptr
    };
    result = executePurecapSlice(caller, arguments, 3, callerConstants, 0, 100, {}, safepoint, {}, relResolver);
    CHECK(result.status == Status::Returned && result.value && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), calleeConstant));
    const auto instanceHandlers = std::to_array<PurecapExceptionHandler>({ { 0, 8, 10 } });
    state.function.code = instanceBody;
    state.function.handlers = instanceHandlers;
    result = executePurecapSlice(caller, arguments, 3, callerConstants, 0, 100, {}, safepoint, {}, relResolver);
    CHECK(result.status == Status::Returned && result.value && result.value->isCell());
    CHECK(!relState.thrown && __builtin_cheri_equal_exact(result.value->asCell(), calleeConstant));
    std::puts("newlib JSC instanceof validates operands and catches linked exceptions");
    state.function.handlers = { };
    state.function.locals = 1;
    std::puts("newlib JSC linked relational comparisons handle cell values, branches and exceptions");
    auto numberBody = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_to_number), 0xff, receiverIndex, 0,
        byte(PurecapOpcode::op_ret), 0xff,
        byte(PurecapOpcode::op_catch), 0xff, 0xfe, 0,
        byte(PurecapOpcode::op_ret), 0xfe
    });
    auto numericBody = numberBody;
    numericBody[0] = byte(PurecapOpcode::op_to_numeric);
    auto addBody = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_add), 0xff, receiverIndex, FirstConstantRegisterIndex8, 0, 0,
        byte(PurecapOpcode::op_catch), 0xff, 0xfe, 0,
        byte(PurecapOpcode::op_ret), 0xfe
    });
    auto divideBody = addBody;
    divideBody[0] = byte(PurecapOpcode::op_div);
    state.function.locals = 2;
    state.function.handlers = relHandlers;
    for (auto body : { std::span<const uint8_t>(numberBody), std::span<const uint8_t>(numericBody),
             std::span<const uint8_t>(addBody), std::span<const uint8_t>(divideBody) }) {
        state.function.code = body;
        result = executePurecapSlice(caller, arguments, 3, callerConstants, 0, 100, {}, safepoint, {}, relResolver);
        CHECK(result.status == Status::Returned && result.value && result.value->isCell());
        CHECK(__builtin_cheri_equal_exact(result.value->asCell(), calleeConstant));
        CHECK(!relState.thrown);
    }
    state.function.handlers = { };
    state.function.locals = 1;
    state.function.code = numberBody;
    relState.expectedOp = PurecapOpcode::op_to_number;
    relAccess.access = [](void* context, size_t offset, PurecapOpcode opcode, JSValue base, JSValue rhs) -> JSValue {
        auto& s = *static_cast<RelationalState*>(context);
        if (offset || opcode != s.expectedOp || !rhs.isUndefined()
            || !base.isCell() || !__builtin_cheri_equal_exact(base.asCell(), s.left))
            return { };
        ++s.calls;
        return s.result;
    };
    relState.calls = 0;
    relState.result = jsNumber(12.5);
    result = run(100);
    CHECK(result.status == Status::Returned && result.value && result.value->isNumber() && result.value->asNumber() == 12.5);
    relState.result = jsBoolean(false);
    CHECK(run(100).status == Status::CallFailed);
    numberBody[1] = FirstConstantRegisterIndex8;
    CHECK(run(100).status == Status::InvalidOperand);
    CHECK(relState.calls == 2);
    std::puts("newlib JSC linked number conversion and addition route coercion exceptions");
    state.function.code = numericBody;
    relState.expectedOp = PurecapOpcode::op_to_numeric;
    relState.result = JSValue(calleeConstant);
    CHECK(run(100).status == Status::CallFailed);
    relAccess.cellIsBigInt = [](JSValue) { return false; };
    CHECK(run(100).status == Status::CallFailed);
    relAccess.cellIsBigInt = [](JSValue value) { return value.isCell(); };
    result = run(100);
    CHECK(result.status == Status::Returned && result.value && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), calleeConstant));
    relState.result = jsNumber(7.25);
    result = run(100);
    CHECK(result.status == Status::Returned && result.value && result.value->asNumber() == 7.25);
    relState.result = jsUndefined();
    CHECK(run(100).status == Status::CallFailed);
    numericBody[1] = FirstConstantRegisterIndex8;
    CHECK(run(100).status == Status::InvalidOperand);
    CHECK(relState.calls == 7);
    std::puts("newlib JSC linked ToNumeric preserves VM-verified BigInt capabilities");
    // Exercise both operand orders. Only one side needs heap coercion.
    relAccess.access = [](void* context, size_t offset, PurecapOpcode opcode, JSValue left, JSValue right) -> JSValue {
        auto& s = *static_cast<RelationalState*>(context);
        ++s.calls;
        if (offset || opcode != s.expectedOp)
            return { };
        auto cell = s.left ? left : right;
        auto number = s.left ? right : left;
        if (!cell.isCell() || !__builtin_cheri_equal_exact(cell.asCell(), s.left ? s.left : s.right)
            || !number.isInt32() || number.asInt32() != 7)
            return { };
        return s.result;
    };
    constexpr uint8_t sevenIndex = FirstConstantRegisterIndex8 + 1;
    const struct { PurecapOpcode op; unsigned length; } binaryCases[] = {
        { PurecapOpcode::op_sub, 6 }, { PurecapOpcode::op_mul, 6 }, { PurecapOpcode::op_div, 6 },
        { PurecapOpcode::op_mod, 4 }, { PurecapOpcode::op_pow, 4 },
        { PurecapOpcode::op_bitand, 6 }, { PurecapOpcode::op_bitor, 6 }, { PurecapOpcode::op_bitxor, 6 },
        { PurecapOpcode::op_lshift, 5 }, { PurecapOpcode::op_rshift, 5 }, { PurecapOpcode::op_urshift, 4 }
    };
    for (auto [op, length] : binaryCases) {
        std::array<uint8_t, 8> body { byte(op), 0xff, receiverIndex, sevenIndex };
        body[length] = byte(PurecapOpcode::op_ret);
        body[length + 1] = 0xff;
        state.function.code = std::span<const uint8_t>(body).first(length + 2);
        relState.expectedOp = op;
        relState.left = callee;
        relState.result = JSValue(23);
        result = run(100);
        CHECK(result.status == Status::Returned && result.value && result.value->asInt32() == 23);
        body[2] = sevenIndex;
        body[3] = FirstConstantRegisterIndex8;
        relState.left = nullptr;
        result = run(100);
        CHECK(result.status == Status::Returned && result.value && result.value->asInt32() == 23);
        relState.result = JSValue(calleeConstant);
        result = run(100);
        if (op == PurecapOpcode::op_urshift)
            CHECK(result.status == Status::CallFailed);
        else {
            CHECK(result.status == Status::Returned && result.value && result.value->isCell());
            CHECK(__builtin_cheri_equal_exact(result.value->asCell(), calleeConstant));
        }
        relState.result = jsBoolean(true);
        CHECK(run(100).status == Status::CallFailed);
        auto calls = relState.calls;
        body[1] = sevenIndex;
        CHECK(run(100).status == Status::InvalidOperand && relState.calls == calls);
    }
    relAccess.access = nullptr;
    state.function.code = divideBody;
    CHECK(run(100).status == Status::UnsupportedValueType);
    std::puts("newlib JSC linked binary arithmetic and bitwise operations validate numeric results");
    relState.left = callee;
    relAccess.access = [](void* context, size_t offset, PurecapOpcode opcode, JSValue base, JSValue rhs) -> JSValue {
        auto& s = *static_cast<RelationalState*>(context);
        ++s.calls;
        bool inPlace = opcode == PurecapOpcode::op_inc || opcode == PurecapOpcode::op_dec;
        if (offset != (inPlace ? 3u : 0u) || opcode != s.expectedOp || !rhs.isUndefined()
            || !base.isCell() || !__builtin_cheri_equal_exact(base.asCell(), s.left))
            return { };
        if (s.result.isEmpty())
            s.thrown = s.right;
        return s.result;
    };
    auto updateBody = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_mov), 0xff, receiverIndex,
        byte(PurecapOpcode::op_inc), 0xff, 0,
        byte(PurecapOpcode::op_ret), 0xff,
        byte(PurecapOpcode::op_catch), 0xfe, 0xfd, 0,
        byte(PurecapOpcode::op_ret), 0xff
    });
    const auto updateHandlers = std::to_array<PurecapExceptionHandler>({ { 3, 6, 8 } });
    for (auto op : { PurecapOpcode::op_inc, PurecapOpcode::op_dec, PurecapOpcode::op_negate,
             PurecapOpcode::op_bitnot, PurecapOpcode::op_unsigned }) {
        bool inPlace = op == PurecapOpcode::op_inc || op == PurecapOpcode::op_dec;
        std::array<uint8_t, 7> unaryBody { byte(op), 0xff, receiverIndex };
        unsigned length = op == PurecapOpcode::op_negate ? 5 : 4;
        unaryBody[length] = byte(PurecapOpcode::op_ret);
        unaryBody[length + 1] = 0xff;
        updateBody[3] = byte(op);
        state.function.code = inPlace ? std::span<const uint8_t>(updateBody)
                                      : std::span<const uint8_t>(unaryBody).first(length + 2);
        relState.expectedOp = op;
        relState.result = JSValue(42);
        result = run(100);
        CHECK(result.status == Status::Returned && result.value && result.value->isInt32() && result.value->asInt32() == 42);
        relState.result = JSValue(calleeConstant);
        result = run(100);
        if (op == PurecapOpcode::op_unsigned)
            CHECK(result.status == Status::CallFailed);
        else {
            CHECK(result.status == Status::Returned && result.value && result.value->isCell());
            CHECK(__builtin_cheri_equal_exact(result.value->asCell(), calleeConstant));
        }
        relState.result = jsBoolean(false);
        CHECK(run(100).status == Status::CallFailed);
        auto calls = relState.calls;
        auto& dest = inPlace ? updateBody[4] : unaryBody[1];
        dest = receiverIndex;
        CHECK(run(100).status == Status::InvalidOperand && relState.calls == calls);
        dest = 0xff;
        if (inPlace) {
            // A throwing coercion must leave the original local intact for the handler.
            state.function.locals = 3;
            state.function.handlers = updateHandlers;
            relState.result = JSValue();
            result = executePurecapSlice(caller, arguments, 3, callerConstants, 0, 100, {}, safepoint, {}, relResolver);
            CHECK(result.status == Status::Returned && result.value && result.value->isCell());
            CHECK(!relState.thrown && __builtin_cheri_equal_exact(result.value->asCell(), callee));
            state.function.handlers = { };
            state.function.locals = 1;
        }
    }
    std::puts("newlib JSC linked unary operations preserve locals across coercion exceptions");
    state.function.properties = &objectAccess;
    std::puts("newlib JSC linked typeof preserves cell and type string capabilities");
    auto accessorBody = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_put_getter_setter_by_id), receiverIndex, 0, 0, FirstConstantRegisterIndex8, FirstConstantRegisterIndex8,
        byte(PurecapOpcode::op_get_by_id), 0xff, receiverIndex, 0, 0, 0,
        byte(PurecapOpcode::op_put_by_id), receiverIndex, 0, 0xff, 0, 0,
        byte(PurecapOpcode::op_ret), 0xff
    });
    state.function.code = accessorBody;
    CHECK(run(100).status == Status::UnsupportedOpcode);
    objectState = { calleeConstant };
    objectAccess.defineAccessor = [](void*, size_t offset, PurecapOpcode opcode, JSValue base, JSValue key, JSValue getter, JSValue setter) {
        if (!base.isCell())
            return false;
        if (opcode == PurecapOpcode::op_put_getter_setter_by_id)
            return !offset && key.isUndefined() && getter.isCell() && setter.isCell();
        if (!key.isInt32() || key.asInt32() != 4)
            return false;
        return (!offset && opcode == PurecapOpcode::op_put_getter_by_val && getter.isCell() && setter.isUndefined())
            || (offset == 5 && opcode == PurecapOpcode::op_put_setter_by_val && getter.isUndefined() && setter.isCell());
    };
    objectAccess.resolveAccessor = [](void* context, size_t, PurecapOpcode opcode, JSValue, JSValue* key, JSCell*& target) {
        if (opcode == PurecapOpcode::op_get_by_val || opcode == PurecapOpcode::op_put_by_val) {
            if (!key || !key->isInt32() || key->asInt32() != 4)
                return false;
        } else if (key)
            return false;
        target = static_cast<ObjectState*>(context)->object;
        return true;
    };
    struct AccessorCalls {
        JSCell* receiver;
        JSCell* function;
        unsigned count { 0 };
    } accessorCalls { callee, calleeConstant };
    PurecapHostCall accessorHost {
        [](void* context, const CallFrame& child) -> std::optional<JSValue> {
            auto& expected = *static_cast<AccessorCalls*>(context);
            auto& calls = expected.count;
            if (!child.thisValue().isCell() || !__builtin_cheri_equal_exact(child.thisValue().asCell(), expected.receiver)
                || !__builtin_cheri_equal_exact(child.callee().asCell(), expected.function))
                return std::nullopt;
            if (++calls == 1 && child.argumentCountIncludingThis() == 1)
                return JSValue(23);
            if (calls == 2 && child.argumentCountIncludingThis() == 2 && child.argument(0).isInt32() && child.argument(0).asInt32() == 23)
                return jsUndefined();
            return std::nullopt;
        }, &accessorCalls
    };
    result = executePurecapSlice(caller, arguments, 3, callerConstants, 0, 100, {}, safepoint, accessorHost, resolver);
    CHECK(result.status == Status::Returned && result.value && result.value->isInt32() && result.value->asInt32() == 23);
    CHECK(accessorCalls.count == 2);
    accessorBody[5] = FirstConstantRegisterIndex8 + 1;
    CHECK(run(100).status == Status::InvalidOperand);
    std::puts("newlib JSC named accessors preserve receivers and setter arguments");

    auto computedAccessors = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_put_getter_by_val), receiverIndex, 6, 0, FirstConstantRegisterIndex8,
        byte(PurecapOpcode::op_put_setter_by_val), receiverIndex, 6, 0, FirstConstantRegisterIndex8,
        byte(PurecapOpcode::op_get_by_val), 0xff, receiverIndex, 6, 0, 0,
        byte(PurecapOpcode::op_put_by_val), receiverIndex, 6, 0xff, 0, 0,
        byte(PurecapOpcode::op_ret), 0xff
    });
    objectAccess.putByVal = [](void*, size_t, PurecapOpcode, JSValue, JSValue, JSValue) { return false; };
    state.function.code = computedAccessors;
    accessorCalls.count = 0;
    result = executePurecapSlice(caller, arguments, 3, callerConstants, 0, 100, {}, safepoint, accessorHost, resolver);
    CHECK(result.status == Status::Returned && result.value && result.value->isInt32() && result.value->asInt32() == 23);
    CHECK(accessorCalls.count == 2);
    computedAccessors[2] = FirstConstantRegisterIndex8 + 3;
    CHECK(run(100).status == Status::InvalidOperand);
    std::puts("newlib JSC computed accessors preserve keys and route setter arguments");

    struct PropertyCheck {
        JSCell* receiver;
        PurecapOpcode expected;
        unsigned calls;
    } check { callee, PurecapOpcode::op_in_by_id, 0 };
    objectAccess.context = &check;
    objectAccess.resolveAccessor = [](void*, size_t, PurecapOpcode, JSValue, JSValue*, JSCell*&) {
        return false; // Neither operation should invoke a getter or setter.
    };
    objectAccess.access = [](void* context, size_t offset, PurecapOpcode opcode, JSValue base, JSValue key) -> JSValue {
        auto& check = *static_cast<PropertyCheck*>(context);
        ++check.calls;
        if (offset || opcode != check.expected || !base.isCell() || !__builtin_cheri_equal_exact(base.asCell(), check.receiver))
            return { };
        bool computed = opcode == PurecapOpcode::op_in_by_val || opcode == PurecapOpcode::op_del_by_val;
        if (computed ? (!key.isInt32() || key.asInt32() != 4) : !key.isUndefined())
            return { };
        return jsBoolean(opcode == PurecapOpcode::op_in_by_id || opcode == PurecapOpcode::op_in_by_val);
    };
    for (auto opcode : { PurecapOpcode::op_in_by_id, PurecapOpcode::op_in_by_val,
                         PurecapOpcode::op_del_by_id, PurecapOpcode::op_del_by_val }) {
        auto code = std::to_array<uint8_t>({ byte(opcode), 0xff, receiverIndex, 6, 0, byte(PurecapOpcode::op_ret), 0xff });
        if (opcode == PurecapOpcode::op_in_by_id) {
            code[4] = byte(PurecapOpcode::op_ret);
            code[5] = 0xff;
        }
        state.function.code = std::span(code).first(opcode == PurecapOpcode::op_in_by_id ? 6 : 7);
        check.expected = opcode;
        check.calls = 0;
        result = run(100);
        CHECK(result.status == Status::Returned && result.value && result.value->isBoolean());
        CHECK(result.value->asBoolean() == (opcode == PurecapOpcode::op_in_by_id || opcode == PurecapOpcode::op_in_by_val));
        if (opcode == PurecapOpcode::op_in_by_val || opcode == PurecapOpcode::op_del_by_val) {
            code[3] = FirstConstantRegisterIndex8 + 3;
            CHECK(run(100).status == Status::InvalidOperand);
            code[3] = 6;
        }
        code[1] = FirstConstantRegisterIndex8;
        CHECK(run(100).status == Status::InvalidOperand && check.calls == 1);
    }
    std::puts("newlib JSC membership and deletion validate operands and bypass accessors");

    constexpr auto throwingBody = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_wide16), byte(PurecapOpcode::op_throw),
        FirstConstantRegisterIndex16, 0
    });
    state.function = { throwingBody, calleeConstants, {}, 0, 0 };
    result = run(100);
    CHECK(result.status == Status::Threw && result.offset == 0 && result.value && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), calleeConstant));
    CHECK(run(3).status == Status::InstructionLimit);

    std::array<uint8_t, caller.size() + 6> catchingCaller {};
    std::copy(caller.begin(), caller.end(), catchingCaller.begin());
    const auto catchCode = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_catch), 0xff, 0xfd, 0,
        byte(PurecapOpcode::op_ret), 0xfd
    });
    std::copy(catchCode.begin(), catchCode.end(), catchingCaller.begin() + caller.size());
    const std::array handlers { PurecapExceptionHandler { 6, 13, caller.size() } };
    auto runCatch = [&](std::span<const PurecapExceptionHandler> table) {
        return executePurecapSlice(catchingCaller, arguments, 3, callerConstants, 0, 100,
            {}, safepoint, {}, resolver, table);
    };
    CHECK(runCatch(handlers).status == Status::ExceptionUnavailable);
    resolver.makeException = [](void* opaque, JSValue& thrown) -> JSCell* {
        auto& state = *static_cast<State*>(opaque);
        return thrown.isCell() && __builtin_cheri_equal_exact(thrown.asCell(), state.calleeConstant)
            ? state.callee : nullptr;
    };
    auto caught = runCatch(handlers);
    CHECK(caught.status == Status::Returned && caught.value && caught.value->isCell());
    CHECK(__builtin_cheri_equal_exact(caught.value->asCell(), calleeConstant));
    const std::array invalid { PurecapExceptionHandler { 6, 13, caller.size() + 1 } };
    CHECK(runCatch(invalid).status == Status::InvalidExceptionHandler);
    const std::array exclusiveEnd { PurecapExceptionHandler { 0, 6, caller.size() } };
    CHECK(runCatch(exclusiveEnd).status == Status::Threw);

    auto callChecks = relResolver;
    callChecks.checkCallable = [](void* context, JSValue target) {
        auto& state = *static_cast<RelationalState*>(context);
        if (target.isInt32() || (target.isCell() && __builtin_cheri_equal_exact(target.asCell(), state.owner->callee)))
            state.thrown = state.owner->calleeConstant;
        return false;
    };
    auto runRejected = [&](const PurecapBytecodeCalls& calls) {
        return executePurecapSlice(catchingCaller, arguments, 3, callerConstants, 0, 100,
            {}, safepoint, {}, calls, handlers);
    };
    for (uint8_t operand : { static_cast<uint8_t>(FirstConstantRegisterIndex8), static_cast<uint8_t>(6) }) {
        catchingCaller[8] = operand;
        result = runRejected(callChecks);
        CHECK(result.status == Status::Returned && result.value && result.value->isCell());
        CHECK(!relState.thrown && __builtin_cheri_equal_exact(result.value->asCell(), calleeConstant));
    }
    catchingCaller[8] = FirstConstantRegisterIndex8;
    callChecks.checkCallable = nullptr;
    callChecks.resolve = nullptr;
    callChecks.prepare = [](void* context, JSCell*, PurecapLinkedCode&, const PurecapBytecodeFunction*&) {
        auto& state = *static_cast<RelationalState*>(context);
        state.thrown = state.owner->calleeConstant;
        return false;
    };
    result = runRejected(callChecks);
    CHECK(result.status == Status::Returned && result.value && result.value->isCell());
    CHECK(!relState.thrown && __builtin_cheri_equal_exact(result.value->asCell(), calleeConstant));
    callChecks.prepare = [](void*, JSCell*, PurecapLinkedCode&, const PurecapBytecodeFunction*&) { return false; };
    CHECK(runRejected(callChecks).status == Status::CallFailed);
    std::puts("newlib JSC non-callable targets and preparation exceptions reach the caller handler");

    auto checkLocal = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_enter),
        byte(PurecapOpcode::op_check_tdz), 0xff,
        byte(PurecapOpcode::op_ret), 0xff
    });
    state.function = { checkLocal, {}, {}, 1, 0 };
    CHECK(runCatch(handlers).status == Status::ExceptionUnavailable);
    resolver.createTDZError = [](void* opaque) -> JSCell* {
        return static_cast<JSCell*>(__builtin_cheri_tag_clear(opaque));
    };
    CHECK(runCatch(handlers).status == Status::ExceptionUnavailable);
    resolver.createTDZError = [](void* opaque) -> JSCell* {
        return static_cast<State*>(opaque)->calleeConstant;
    };
    result = runCatch(exclusiveEnd);
    CHECK(result.status == Status::Threw && result.offset == 1);
    result = runCatch(handlers);
    CHECK(result.status == Status::Returned && result.value && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), calleeConstant));
    state.function = { checkLocal, {}, {}, 1, 1 };
    result = runCatch(handlers);
    CHECK(result.status == Status::Returned && result.value && result.value->isUndefined());
    checkLocal[2] = 0xfe;
    CHECK(runCatch(handlers).status == Status::InvalidOperand);
    std::puts("newlib JSC temporal dead zone checks distinguish Empty from undefined");

    constexpr auto strictDelete = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_del_by_val), 0xff, FirstConstantRegisterIndex8, 6, 1,
        byte(PurecapOpcode::op_ret), 0xff
    });
    PurecapPropertyAccess deletion {
        &state, 0, nullptr,
        [](void*, size_t, PurecapOpcode, JSValue, JSValue) { return jsBoolean(false); }
    };
    state.function = { strictDelete, calleeConstants, {}, 1, 0, {}, 0, &deletion };
    result = runCatch(handlers);
    CHECK(result.status == Status::Returned && result.value && result.value->isBoolean() && !result.value->asBoolean());
    resolver.pendingException = [](void* context) -> std::optional<JSValue> {
        return JSValue(static_cast<State*>(context)->calleeConstant);
    };
    result = runCatch(exclusiveEnd);
    CHECK(result.status == Status::Threw && result.value && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), calleeConstant));
    result = runCatch(handlers);
    CHECK(result.status == Status::Returned && result.value && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), calleeConstant));
    std::puts("newlib JSC property exceptions reach caller catch handlers");

    auto nativeCalls = resolver;
    nativeCalls.resolve = nullptr;
    PurecapHostCall failingHost {
        [](void*, const CallFrame&) -> std::optional<JSValue> { return std::nullopt; }
    };
    auto runNative = [&](std::span<const PurecapExceptionHandler> table) {
        return executePurecapSlice(catchingCaller, arguments, 3, callerConstants, 0, 100,
            {}, safepoint, failingHost, nativeCalls, table);
    };
    result = runNative(handlers);
    CHECK(result.status == Status::Returned && result.value && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), calleeConstant));
    result = runNative(exclusiveEnd);
    CHECK(result.status == Status::Threw && result.offset == 6);
    nativeCalls.pendingException = nullptr;
    CHECK(runNative(handlers).status == Status::CallFailed);

    constexpr auto failedWrite = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_put_by_val), FirstConstantRegisterIndex8, 6, 5, 0, 0,
        byte(PurecapOpcode::op_ret), 5
    });
    state.function.code = failedWrite;
    deletion.putByVal = [](void*, size_t, PurecapOpcode, JSValue, JSValue, JSValue) { return false; };
    result = runCatch(handlers);
    CHECK(result.status == Status::Returned && result.value && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), calleeConstant));
    CHECK(runCatch(exclusiveEnd).status == Status::Threw);
    resolver.pendingException = nullptr;
    CHECK(runCatch(handlers).status == Status::CallFailed);
    std::puts("newlib JSC native calls and computed writes route pending exceptions");

    // A finally handler rethrows the exception register, not the payload register.
    constexpr auto rethrowBody = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_throw), FirstConstantRegisterIndex8,
        byte(PurecapOpcode::op_catch), 0xff, 0xfe, 0,
        byte(PurecapOpcode::op_throw), 0xff
    });
    const std::array innerHandlers { PurecapExceptionHandler { 0, 2, 2 } };
    state.function = { rethrowBody, calleeConstants, {}, 2, 0, innerHandlers };
    result = runCatch(exclusiveEnd);
    CHECK(result.status == Status::Threw && result.value && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), callee));
    resolver.makeException = [](void* opaque, JSValue& thrown) -> JSCell* {
        auto& state = *static_cast<State*>(opaque);
        if (!thrown.isCell())
            return nullptr;
        if (__builtin_cheri_equal_exact(thrown.asCell(), state.callee))
            thrown = JSValue(state.calleeConstant);
        return __builtin_cheri_equal_exact(thrown.asCell(), state.calleeConstant) ? state.callee : nullptr;
    };
    result = runCatch(handlers);
    CHECK(result.status == Status::Returned && result.value && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), calleeConstant));
    resolver.makeException = [](void* opaque, JSValue& thrown) -> JSCell* {
        thrown = JSValue();
        return static_cast<State*>(opaque)->callee;
    };
    CHECK(runCatch(handlers).status == Status::ExceptionUnavailable);
    std::puts("newlib JSC finally rethrows preserve the original exception payload");

    constexpr auto throwUndefined = std::to_array<uint8_t>({ byte(PurecapOpcode::op_throw), 5 });
    const std::array undefinedThis { jsUndefined() };
    result = executePurecapSlice(throwUndefined, undefinedThis, 0, {});
    CHECK(result.status == Status::Threw && result.value && result.value->isUndefined());
    const std::array reservedValue { JSValue::decode(EncodedJSValue::scribbled()) };
    CHECK(executePurecapSlice(throwUndefined, reservedValue, 0, {}).status == Status::InvalidOperand);
    CHECK(executePurecapSlice(std::span(throwUndefined).first(1), undefinedThis, 0, {}).status == Status::Truncated);

    state.function = { caller, callerConstants, {}, 3, 0 };
    CHECK(run(1000).status == Status::CallDepthLimit);
    std::puts("newlib JSC nested bytecode calls share budgets and preserve roots");
    std::puts("newlib JSC C-loop propagates thrown values across callee frames");
    std::puts("newlib JSC C-loop routes throws to typed catch slots");
    return 1;
}

static int TestNativeCalleeSlot(JSCell* restricted)
{
    auto* native = reinterpret_cast<NativeCallee*>(restricted);
    auto encoded = EncodedJSValue::tryNativeCallee(native);
    CHECK(encoded && !encoded->cellForTracing());
    CalleeBits bits(native);
    CHECK(bits && bits.isNativeCallee() && !bits.isCell());
    CHECK(__builtin_cheri_equal_exact(bits.asNativeCallee(), native));
    CHECK(bits.encodedBits().sameRepresentation(*encoded));
    bits = restricted;
    CHECK(bits.isCell() && !bits.isNativeCallee());
    CHECK(__builtin_cheri_equal_exact(bits.asCell(), restricted));
    CHECK(bits.encodedBits().sameRepresentation(CalleeBits::encodeJSCallee(restricted)));
    bits = static_cast<NativeCallee*>(nullptr);
    CHECK(!bits && bits.isCell() && !bits.asCell() && bits == CalleeBits::nullCallee());
    CHECK(!EncodedJSValue::tryNativeCallee(__builtin_cheri_tag_clear(native)));

    PurecapFrameStack stack;
    const std::array args { jsUndefined() };
    CHECK(stack.push(jsUndefined(), args, 0));
    auto* frame = stack.top();
    frame->setCallee(native);
    CHECK(frame->isNativeCalleeFrame() && !frame->callee().isCell());
    CHECK(__builtin_cheri_equal_exact(frame->callee().asNativeCallee(), native));
    const auto calleeSlot = static_cast<int>(CallFrameSlot::callee);
    CHECK(!frame->readValueRegister(calleeSlot));
    CHECK(!frame->setCallee(JSValue::decode(*encoded)));

    unsigned roots = 0;
    auto visit = [&](JSCell*, const CallFrame&, size_t, StackVisitor::ValueSlot, size_t) {
        ++roots;
        return true;
    };
    CHECK(StackVisitor::visitValueCells(stack, visit) == PurecapWalkResult::Complete && !roots);
    CHECK(frame->setCallee(JSValue(restricted)) && !frame->isNativeCalleeFrame());
    CHECK(StackVisitor::visitValueCells(stack, visit) == PurecapWalkResult::Complete && roots == 1);
    CHECK(!frame->callerFrame());
    CHECK(CallFrame::firstNonNativeFrame(nullptr) == nullptr);
    CHECK(__builtin_cheri_equal_exact(CallFrame::firstNonNativeFrame(frame), frame));
    for (unsigned depth = 0; depth < 2; ++depth) {
        CHECK(stack.push(jsUndefined(), args, 0));
        stack.top()->setCallee(native);
    }
    CHECK(__builtin_cheri_equal_exact(CallFrame::firstNonNativeFrame(stack.top()), frame));
    CHECK(__builtin_cheri_equal_exact(stack.top()->callerFrame()->callerFrame(), frame));
    frame->setCallee(native);
    CHECK(!CallFrame::firstNonNativeFrame(stack.top()));
    std::puts("newlib JSC native callees preserve capabilities without becoming GC roots");
    return 1;
}

static int TestCLoopSlice(JSCell* restricted)
{
    using namespace JSC::LLInt;
    using Status = PurecapExecutionStatus;
    constexpr auto opcode = [](PurecapOpcode value) { return static_cast<uint8_t>(value); };
    constexpr uint8_t move = opcode(PurecapOpcode::op_mov);
    constexpr uint8_t ret = opcode(PurecapOpcode::op_ret);
    constexpr uint8_t wide16 = opcode(PurecapOpcode::op_wide16);
    constexpr uint8_t wide32 = opcode(PurecapOpcode::op_wide32);
    constexpr std::array<uint8_t, 15> bytecode {
        move, 0xff, FirstConstantRegisterIndex8,
        wide16, move, 0xfe, 0xff, 0xff, 0xff,
        wide32, ret, 0xfe, 0xff, 0xff, 0xff
    };
    const std::array arguments { jsUndefined() };
    const std::array constants { Register(JSValue(restricted)) };

    auto result = executePurecapSlice(bytecode, arguments, 2, constants);
    CHECK(result.status == Status::Returned && result.offset == 9 && result.value && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), restricted));

    auto execute = [&](std::span<const uint8_t> code) {
        return executePurecapSlice(code, arguments, 2, constants);
    };
    CHECK(execute(std::array<uint8_t, 1> { wide32 }).status == Status::Truncated);
    CHECK(execute(std::array<uint8_t, 2> { move, 0xff }).status == Status::Truncated);
    CHECK(execute(std::array<uint8_t, 1> { 0xff }).status == Status::UnsupportedOpcode);
    CHECK(execute(std::array<uint8_t, 2> { wide16, wide32 }).status == Status::UnsupportedOpcode);
    CHECK(execute(std::array<uint8_t, 3> { move, FirstConstantRegisterIndex8, 5 }).status == Status::InvalidOperand);
    CHECK(execute(std::array<uint8_t, 3> { move, 0xff, 0xfe }).status == Status::InvalidOperand);
    CHECK(execute(std::array<uint8_t, 2> { ret, FirstConstantRegisterIndex8 + 1 }).status == Status::InvalidOperand);
    CHECK(execute(std::span(bytecode).first(9)).status == Status::MissingReturn);
    const std::array deleted { Register(JSValue::decode(EncodedJSValue::deleted())) };
    auto deletedReturn = executePurecapSlice(std::array<uint8_t, 2> { ret, FirstConstantRegisterIndex8 },
        arguments, 2, deleted);
    CHECK(deletedReturn.status == Status::InvalidOperand);
    const std::array scribbled { Register(JSValue::decode(EncodedJSValue::scribbled())) };
    auto scribbledReturn = executePurecapSlice(std::array<uint8_t, 2> { ret, FirstConstantRegisterIndex8 },
        arguments, 2, scribbled);
    CHECK(scribbledReturn.status == Status::InvalidOperand);
    auto missingArgument = execute(std::array<uint8_t, 2> { ret, 6 });
    CHECK(missingArgument.status == Status::Returned && missingArgument.value->isUndefined());
    CHECK(executePurecapSlice(bytecode, {}, 2, constants).status == Status::FrameUnavailable);
    std::puts("newlib JSC C-loop slice executes move and return bytecodes");
    return 1;
}

static int TestCLoopProtoEntry(JSCell* cell)
{
    using namespace JSC::LLInt;
    using Status = PurecapExecutionStatus;
    constexpr auto ret = static_cast<uint8_t>(PurecapOpcode::op_ret);
    const std::array actual { JSValue::encode(JSValue(cell)) };
    const auto* bounded = __builtin_cheri_bounds_set_exact(actual.data(), sizeof(actual));
    auto* readOnly = __builtin_cheri_perms_and(bounded, ~__CHERI_CAP_PERMISSION_PERMIT_STORE__);
    ProtoCallFrame proto;
    proto.setThisValue(jsNumber(42));
    proto.setArgumentCountIncludingThis(2);
    proto.setPaddedArgCount(4);
    proto.args = readOnly;
    CallFrame* publishedTop = nullptr;
    auto interruptWhenPublished = [](void* context, size_t, const PurecapExecutionRoots&) {
        return !*static_cast<CallFrame**>(context);
    };
    auto run = [&](uint8_t operand, PurecapSafepoint safepoint = {}) {
        const std::array<uint8_t, 2> code { ret, operand };
        return executePurecapProtoCall(proto, { code, {}, {} }, 100, safepoint, {}, {}, &publishedTop);
    };
    struct HostEntryState {
        CallFrame** top;
        JSCell* cell;
        unsigned calls { 0 };
    } hostEntry { &publishedTop, cell };
    auto inspectHostEntry = [](void* context, const CallFrame& frame) -> std::optional<JSValue> {
        auto& state = *static_cast<HostEntryState*>(context);
        ++state.calls;
        if (!__builtin_cheri_equal_exact(*state.top, &frame) || frame.callerFrame()
            || frame.argumentCount() != 1 || frame.argumentCapacityIncludingThis() != 4
            || !frame.getArgumentUnsafe(2).isUndefined() || frame.thisValue().asInt32() != 42)
            return std::nullopt;
        auto value = frame.argumentSlot(0);
        if (!value || !value->isCell() || !__builtin_cheri_equal_exact(value->asCell(), state.cell))
            return std::nullopt;
        return value;
    };
    auto hostResult = executePurecapProtoHostCall(proto, { inspectHostEntry, &hostEntry }, &publishedTop);
    CHECK(hostResult.status == Status::Returned && hostEntry.calls == 1 && !publishedTop);
    CHECK(__builtin_cheri_equal_exact(hostResult.value->asCell(), cell));
    auto rejectResult = [](void*, const CallFrame&) -> std::optional<JSValue> { return JSValue(); };
    CHECK(executePurecapProtoHostCall(proto, { rejectResult }, &publishedTop).status == Status::CallFailed && !publishedTop);
    proto.setArgumentCountIncludingThis(3);
    CHECK(executePurecapProtoHostCall(proto, { inspectHostEntry, &hostEntry }, &publishedTop).status == Status::FrameUnavailable);
    CHECK(hostEntry.calls == 1 && !publishedTop);
    proto.setArgumentCountIncludingThis(2);

    auto result = run(5);
    CHECK(result.status == Status::Returned && result.value->asInt32() == 42 && !publishedTop);
    CHECK(run(5, { interruptWhenPublished, &publishedTop }).status == Status::Interrupted && !publishedTop);
    struct NestedState {
        CallFrame** top;
        ProtoCallFrame* proto;
        CallFrame* caller { nullptr };
        unsigned visits { 0 };
    } nested { &publishedTop, &proto };
    PurecapPropertyAccess conversions {
        &nested, 0, nullptr,
        [](void* context, size_t, PurecapOpcode opcode, JSValue, JSValue) -> JSValue {
            auto& state = *static_cast<NestedState*>(context);
            state.caller = *state.top;
            uint8_t source = opcode == PurecapOpcode::op_to_number ? 5 : 6;
            const std::array<uint8_t, 2> child { static_cast<uint8_t>(PurecapOpcode::op_ret), source };
            auto inspectChild = [](void* context, size_t, const PurecapExecutionRoots&) {
                auto& state = *static_cast<NestedState*>(context);
                if (!__builtin_cheri_equal_exact((*state.top)->callerFrame(), state.caller)
                    || PurecapFrameStack::activeCoercion(state.top))
                    return false;
                ++state.visits;
                return true;
            };
            auto result = executePurecapProtoCall(*state.proto, { child, {}, {} }, 100,
                { inspectChild, &state }, {}, {}, state.top);
            if (result.status != Status::Returned || !__builtin_cheri_equal_exact(*state.top, state.caller))
                return { };
            return *result.value;
        }
    };
    const std::array<uint8_t, 6> convert { static_cast<uint8_t>(PurecapOpcode::op_to_number), 0xff, 6, 0, ret, 0xff };
    PurecapBytecodeFunction converting { convert, {}, {}, 1, 0, {}, 0, &conversions };
    result = executePurecapProtoCall(proto, converting, 3, {}, {}, {}, &publishedTop);
    CHECK(result.status == Status::Returned && result.value && result.value->asInt32() == 42);
    CHECK(!publishedTop && nested.visits == 1);
    result = executePurecapProtoCall(proto, converting, 2, {}, {}, {}, &publishedTop);
    CHECK(result.status == Status::InstructionLimit && result.offset == 4 && !publishedTop && nested.visits == 2);
    std::puts("newlib JSC nested coercion shares caller frames and instruction budget");
    for (auto op : { PurecapOpcode::op_to_string, PurecapOpcode::op_to_primitive,
             PurecapOpcode::op_to_property_key, PurecapOpcode::op_to_property_key_or_number }) {
        std::array<uint8_t, 5> body { static_cast<uint8_t>(op), 0xff, 6, ret, 0xff };
        converting.code = body;
        auto visits = nested.visits;
        result = executePurecapProtoCall(proto, converting, 3, {}, {}, {}, &publishedTop);
        CHECK(result.status == Status::Returned && result.value && result.value->isCell());
        CHECK(__builtin_cheri_equal_exact(result.value->asCell(), cell) && !publishedTop);
        body[1] = FirstConstantRegisterIndex8;
        result = executePurecapProtoCall(proto, converting, 3, {}, {}, {}, &publishedTop);
        CHECK(result.status == Status::InvalidOperand && !publishedTop && nested.visits == visits + 1);
    }
    conversions.concatenate = [](void* context, const CallFrame& frame, int slot, unsigned count) -> JSValue {
        auto& state = *static_cast<NestedState*>(context);
        if (!PurecapFrameStack::activeCoercion(state.top) || slot != -1 || count != 1)
            return { };
        return frame.local(0).value_or(JSValue());
    };
    const std::array<uint8_t, 9> concat {
        static_cast<uint8_t>(PurecapOpcode::op_mov), 0xff, 6,
        static_cast<uint8_t>(PurecapOpcode::op_strcat), 0xff, 0xff, 1, ret, 0xff
    };
    converting.code = concat;
    result = executePurecapProtoCall(proto, converting, 3, {}, {}, {}, &publishedTop);
    CHECK(result.status == Status::Returned && result.value && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), cell) && !publishedTop);
    std::puts("newlib JSC string and property key conversion preserve nested cell capabilities");
    struct SwitchState {
        PurecapOpcode expected;
        JSCell* input;
        uint32_t index;
        int32_t offset;
        unsigned calls { 0 };
    } table { PurecapOpcode::op_switch_imm, cell, 200, 5 };
    PurecapPropertyAccess tables { &table, 0, nullptr, nullptr };
    tables.switchOffset = [](void* context, PurecapOpcode opcode, uint32_t index, JSValue value) -> std::optional<int32_t> {
        auto& table = *static_cast<SwitchState*>(context);
        ++table.calls;
        if (opcode != table.expected || index != table.index || !value.isCell()
            || !__builtin_cheri_equal_exact(value.asCell(), table.input))
            return std::nullopt;
        return table.offset;
    };
    auto dispatch = [&](std::span<const uint8_t> code) {
        return executePurecapProtoCall(proto, { code, {}, {}, 0, 0, {}, 0, &tables }, 5, {}, {}, {}, &publishedTop);
    };
    std::array<uint8_t, 7> cases { 0, 200, 6, ret, 6, ret, 5 };
    for (auto op : { PurecapOpcode::op_switch_imm, PurecapOpcode::op_switch_char, PurecapOpcode::op_switch_string }) {
        table.expected = op;
        cases[0] = static_cast<uint8_t>(op);
        result = dispatch(cases);
        CHECK(result.status == Status::Returned && result.offset == 5 && result.value->asInt32() == 42 && !publishedTop);
    }
    for (auto offset : { -1, 1, 4, 7, INT32_MAX }) {
        table.offset = offset;
        CHECK(dispatch(cases).status == Status::InvalidBranchTarget);
    }
    table.offset = 0;
    auto calls = table.calls;
    CHECK(dispatch(cases).status == Status::InstructionLimit && table.calls == calls + 5);
    cases[1] = 201;
    CHECK(dispatch(cases).status == Status::CallFailed);
    cases[2] = FirstConstantRegisterIndex8;
    calls = table.calls;
    CHECK(dispatch(cases).status == Status::InvalidOperand && table.calls == calls);
    CHECK(dispatch(std::span(cases).first(2)).status == Status::Truncated);
    table.index = 0x8123;
    table.offset = 6;
    const std::array<uint8_t, 8> wideSwitch {
        static_cast<uint8_t>(PurecapOpcode::op_wide16), cases[0], 0x23, 0x81, 6, 0, ret, 6
    };
    result = dispatch(wideSwitch);
    CHECK(result.status == Status::Returned && result.offset == 6 && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), cell) && !publishedTop);
    tables.switchOffset = nullptr;
    CHECK(dispatch(wideSwitch).status == Status::UnsupportedOpcode);
    std::puts("newlib JSC switch tables validate branch boundaries and share the instruction budget");
    struct TraceState {
        CallFrame** top;
        unsigned polls { 0 };
    } trace { &publishedTop };
    auto inspectOffset = [](void* context, size_t offset, const PurecapExecutionRoots&) {
        auto& state = *static_cast<TraceState*>(context);
        auto* top = *state.top;
        if (!top || !top->bytecodeIndex() || top->bytecodeIndex().offset() != offset
            || top->argumentCount() != 1 || top->argumentCapacityIncludingThis() != 6)
            return false;
        ++state.polls;
        return true;
    };
    const std::array<uint8_t, 4> tracedCode {
        static_cast<uint8_t>(PurecapOpcode::op_nop), static_cast<uint8_t>(PurecapOpcode::op_check_traps), ret, 5
    };
    result = executePurecapProtoCall(proto, { tracedCode, {}, {}, 0, 0, {}, 6 }, 100, { inspectOffset, &trace }, {}, {}, &publishedTop);
    CHECK(result.status == Status::Returned && trace.polls == 2 && !publishedTop);

    result = run(6);
    CHECK(result.status == Status::Returned && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), cell));
    result = run(7);
    CHECK(result.status == Status::Returned && result.value->isUndefined());
    proto.setArgumentCountIncludingThis(3);
    CHECK(run(6).status == Status::FrameUnavailable);
    proto.setArgumentCountIncludingThis(2);
    proto.args = __builtin_cheri_perms_and(readOnly, ~__CHERI_CAP_PERMISSION_PERMIT_LOAD_CAPABILITY__);
    CHECK(run(6).status == Status::FrameUnavailable);
    proto.args = static_cast<const EncodedJSValue*>(
        __builtin_cheri_address_set(readOnly, __builtin_cheri_address_get(readOnly) + 1));
    CHECK(run(6).status == Status::FrameUnavailable);
    proto.args = nullptr;
    CHECK(run(6).status == Status::FrameUnavailable);
    proto.setArgumentCountIncludingThis(1);
    result = run(5);
    CHECK(result.status == Status::Returned && result.value->asInt32() == 42);
    proto.setPaddedArgCount(0);
    CHECK(run(5).status == Status::FrameUnavailable);
    return 1;
}

static int TestCLoopArithmetic(JSCell* cell)
{
    using namespace JSC::LLInt;
    using Status = PurecapExecutionStatus;
    constexpr uint8_t enter = static_cast<uint8_t>(PurecapOpcode::op_enter);
    constexpr uint8_t add = static_cast<uint8_t>(PurecapOpcode::op_add);
    constexpr uint8_t ret = static_cast<uint8_t>(PurecapOpcode::op_ret);
    constexpr uint8_t wide16 = static_cast<uint8_t>(PurecapOpcode::op_wide16);
    constexpr std::array<uint8_t, 9> code {
        enter, add, 0xff, FirstConstantRegisterIndex8, FirstConstantRegisterIndex8 + 1, 0, 0, ret, 0xff
    };
    constexpr std::array<uint8_t, 15> wideCode {
        enter, wide16, add, 0xff, 0xff, FirstConstantRegisterIndex16, 0,
        FirstConstantRegisterIndex16 + 1, 0, 1, 0, 0, 0, ret, 0xff
    };
    const std::array arguments { jsUndefined() };
    auto run = [&](JSValue left, JSValue right, std::span<const uint8_t> instructions) {
        const std::array constants { Register(left), Register(right) };
        return executePurecapSlice(instructions, arguments, 2, constants, 1);
    };
    auto value = run(JSValue(1), JSValue(2), code);
    CHECK(value.status == Status::Returned && value.offset == 7 && value.value->asInt32() == 3);
    value = run(JSValue(INT32_MAX), JSValue(1), wideCode);
    CHECK(value.status == Status::Returned && value.offset == 13 && value.value->isDouble());
    CHECK(value.value->asDouble() == 2147483648.0);
    value = run(jsDoubleNumber(-0.0), jsDoubleNumber(-0.0), code);
    CHECK(value.status == Status::Returned && std::bit_cast<uint64_t>(value.value->asDouble()) == (UINT64_C(1) << 63));
    value = run(jsBoolean(true), jsNull(), code);
    CHECK(value.status == Status::Returned && value.value->asInt32() == 1);
    CHECK(run(JSValue(cell), JSValue(2), code).status == Status::UnsupportedValueType);
    CHECK(run(JSValue(1), JSValue(2), std::span(code).first(6)).status == Status::Truncated);
    auto arithmetic = code;
    arithmetic[1] = static_cast<uint8_t>(PurecapOpcode::op_sub);
    value = run(JSValue(3), JSValue(8), arithmetic);
    CHECK(value.status == Status::Returned && value.value->asInt32() == -5);
    value = run(JSValue(INT32_MIN), JSValue(1), arithmetic);
    CHECK(value.status == Status::Returned && value.value->asDouble() == -2147483649.0);

    auto wideArithmetic = wideCode;
    wideArithmetic[2] = static_cast<uint8_t>(PurecapOpcode::op_mul);
    value = run(JSValue(INT32_MAX), JSValue(2), wideArithmetic);
    CHECK(value.status == Status::Returned && value.value->asDouble() == 4294967294.0);
    value = run(JSValue(0), JSValue(-3), wideArithmetic);
    CHECK(value.status == Status::Returned && value.value->isDouble());
    CHECK(std::bit_cast<uint64_t>(value.value->asDouble()) == (UINT64_C(1) << 63));

    arithmetic[1] = static_cast<uint8_t>(PurecapOpcode::op_div);
    value = run(JSValue(3), JSValue(2), arithmetic);
    CHECK(value.status == Status::Returned && value.value->asDouble() == 1.5);
    value = run(JSValue(1), jsDoubleNumber(-0.0), arithmetic);
    CHECK(value.status == Status::Returned && value.value->asDouble() == -__builtin_inf());
    value = run(JSValue(0), JSValue(0), arithmetic);
    CHECK(value.status == Status::Returned && __builtin_isnan(value.value->asDouble()));
    value = run(JSValue(1), jsUndefined(), arithmetic);
    CHECK(value.status == Status::Returned && __builtin_isnan(value.value->asDouble()));
    CHECK(run(JSValue(1), JSValue(cell), arithmetic).status == Status::UnsupportedValueType);

    constexpr std::array<uint8_t, 7> remainder {
        enter, static_cast<uint8_t>(PurecapOpcode::op_mod), 0xff,
        FirstConstantRegisterIndex8, FirstConstantRegisterIndex8 + 1, ret, 0xff
    };
    value = run(jsDoubleNumber(-5.5), JSValue(2), remainder);
    CHECK(value.status == Status::Returned && value.value->asDouble() == -1.5);
    value = run(JSValue(-4), JSValue(2), remainder);
    CHECK(value.status == Status::Returned && value.value->isDouble());
    CHECK(std::bit_cast<uint64_t>(value.value->asDouble()) == (UINT64_C(1) << 63));
    value = run(JSValue(3), jsDoubleNumber(__builtin_inf()), remainder);
    CHECK(value.status == Status::Returned && value.value->asInt32() == 3);
    value = run(JSValue(3), jsNull(), remainder);
    CHECK(value.status == Status::Returned && __builtin_isnan(value.value->asDouble()));
    value = run(jsDoubleNumber(__builtin_inf()), JSValue(3), remainder);
    CHECK(value.status == Status::Returned && __builtin_isnan(value.value->asDouble()));
    CHECK(run(JSValue(cell), JSValue(2), remainder).status == Status::UnsupportedValueType);

    constexpr std::array<uint8_t, 7> exponentiation {
        enter, static_cast<uint8_t>(PurecapOpcode::op_pow), 0xff,
        FirstConstantRegisterIndex8, FirstConstantRegisterIndex8 + 1, ret, 0xff
    };
    value = run(JSValue(-2), JSValue(3), exponentiation);
    CHECK(value.status == Status::Returned && value.value->asInt32() == -8);
    value = run(JSValue(4), jsDoubleNumber(-0.5), exponentiation);
    CHECK(value.status == Status::Returned && value.value->asDouble() == 0.5);
    value = run(jsUndefined(), jsNull(), exponentiation);
    CHECK(value.status == Status::Returned && value.value->asInt32() == 1);
    value = run(JSValue(1), jsUndefined(), exponentiation);
    CHECK(value.status == Status::Returned && __builtin_isnan(value.value->asDouble()));
    value = run(JSValue(-1), jsDoubleNumber(__builtin_inf()), exponentiation);
    CHECK(value.status == Status::Returned && __builtin_isnan(value.value->asDouble()));
    value = run(jsDoubleNumber(-0.0), JSValue(3), exponentiation);
    CHECK(value.status == Status::Returned && value.value->isDouble());
    CHECK(std::bit_cast<uint64_t>(value.value->asDouble()) == (UINT64_C(1) << 63));
    value = run(jsDoubleNumber(-0.0), JSValue(-3), exponentiation);
    CHECK(value.status == Status::Returned && value.value->asDouble() == -__builtin_inf());
    CHECK(run(JSValue(2), JSValue(cell), exponentiation).status == Status::UnsupportedValueType);

    arithmetic[1] = static_cast<uint8_t>(PurecapOpcode::op_bitand);
    value = run(jsDoubleNumber(4294967299.75), JSValue(6), arithmetic);
    CHECK(value.status == Status::Returned && value.value->asInt32() == 2);
    arithmetic[1] = static_cast<uint8_t>(PurecapOpcode::op_bitor);
    value = run(jsUndefined(), jsBoolean(true), arithmetic);
    CHECK(value.status == Status::Returned && value.value->asInt32() == 1);
    wideArithmetic[2] = static_cast<uint8_t>(PurecapOpcode::op_bitxor);
    value = run(jsDoubleNumber(-2147483648.75), JSValue(-1), wideArithmetic);
    CHECK(value.status == Status::Returned && value.value->asInt32() == INT32_MAX);
    CHECK(run(JSValue(cell), JSValue(1), wideArithmetic).status == Status::UnsupportedValueType);

    auto shift = std::to_array<uint8_t>({ static_cast<uint8_t>(PurecapOpcode::op_lshift),
        0xff, FirstConstantRegisterIndex8, FirstConstantRegisterIndex8 + 1, 0, ret, 0xff });
    value = run(JSValue(1), JSValue(-1), shift);
    CHECK(value.status == Status::Returned && value.value->asInt32() == INT32_MIN);
    shift[0] = static_cast<uint8_t>(PurecapOpcode::op_rshift);
    value = run(JSValue(-8), jsDoubleNumber(33.75), shift);
    CHECK(value.status == Status::Returned && value.value->asInt32() == -4);
    auto unsignedShift = std::to_array<uint8_t>({ static_cast<uint8_t>(PurecapOpcode::op_urshift),
        0xff, FirstConstantRegisterIndex8, FirstConstantRegisterIndex8 + 1, ret, 0xff });
    value = run(JSValue(-1), jsDoubleNumber(__builtin_inf()), unsignedShift);
    CHECK(value.status == Status::Returned && value.value->isDouble() && value.value->asDouble() == 4294967295.0);
    value = run(JSValue(-1), JSValue(33), unsignedShift);
    CHECK(value.status == Status::Returned && value.value->asInt32() == INT32_MAX);

    value = executePurecapSlice(std::array<uint8_t, 3> { enter, ret, 0xff }, arguments, 2, {}, 1);
    CHECK(value.status == Status::Returned && value.value->isUndefined());
    CHECK(executePurecapSlice(std::array<uint8_t, 3> { enter, ret, 0xfe }, arguments, 2, {}, 1).status == Status::InvalidOperand);
    CHECK(executePurecapSlice(std::array<uint8_t, 2> { enter, enter }, arguments, 2, {}, 1).status == Status::UnsupportedOpcode);
    CHECK(executePurecapSlice(std::array<uint8_t, 2> { wide16, enter }, arguments, 2, {}, 1).status == Status::UnsupportedOpcode);
    CHECK(executePurecapSlice(code, arguments, 1, {}, 2).status == Status::FrameUnavailable);
    std::puts("newlib JSC C-loop initializes variables and executes numeric arithmetic");
    return 1;
}

static int TestCLoopUnaryArithmetic(JSCell* cell)
{
    using namespace JSC::LLInt;
    using Status = PurecapExecutionStatus;
    constexpr auto byte = [](PurecapOpcode opcode) { return static_cast<uint8_t>(opcode); };
    constexpr uint8_t constant = FirstConstantRegisterIndex8;
    constexpr std::array<uint8_t, 7> negate {
        byte(PurecapOpcode::op_negate), 0xff, constant, 0, 0, byte(PurecapOpcode::op_ret), 0xff
    };
    constexpr std::array<uint8_t, 11> increment {
        byte(PurecapOpcode::op_mov), 0xff, constant,
        byte(PurecapOpcode::op_wide16), byte(PurecapOpcode::op_inc), 0xff, 0xff, 1, 0,
        byte(PurecapOpcode::op_ret), 0xff
    };
    auto run = [](std::span<const uint8_t> code, JSValue input) {
        const std::array arguments { jsUndefined(), input };
        const std::array constants { Register(input) };
        return executePurecapSlice(code, arguments, 1, constants);
    };

    auto result = run(negate, JSValue(0));
    CHECK(result.status == Status::Returned && result.value->isDouble());
    CHECK(std::bit_cast<uint64_t>(result.value->asDouble()) == (UINT64_C(1) << 63));
    result = run(negate, JSValue(INT32_MIN));
    CHECK(result.status == Status::Returned && result.value->isDouble() && result.value->asDouble() == 2147483648.0);
    result = run(negate, jsUndefined());
    CHECK(result.status == Status::Returned && __builtin_isnan(result.value->asDouble()));
    CHECK(run(negate, JSValue(cell)).status == Status::UnsupportedValueType);
    CHECK(run(std::span(negate).first(4), JSValue(1)).status == Status::Truncated);

    result = run(increment, JSValue(INT32_MAX));
    CHECK(result.status == Status::Returned && result.offset == 9);
    CHECK(result.value->isDouble() && result.value->asDouble() == 2147483648.0);
    result = run(increment, jsNull());
    CHECK(result.status == Status::Returned && result.value->asInt32() == 1);
    constexpr auto decrement = std::to_array<uint8_t>({ byte(PurecapOpcode::op_dec), 6, 0, byte(PurecapOpcode::op_ret), 6 });
    result = run(decrement, jsDoubleNumber(1.5));
    CHECK(result.status == Status::Returned && result.value->isDouble() && result.value->asDouble() == 0.5);
    constexpr auto invalidWrite = std::to_array<uint8_t>({ byte(PurecapOpcode::op_inc), constant, 0 });
    CHECK(run(invalidWrite, JSValue(1)).status == Status::InvalidOperand);
    constexpr auto toNumber = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_to_number), 0xff, constant, 0, byte(PurecapOpcode::op_ret), 0xff
    });
    constexpr auto toNumeric = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_wide16), byte(PurecapOpcode::op_to_numeric),
        0xff, 0xff, FirstConstantRegisterIndex16, 0, 0, 0, byte(PurecapOpcode::op_ret), 0xff
    });
    result = run(toNumber, jsBoolean(false));
    CHECK(result.status == Status::Returned && result.offset == 4 && result.value->asInt32() == 0);
    result = run(toNumeric, jsUndefined());
    CHECK(result.status == Status::Returned && result.offset == 8 && __builtin_isnan(result.value->asDouble()));
    result = run(toNumeric, jsDoubleNumber(-0.0));
    CHECK(result.status == Status::Returned && result.value->isDouble());
    CHECK(std::bit_cast<uint64_t>(result.value->asDouble()) == (UINT64_C(1) << 63));
    CHECK(run(toNumber, JSValue(cell)).status == Status::UnsupportedValueType);
    CHECK(run(std::span(toNumeric).first(7), jsNull()).status == Status::Truncated);
    auto bitNot = toNumber;
    bitNot[0] = byte(PurecapOpcode::op_bitnot);
    result = run(bitNot, jsDoubleNumber(-0.0));
    CHECK(result.status == Status::Returned && result.value->asInt32() == -1);
    result = run(bitNot, jsDoubleNumber(4294967297.5));
    CHECK(result.status == Status::Returned && result.value->asInt32() == -2);
    CHECK(run(bitNot, JSValue(cell)).status == Status::UnsupportedValueType);
    auto toUnsigned = toNumeric;
    toUnsigned[1] = byte(PurecapOpcode::op_unsigned);
    result = run(toUnsigned, JSValue(-1));
    CHECK(result.status == Status::Returned && result.value->isDouble()
        && result.value->asDouble() == 4294967295.0);
    result = run(toUnsigned, jsDoubleNumber(4294967297.5));
    CHECK(result.status == Status::Returned && result.value->asInt32() == 1);
    for (auto input : { jsDoubleNumber(-0.0), jsDoubleNumber(__builtin_inf()), jsUndefined() }) {
        result = run(toUnsigned, input);
        CHECK(result.status == Status::Returned && result.value->isInt32() && !result.value->asInt32());
    }
    CHECK(run(toUnsigned, JSValue(cell)).status == Status::UnsupportedValueType);
    std::puts("newlib JSC C-loop executes unary numeric arithmetic");
    return 1;
}

static int TestCLoopUnsignedComparisons(JSCell* cell)
{
    using namespace JSC::LLInt;
    using Status = PurecapExecutionStatus;
    constexpr auto byte = [](PurecapOpcode opcode) { return static_cast<uint8_t>(opcode); };
    constexpr auto ret = byte(PurecapOpcode::op_ret);
    auto comparison = std::to_array<uint8_t>({ byte(PurecapOpcode::op_below), 0xff, 6, 7, ret, 0xff });
    auto branch = std::to_array<uint8_t>({ byte(PurecapOpcode::op_wide16),
        byte(PurecapOpcode::op_jbelow), 6, 0, 7, 0, 10, 0, ret, 6, ret, 7 });
    auto run = [](std::span<const uint8_t> code, JSValue lhs, JSValue rhs) {
        const std::array arguments { jsUndefined(), lhs, rhs };
        return executePurecapSlice(code, arguments, 1, {});
    };
    auto matches = [&](JSValue lhs, JSValue rhs, bool expected) {
        auto value = run(comparison, lhs, rhs);
        auto jump = run(branch, lhs, rhs);
        return value.status == Status::Returned && value.value && value.value->isBoolean()
            && value.value->asBoolean() == expected
            && jump.status == Status::Returned && jump.offset == (expected ? 10u : 8u);
    };
    CHECK(matches(JSValue(1), JSValue(-1), true));
    CHECK(matches(JSValue(-1), JSValue(1), false));
    CHECK(matches(JSValue(INT32_MIN), JSValue(INT32_MAX), false));
    CHECK(matches(JSValue(-1), JSValue(-1), false));
    comparison[0] = byte(PurecapOpcode::op_beloweq);
    branch[1] = byte(PurecapOpcode::op_jbeloweq);
    CHECK(matches(JSValue(-1), JSValue(-1), true));
    CHECK(matches(JSValue(INT32_MAX), JSValue(INT32_MIN), true));
    CHECK(run(comparison, jsDoubleNumber(1.0), JSValue(2)).status == Status::UnsupportedValueType);
    CHECK(run(branch, JSValue(1), JSValue(cell)).status == Status::UnsupportedValueType);
    branch[6] = 9;
    CHECK(run(branch, JSValue(0), JSValue(0)).status == Status::InvalidBranchTarget);

    std::puts("newlib JSC C-loop executes unsigned Int32 comparisons and branches");
    return 1;
}

static int TestCLoopValuePredicates(JSCell* cell)
{
    using namespace JSC::LLInt;
    using Status = PurecapExecutionStatus;
    constexpr auto byte = [](PurecapOpcode opcode) { return static_cast<uint8_t>(opcode); };
    auto run = [&](PurecapOpcode opcode, uint8_t source, JSValue argument, size_t variables = 0) {
        const std::array arguments { jsUndefined(), argument };
        const std::array code {
            byte(PurecapOpcode::op_enter), byte(opcode), uint8_t { 0xff },
            source, byte(PurecapOpcode::op_ret), uint8_t { 0xff }
        };
        return executePurecapSlice(code, arguments, 2, {}, variables);
    };
    auto matches = [](const PurecapExecutionResult& result, bool expected) {
        return result.status == Status::Returned && result.value && result.value->isBoolean()
            && result.value->asBoolean() == expected;
    };
    for (auto value : { jsBoolean(false), jsBoolean(true) }) {
        CHECK(matches(run(PurecapOpcode::op_is_boolean, 6, value), true));
        CHECK(matches(run(PurecapOpcode::op_is_number, 6, value), false));
    }
    for (auto value : { JSValue(0), jsDoubleNumber(-0.0), jsDoubleNumber(__builtin_nan("")),
        jsDoubleNumber(__builtin_inf()) }) {
        CHECK(matches(run(PurecapOpcode::op_is_number, 6, value), true));
        CHECK(matches(run(PurecapOpcode::op_is_boolean, 6, value), false));
    }
    for (auto value : { jsNull(), jsUndefined(), JSValue(cell) }) {
        CHECK(matches(run(PurecapOpcode::op_is_number, 6, value), false));
        CHECK(matches(run(PurecapOpcode::op_is_boolean, 6, value), false));
        CHECK(matches(run(PurecapOpcode::op_is_empty, 6, value), false));
    }
    CHECK(matches(run(PurecapOpcode::op_is_empty, 0xff, jsUndefined()), true));
    CHECK(matches(run(PurecapOpcode::op_is_empty, 0xff, jsUndefined(), 1), false));
    CHECK(run(PurecapOpcode::op_is_empty, 0xfd, jsUndefined()).status == Status::InvalidOperand);
    CHECK(run(PurecapOpcode::op_is_number, 0xfe, jsUndefined()).status == Status::InvalidOperand);

    // Reset an initialized completion register to Empty, as finally does.
    const std::array arguments { jsUndefined(), jsUndefined() };
    const std::array constants { Register(JSValue()) };
    uint8_t initialize[] {
        byte(PurecapOpcode::op_enter),
        byte(PurecapOpcode::op_mov), 0xff, FirstConstantRegisterIndex8,
        byte(PurecapOpcode::op_is_empty), 0xfe, 0xff,
        byte(PurecapOpcode::op_ret), 0xfe
    };
    CHECK(matches(executePurecapSlice(initialize, arguments, 2, constants, 1), true));
    initialize[2] = 6;
    CHECK(executePurecapSlice(initialize, arguments, 2, constants, 1).status == Status::InvalidOperand);
    initialize[2] = 0xff;
    initialize[8] = 0xff;
    auto emptyReturn = executePurecapSlice(initialize, arguments, 2, constants, 1);
    CHECK(emptyReturn.status == Status::InvalidOperand && emptyReturn.offset == 7);

    constexpr std::array primitivePredicates {
        PurecapOpcode::op_typeof_is_undefined, PurecapOpcode::op_typeof_is_object,
        PurecapOpcode::op_typeof_is_function, PurecapOpcode::op_is_object,
        PurecapOpcode::op_is_callable, PurecapOpcode::op_is_constructor
    };
    for (auto opcode : primitivePredicates) {
        CHECK(matches(run(opcode, 6, jsUndefined()), opcode == PurecapOpcode::op_typeof_is_undefined));
        CHECK(matches(run(opcode, 6, jsNull()), opcode == PurecapOpcode::op_typeof_is_object));
        CHECK(matches(run(opcode, 6, jsBoolean(true)), false));
        CHECK(matches(run(opcode, 6, JSValue(42)), false));
        CHECK(run(opcode, 6, JSValue(cell)).status == Status::UnsupportedValueType);
        CHECK(run(opcode, 0xfe, jsUndefined()).status == Status::InvalidOperand);
    }

    std::puts("newlib JSC C-loop classifies Boolean Number and Empty slots");
    return 1;
}

static int TestCLoopArguments(JSCell* cell)
{
    using namespace JSC::LLInt;
    using Status = PurecapExecutionStatus;
    constexpr auto byte = [](PurecapOpcode opcode) { return static_cast<uint8_t>(opcode); };
    const std::array arguments { jsBoolean(true), JSValue(cell) };
    auto get = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_wide16), byte(PurecapOpcode::op_get_argument),
        0xff, 0xff, 1, 0, 0, 0, byte(PurecapOpcode::op_ret), 0xff
    });
    auto result = executePurecapSlice(get, arguments, 1, {});
    CHECK(result.status == Status::Returned && result.value && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), cell));
    get[4] = 0;
    result = executePurecapSlice(get, arguments, 1, {});
    CHECK(result.status == Status::Returned && result.value && result.value->isTrue());
    get[4] = 2;
    result = executePurecapSlice(get, arguments, 1, {});
    CHECK(result.status == Status::Returned && result.value && result.value->isUndefined());
    get[4] = get[5] = 0xff;
    CHECK(executePurecapSlice(get, arguments, 1, {}).status == Status::InvalidOperand);

    auto count = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_argument_count), 0xff, byte(PurecapOpcode::op_ret), 0xff
    });
    for (size_t slots : { 1, 2 }) {
        result = executePurecapSlice(count, std::span(arguments).first(slots), 1, {});
        CHECK(result.status == Status::Returned && result.value && result.value->isInt32());
        CHECK(result.value->asInt32() == static_cast<int32_t>(slots) - 1);
    }
    count[1] = FirstConstantRegisterIndex8;
    CHECK(executePurecapSlice(count, arguments, 1, {}).status == Status::InvalidOperand);
    return 1;
}

static int TestCLoopNullish(JSCell* cell)
{
    using namespace JSC::LLInt;
    using Status = PurecapExecutionStatus;
    constexpr auto byte = [](PurecapOpcode opcode) { return static_cast<uint8_t>(opcode); };
    constexpr auto ret = byte(PurecapOpcode::op_ret);
    auto run = [](std::span<const uint8_t> code, JSValue value) {
        const std::array arguments { jsUndefined(), value, jsUndefined() };
        return executePurecapSlice(code, arguments, 1, {});
    };
    auto matches = [](const PurecapExecutionResult& result, bool expected) {
        return result.status == Status::Returned && result.value && result.value->isBoolean()
            && result.value->asBoolean() == expected;
    };
    auto nan = jsDoubleNumber(__builtin_nan(""));
    constexpr auto isNullish = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_is_undefined_or_null), 0xff, 6, ret, 0xff
    });
    auto nullish = std::to_array<uint8_t>({ byte(PurecapOpcode::op_wide16),
        byte(PurecapOpcode::op_jundefined_or_null), 6, 0, 8, 0, ret, 6, ret, 7 });
    auto nonNullish = nullish;
    nonNullish[1] = byte(PurecapOpcode::op_jnundefined_or_null);
    auto returnsAt = [](const PurecapExecutionResult& result, size_t offset) {
        return result.status == Status::Returned && result.offset == offset;
    };
    for (auto value : { jsUndefined(), jsNull() }) {
        CHECK(matches(run(isNullish, value), true));
        CHECK(returnsAt(run(nullish, value), 8));
        CHECK(returnsAt(run(nonNullish, value), 6));
    }
    for (auto value : { jsBoolean(false), JSValue(0), nan, JSValue(cell) }) {
        CHECK(matches(run(isNullish, value), false));
        auto result = run(nullish, value);
        CHECK(returnsAt(result, 6));
        if (value.isCell())
            CHECK(__builtin_cheri_equal_exact(result.value->asCell(), cell));
        CHECK(returnsAt(run(nonNullish, value), 8));
    }
    nullish[4] = 7;
    CHECK(run(nullish, jsNull()).status == Status::InvalidBranchTarget);

    std::puts("newlib JSC C-loop executes nullish predicates and branches");
    return 1;
}

static int TestCLoopPrimitiveLogic(JSCell* cell)
{
    using namespace JSC::LLInt;
    using Status = PurecapExecutionStatus;
    constexpr auto byte = [](PurecapOpcode opcode) { return static_cast<uint8_t>(opcode); };
    constexpr auto logicalNot = std::to_array<uint8_t>({ byte(PurecapOpcode::op_not), 0xff, 6, byte(PurecapOpcode::op_ret), 0xff });
    constexpr auto strictEq = std::to_array<uint8_t>({ byte(PurecapOpcode::op_stricteq), 0xff, 6, 7, byte(PurecapOpcode::op_ret), 0xff });
    auto strictNeq = strictEq;
    strictNeq[0] = byte(PurecapOpcode::op_nstricteq);
    auto run = [](std::span<const uint8_t> code, JSValue left, JSValue right = jsUndefined()) {
        const std::array arguments { jsUndefined(), left, right };
        return executePurecapSlice(code, arguments, 1, {});
    };
    auto matches = [](const PurecapExecutionResult& result, bool expected) {
        return result.status == Status::Returned && result.value && result.value->isBoolean()
            && result.value->asBoolean() == expected;
    };

    auto nan = jsDoubleNumber(__builtin_nan(""));
    for (auto value : { jsUndefined(), jsNull(), jsBoolean(false), JSValue(0), jsDoubleNumber(-0.0), nan })
        CHECK(matches(run(logicalNot, value), true));
    for (auto value : { jsBoolean(true), JSValue(-1), jsDoubleNumber(0.5), jsDoubleNumber(__builtin_inf()) })
        CHECK(matches(run(logicalNot, value), false));
    CHECK(matches(run(strictEq, JSValue(0), jsDoubleNumber(-0.0)), true));
    CHECK(matches(run(strictEq, JSValue(1), jsDoubleNumber(1.0)), true));
    CHECK(matches(run(strictEq, jsNull(), jsNull()), true));
    CHECK(matches(run(strictEq, jsUndefined(), jsUndefined()), true));
    CHECK(matches(run(strictEq, jsNull(), jsUndefined()), false));
    CHECK(matches(run(strictEq, jsBoolean(true), JSValue(1)), false));
    CHECK(matches(run(strictEq, nan, nan), false));
    CHECK(matches(run(strictNeq, nan, nan), true));
    CHECK(matches(run(strictNeq, jsBoolean(false), jsBoolean(false)), false));
    CHECK(run(logicalNot, JSValue(cell)).status == Status::UnsupportedValueType);
    CHECK(run(strictEq, JSValue(cell), JSValue(cell)).status == Status::UnsupportedValueType);
    CHECK(run(std::span(strictEq).first(3), JSValue(1)).status == Status::Truncated);
    auto eq = strictEq;
    eq[0] = byte(PurecapOpcode::op_eq);
    auto neq = eq;
    neq[0] = byte(PurecapOpcode::op_neq);
    CHECK(matches(run(eq, jsNull(), jsUndefined()), true));
    CHECK(matches(run(eq, jsBoolean(true), JSValue(1)), true));
    CHECK(matches(run(eq, jsDoubleNumber(-0.0), jsBoolean(false)), true));
    CHECK(matches(run(eq, JSValue(0), jsNull()), false));
    CHECK(matches(run(eq, jsUndefined(), jsBoolean(false)), false));
    CHECK(matches(run(neq, nan, nan), true));
    CHECK(matches(run(neq, JSValue(1), jsBoolean(true)), false));
    CHECK(run(eq, JSValue(cell), jsNull()).status == Status::UnsupportedValueType);

    auto eqNull = logicalNot;
    eqNull[0] = byte(PurecapOpcode::op_eq_null);
    CHECK(matches(run(eqNull, jsUndefined()), true));
    CHECK(matches(run(eqNull, JSValue(0)), false));
    eqNull[0] = byte(PurecapOpcode::op_neq_null);
    CHECK(matches(run(eqNull, jsNull()), false));
    CHECK(run(eqNull, JSValue(cell)).status == Status::UnsupportedValueType);

    constexpr auto ret = byte(PurecapOpcode::op_ret);
    auto branch = std::to_array<uint8_t>({ byte(PurecapOpcode::op_wide16),
        byte(PurecapOpcode::op_jeq), 6, 0, 7, 0, 10, 0, ret, 6, ret, 7 });
    auto branched = run(branch, jsBoolean(true), JSValue(1));
    CHECK(branched.status == Status::Returned && branched.offset == 10);
    branch[1] = byte(PurecapOpcode::op_jneq);
    branched = run(branch, jsBoolean(true), JSValue(1));
    CHECK(branched.status == Status::Returned && branched.offset == 8);
    branch[6] = 9;
    CHECK(run(branch, nan, nan).status == Status::InvalidBranchTarget);
    branch[6] = 10;
    branch[1] = byte(PurecapOpcode::op_jstricteq);
    branched = run(branch, JSValue(0), jsDoubleNumber(-0.0));
    CHECK(branched.status == Status::Returned && branched.offset == 10);
    branched = run(branch, jsBoolean(true), JSValue(1));
    CHECK(branched.status == Status::Returned && branched.offset == 8);
    branched = run(branch, jsNull(), jsUndefined());
    CHECK(branched.status == Status::Returned && branched.offset == 8);
    CHECK(run(branch, JSValue(cell), JSValue(cell)).status == Status::UnsupportedValueType);
    branch[1] = byte(PurecapOpcode::op_jnstricteq);
    branched = run(branch, nan, nan);
    CHECK(branched.status == Status::Returned && branched.offset == 10);
    auto nullBranch = std::to_array<uint8_t>({ byte(PurecapOpcode::op_jeq_null), 6, 5, ret, 6, ret, 5 });
    branched = run(nullBranch, jsUndefined());
    CHECK(branched.status == Status::Returned && branched.offset == 5);
    nullBranch[0] = byte(PurecapOpcode::op_jneq_null);
    branched = run(nullBranch, jsNull());
    CHECK(branched.status == Status::Returned && branched.offset == 3);
    auto strictBranch = std::to_array<uint8_t>({ byte(PurecapOpcode::op_jstricteq), 6, 7, 6, ret, 6, ret, 7 });
    branched = run(strictBranch, jsNull(), jsNull());
    CHECK(branched.status == Status::Returned && branched.offset == 6);
    strictBranch[3] = 5;
    CHECK(run(strictBranch, jsNull(), jsNull()).status == Status::InvalidBranchTarget);

    std::puts("newlib JSC C-loop executes primitive logical operations");
    return 1;
}

static int TestCLoopBranches(JSCell* cell)
{
    using namespace JSC::LLInt;
    using Status = PurecapExecutionStatus;
    constexpr auto byte = [](PurecapOpcode opcode) { return static_cast<uint8_t>(opcode); };
    constexpr auto jump = byte(PurecapOpcode::op_jmp);
    constexpr auto jtrue = byte(PurecapOpcode::op_jtrue);
    constexpr auto jfalse = byte(PurecapOpcode::op_jfalse);
    constexpr auto wide16 = byte(PurecapOpcode::op_wide16);
    constexpr auto wide32 = byte(PurecapOpcode::op_wide32);
    constexpr auto move = byte(PurecapOpcode::op_mov);
    constexpr auto dec = byte(PurecapOpcode::op_dec);
    constexpr auto nop = byte(PurecapOpcode::op_nop);
    constexpr auto ret = byte(PurecapOpcode::op_ret);
    constexpr auto select = std::to_array<uint8_t>({ jfalse, 6, 5, ret, 6, ret, 5 });
    auto run = [](std::span<const uint8_t> code, JSValue input, size_t budget = 100) {
        const std::array arguments { JSValue(17), input };
        return executePurecapSlice(code, arguments, 1, {}, 0, budget);
    };

    auto result = run(select, jsDoubleNumber(__builtin_nan("")));
    CHECK(result.status == Status::Returned && result.offset == 5 && result.value->asInt32() == 17);
    result = run(select, JSValue(3));
    CHECK(result.status == Status::Returned && result.offset == 3 && result.value->asInt32() == 3);
    CHECK(run(select, JSValue(cell)).status == Status::UnsupportedValueType);

    constexpr auto forward = std::to_array<uint8_t>({ wide16, jump, 6, 0, ret, 6, ret, 5 });
    result = run(forward, JSValue(3));
    CHECK(result.status == Status::Returned && result.offset == 6 && result.value->asInt32() == 17);
    constexpr auto loop = std::to_array<uint8_t>({
        move, 0xff, 6, dec, 0xff, 0,
        wide32, jtrue, 0xff, 0xff, 0xff, 0xff, 0xfd, 0xff, 0xff, 0xff,
        ret, 0xff
    });
    result = run(loop, JSValue(3));
    CHECK(result.status == Status::Returned && result.offset == 16 && result.value->asInt32() == 0);
    result = run(std::to_array<uint8_t>({ nop, jump, 0xff }), jsUndefined(), 4);
    CHECK(result.status == Status::InstructionLimit && result.offset == 0);

    CHECK(run(std::to_array<uint8_t>({ jump, 0 }), jsUndefined()).status == Status::InvalidBranchTarget);
    CHECK(run(std::to_array<uint8_t>({ jump, 0xff }), jsUndefined()).status == Status::InvalidBranchTarget);
    CHECK(run(std::to_array<uint8_t>({ jump, 2 }), jsUndefined()).status == Status::InvalidBranchTarget);
    CHECK(run(std::to_array<uint8_t>({ jump, 3, wide16, ret, 5, 0 }), jsUndefined()).status == Status::InvalidBranchTarget);
    CHECK(run(std::to_array<uint8_t>({ jump, 3, ret, 5 }), jsUndefined()).status == Status::InvalidBranchTarget);
    CHECK(run(std::to_array<uint8_t>({ jtrue, 6 }), JSValue(1)).status == Status::Truncated);
    std::puts("newlib JSC C-loop executes bounded branches and validates targets");
    return 1;
}

static int TestCLoopNumericComparisons(JSCell* cell)
{
    using namespace JSC::LLInt;
    using Status = PurecapExecutionStatus;
    constexpr auto byte = [](PurecapOpcode opcode) { return static_cast<uint8_t>(opcode); };
    constexpr auto ret = byte(PurecapOpcode::op_ret);
    auto code = std::to_array<uint8_t>({ 0, 6, 6, 7, ret, 6 });
    auto run = [&](JSValue left, JSValue right) {
        const std::array arguments { jsUndefined(), left, right };
        return executePurecapSlice(code, arguments, 0, {});
    };
    auto returnsBoolean = [](const PurecapExecutionResult& result, bool expected) {
        return result.status == Status::Returned && result.value && result.value->isBoolean()
            && result.value->asBoolean() == expected;
    };

    struct ComparisonCase {
        PurecapOpcode opcode;
        bool ascending;
        bool equal;
    };
    constexpr ComparisonCase cases[] {
        { PurecapOpcode::op_less, true, false },
        { PurecapOpcode::op_lesseq, true, true },
        { PurecapOpcode::op_greater, false, false },
        { PurecapOpcode::op_greatereq, false, true },
    };
    const auto nan = jsDoubleNumber(__builtin_nan(""));
    for (const auto& test : cases) {
        code[0] = byte(test.opcode);
        CHECK(returnsBoolean(run(JSValue(1), jsDoubleNumber(2.5)), test.ascending));
        CHECK(returnsBoolean(run(jsDoubleNumber(2.5), JSValue(1)), !test.ascending));
        CHECK(returnsBoolean(run(JSValue(0), jsDoubleNumber(-0.0)), test.equal));
        CHECK(returnsBoolean(run(nan, JSValue(2)), false));
        CHECK(returnsBoolean(run(JSValue(2), nan), false));
        CHECK(returnsBoolean(run(JSC::jsNull(), JSC::jsBoolean(true)), test.ascending));
        CHECK(returnsBoolean(run(JSC::jsBoolean(true), JSC::jsNull()), !test.ascending));
        CHECK(returnsBoolean(run(JSC::jsBoolean(false), JSC::jsNull()), test.equal));
        CHECK(returnsBoolean(run(JSC::jsUndefined(), JSC::jsNull()), false));
        CHECK(returnsBoolean(run(JSC::jsNull(), JSC::jsUndefined()), false));
    }
    CHECK(run(JSValue(2), JSValue(cell)).status == Status::UnsupportedValueType);
    code[2] = 0xff;
    CHECK(run(JSValue(1), JSValue(2)).status == Status::InvalidOperand);

    constexpr auto wideCode = std::to_array<uint8_t>({
        byte(PurecapOpcode::op_wide16), byte(PurecapOpcode::op_less),
        0xff, 0xff, 6, 0, 7, 0, ret, 0xff
    });
    const std::array arguments { jsUndefined(), JSValue(1), jsDoubleNumber(__builtin_inf()) };
    CHECK(returnsBoolean(executePurecapSlice(wideCode, arguments, 1, {}), true));
    CHECK(executePurecapSlice(std::span(wideCode).first(7), arguments, 1, {}).status == Status::Truncated);
    std::puts("newlib JSC C-loop stores numeric comparison results");
    return 1;
}

static int TestCLoopNumericBranches(JSCell* cell)
{
    using namespace JSC::LLInt;
    using Status = PurecapExecutionStatus;
    constexpr auto byte = [](PurecapOpcode opcode) { return static_cast<uint8_t>(opcode); };
    constexpr auto ret = byte(PurecapOpcode::op_ret);
    constexpr auto inc = byte(PurecapOpcode::op_inc);
    constexpr auto loopHint = byte(PurecapOpcode::op_loop_hint);
    constexpr auto checkTraps = byte(PurecapOpcode::op_check_traps);
    constexpr auto wide16 = byte(PurecapOpcode::op_wide16);
    constexpr auto jless = byte(PurecapOpcode::op_jless);
    constexpr auto jnless = byte(PurecapOpcode::op_jnless);
    constexpr auto loop = std::to_array<uint8_t>({
        loopHint, checkTraps, inc, 6, 0, wide16, jless, 6, 0, 7, 0, 0xfb, 0xff, ret, 6
    });
    const std::array loopArguments { jsUndefined(), JSValue(0), JSValue(5) };
    auto result = executePurecapSlice(loop, loopArguments, 0, {});
    CHECK(result.status == Status::Returned && result.offset == 13 && result.value->asInt32() == 5);
    CHECK(executePurecapSlice(loop, loopArguments, 0, {}, 0, 3).status == Status::InstructionLimit);

    PurecapSafepoint interruptAtTrapCheck {
        [](void*, size_t offset, const PurecapExecutionRoots&) { return offset != 1; }
    };
    result = executePurecapSlice(loop, loopArguments, 0, {}, 0, 100, {}, interruptAtTrapCheck);
    CHECK(result.status == Status::Interrupted && result.offset == 1);

    auto branch = std::to_array<uint8_t>({ jless, 6, 7, 6, ret, 6, ret, 7 });
    auto run = [&](JSValue left, JSValue right) {
        const std::array arguments { jsUndefined(), left, right };
        return executePurecapSlice(branch, arguments, 0, {});
    };
    struct BranchCase {
        PurecapOpcode opcode;
        size_t increasingOffset;
        size_t equalOffset;
        size_t unorderedOffset;
    };
    constexpr BranchCase cases[] {
        { PurecapOpcode::op_jless, 6, 4, 4 },
        { PurecapOpcode::op_jlesseq, 6, 6, 4 },
        { PurecapOpcode::op_jgreater, 4, 4, 4 },
        { PurecapOpcode::op_jgreatereq, 4, 6, 4 },
        { PurecapOpcode::op_jnless, 4, 6, 6 },
        { PurecapOpcode::op_jnlesseq, 4, 4, 6 },
        { PurecapOpcode::op_jngreater, 6, 6, 6 },
        { PurecapOpcode::op_jngreatereq, 6, 4, 6 },
    };
    auto nan = jsDoubleNumber(__builtin_nan(""));
    auto returnsAt = [](const PurecapExecutionResult& execution, size_t offset) {
        return execution.status == Status::Returned && execution.offset == offset;
    };
    for (const auto& test : cases) {
        branch[0] = byte(test.opcode);
        CHECK(returnsAt(run(JSValue(1), jsDoubleNumber(2.5)), test.increasingOffset));
        CHECK(returnsAt(run(JSValue(0), jsDoubleNumber(-0.0)), test.equalOffset));
        CHECK(returnsAt(run(nan, JSValue(2)), test.unorderedOffset));
        CHECK(returnsAt(run(JSC::jsNull(), JSC::jsBoolean(true)), test.increasingOffset));
        CHECK(returnsAt(run(JSC::jsBoolean(false), JSC::jsNull()), test.equalOffset));
        CHECK(returnsAt(run(JSC::jsUndefined(), JSC::jsNull()), test.unorderedOffset));
        CHECK(run(JSValue(cell), JSValue(2)).status == Status::UnsupportedValueType);
    }

    branch[0] = jnless;
    branch[2] = 0xff;
    CHECK(run(JSValue(1), JSValue(2)).status == Status::InvalidOperand);
    branch[2] = 7;
    branch[3] = 1;
    CHECK(run(nan, JSValue(2)).status == Status::InvalidBranchTarget);
    std::puts("newlib JSC C-loop executes numeric comparison branches and loop hints");
    return 1;
}

static int TestCLoopOutOfLineJumps()
{
    using namespace JSC::LLInt;
    using Status = PurecapExecutionStatus;
    constexpr auto byte = [](PurecapOpcode opcode) { return static_cast<uint8_t>(opcode); };
    constexpr auto jump = byte(PurecapOpcode::op_jmp);
    constexpr auto ret = byte(PurecapOpcode::op_ret);
    std::array<uint8_t, 133> distantBranches;
    distantBranches.fill(byte(PurecapOpcode::op_nop));
    distantBranches[0] = jump;
    distantBranches[1] = 0;
    distantBranches[2] = ret;
    distantBranches[3] = 5;
    distantBranches[131] = jump;
    distantBranches[132] = 0;
    const std::array arguments { JSValue(42) };
    auto run = [&](std::span<const uint8_t> code, std::span<const PurecapOutOfLineJump> targets, size_t budget = 10) {
        return executePurecapSlice(code, arguments, 0, {}, 0, budget, targets);
    };

    constexpr std::array targets { PurecapOutOfLineJump { 0, 131 }, PurecapOutOfLineJump { 131, -129 } };
    auto result = run(distantBranches, targets);
    CHECK(result.status == Status::Returned && result.offset == 2 && result.value->asInt32() == 42);
    result = run(distantBranches, std::span(targets).first(1));
    CHECK(result.status == Status::InvalidBranchTarget && result.offset == 131);

    constexpr auto wide = std::to_array<uint8_t>({ byte(PurecapOpcode::op_wide16), jump, 0, 0, ret, 5 });
    constexpr std::array wideTarget { PurecapOutOfLineJump { 0, 4 } };
    CHECK(run(wide, wideTarget).status == Status::Returned);
    constexpr std::array middleOfInstruction { PurecapOutOfLineJump { 0, 1 } };
    CHECK(run(wide, middleOfInstruction).status == Status::InvalidBranchTarget);
    constexpr std::array duplicate { wideTarget[0], wideTarget[0] };
    CHECK(run(wide, duplicate).status == Status::InvalidBranchTarget);
    constexpr std::array unsorted { targets[1], targets[0] };
    CHECK(run(distantBranches, unsorted).status == Status::InvalidBranchTarget);
    constexpr std::array outsideCode { PurecapOutOfLineJump { 0, INT32_MIN } };
    CHECK(run(wide, outsideCode).status == Status::InvalidBranchTarget);

    constexpr std::array selfTarget { PurecapOutOfLineJump { 0, 0 } };
    result = run(std::to_array<uint8_t>({ jump, 0 }), selfTarget, 3);
    CHECK(result.status == Status::InstructionLimit && result.offset == 0);
    std::puts("newlib JSC C-loop resolves out-of-line branch targets");
    return 1;
}

static int TestCLoopSafepoints(JSCell* argumentCell, JSCell* constantCell)
{
    using namespace JSC::LLInt;
    using Status = PurecapExecutionStatus;
    constexpr auto byte = [](PurecapOpcode opcode) { return static_cast<uint8_t>(opcode); };
    constexpr auto move = byte(PurecapOpcode::op_mov);
    constexpr auto code = std::to_array<uint8_t>({
        move, 0xff, FirstConstantRegisterIndex8,
        move, 0xfe, 7,
        byte(PurecapOpcode::op_dec), 0xfe, 0,
        byte(PurecapOpcode::op_jtrue), 0xfe, 0xfd,
        byte(PurecapOpcode::op_ret), 0xff
    });
    const std::array arguments { jsUndefined(), JSValue(argumentCell), JSValue(3) };
    const std::array constants { Register(JSValue(constantCell)), Register::withInt(42) };
    struct State {
        JSCell* argument;
        JSCell* constant;
        size_t polls { 0 };
        bool valid { true };
        bool interrupt { false };
    };
    auto callback = [](void* context, size_t nextOffset, const PurecapExecutionRoots& roots) {
        auto& state = *static_cast<State*>(context);
        bool atEntry = state.polls++ == 0;
        size_t visited = 0;
        state.valid &= nextOffset == (atEntry ? 0 : 6);
        auto stopped = roots.visit([](JSCell*) { return false; });
        auto walked = roots.visit([&](JSCell* cell) {
            auto* expected = visited++ == 0 ? state.argument : state.constant;
            state.valid &= __builtin_cheri_equal_exact(cell, expected);
            return true;
        });
        state.valid &= visited == (atEntry ? 2 : 3) && stopped == PurecapWalkResult::Stopped
            && walked == PurecapWalkResult::Complete;
        return atEntry || !state.interrupt;
    };

    State running { argumentCell, constantCell };
    auto result = executePurecapSlice(code, arguments, 2, constants, 0, 20, {}, { callback, &running });
    CHECK(running.valid && running.polls == 3);
    CHECK(result.status == Status::Returned && result.value && result.value->isCell());
    CHECK(__builtin_cheri_equal_exact(result.value->asCell(), constantCell));
    State interrupted { argumentCell, constantCell };
    interrupted.interrupt = true;
    result = executePurecapSlice(code, arguments, 2, constants, 0, 20, {}, { callback, &interrupted });
    CHECK(interrupted.valid && interrupted.polls == 2);
    CHECK(result.status == Status::Interrupted && result.offset == 6 && !result.value);
    std::puts("newlib JSC C-loop safepoints expose live capability roots");
    return 1;
}

extern "C" int NewlibJscFrameSelfTest()
{
    static_assert(stackAlignmentBytes() == alignof(Register));
    static_assert(stackAlignmentRegisters() == 1 && logStackAlignmentRegisters() == 0);
    static_assert(roundArgumentCountToAlignFrame(3) == 3);
    static_assert(roundLocalRegisterCountForFramePointerOffset(5) == 5);
    static_assert(roundArgumentCountToAlignFrame(UINT_MAX) == UINT_MAX);
    alignas(Register) unsigned char alignedSlot[sizeof(Register)] {};
    CHECK(isStackAligned(alignedSlot) && !isStackAligned(alignedSlot + 1));
    static_assert(SPICEOS_EXP_VALUE_BYTES == sizeof(EncodedJSValue));
    static_assert(SPICEOS_EXP_VALUE_ALIGNMENT == alignof(EncodedJSValue));
    static_assert(SPICEOS_EXP_REGISTER_ALIGNMENT == alignof(Register));
    static_assert(SPICEOS_EXP_FRAME_HEADER_ALIGNMENT == alignof(PurecapCallFrameHeader));
    static_assert(SPICEOS_EXP_VALUE_PAYLOAD_OFFSET % alignof(JSCell*) == 0);
    static_assert(SPICEOS_EXP_REGISTER_BYTES==sizeof(Register));
    static_assert(SPICEOS_EXP_FRAME_HEADER_BYTES==sizeof(PurecapCallFrameHeader));
    static_assert(SPICEOS_EXP_CALLEE_OFFSET==offsetof(PurecapCallFrameHeader,callee));
    static_assert(SPICEOS_EXP_ARGUMENT_COUNT_OFFSET==offsetof(PurecapCallFrameHeader,argumentCountIncludingThis));
    auto raw=static_cast<unsigned char*>(std::malloc(256));CHECK(raw);
    auto p=reinterpret_cast<JSCell*>(__builtin_cheri_bounds_set_exact(raw+32,16));
    auto ro=__builtin_cheri_perms_and(p,~(__CHERI_CAP_PERMISSION_PERMIT_STORE__|__CHERI_CAP_PERMISSION_PERMIT_STORE_CAPABILITY__));
    const auto encodedCell = JSValue::encode(JSValue(ro));
    const auto* cellBytes = reinterpret_cast<const unsigned char*>(&encodedCell);
    uint32_t kind = 0;
    std::memcpy(&kind, cellBytes + SPICEOS_EXP_VALUE_KIND_OFFSET, sizeof(kind));
    CHECK(kind == SPICEOS_EXP_VALUE_KIND_CELL);
    JSCell* copiedCell = nullptr;
    std::memmove(&copiedCell, cellBytes + SPICEOS_EXP_VALUE_PAYLOAD_OFFSET, sizeof(copiedCell));
    CHECK(__builtin_cheri_equal_exact(copiedCell, ro));
    const auto encodedDouble = EncodedJSValue::number(-0.0);
    const auto* doubleBytes = reinterpret_cast<const unsigned char*>(&encodedDouble);
    std::memcpy(&kind, doubleBytes + SPICEOS_EXP_VALUE_KIND_OFFSET, sizeof(kind));
    CHECK(kind == SPICEOS_EXP_VALUE_KIND_DOUBLE);
    uint64_t doubleBits = 0;
    std::memcpy(&doubleBits, doubleBytes + SPICEOS_EXP_VALUE_PAYLOAD_OFFSET, sizeof(doubleBits));
    CHECK(doubleBits == (UINT64_C(1) << 63));
    CHECK(TestCLoopUnsignedComparisons(ro));
    CHECK(TestCLoopValuePredicates(ro));
    CHECK(TestCLoopArguments(ro));
    CHECK(TestCLoopNullish(ro));
    CHECK(TestBytecodeOperands(p, ro));
    CHECK(TestVarargsDestination(ro));
    CHECK(TestCalleeReservation(ro));
    CHECK(TestNativeCalleeSlot(ro));
    CHECK(TestCLoopHostCall(ro));
    CHECK(TestCLoopBytecodeCall(ro, p));
    CHECK(TestCLoopSlice(ro));
    CHECK(TestCLoopProtoEntry(ro));
    CHECK(TestCLoopArithmetic(ro));
    CHECK(TestCLoopUnaryArithmetic(ro));
    CHECK(TestCLoopPrimitiveLogic(ro));
    CHECK(TestCLoopBranches(ro));
    CHECK(TestCLoopNumericComparisons(ro));
    CHECK(TestCLoopNumericBranches(ro));
    CHECK(TestCLoopOutOfLineJumps());
    CHECK(TestCLoopSafepoints(p, ro));
    std::array<JSValue,3> args={JSValue(ro),JSValue(p),JSValue(17)};
    PurecapFrameStack stack;
    CHECK(!stack.top()&&stack.size()==0&&!stack.pop());
    CHECK(stack.walk([](const CallFrame&,size_t){return false;})==PurecapWalkResult::Complete);
    CHECK(!stack.push(JSValue(p),{},0)&&stack.size()==0);
    CHECK(!stack.push(JSValue(p),args,SIZE_MAX)&&stack.size()==0);
    auto code=reinterpret_cast<CodeBlock*>(__builtin_cheri_bounds_set_exact(raw+64,16));
    CHECK(stack.push(JSValue(p),args,2,PC,code,11));
    CallFrame* first=stack.top();CHECK(first&&stack.size()==1&&!first->callerFrame());
    CHECK(first->local(0)->isEmpty()&&first->localCount()==2);
    CHECK(first->setLocal(0,JSValue(ro)));
    CHECK(first->argument(2).isUndefined()&&!first->setArgument(2,JSValue(19)));
    CHECK(first->argumentCount()==2&&first->getArgumentUnsafe(SIZE_MAX).isUndefined());
    CHECK(__builtin_cheri_equal_exact(first->uncheckedArgument(0).asCell(),p));
    CHECK(__builtin_cheri_equal_exact(first->newTarget().asCell(),ro));
    CHECK(!first->setArgumentCountIncludingThis(0)&&!first->setArgumentCountIncludingThis(4));
    CHECK(first->codeBlock()==code&&first->callSiteAsRawBits()==11);
    CHECK(first->setCodeBlock(nullptr)&&!first->codeBlock());
    CHECK(first->setCodeBlock(code)&&__builtin_cheri_equal_exact(first->codeBlock(),code));
    CHECK(__builtin_cheri_equal_exact(first->header().returnPC,PC));
    CHECK(__builtin_cheri_equal_exact(first->returnPCForInspection(), reinterpret_cast<void*>(PC)));
    CHECK(first->recordBytecodeOffset(7) && first->bytecodeIndex().offset() == 7);
    CHECK(!first->recordBytecodeOffset(SIZE_MAX) && first->bytecodeIndex().offset() == 7);
    CHECK(!stack.push(JSValue(p),args,SIZE_MAX)&&stack.top()==first);
    std::array<JSValue,1> innerArgs={JSValue(ro)};
    CHECK(stack.push(JSValue(ro),innerArgs,1,PC,nullptr,22));
    CallFrame* second=stack.top();CHECK(second!=first&&second->callerFrame()==first);
    unsigned firstAndCallers = 0;
    CHECK(StackVisitor::visitFrom(first, [&](const CallFrame& frame, size_t depth) {
        ++firstAndCallers;
        return __builtin_cheri_equal_exact(&frame, first) && depth == 0 && !stack.pop();
    }) == PurecapWalkResult::Complete);
    CHECK(firstAndCallers == 1);
    CHECK(StackVisitor::visitFrom(second, [](const CallFrame&, size_t) { return false; }) == PurecapWalkResult::Stopped);
    CHECK(first->setCallSiteIndex(BytecodeIndex(7).asBits()));
    CHECK(second->setCodeBlock(code) && second->setCallSiteIndex(BytecodeIndex(13).asBits()));
    auto bothMatch = [&](CodeBlock* block, BytecodeIndex index) {
        return __builtin_cheri_equal_exact(block, code) && index.offset() >= 7;
    };
    auto handler = StackVisitor::findHandlerFrame(second, bothMatch);
    CHECK(__builtin_cheri_equal_exact(handler.match, second) && handler.last == second);
    second->setCallee(reinterpret_cast<NativeCallee*>(ro));
    handler = StackVisitor::findHandlerFrame(second, bothMatch);
    CHECK(__builtin_cheri_equal_exact(handler.match, first) && handler.last == first);
    handler = StackVisitor::findHandlerFrame(second, [](CodeBlock*, BytecodeIndex) { return false; });
    CHECK(!handler.match && __builtin_cheri_equal_exact(handler.last, first));
    CHECK(second->setCallee(JSValue(ro)) && second->setCodeBlock(nullptr));
    CHECK(second->setCallSiteIndex(22));

    CHECK(first->setCallSiteIndex(12)&&first->setArgument(1,JSValue(-7)));
    CHECK(__builtin_cheri_equal_exact(second->header().callerFrame,&first->header()));
    size_t visits=0;bool mutationsBlocked=true,reentrantBlocked=true,order=true;
    auto result=StackVisitor::visit(stack,[&](const CallFrame& frame,size_t index){
        order=order&&(&frame==(index?first:second));visits++;
        mutationsBlocked=mutationsBlocked&&!stack.pop()&&!stack.push(JSValue(p),innerArgs,0)
            &&!first->setLocal(0,JSValue(0))&&!second->setCallee(JSValue(0))
            &&!first->setArgumentCountIncludingThis(1)&&!second->setCallSiteIndex(33)
            &&!first->setCodeBlock(nullptr);
        reentrantBlocked=reentrantBlocked&&stack.walk([](const CallFrame&,size_t){return true;})==PurecapWalkResult::Reentrant;
        return true;
    });
    CHECK(result==PurecapWalkResult::Complete&&visits==2&&order&&mutationsBlocked&&reentrantBlocked);
    CHECK(__builtin_cheri_equal_exact(first->codeBlock(),code));
    CHECK(first->setCallSiteIndex(13)); // Walk guard was released.
    CHECK(StackVisitor::visit(stack,[](const CallFrame&,size_t){return false;})==PurecapWalkResult::Stopped);
    size_t roots=0;bool rootMetadata=true;
    result=StackVisitor::visitValueCells(stack,[&](JSCell* cell,const CallFrame& frame,size_t depth,StackVisitor::ValueSlot kind,size_t index){
        auto expected=depth==0||kind==StackVisitor::ValueSlot::This||kind==StackVisitor::ValueSlot::Local?ro:p;
        rootMetadata=rootMetadata&&__builtin_cheri_equal_exact(cell,expected);
        rootMetadata=rootMetadata&&(&frame==(depth?first:second));
        if(kind==StackVisitor::ValueSlot::Argument)rootMetadata=rootMetadata&&index==0;
        roots++;return true;
    });
    CHECK(result==PurecapWalkResult::Complete&&roots==6&&rootMetadata);
    CHECK(first->setArgumentCountIncludingThis(1));
    roots=0;
    CHECK(StackVisitor::visitValueCells(stack,[&](JSCell*,const CallFrame&,size_t,StackVisitor::ValueSlot,size_t){roots++;return true;})==PurecapWalkResult::Complete&&roots==5);
    CHECK(first->setArgumentCountIncludingThis(3));
    auto& corrupt=const_cast<PurecapCallFrameHeader&>(second->header());
    auto original=corrupt.callerFrame;
    corrupt.callerFrame=__builtin_cheri_tag_clear(original);
    CHECK(StackVisitor::visit(stack,[](const CallFrame&,size_t){return true;})==PurecapWalkResult::InvalidFrame);
    corrupt.callerFrame=original;
    corrupt.argumentCountIncludingThis=2;
    CHECK(StackVisitor::visit(stack,[](const CallFrame&,size_t){return true;})==PurecapWalkResult::InvalidFrame);
    corrupt.argumentCountIncludingThis=1;
    CHECK(second->setCallSiteIndex(24)); // Failure also released the walk guard.
    CHECK(stack.pop()&&stack.top()==first&&stack.size()==1);
    CHECK(__builtin_cheri_equal_exact(stack.top()->thisValue().asCell(),ro));
    CHECK(!first->setZombieFrame(JSValue(0), code));
    CHECK(first->setZombieFrame(JSValue(p), code));
    CHECK(first->argumentCount() == 0 && first->thisValue().isUndefined() && first->local(0)->isEmpty());
    CHECK(!first->bytecodeIndex() && __builtin_cheri_equal_exact(first->codeBlock(), code));
    CHECK(__builtin_cheri_equal_exact(first->callee().asCell(), p));
    first->clearReturnPC();
    CHECK(!first->returnPCForInspection());
    CHECK(stack.pop()&&!stack.top()&&!stack.pop());
    // Many frames are destroyed iteratively, with stable parent addresses.
    for(unsigned i=0;i<192;i++)CHECK(stack.push(JSValue(p),innerArgs,0));
    visits=0;CHECK(stack.walk([&](const CallFrame&,size_t){visits++;return true;})==PurecapWalkResult::Complete&&visits==192);
    while(stack.pop()){}CHECK(stack.size()==0);
    {PurecapFrameStack automatic;for(unsigned i=0;i<32;i++)CHECK(automatic.push(JSValue(p),innerArgs,1));}
    std::free(raw);
    std::puts("newlib JSC owned frames, managed walking and value-cell enumeration passed");
    return 1;
}
