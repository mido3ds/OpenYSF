// Only in the browser build: what other libraries expect of the system.
#include <mu/utils.h>

namespace mu {
	// the console of the browser shows the stack by itself
	size_t _callstack_capture(void**, size_t) { return 0; }
	void _callstack_print_to(void**, size_t) {}

	Str folder_config(memory::Allocator* allocator) { return Str("/config", allocator); }
}
