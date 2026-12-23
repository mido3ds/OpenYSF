#include "src/aircraft.h"
#include "tests/test.h"

TEST_SUITE(test_controls_devices_travel) {
	AircraftControls controls {};
	mu_test(controls.gear.actual == 1); // parked aircraft stand on their gear

	controls.gear.command = 0;
	controls.flap.command = 0.4f;
	controls.bomb_bay.command = 7; // out of range commands stop at the end of travel
	aircraft_controls_advance(controls, 0.5f);
	mu_test(controls.gear.actual < 1 && controls.gear.actual > 0);
	mu_test(controls.flap.actual > 0 && controls.flap.actual < 0.4f);
	mu_test(controls.spoiler.actual == 0);

	// arrives and stays, whatever the size of dt
	aircraft_controls_advance(controls, 1000);
	aircraft_controls_advance(controls, 0.5f);
	mu_test(controls.gear.actual == 0);
	mu_test(controls.flap.actual == 0.4f);
	mu_test(controls.bomb_bay.actual == 1);

	controls.gear.command = 1;
	aircraft_controls_advance(controls, 1000);
	mu_test(controls.gear.actual == 1);
}
