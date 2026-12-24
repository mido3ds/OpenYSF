#include "web.h"

#include <emscripten.h>
#include <emscripten/eventloop.h>

#include "world.h"

// what other libraries expect of the system

namespace mu {
	// the console of the browser shows the stack by itself
	size_t _callstack_capture(void**, size_t) { return 0; }
	void _callstack_print_to(void**, size_t) {}

	Str folder_config(memory::Allocator* allocator) { return Str("/config", allocator); }
}

static World* world;

void web_begin(World& self) {
	world = &self;
	if (world->controlled) {
		control_begin(*world);
	}
	emscripten_runtime_keepalive_push();
	EM_ASM({ Module.game_has_begun(); });
}

///////////////////////////// for page.js /////////////////////////////

extern "C" {
	// a command of --control, returns its line of JSON
	EMSCRIPTEN_KEEPALIVE const char* web_command(const char* line) {
		static mu::Str reply;
		reply = control_run(*world, line);
		return reply.c_str();
	}
}
