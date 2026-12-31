#pragma once

// Installed only for synchronous top-level program requests on the
// renderer. The VM owns the source and all generated code.
namespace JSC {
struct ProgramProfile {
	unsigned long (*now)();
	unsigned hits = 0, misses = 0, rejected = 0;
	unsigned long lookup = 0, parse = 0, generate = 0;
	static inline ProgramProfile* active = nullptr;
};
}
