#pragma once

// Light of the sun and the sky at any hour, and the tables that shaders read the sky from. See shaders/atmosphere.h

#include <glm/vec3.hpp>

#include "gpu.h"

// Haze of shaders/atmosphere.h for a visibility in metres. The sky is a bit clearer than what things vanish in, or it would be white
float sky_haze(float visibility);

// where the sun is at that hour (0 to 24), if at noon it is there. It rises in the east at 6 and sets in the west at 18
glm::vec3 sky_sun_dir(float hour, const glm::vec3& at_noon);

struct SkyLight {
	glm::vec3 sun;  // on a surface that faces it, 1 -> as much as in space
	glm::vec3 blue; // on a level surface, of the whole sky without the sun
};

// up: sine of the elevation of the sun, altitude: metres
SkyLight sky_light(float up, float haze, float altitude);

struct SkyTables {
	GpuTexture sun, again, view;
	float haze = -1, up, altitude; // that they are for
};

// Outside of a pass. Does nothing if they are for the same sky already, else true
bool sky_tables_update(SkyTables& self, float up, float haze, float altitude);
void sky_tables_free(SkyTables& self);
