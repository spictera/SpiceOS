#pragma once

#include <wtf/SpiceOSWeakRefState.h>

namespace WTF {

template<typename T, DestructionThread destructionThread = DestructionThread::Any>
class ThreadSafeRefCountedAndCanMakeThreadSafeWeakPtr {
	WTF_MAKE_NONCOPYABLE(ThreadSafeRefCountedAndCanMakeThreadSafeWeakPtr);
	WTF_DEPRECATED_MAKE_FAST_ALLOCATED(ThreadSafeRefCountedAndCanMakeThreadSafeWeakPtr);
public:
	SWIFT_UNSAFE void ref() const
	{
		if (auto* block = m_state.ref())
			block->strongRef();
	}

	SWIFT_UNSAFE void deref() const
	{
		auto [block, destroysObject] = m_state.deref();
		if (block) {
			block->template strongDeref<T, destructionThread>();
			return;
		}
		if (!destroysObject)
			return;

		SUPPRESS_UNCOUNTED_LAMBDA_CAPTURE auto deleteObject = [this] {
			delete static_cast<const T*>(this);
		};
		switch (destructionThread) {
		case DestructionThread::Any:
			deleteObject();
			break;
		case DestructionThread::Main:
			ensureOnMainThread(WTF::move(deleteObject));
			break;
		case DestructionThread::MainRunLoop:
			ensureOnMainRunLoop(WTF::move(deleteObject));
			break;
		}
	}

	uint32_t refCount() const
	{
		auto [block, count] = m_state.snapshot();
		return block ? block->refCount() : count;
	}

	bool hasOneRef() const { return refCount() == 1; }

	uint32_t weakRefCount() const
	{
		auto* block = m_state.snapshot().controlBlock;
		return block ? block->weakRefCount() : 0;
	}

protected:
	ThreadSafeRefCountedAndCanMakeThreadSafeWeakPtr() = default;

	~ThreadSafeRefCountedAndCanMakeThreadSafeWeakPtr()
	{
		ASSERT_WITH_SECURITY_IMPLICATION(refCount() == 1);
	}

	NODELETE SUPPRESS_NODELETE ThreadSafeWeakPtrControlBlock& controlBlock() const
	{
		if (auto* block = m_state.snapshot().controlBlock)
			return *block;

		auto* candidate = new ThreadSafeWeakPtrControlBlock(this);
		auto* block = m_state.publish(candidate, [candidate](uint32_t count) {
			candidate->setStrongReferenceCountDuringInitialization(count);
		});
		if (block != candidate)
			delete candidate;
		return *block;
	}

private:
	template<typename> friend class ThreadSafeWeakPtr;
	template<typename> friend class ThreadSafeWeakRef;
	template<typename> friend class ThreadSafeWeakHashSet;

	mutable SpiceOSWeakRefState<ThreadSafeWeakPtrControlBlock> m_state;
} SWIFT_RETURNED_AS_UNRETAINED_BY_DEFAULT BASE_CLASS_SWIFT_SHARED_REFERENCE(.ref, .deref);

} // namespace WTF
