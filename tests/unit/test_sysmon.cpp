#include "src/world.h"
#include "tests/test.h"

static void _some_system(World& world) {
	DEF_SYSTEM
	world.settings.fps_limit++;
}

static void _other_system(World& world) {
	DEF_SYSTEM
	world.settings.fps_limit += 100;
}

TEST_SUITE(test_sysmon_two_worlds) {
	World a {}, b {};
	a.settings.fps_limit = b.settings.fps_limit = 0;

	_some_system(a);
	_other_system(a);
	_other_system(b); // b sees this system first, it had another index in a
	_some_system(b);

	mu_test(a.settings.fps_limit == 101);
	mu_test(b.settings.fps_limit == 101);
#ifdef DEBUG
	bool found = false;
	for (auto& system : b.sysmon.systems) {
		if (system.name == "_other_system") {
			found = true;
			system.enabled = false; // only in b
		}
	}
	mu_test(found);
	_other_system(a);
	_other_system(b);
	mu_test(a.settings.fps_limit == 201);
	mu_test(b.settings.fps_limit == 101);
#endif
}
