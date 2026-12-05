#pragma once

#include <wtf/SpiceOSStackSnapshot.h>

namespace WTF {

template<class Block>
struct SpiceOSHeapBlockAddressKey 
{
	static unsigned hash(size_t blockAddress)
	{
		return static_cast<unsigned>(blockAddress / Block::blockSize);
	}

	static bool equal(const Block* block, size_t blockAddress)
	{
		return __builtin_cheri_address_get(block) == blockAddress;
	}
};

template<class Block, class Registry>
inline Block* spiceosFindHeapBlock(const Registry& registry, size_t address)
{
	auto match = registry.template find<SpiceOSHeapBlockAddressKey<Block>>(address & ~(Block::blockSize - 1));
	return match == registry.end() ? nullptr : *match;
}

template<class Block>
inline char* spiceosAddressInHeapBlock(Block* block, size_t address)
{
	if (!block || !spiceosSnapshotCanAccess(block, Block::blockSize, __CHERI_CAP_PERMISSION_PERMIT_LOAD__))
		return nullptr;
	size_t base = __builtin_cheri_address_get(block);
	if (address < base || address - base >= Block::blockSize)
		return nullptr;
	return static_cast<char*>(__builtin_cheri_address_set(block, address));
}

}
