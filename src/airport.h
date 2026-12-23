#pragma once

#include <glm/glm.hpp>
#include <mu/utils.h>

#include "collision_model.h"
#include "damage.h"
#include "nav.h"

struct World;

// Where the glide slope of a NavAid begins: of ILS boxes next to runways, of ships and of islands. All in the ground object,
// range is 0 if it has none.
struct GlideSlope {
	glm::vec3 pos;
	glm::vec3 dir; // unit, away from the runway and up, to where aircraft come from
	float range;   // metres
	float before, after; // metres of the deck behind and ahead of pos, 0 if it isn't on a deck
};

// deck: see GroundObj::deck
GlideSlope glide_slope_from_nav_aid(const NavAid& aid, const CollisionModel& deck);

// one direction of a runway or a deck
struct Runway {
	mu::Str name;        // tag of its ILS, or of its pattern (path with id 12), empty if it has neither
	glm::vec3 touchdown; // on the ground, where the glide slope ends
	glm::vec3 dir;       // unit, level, to where aircraft land and take off
	float glide;         // radians
	float before, after; // metres of it on both sides of the touchdown
	float width;
	float middle;         // metres that its middle is right of the touchdown, 0 unless a pilot takes off beside it
	bool has_ils;

	ObjectId carrier_id;  // GroundObj::id of the ship that it is on, 0 -> on the ground
	glm::vec3 velocity;   // of that ship
};

// how to taxi, in the direction of its points
struct TaxiPath {
	mu::Vec<glm::vec3> points;
};

// where airways start and end, and what they go over
struct Airports {
	mu::Vec<Runway> runways;          // not the ones on ships, see runway_find()
	mu::Vec<TaxiPath> to_runway;      // paths with id 11, their last segment is on the runway, for the takeoff
	mu::Vec<TaxiPath> from_runway;    // paths with id 10, to a place to park
	struct Place { mu::Str tag; glm::vec3 pos; float radius; };
	mu::Vec<Place> places;            // tagged regions of airports and fixes
	bool should_be_loaded;            // after the ground objects, sys::airports_load() does
};

// Called when the scenery and its ground objects are there.
Airports airports_from_scenery(const World& world);

// The one with that tag as it is now, on a ship too. False if there is none.
bool runway_find(const World& world, mu::StrView name, Runway& runway);

// The deck of a ground object, false if it has no glide slope.
bool runway_on_ground_obj(const World& world, int index, Runway& runway);

// The best one to land at from pos: near, long enough and not with the wind from behind, false if there is none.
// needs_ils: only the ones with an ILS, as the autopilot of the manual
bool runway_find_nearest(const World& world, const glm::vec3& pos, float min_length, bool needs_ils, Runway& runway);

// Where a point of an air route is: tag of a region or of a ground object, false if there is none.
bool airport_place_find(const World& world, mu::StrView tag, glm::vec3& pos);
