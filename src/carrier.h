#pragma once

#include <glm/glm.hpp>
#include <mu/utils.h>

#include "collision_model.h"
#include "damage.h"
#include "dat.h"

struct World;
struct Aircraft;
struct GroundObj;

// What a ship has for aircraft that need more runway than it is long, from the .acp file that CARRIER of the .dat names.
// All in the ground object. Everything is empty if it isn't there.
struct CarrierGear {
	CollisionModel wires;    // 2nd line, .srf of the area where the hook catches a wire
	CollisionModel catapult; // 3rd line, the area where one stands to be launched
	struct Wire { glm::vec3 a, b; };
	mu::Vec<Wire> shown;     // ARRESTINGWIRE, to draw
};

CarrierGear carrier_gear_from_dat(const DATMap& dat);

// What a ship does to an aircraft. The brake on the catapult holds it, whatever the engines do, full throttle without it launches it, and a hook that is down in the
// area of the wires, which goes with the brake, stops it.
struct CarrierPull {
	enum class Kind { NONE, CATAPULT, WIRE } kind;
	ObjectId ship;  // GroundObj::id
	float accel;    // m/s^2, along the nose, or against the way that it rolls
	bool was_ready; // it stood on the catapult in the last step
	bool was_over_wires; // it rolled over them in the last step
};

// Does it stand on a catapult and look to where that goes?
bool carrier_on_catapult(const World& world, const Aircraft& self);

// The crew of the deck brings an aircraft that stands on it to a free place on the catapult, or to the runway of an island.
// shortcut: at once, let it taxi when somebody can see it
enum class DeckPlace {
	NONE,     // the deck has no better one than where it stands
	OCCUPIED, // for now
	THERE,    // it was brought to it
};
DeckPlace carrier_bring_to_take_off(World& world, Aircraft& self);

// m/s^2 that a ship adds in this step
glm::vec3 carrier_pull(World& world, Aircraft& self);
