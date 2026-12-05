/* Managed experimental frame-chain walking; no native/unwind/GC integration. */
#pragma once
#include "PurecapFrameStack.h"
namespace JSC {
class StackVisitor final {
public:
    enum class ValueSlot { Callee, This, Argument, Local };
    template<class Visitor> static PurecapWalkResult visit(PurecapFrameStack& stack,Visitor&& visitor)
    {return stack.walk(std::forward<Visitor>(visitor));}
    template<class Visitor> static PurecapWalkResult visitFrom(const CallFrame* start, Visitor&& visitor)
    {
        if (!start)
            return PurecapWalkResult::Complete;
        if (!start->m_owner)
            return PurecapWalkResult::InvalidFrame;
        bool found = false;
        size_t depth = 0;
        auto result = start->m_owner->walk([&](const CallFrame& frame, size_t) {
            found |= &frame == start;
            return !found || visitor(frame, depth++);
        });
        if (result == PurecapWalkResult::Complete && !found)
            return PurecapWalkResult::InvalidFrame;
        return result;
    }

    struct HandlerSearch {
        const CallFrame* match { nullptr };
        const CallFrame* last { nullptr };
    };

    template<class Matcher> static HandlerSearch findHandlerFrame(const CallFrame* start, Matcher&& matches)
    {
        HandlerSearch search;
        auto result = visitFrom(start, [&](const CallFrame& frame, size_t) {
            search.last = &frame;
            auto* codeBlock = frame.codeBlock();
            auto index = frame.bytecodeIndex();
            if (frame.isNativeCalleeFrame() || !codeBlock || !index || !matches(codeBlock, index))
                return true;
            search.match = &frame;
            return false;
        });
        if (result != PurecapWalkResult::Complete && result != PurecapWalkResult::Stopped)
            return {};
        return search;
    }

    // The callback gets original capabilities, not reconstructed integer addresses.
    // CodeBlock metadata and other VM/heap roots are not covered by this API.
    template<class Visitor> static PurecapWalkResult visitValueCells(PurecapFrameStack& stack,Visitor&& visitor)
    {
        auto visitFrame = [&](const CallFrame& frame,size_t depth){
            auto emit=[&](JSValue value,ValueSlot slot,size_t index){
                return !value.isCell()||visitor(value.asCell(),frame,depth,slot,index);
            };
            if(!emit(frame.callee(),ValueSlot::Callee,0))return false;
            if(!emit(*frame.thisValue(),ValueSlot::This,0))return false;
            for(size_t i=0;i<frame.argumentCountIncludingThis()-1;i++)
                if(!emit(*frame.argument(i),ValueSlot::Argument,i))return false;
            for(size_t i=0;i<frame.localCount();i++)
                if(!emit(*frame.local(i),ValueSlot::Local,i))return false;
            return true;
        };
        return stack.walkFrames(visitFrame, true);
    }
};
}
