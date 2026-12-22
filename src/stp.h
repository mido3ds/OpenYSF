#pragma once

#include <glm/vec3.hpp>
#include <mu/utils.h>

struct StartInfo {
	mu::Str name;
	glm::vec3 position;
	glm::vec3 attitude;
	float speed;
	float throttle;
	bool landing_gear_is_out = true;
};

mu::Vec<StartInfo> start_info_from_stp_file(mu::StrView stp_file_abs_path);
