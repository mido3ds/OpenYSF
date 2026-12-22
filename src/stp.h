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
};

// only the starts before the first mistake if the file is malformed
mu::Vec<StartInfo> start_info_from_stp_file(mu::StrView stp_file_abs_path);
