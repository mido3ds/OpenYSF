#pragma once

#include <new>

#include <mu/utils.h>

// Free all that was allocated from it. `self = {}` forgets the blocks without freeing them.
inline void arena_reset(mu::memory::Arena& self) {
	self.~Arena();
	new (&self) mu::memory::Arena;
}

// use it instead of mu::memory::reset_tmp(), which has the same problem
inline void memory_reset_tmp() {
	arena_reset(*static_cast<mu::memory::Arena*>(mu::memory::tmp()));
}
