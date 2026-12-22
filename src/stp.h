#pragma once

#include <glm/vec3.hpp>
#include <mu/utils.h>

struct StartInfo {
	mu::Str name;
	glm::vec3 position;
	glm::vec3 attitude; // radians: heading, pitch, bank. See transformation_matrix()
	float speed;
	float throttle;
	bool landing_gear_is_out = true;

	int iff = -1; // P IFF, only for this team. -1 is for everybody

	// P CARRIER, tag of the ground object that it stands on, or empty. Position and attitude are where that is
	// before it moves.
	// shortcut: nobody reads it, decks aren't solid and ships don't move yet
	mu::Str carrier;
	glm::vec3 carrier_position; // from the origin of the carrier, which may be turned
	glm::vec3 carrier_attitude;
};

// only the starts before the first mistake if the file is malformed
mu::Vec<StartInfo> start_info_from_stp_file(mu::StrView stp_file_abs_path);
